#pragma once

#include "core/AssemblyIndex.h"
#include "core/OccHandle.h"
#include "render/SceneStyle.h"

#include <AIS_InteractiveContext.hxx>
#include <AIS_InteractiveObject.hxx>
#include <Bnd_Box.hxx>
#include <Graphic3d_SequenceOfHClipPlane.hxx>
#include <Quantity_Color.hxx>
#include <SelectMgr_EntityOwner.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Pnt.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

class XCAFPrs_AISObject;

namespace sc::render {

// Builds and manages the 3D presentation of an assembly.
//
// Instancing: each distinct part (prototype label + inherited color) gets one
// XCAFPrs_AISObject, which is never displayed itself. Every part instance is
// an AIS_ConnectedInteractive that references it with its own placement, so a
// part used 500 times is triangulated and uploaded to the GPU once.
//
// An instance that needs its own appearance (e.g. transparency) is detached
// into a dedicated presentation, because connected objects share their
// prototype's graphic aspects.
//
// All methods take node ids; assembly nodes apply to every part below them.
// Methods never redraw the viewer; the caller invalidates the view afterwards.
class SceneManager {
public:
  explicit SceneManager(const OccHandle<AIS_InteractiveContext>& context);
  ~SceneManager();

  SceneManager(const SceneManager&) = delete;
  SceneManager& operator=(const SceneManager&) = delete;

  void setModel(std::shared_ptr<const core::AssemblyIndex> index);
  // Shows an edited version of the model (an assembly editor's next snapshot,
  // docs/designs/assembly-editor.md): the parts' presentations whose prototype (by prototypeId)
  // and color are unchanged are kept, so only the instances are rebuilt. Every part is shown
  // again, without its transparency, color or explode offset: the caller puts those back.
  void updateModel(std::shared_ptr<const core::AssemblyIndex> index);
  // Shows a version of the model that differs only in placements (an assembly editor's move):
  // every part keeps its presentation, look and visibility and is placed again. Falls back to
  // updateModel when the structure differs.
  void updatePlacements(std::shared_ptr<const core::AssemblyIndex> index);
  // The presentations drawing the visible parts below 'nodes' (for the placement gizmo, which
  // moves them while it is dragged).
  std::vector<OccHandle<AIS_InteractiveObject>> presentationsOf(const std::vector<core::NodeId>& nodes) const;
  // Copies of the visible parts below 'nodes', each set moved by one of 'transforms' (world,
  // applied after the parts' placement): a pattern's preview (docs/designs/assembly-editor.md,
  // decision 14). Not pickable. Empty transforms, clearPreview or a new model remove it.
  void showPreview(const std::vector<core::NodeId>& nodes, const std::vector<gp_Trsf>& transforms);
  void clearPreview();
  int previewCount() const { return static_cast<int>(_preview.size()); }
  void clear();
  const std::shared_ptr<const core::AssemblyIndex>& model() const { return _index; }

  DisplayStyle displayStyle() const { return _style; }
  void setDisplayStyle(DisplayStyle style);

  // --- Visibility ---------------------------------------------------------------
  void setVisible(const std::vector<core::NodeId>& nodes, bool visible);
  void isolate(const std::vector<core::NodeId>& nodes);
  void showAll();
  // Parts: whether shown. Assemblies: whether any part below is shown.
  bool isVisible(core::NodeId node) const;

  // --- Appearance -----------------------------------------------------------------
  // 0 = opaque, 1 = invisible.
  void setTransparency(const std::vector<core::NodeId>& nodes, double transparency);

  // --- Selection ------------------------------------------------------------------
  // Part instance shown by an interactive object, or NoNode (e.g. the view cube).
  core::NodeId partOf(const OccHandle<AIS_InteractiveObject>& object) const;
  // Currently selected part instances, from the context's selection.
  std::vector<core::NodeId> selectedParts() const;
  // Replaces the context selection with the visible parts below the given nodes.
  void select(const std::vector<core::NodeId>& nodes);

  // --- Picking modes -------------------------------------------------------------
  // Selection modes active on every displayed part (AIS_Shape::SelectionMode
  // values). Empty means whole parts (mode 0), the default. Changing modes
  // clears the selection.
  void setSelectionModes(const std::vector<int>& modes);
  const std::vector<int>& selectionModes() const { return _selectionModes; }
  static std::vector<int> subShapeModes(bool vertices, bool edges, bool faces);

  struct PickedEntity {
    core::NodeId part = core::NoNode;
    // The picked vertex/edge/face in world coordinates of the assembled model (an exploded
    // part's offset is not in it: the tools that pick do not run exploded).
    TopoDS_Shape worldShape;
  };
  // The B-rep entity behind a sub-shape selection owner, or nullopt (whole
  // objects, the view cube, measurement witnesses).
  std::optional<PickedEntity> pickedEntity(const OccHandle<SelectMgr_EntityOwner>& owner) const;
  // Where the selector's last pick met this owner. Not always the first pick: a selection filter
  // (the section handles while a tool picks sub-shapes) can drop owners in front of it.
  static gp_Pnt pickedPoint(const OccHandle<AIS_InteractiveContext>& context,
                            const OccHandle<SelectMgr_EntityOwner>& owner);

