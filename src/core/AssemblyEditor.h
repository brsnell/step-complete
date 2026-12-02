#pragma once

#include "core/AssemblyIndex.h"
#include "core/Document.h"
#include "core/Pattern.h"
#include "core/StepImporter.h"
#include "core/Units.h"

#include <TDF_Label.hxx>
#include <gp_Trsf.hxx>

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

class XCAFDoc_ShapeTool;

namespace sc::core {

// Where add() puts a copied instance (docs/designs/assembly-editor.md, decision 4).
enum class AddPlacement {
  AsInSource, // at its world placement in the source model
  AtOrigin,   // in the part's own coordinates
};

struct SaveResult {
  bool ok = false;
  std::string error;        // set when !ok
  bool tessellated = false; // written as AP242, for a part read from a mesh file (AP214 cannot hold it)
};

// An assembly being built from instances of open models (docs/designs/assembly-editor.md).
//
// Owns an editable XCAF document with one root assembly. Every edit is one OCAF transaction, so
// undo() and redo() step through them. After each change the editor publishes a snapshot: an
// AssemblyIndex over a copy of the document (the geometry is shared, not copied), which never
// changes afterwards, so viewers and background jobs can keep reading it while the next edit is
// made. The snapshot reports the editor's own ids (pathId, prototypeId), which stay the same from
// one edit to the next; edits take those ids.
//
// GUI thread only; save() may run on another thread, since it writes from a snapshot.
class AssemblyEditor {
public:
  static constexpr int UndoLimit = 100;

  explicit AssemblyEditor(const std::string& rootName);
  ~AssemblyEditor();

  AssemblyEditor(const AssemblyEditor&) = delete;
  AssemblyEditor& operator=(const AssemblyEditor&) = delete;

  // The value written to a saved file's STEP header ("STEP Complete 2.0.0").
  static std::string originatingSystem();
  // The document was read from a STEP file the editor saved (decision 1).
  static bool isOwnFile(const Document& document);
  // An editor holding a copy of 'model', a file the editor saved: null unless isOwnFile and the
  // model has one root assembly. The source document is not changed.
  static std::unique_ptr<AssemblyEditor> reopen(const AssemblyIndex& model);

  const std::shared_ptr<const AssemblyIndex>& snapshot() const { return _snapshot; }
  // The snapshot, with a document that holds its placements: after a move, snapshot() keeps the
  // previous document (AssemblyIndex::withPlacementsOf), which saving and the glTF and OBJ
  // writers cannot use. Copies the document once per state, when first asked.
  std::shared_ptr<const AssemblyIndex> exactSnapshot();
  std::string rootPathId() const;

  // --- Edits: each is one undo step; false (or nothing created) when nothing changed -----------

  // Copies 'nodes' of 'source' into the assembly 'parentPathId' (the root or a sub-assembly).
  // A definition copied before from the same source is reused. Returns the new instances' ids.
  std::vector<std::string> add(const AssemblyIndex& source, const std::vector<NodeId>& nodes,
                               const std::string& parentPathId,
                               AddPlacement placement = AddPlacement::AsInSource);
  // Removes instances, and definitions no instance uses any more.
  bool remove(const std::vector<std::string>& pathIds);
  // Adds a copy of each instance beside it, at the same place. Returns the copies' ids.
  std::vector<std::string> duplicate(const std::vector<std::string>& pathIds);
  // Sets an instance's placement in its parent assembly.
  bool setLocation(const std::string& pathId, const gp_Trsf& local);
  // Moves instances by a world transform (applied after their current world placement).
  bool transform(const std::vector<std::string>& pathIds, const gp_Trsf& world);

  // --- Sub-assemblies (decision 13); each instance keeps its world placement --------------
  // Puts the instances into a new sub-assembly named 'name', under the first one's parent.
  // Returns the new sub-assembly's id; empty when refused (a sub-assembly would contain itself).
  std::string group(const std::vector<std::string>& pathIds, const std::string& name);
  // Moves a sub-assembly's components up into its parent and removes it. Returns their ids.
  std::vector<std::string> ungroup(const std::string& pathId);
  // Moves instances into the sub-assembly (or the root) 'parentPathId'. Returns their new ids;
  // empty when refused (one would contain itself).
  std::vector<std::string> reparent(const std::vector<std::string>& pathIds, const std::string& parentPathId);
  enum class RenameTarget {
    Instance,   // this instance's name (the root: the assembly's)
    Definition, // the product name every instance of it shares
  };
  bool rename(const std::string& pathId, const std::string& name, RenameTarget target);
  // Pattern copies of each instance under its own parent (decision 14), one undo step. Returns
  // the copies' ids; empty when the spec makes none.
  std::vector<std::string> pattern(const std::vector<std::string>& pathIds, const PatternSpec& spec);
  // Gives a sub-assembly instance a definition of its own (decision 6): its sub-assembly levels
  // are copied, its parts stay shared. Returns its new id; empty for a part or the root.
  std::string makeUnique(const std::string& pathId);

  bool canUndo() const;
  bool canRedo() const;
  bool undo();
  bool redo();
  // Forgets the undo history: what the assembly holds now is where it starts from.
  void clearHistory();

  // Writes the current snapshot as STEP (see saveAssembly).
  SaveResult save(const std::string& utf8Path, LengthUnit unit, const ProgressCallback& progress = {});

private:
  struct SourceCopies;

  // What an undo step changed: a move only changes placements, so its snapshot keeps the
  // previous document (exactSnapshot).
  enum class EditKind { Structure, Move };

  template <typename Change>
  bool edit(EditKind kind, Change&& change);
  void removeOrphans();
  void refresh(EditKind kind);
  std::shared_ptr<const AssemblyIndex> copySnapshot() const;
  NodeId liveNode(const std::string& pathId) const;
  // The selected instances that can be edited: known, not the root, not inside another of them,
  // and one per component label (two paths through a shared definition are one component).
  std::vector<NodeId> editableInstances(const std::vector<std::string>& pathIds) const;
  SourceCopies& copiesFor(const DocumentPtr& source);

  DocumentPtr _document;
  OccHandle<XCAFDoc_ShapeTool> _shapes;
  TDF_Label _root;
  std::unique_ptr<AssemblyIndex> _live; // over _document, for resolving ids
  std::unordered_map<std::string, NodeId> _liveIds;
  std::shared_ptr<const AssemblyIndex> _snapshot;
  std::shared_ptr<const AssemblyIndex> _exact; // exactSnapshot's copy of the current state
  std::vector<EditKind> _done;                 // beside OCAF's undo history, newest last
  std::vector<EditKind> _undone;               // beside its redo history
  std::vector<std::unique_ptr<SourceCopies>> _copies;
};

// Writes an editor snapshot as STEP AP214 with names, colors, layers and materials, in 'unit'
// (millimetres, centimetres, metres, inches or feet), with STEP Complete as the originating
// system. The file is written beside the target under a temporary name and then renamed over
// it, so a failed save leaves the old file. Takes xcafMutex (OCCT's writer settings are global).
SaveResult saveAssembly(const AssemblyIndex& snapshot, const std::string& utf8Path, LengthUnit unit,
                        const ProgressCallback& progress = {});

} // namespace sc::core
