#include "core/AssemblyEditor.h"

#include "core/ProgressBridge.h"
#include "core/Version.h"

#include <APIHeaderSection_MakeHeader.hxx>
#include <BRep_Tool.hxx>
#include <DESTEP_Parameters.hxx>
#include <IFSelect_ReturnStatus.hxx>
#include <NCollection_DataMap.hxx>
#include <STEPCAFControl_Writer.hxx>
#include <STEPControl_StepModelType.hxx>
#include <Standard_Failure.hxx>
#include <TCollection_HAsciiString.hxx>
#include <TDF_Tool.hxx>
#include <TDataStd_Name.hxx>
#include <TDataStd_UAttribute.hxx>
#include <TDocStd_Document.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS.hxx>
#include <UnitsMethods_LengthUnit.hxx>
#include <XCAFDoc.hxx>
#include <XCAFDoc_ColorTool.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_Editor.hxx>
#include <XCAFDoc_ShapeTool.hxx>
#include <XCAFDoc_VisMaterial.hxx>

#include <algorithm>
#include <filesystem>
#include <random>
#include <set>
#include <system_error>

namespace sc::core {

namespace {

using LabelMap = NCollection_DataMap<TDF_Label, TDF_Label>;
using VisMaterialMap = NCollection_DataMap<OccHandle<XCAFDoc_VisMaterial>, OccHandle<XCAFDoc_VisMaterial>>;

std::string entryOf(const TDF_Label& label) {
  TCollection_AsciiString entry;
  TDF_Tool::Entry(label, entry);
  return entry.ToCString();
}

void markAssembly(const TDF_Label& label) {
  TDataStd_UAttribute::Set(label, XCAFDoc::AssemblyGUID());
}

void copyName(const TDF_Label& from, const TDF_Label& to) {
  OccHandle<TDataStd_Name> name;
  if (from.FindAttribute(TDataStd_Name::GetID(), name)) {
    TDataStd_Name::Set(to, name->Get());
  }
}

// Colors, layers, materials and attributes, then the name; shown, whatever the source said: hiding
// is view state in an assembly (decision 12), and OCCT's STEP writer crashes on a hidden instance.
void copyMetaData(const TDF_Label& from, const TDF_Label& to, VisMaterialMap& visMaterials) {
  XCAFDoc_Editor::CloneMetaData(from, to, &visMaterials);
  copyName(from, to);
  XCAFDoc_DocumentTool::ColorTool(to)->SetVisibility(to, true);
}

// Copies the definition at 'from' (a part, or an assembly with everything below it) into the
// document of 'to'. Definitions in 'copies' are reused, so a part placed many times stays one
// definition; 'copies' records the new ones. Labels in 'copies' that no longer hold a shape (their
// copy was undone) are copied again.
TDF_Label copyDefinition(const TDF_Label& from, const OccHandle<XCAFDoc_ShapeTool>& to, LabelMap& copies,
                         VisMaterialMap& visMaterials) {
  if (const TDF_Label* known = copies.Seek(from); known != nullptr && to->IsShape(*known)) {
    return *known;
  }
  TDF_Label copy;
  if (XCAFDoc_ShapeTool::IsAssembly(from)) {
    copy = to->NewShape();
    markAssembly(copy);
    copyMetaData(from, copy, visMaterials);
    NCollection_Sequence<TDF_Label> components;
    XCAFDoc_ShapeTool::GetComponents(from, components);
    for (const TDF_Label& component : components) {
      TDF_Label referred;
      if (!XCAFDoc_ShapeTool::GetReferredShape(component, referred)) {
        continue;
      }
      const TDF_Label definition = copyDefinition(referred, to, copies, visMaterials);
      if (definition.IsNull()) {
        continue;
      }
      const TDF_Label instance =
          to->AddComponent(copy, definition, XCAFDoc_ShapeTool::GetLocation(component));
      copyMetaData(component, instance, visMaterials);
    }
  } else {
    // A part: OCCT's clone keeps its sub-shape labels (face colors); their metadata is ours to copy.
    LabelMap cloned;
    copy = XCAFDoc_Editor::CloneShapeLabel(from, XCAFDoc_DocumentTool::ShapeTool(from), to, cloned);
    if (copy.IsNull()) {
      return copy;
    }
    for (LabelMap::Iterator it(cloned); it.More(); it.Next()) {
      copyMetaData(it.Key(), it.Value(), visMaterials);
    }
  }
  copies.Bind(from, copy);
  return copy;
}

// Copies the assembly levels of a definition in its own document; parts (and their colors,
// names...) stay the same definitions. For Make Unique.
TDF_Label copyAssemblyLevels(const TDF_Label& from, const OccHandle<XCAFDoc_ShapeTool>& shapes,
                             VisMaterialMap& visMaterials) {
  if (!XCAFDoc_ShapeTool::IsAssembly(from)) {
    return from;
  }
  const TDF_Label copy = shapes->NewShape();
  markAssembly(copy);
  copyMetaData(from, copy, visMaterials);
  NCollection_Sequence<TDF_Label> components;
  XCAFDoc_ShapeTool::GetComponents(from, components);
  for (const TDF_Label& component : components) {
    TDF_Label referred;
    if (XCAFDoc_ShapeTool::GetReferredShape(component, referred)) {
      const TDF_Label instance =
          shapes->AddComponent(copy, copyAssemblyLevels(referred, shapes, visMaterials),
                               XCAFDoc_ShapeTool::GetLocation(component));
      copyMetaData(component, instance, visMaterials);
    }
  }
  return copy;
}

// 'definition' is 'inside' or holds it at any depth: placing it there would make a cycle.
bool holds(const TDF_Label& definition, const TDF_Label& inside) {
  if (definition == inside) {
    return true;
  }
  NCollection_Sequence<TDF_Label> components;
  XCAFDoc_ShapeTool::GetComponents(definition, components);
  for (const TDF_Label& component : components) {
    TDF_Label referred;
    if (XCAFDoc_ShapeTool::GetReferredShape(component, referred) && holds(referred, inside)) {
      return true;
    }
  }
  return false;
}

UnitsMethods_LengthUnit stepUnit(LengthUnit unit) {
  switch (unit) {
  case LengthUnit::Micrometer:
    return UnitsMethods_LengthUnit_Micron;
  case LengthUnit::Millimeter:
    return UnitsMethods_LengthUnit_Millimeter;
  case LengthUnit::Centimeter:
    return UnitsMethods_LengthUnit_Centimeter;
  case LengthUnit::Meter:
    return UnitsMethods_LengthUnit_Meter;
  case LengthUnit::Inch:
    return UnitsMethods_LengthUnit_Inch;
  case LengthUnit::Foot:
    return UnitsMethods_LengthUnit_Foot;
  }
  return UnitsMethods_LengthUnit_Millimeter;
}

// A part read from a mesh file (STL, OBJ, glTF) is faces that hold only triangles, with no surface.
bool hasMeshOnlyFaces(const AssemblyIndex& index) {
  std::set<std::string> seen;
  for (const NodeId id : index.partInstances()) {
    if (!seen.insert(index.prototypeId(id)).second) {
      continue;
    }
    for (TopExp_Explorer face(index.prototypeShape(id), TopAbs_FACE); face.More(); face.Next()) {
      if (BRep_Tool::Surface(TopoDS::Face(face.Current())).IsNull()) {
        return true;
      }
    }
  }
  return false;
}

} // namespace

struct AssemblyEditor::SourceCopies {
  std::weak_ptr<Document> source;
  LabelMap definitions; // source definition label -> its copy in the editor's document
  VisMaterialMap visMaterials;
};

AssemblyEditor::AssemblyEditor(const std::string& rootName) : _document(std::make_shared<Document>()) {
  _shapes = XCAFDoc_DocumentTool::ShapeTool(_document->ocaf()->Main());
  _root = _shapes->NewShape();
  markAssembly(_root);
  TDataStd_Name::Set(_root, TCollection_ExtendedString(rootName.c_str(), true));
  _document->ocaf()->SetUndoLimit(UndoLimit); // what came before is the starting point, not an edit
  refresh(EditKind::Structure);
}

AssemblyEditor::~AssemblyEditor() = default;

std::string AssemblyEditor::originatingSystem() {
  return std::string(AppName) + ' ' + AppVersion;
}

bool AssemblyEditor::isOwnFile(const Document& document) {
  return document.format() == FileFormat::Step && document.originatingSystem().rfind(AppName, 0) == 0;
}

std::unique_ptr<AssemblyEditor> AssemblyEditor::reopen(const AssemblyIndex& model) {
  if (!model.document() || !isOwnFile(*model.document()) || model.roots().size() != 1 ||
      model.node(model.roots().front()).kind != NodeKind::Assembly) {
    return nullptr;
  }
  const AssemblyNode& root = model.node(model.roots().front());
  auto editor = std::make_unique<AssemblyEditor>(root.name);
  const OccHandle<TDocStd_Document>& ocaf = editor->_document->ocaf();
  // The copy is where the user starts from, so it is made outside the undo history.
  const int undoLimit = ocaf->GetUndoLimit();
  ocaf->SetUndoLimit(0);
  SourceCopies& copies = editor->copiesFor(model.document());
  copyMetaData(root.prototypeLabel, editor->_root, copies.visMaterials);
  for (const NodeId child : root.children) {
    const AssemblyNode& node = model.node(child);
    const TDF_Label definition =
        copyDefinition(node.prototypeLabel, editor->_shapes, copies.definitions, copies.visMaterials);
    if (!definition.IsNull()) {
      const TDF_Label instance = editor->_shapes->AddComponent(
          editor->_root, definition, XCAFDoc_ShapeTool::GetLocation(node.instanceLabel));
      copyMetaData(node.instanceLabel, instance, copies.visMaterials);
    }
  }
  editor->_shapes->UpdateAssemblies();
  ocaf->SetUndoLimit(undoLimit);
  editor->refresh(EditKind::Structure);
  return editor;
}

std::string AssemblyEditor::rootPathId() const {
  return entryOf(_root);
}

template <typename Change>
bool AssemblyEditor::edit(EditKind kind, Change&& change) {
  const OccHandle<TDocStd_Document>& ocaf = _document->ocaf();
  ocaf->OpenCommand();
  bool changed = false;
  try {
    changed = change();
    if (changed) {
      removeOrphans();
      _shapes->UpdateAssemblies();
    }
  } catch (const Standard_Failure&) {
    changed = false;
  }
  if (!changed) {
    ocaf->AbortCommand();
    return false;
  }
  ocaf->CommitCommand();
  _done.push_back(kind);
  if (_done.size() > static_cast<size_t>(UndoLimit)) {
    _done.erase(_done.begin()); // OCAF forgets its oldest step too
  }
  _undone.clear();
  refresh(kind);
  return true;
}

void AssemblyEditor::removeOrphans() {
  // A definition whose last instance went is a free shape, which would be saved as a second
  // root. Removing an orphaned assembly can orphan what it held, hence the loop.
  for (bool removed = true; removed;) {
    removed = false;
    NCollection_Sequence<TDF_Label> freeShapes;
    _shapes->GetFreeShapes(freeShapes);
    for (const TDF_Label& label : freeShapes) {
      if (label != _root && _shapes->RemoveShape(label, true)) {
        removed = true;
      }
    }
  }
}

void AssemblyEditor::refresh(EditKind kind) {
  _live = std::make_unique<AssemblyIndex>(_document);
  _liveIds.clear();
  for (NodeId id = 0; id < static_cast<NodeId>(_live->nodes().size()); ++id) {
    _liveIds.emplace(_live->pathId(id), id);
  }
  _exact.reset();
  if (kind == EditKind::Move && _snapshot && _snapshot->nodes().size() == _live->nodes().size()) {
    // Only placements changed: the snapshot keeps its document (copying it is most of an edit's
    // cost) and takes the new placements from the editor's own index.
    _snapshot = std::make_shared<const AssemblyIndex>(_snapshot->withPlacementsOf(*_live));
    return;
  }
  _snapshot = copySnapshot();
}

std::shared_ptr<const AssemblyIndex> AssemblyEditor::copySnapshot() const {
  AssemblyIndex::Identity identity;
  identity.pathIds = _live->pathIds();
  identity.prototypeIds.reserve(identity.pathIds.size());
  for (NodeId id = 0; id < static_cast<NodeId>(identity.pathIds.size()); ++id) {
    identity.prototypeIds.push_back(_live->prototypeId(id));
  }

  // The snapshot copies labels only: shapes (and their meshes) are shared with the editor.
  auto document = std::make_shared<Document>();
  document->setFormat(FileFormat::Step);
  const OccHandle<XCAFDoc_ShapeTool> shapes = XCAFDoc_DocumentTool::ShapeTool(document->ocaf()->Main());
  LabelMap copies;
  VisMaterialMap visMaterials;
  copyDefinition(_root, shapes, copies, visMaterials);
  shapes->UpdateAssemblies();
  return std::make_shared<const AssemblyIndex>(document, std::move(identity));
}

std::shared_ptr<const AssemblyIndex> AssemblyEditor::exactSnapshot() {
  if (_snapshot->documentHasPlacements()) {
    return _snapshot;
  }
  if (!_exact) {
    _exact = copySnapshot();
  }
  return _exact;
}

NodeId AssemblyEditor::liveNode(const std::string& pathId) const {
  const auto it = _liveIds.find(pathId);
  return it == _liveIds.end() ? NoNode : it->second;
}

std::vector<NodeId> AssemblyEditor::editableInstances(const std::vector<std::string>& pathIds) const {
  std::set<NodeId> chosen;
  for (const std::string& pathId : pathIds) {
    const NodeId id = liveNode(pathId);
    if (id != NoNode && _live->node(id).parent != NoNode) {
      chosen.insert(id);
    }
  }
  std::vector<NodeId> out;
  std::set<std::string> components;
  for (const NodeId id : chosen) {
    bool inside = false;
    for (NodeId up = _live->node(id).parent; up != NoNode && !inside; up = _live->node(up).parent) {
      inside = chosen.count(up) != 0;
    }
    if (!inside && components.insert(entryOf(_live->node(id).instanceLabel)).second) {
      out.push_back(id);
    }
  }
  return out;
}

AssemblyEditor::SourceCopies& AssemblyEditor::copiesFor(const DocumentPtr& source) {
  // Forget the copies of documents that were closed: their labels may be reused by others.
  _copies.erase(
      std::remove_if(_copies.begin(), _copies.end(),
                     [](const std::unique_ptr<SourceCopies>& copies) { return copies->source.expired(); }),
      _copies.end());
  for (const std::unique_ptr<SourceCopies>& copies : _copies) {
    if (copies->source.lock() == source) {
      return *copies;
    }
  }
  _copies.push_back(std::make_unique<SourceCopies>());
  _copies.back()->source = source;
  return *_copies.back();
}

std::vector<std::string> AssemblyEditor::add(const AssemblyIndex& source, const std::vector<NodeId>& nodes,
                                             const std::string& parentPathId, AddPlacement placement) {
  const NodeId parent = liveNode(parentPathId);
  if (parent == NoNode || !source.document() || _live->node(parent).kind != NodeKind::Assembly) {
    return {};
  }
  // A node below another chosen node comes along with it.
  std::set<NodeId> chosen;
  for (const NodeId id : nodes) {
    if (id >= 0 && static_cast<size_t>(id) < source.nodes().size()) {
      chosen.insert(id);
    }
  }
  std::vector<NodeId> tops;
  for (const NodeId id : nodes) {
    bool inside = false;
    for (NodeId up = id >= 0 && static_cast<size_t>(id) < source.nodes().size() ? source.node(id).parent
                                                                                : NoNode;
         up != NoNode && !inside; up = source.node(up).parent) {
      inside = chosen.count(up) != 0;
    }
    if (chosen.count(id) != 0 && !inside && std::find(tops.begin(), tops.end(), id) == tops.end()) {
      tops.push_back(id);
    }
  }

  const TDF_Label parentDefinition = _live->node(parent).prototypeLabel;
  const gp_Trsf parentWorld = _live->node(parent).location.Transformation();
  std::vector<std::string> created;
  edit(EditKind::Structure, [&] {
    SourceCopies& copies = copiesFor(source.document());
    const OccHandle<XCAFDoc_ColorTool> colors = XCAFDoc_DocumentTool::ColorTool(_root);
    for (const NodeId id : tops) {
      const AssemblyNode& node = source.node(id);
      const TDF_Label definition =
          copyDefinition(node.prototypeLabel, _shapes, copies.definitions, copies.visMaterials);
      if (definition.IsNull()) {
        continue;
      }
      const gp_Trsf world =
          placement == AddPlacement::AsInSource ? node.location.Transformation() : gp_Trsf();
      const TDF_Label instance = _shapes->AddComponent(parentDefinition, definition,
                                                       TopLoc_Location(parentWorld.Inverted() * world));
      if (node.instanceLabel != node.prototypeLabel && node.name != node.prototypeName) {
        TDataStd_Name::Set(instance, TCollection_ExtendedString(node.name.c_str(), true));
      }
      // The color the instance showed in its model, which may come from assemblies not copied.
      if (node.inheritedColor) {
        colors->SetColor(instance, *node.inheritedColor, XCAFDoc_ColorSurf);
      }
      created.push_back(parentPathId + '/' + entryOf(instance));
    }
    return !created.empty();
  });
  return created;
}

bool AssemblyEditor::remove(const std::vector<std::string>& pathIds) {
  const std::vector<NodeId> instances = editableInstances(pathIds);
  if (instances.empty()) {
    return false;
  }
  return edit(EditKind::Structure, [&] {
    for (const NodeId id : instances) {
      _shapes->RemoveComponent(_live->node(id).instanceLabel);
    }
    return true;
  });
}

std::vector<std::string> AssemblyEditor::duplicate(const std::vector<std::string>& pathIds) {
  const std::vector<NodeId> instances = editableInstances(pathIds);
  std::vector<std::string> created;
  edit(EditKind::Structure, [&] {
    VisMaterialMap visMaterials;
    for (const NodeId id : instances) {
      const AssemblyNode& node = _live->node(id);
      const AssemblyNode& parent = _live->node(node.parent);
      const TDF_Label copy = _shapes->AddComponent(parent.prototypeLabel, node.prototypeLabel,
                                                   XCAFDoc_ShapeTool::GetLocation(node.instanceLabel));
      copyMetaData(node.instanceLabel, copy, visMaterials);
      created.push_back(_live->pathId(node.parent) + '/' + entryOf(copy));
    }
    return !created.empty();
  });
  return created;
}

bool AssemblyEditor::setLocation(const std::string& pathId, const gp_Trsf& local) {
  const std::vector<NodeId> instances = editableInstances({pathId});
  if (instances.empty()) {
    return false;
  }
  const TDF_Label label = _live->node(instances.front()).instanceLabel;
  return edit(EditKind::Move, [&] {
    // XCAF applies the given location after the current one: hand it the difference.
    const gp_Trsf current = XCAFDoc_ShapeTool::GetLocation(label).Transformation();
    TDF_Label reference;
    return _shapes->SetLocation(label, TopLoc_Location(local * current.Inverted()), reference);
  });
}

bool AssemblyEditor::transform(const std::vector<std::string>& pathIds, const gp_Trsf& world) {
  const std::vector<NodeId> instances = editableInstances(pathIds);
  if (instances.empty()) {
    return false;
  }
  return edit(EditKind::Move, [&] {
    bool moved = false;
    for (const NodeId id : instances) {
      const AssemblyNode& node = _live->node(id);
      const gp_Trsf parentWorld = _live->node(node.parent).location.Transformation();
      // The new local placement L' = P⁻¹ · T · P · L, so the world placement becomes T · P · L.
      const gp_Trsf difference = parentWorld.Inverted() * world * parentWorld;
      TDF_Label reference;
      moved = _shapes->SetLocation(node.instanceLabel, TopLoc_Location(difference), reference) || moved;
    }
    return moved;
  });
}

std::string AssemblyEditor::group(const std::vector<std::string>& pathIds, const std::string& name) {
  const std::vector<NodeId> instances = editableInstances(pathIds);
  if (instances.empty()) {
    return {};
  }
  const AssemblyNode& parent = _live->node(_live->node(instances.front()).parent);
  for (const NodeId id : instances) {
    if (holds(_live->node(id).prototypeLabel, parent.prototypeLabel)) {
      return {}; // the group would sit inside one of its own members
    }
  }
  const std::string parentPathId = _live->pathId(parent.id);
  const gp_Trsf parentWorld = parent.location.Transformation();
  std::string created;
  edit(EditKind::Structure, [&] {
    const TDF_Label definition = _shapes->NewShape();
    markAssembly(definition);
    TDataStd_Name::Set(definition, TCollection_ExtendedString(name.c_str(), true));
    // The group sits where its parent is, so each member keeps its world placement.
    const TDF_Label groupInstance =
        _shapes->AddComponent(parent.prototypeLabel, definition, TopLoc_Location());
    VisMaterialMap visMaterials;
    for (const NodeId id : instances) {
      const AssemblyNode& node = _live->node(id);
      const TDF_Label member =
          _shapes->AddComponent(definition, node.prototypeLabel,
                                TopLoc_Location(parentWorld.Inverted() * node.location.Transformation()));
      copyMetaData(node.instanceLabel, member, visMaterials);
      _shapes->RemoveComponent(node.instanceLabel);
    }
    created = parentPathId + '/' + entryOf(groupInstance);
    return true;
  });
  return created;
}

std::vector<std::string> AssemblyEditor::ungroup(const std::string& pathId) {
  const std::vector<NodeId> instances = editableInstances({pathId});
  if (instances.empty() || _live->node(instances.front()).kind != NodeKind::Assembly) {
    return {};
  }
  const AssemblyNode& group = _live->node(instances.front());
  const AssemblyNode& parent = _live->node(group.parent);
  const std::string parentPathId = _live->pathId(parent.id);
  std::vector<std::string> created;
  edit(EditKind::Structure, [&] {
    const gp_Trsf groupLocal = XCAFDoc_ShapeTool::GetLocation(group.instanceLabel).Transformation();
    const OccHandle<XCAFDoc_ColorTool> colors = XCAFDoc_DocumentTool::ColorTool(_root);
    Quantity_ColorRGBA groupColor;
    const bool groupHasColor = colors->GetColor(group.instanceLabel, XCAFDoc_ColorSurf, groupColor);
    VisMaterialMap visMaterials;
    NCollection_Sequence<TDF_Label> components;
    XCAFDoc_ShapeTool::GetComponents(group.prototypeLabel, components);
    for (const TDF_Label& component : components) {
      TDF_Label referred;
      if (!XCAFDoc_ShapeTool::GetReferredShape(component, referred)) {
        continue;
      }
      const gp_Trsf local = groupLocal * XCAFDoc_ShapeTool::GetLocation(component).Transformation();
      const TDF_Label lifted = _shapes->AddComponent(parent.prototypeLabel, referred, TopLoc_Location(local));
      copyMetaData(component, lifted, visMaterials);
      Quantity_ColorRGBA own;
      if (groupHasColor && !colors->GetColor(lifted, XCAFDoc_ColorSurf, own)) {
        colors->SetColor(lifted, groupColor, XCAFDoc_ColorSurf); // what it showed inside the group
      }
      created.push_back(parentPathId + '/' + entryOf(lifted));
    }
    _shapes->RemoveComponent(group.instanceLabel);
    return true;
  });
  return created;
}

std::vector<std::string> AssemblyEditor::reparent(const std::vector<std::string>& pathIds,
                                                  const std::string& parentPathId) {
  const NodeId target = liveNode(parentPathId);
  if (target == NoNode || _live->node(target).kind != NodeKind::Assembly) {
    return {};
  }
  const AssemblyNode& parent = _live->node(target);
  std::vector<NodeId> instances;
  for (const NodeId id : editableInstances(pathIds)) {
    if (holds(_live->node(id).prototypeLabel, parent.prototypeLabel)) {
      return {}; // it would contain itself
    }
    if (_live->node(id).parent != target) {
      instances.push_back(id);
    }
  }
  if (instances.empty()) {
    return {};
  }
  const gp_Trsf parentWorld = parent.location.Transformation();
  std::vector<std::string> created;
  edit(EditKind::Structure, [&] {
    VisMaterialMap visMaterials;
    for (const NodeId id : instances) {
      const AssemblyNode& node = _live->node(id);
      const TDF_Label moved =
          _shapes->AddComponent(parent.prototypeLabel, node.prototypeLabel,
                                TopLoc_Location(parentWorld.Inverted() * node.location.Transformation()));
      copyMetaData(node.instanceLabel, moved, visMaterials);
      _shapes->RemoveComponent(node.instanceLabel);
      created.push_back(parentPathId + '/' + entryOf(moved));
    }
    return true;
  });
  return created;
}

bool AssemblyEditor::rename(const std::string& pathId, const std::string& name, RenameTarget target) {
  const NodeId id = liveNode(pathId);
  if (id == NoNode || name.empty()) {
    return false;
  }
  const AssemblyNode& node = _live->node(id);
  // The root has no instance of its own: its name is the assembly's (definition) name.
  const TDF_Label label =
      target == RenameTarget::Definition || node.parent == NoNode ? node.prototypeLabel : node.instanceLabel;
  OccHandle<TDataStd_Name> current;
  if (label.FindAttribute(TDataStd_Name::GetID(), current) && toUtf8(current->Get()) == name) {
    return false;
  }
  return edit(EditKind::Structure, [&] {
    TDataStd_Name::Set(label, TCollection_ExtendedString(name.c_str(), true));
    return true;
  });
}

std::vector<std::string> AssemblyEditor::pattern(const std::vector<std::string>& pathIds,
                                                 const PatternSpec& spec) {
  const std::vector<NodeId> instances = editableInstances(pathIds);
  const std::vector<gp_Trsf> transforms = patternTransforms(spec);
  if (instances.empty() || transforms.empty() ||
      instances.size() * transforms.size() > static_cast<size_t>(MaxPatternCopies)) {
    return {};
  }
  std::vector<std::string> created;
  edit(EditKind::Structure, [&] {
    VisMaterialMap visMaterials;
    for (const gp_Trsf& world : transforms) {
      for (const NodeId id : instances) {
        const AssemblyNode& node = _live->node(id);
        const AssemblyNode& parent = _live->node(node.parent);
        // The copy's world placement is world · W, so its local one is P⁻¹ · world · W.
        const gp_Trsf local =
            parent.location.Transformation().Inverted() * world * node.location.Transformation();
        const TDF_Label copy =
            _shapes->AddComponent(parent.prototypeLabel, node.prototypeLabel, TopLoc_Location(local));
        copyMetaData(node.instanceLabel, copy, visMaterials);
        created.push_back(_live->pathId(parent.id) + '/' + entryOf(copy));
      }
    }
    return true;
  });
  return created;
}

std::string AssemblyEditor::makeUnique(const std::string& pathId) {
  const std::vector<NodeId> instances = editableInstances({pathId});
  if (instances.empty() || _live->node(instances.front()).kind != NodeKind::Assembly) {
    return {};
  }
  const AssemblyNode& node = _live->node(instances.front());
  const std::string parentPathId = _live->pathId(node.parent);
  const TDF_Label parentDefinition = _live->node(node.parent).prototypeLabel;
  std::string created;
  edit(EditKind::Structure, [&] {
    VisMaterialMap visMaterials;
    const TDF_Label copy = copyAssemblyLevels(node.prototypeLabel, _shapes, visMaterials);
    const TDF_Label instance =
        _shapes->AddComponent(parentDefinition, copy, XCAFDoc_ShapeTool::GetLocation(node.instanceLabel));
    copyMetaData(node.instanceLabel, instance, visMaterials);
    _shapes->RemoveComponent(node.instanceLabel);
    created = parentPathId + '/' + entryOf(instance);
    return true;
  });
  return created;
}

bool AssemblyEditor::canUndo() const {
  return _document->ocaf()->GetAvailableUndos() > 0;
}

bool AssemblyEditor::canRedo() const {
  return _document->ocaf()->GetAvailableRedos() > 0;
}

bool AssemblyEditor::undo() {
  if (!canUndo() || !_document->ocaf()->Undo()) {
    return false;
  }
  const EditKind kind = _done.empty() ? EditKind::Structure : _done.back();
  if (!_done.empty()) {
    _done.pop_back();
  }
  _undone.push_back(kind);
  refresh(kind);
  return true;
}

bool AssemblyEditor::redo() {
  if (!canRedo() || !_document->ocaf()->Redo()) {
    return false;
  }
  const EditKind kind = _undone.empty() ? EditKind::Structure : _undone.back();
  if (!_undone.empty()) {
    _undone.pop_back();
  }
  _done.push_back(kind);
  refresh(kind);
  return true;
}

void AssemblyEditor::clearHistory() {
  _document->ocaf()->ClearUndos();
  _document->ocaf()->ClearRedos();
  _done.clear();
  _undone.clear();
}

SaveResult AssemblyEditor::save(const std::string& utf8Path, LengthUnit unit,
                                const ProgressCallback& progress) {
  return saveAssembly(*exactSnapshot(), utf8Path, unit, progress);
}

SaveResult saveAssembly(const AssemblyIndex& snapshot, const std::string& utf8Path, LengthUnit unit,
                        const ProgressCallback& progress) {
  namespace fs = std::filesystem;
  SaveResult result;
  if (!snapshot.document() || snapshot.partInstances().empty()) {
    result.error = "The assembly has no parts.";
    return result;
  }
  if (!snapshot.documentHasPlacements()) {
    result.error = "Internal error: the assembly's placements are not in its document (use exactSnapshot).";
    return result;
  }
  const fs::path target = fs::u8path(utf8Path);
  const std::string temporaryName =
      ".~" + target.filename().u8string() + '.' + std::to_string(std::random_device{}() % 1000000U);
  const fs::path temporary = target.parent_path() / fs::u8path(temporaryName);

  {
    const std::lock_guard<std::mutex> lock(xcafMutex());
    STEPCAFControl_Writer writer;
    DESTEP_Parameters parameters;
    parameters.WriteUnit = stepUnit(unit);
    // AP214, unless a part is a mesh: AP214 cannot hold triangles, AP242 writes them as tessellated
    // geometry (docs/designs/assembly-editor.md, decision 11).
    result.tessellated = hasMeshOnlyFaces(snapshot);
    parameters.WriteSchema = result.tessellated ? DESTEP_Parameters::WriteMode_StepSchema_AP242DIS
                                                : DESTEP_Parameters::WriteMode_StepSchema_AP214IS;
    parameters.WriteTessellated = DESTEP_Parameters::RWMode_Tessellated_OnNoBRep;
    parameters.WriteName = true;
    parameters.WriteColor = true;
    parameters.WriteLayer = true;

    OccHandle<ProgressBridge> bridge = new ProgressBridge(progress, nullptr);
    Message_ProgressScope scope(bridge->Start(), "Saving", 2);
    bridge->setStage("Translating");
    OccHandle<TDocStd_Document> ocaf = snapshot.document()->ocaf();
    bool written = false;
    try {
      written = writer.Transfer(ocaf, parameters, STEPControl_AsIs, nullptr, scope.Next());
      if (written) {
        const OccHandle<StepData_StepModel> model = writer.ChangeWriter().Model();
        APIHeaderSection_MakeHeader header(model);
        header.SetName(new TCollection_HAsciiString(target.filename().u8string().c_str()));
        header.SetOriginatingSystem(
            new TCollection_HAsciiString(AssemblyEditor::originatingSystem().c_str()));
        header.SetPreprocessorVersion(
            new TCollection_HAsciiString(AssemblyEditor::originatingSystem().c_str()));
        header.Apply(model);
        bridge->setStage("Writing");
        written = writer.Write(temporary.u8string().c_str()) == IFSelect_RetDone;
      }
    } catch (const Standard_Failure& failure) {
      result.error = std::string("The STEP writer failed: ") + failure.what();
      written = false;
    }
    if (!written) {
      std::error_code ignored;
      fs::remove(temporary, ignored);
      if (result.error.empty()) {
        result.error = "The STEP writer could not write the file.";
      }
      return result;
    }
  }

  std::error_code ec;
  fs::rename(temporary, target, ec);
  if (ec) {
    std::error_code ignored;
    fs::remove(temporary, ignored);
    result.error = "Could not replace " + target.u8string() + ": " + ec.message();
    return result;
  }
  if (progress) {
    progress(1.0, "Saved");
  }
  result.ok = true;
  return result;
}

} // namespace sc::core