  // --- Section planes ------------------------------------------------------------
  // Clip planes applied to every part (not to PMI, measurement witnesses or the
  // view cube, which stay whole). Null or empty removes clipping.
  void setClipPlanes(const OccHandle<Graphic3d_SequenceOfHClipPlane>& planes);
  const OccHandle<Graphic3d_SequenceOfHClipPlane>& clipPlanes() const { return _clipPlanes; }

  // --- Geometry check -------------------------------------------------------------
  // Draws one faulty face, edge or vertex (world coordinates) in red on top of the
  // model, replacing the previous one; a null shape clears it. Not selectable.
  void showIssue(const TopoDS_Shape& worldShape);
  void clearIssue();
  bool hasIssue() const { return !_issue.IsNull(); }

  // --- Part colors (docs/designs/part-color-overrides.md) -------------------------------
  // The user's color for whole part instances (assemblies: every part below), replacing the
  // file's colors; nullopt gives the file's colors back. Kept while overridden and restored.
  void setPartColor(const std::vector<core::NodeId>& nodes, const std::optional<Quantity_Color>& color);
  std::optional<Quantity_Color> partColor(core::NodeId part) const;

  // --- Part overrides ----------------------------------------------------------------
  // Shows another presentation in place of a part's own (e.g. the wall thickness colors) while
  // keeping its visibility, selection and clip planes; selecting it selects the part. Null
  // restores the part's own presentation. The override is positioned by its own transformation.
  void setPartOverride(core::NodeId part, const OccHandle<AIS_InteractiveObject>& presentation);
  void clearPartOverrides();
  bool hasOverride(core::NodeId part) const;

  // --- Exploded view ---------------------------------------------------------------
  // A world translation per node id (docs/designs/exploded-view.md), applied to each part on top
  // of its placement; empty (or a shorter vector) puts the parts back. Overrides keep their own
  // placement.
  void setPartOffsets(std::vector<gp_Vec> offsets);
  bool isExploded() const { return !_offsets.empty(); }
  // The part's placement as displayed: its offset, then its location in the assembly.
  gp_Trsf displayedPlacement(core::NodeId part) const;

  // World bounding box of the visible parts below the nodes (void if none), as displayed.
  Bnd_Box boundingBox(const std::vector<core::NodeId>& nodes) const;

  // Diagnostics: number of shared prototypes and of instances using them.
  int prototypeCount() const { return static_cast<int>(_prototypes.size()); }
  int detachedCount() const;

private:
  struct PartEntry {
    OccHandle<AIS_InteractiveObject> object; // connected instance or detached presentation
    OccHandle<AIS_InteractiveObject> own;    // while overridden: the part's own presentation
    bool visible = false;
    bool detached = false;
    std::optional<Quantity_Color> color; // the user's part color
  };

  OccHandle<XCAFPrs_AISObject> prototypeFor(const core::AssemblyNode& node);
  OccHandle<AIS_InteractiveObject> createInstance(const core::AssemblyNode& node);
  void detach(core::NodeId part);
  void replaceObject(core::NodeId id, PartEntry& part, const OccHandle<AIS_InteractiveObject>& object);
  void displayPart(const OccHandle<AIS_InteractiveObject>& object);
  void place(const OccHandle<AIS_InteractiveObject>& object, const gp_Trsf& placement);
  std::vector<int> activeSelectionModes() const;
  void applyStyleTo(const OccHandle<AIS_InteractiveObject>& object);
  void applyHighlightMode();
  std::vector<core::NodeId> expandToParts(const std::vector<core::NodeId>& nodes) const;
  PartEntry* entry(core::NodeId part);
  const PartEntry* entry(core::NodeId part) const;

  OccHandle<AIS_InteractiveContext> _context;
  std::shared_ptr<const core::AssemblyIndex> _index;
  std::vector<PartEntry> _parts; // indexed by NodeId; empty object for assemblies
  std::unordered_map<const AIS_InteractiveObject*, core::NodeId> _objectToPart;
  struct Prototype {
    OccHandle<XCAFPrs_AISObject> presentation;
    // The model whose label the presentation reads: an older snapshot after updateModel, kept
    // open as long as the presentation uses it.
    std::shared_ptr<const core::AssemblyIndex> owner;
  };
  void removeParts();
  void buildParts();
  std::map<std::string, Prototype> _prototypes; // by prototypeId and color
  DisplayStyle _style = DisplayStyle::ShadedWithEdges;
  std::vector<int> _selectionModes;
  OccHandle<Graphic3d_SequenceOfHClipPlane> _clipPlanes;
  OccHandle<AIS_InteractiveObject> _issue;                // the geometry check's red highlight
  std::vector<gp_Vec> _offsets;                           // exploded view, by NodeId
  std::vector<OccHandle<AIS_InteractiveObject>> _preview; // showPreview's copies
};

} // namespace sc::render
