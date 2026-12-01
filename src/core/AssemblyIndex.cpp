#include "core/AssemblyIndex.h"

#include "core/OccCompat.h"

#include <TDF_Tool.hxx>

#include <TCollection_HAsciiString.hxx>
#include <TDataStd_Name.hxx>
#include <TDataStd_NamedData.hxx>
#include <TDataStd_TreeNode.hxx>
#include <XCAFDoc.hxx>
#include <XCAFDoc_Area.hxx>
#include <XCAFDoc_Centroid.hxx>
#include <XCAFDoc_ColorTool.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_LayerTool.hxx>
#include <XCAFDoc_MaterialTool.hxx>
#include <XCAFDoc_ShapeTool.hxx>
#include <XCAFDoc_Volume.hxx>

#include <algorithm>
#include <set>
#include <stdexcept>

namespace sc::core {

namespace {

std::string labelName(const TDF_Label& label) {
  OccHandle<TDataStd_Name> name;
  if (!label.IsNull() && label.FindAttribute(TDataStd_Name::GetID(), name)) {
    return toUtf8(name->Get());
  }
  return {};
}

std::optional<Quantity_ColorRGBA> ownColor(const OccHandle<XCAFDoc_ColorTool>& colors,
                                           const TDF_Label& label) {
  Quantity_ColorRGBA color;
  if (colors->GetColor(label, XCAFDoc_ColorSurf, color) || colors->GetColor(label, XCAFDoc_ColorGen, color)) {
    return color;
  }
  return std::nullopt;
}

void appendLayers(const OccHandle<XCAFDoc_LayerTool>& layerTool, const TDF_Label& label,
                  std::vector<std::string>& out) {
  OccHandle<occ::HExtendedStringSequence> names = new occ::HExtendedStringSequence();
  if (!layerTool->GetLayers(label, names)) {
    return;
  }
  for (int i = 1; i <= names->Length(); ++i) {
    std::string layer = toUtf8(names->Value(i));
    if (std::find(out.begin(), out.end(), layer) == out.end()) {
      out.push_back(std::move(layer));
    }
  }
}

// Iterates any NCollection map type without naming it (OCCT 8 deprecates the typedef names).
template <class Map, class Fn>
void forEachEntry(const Map& map, Fn&& visit) {
  for (typename Map::Iterator it(map); it.More(); it.Next()) {
    visit(it.Key(), it.Value());
  }
}

void appendAttributes(const TDF_Label& label, std::vector<std::pair<std::string, std::string>>& out) {
  OccHandle<TDataStd_NamedData> data;
  if (label.IsNull() || !label.FindAttribute(TDataStd_NamedData::GetID(), data)) {
    return;
  }
  data->LoadDeferredData();
  const size_t first = out.size();
  forEachEntry(data->GetStringsContainer(),
               [&out](const TCollection_ExtendedString& key, const TCollection_ExtendedString& value) {
                 out.emplace_back(toUtf8(key), toUtf8(value));
               });
  forEachEntry(data->GetIntegersContainer(), [&out](const TCollection_ExtendedString& key, int value) {
    out.emplace_back(toUtf8(key), std::to_string(value));
  });
  forEachEntry(data->GetRealsContainer(), [&out](const TCollection_ExtendedString& key, double value) {
    out.emplace_back(toUtf8(key), formatNumber(value, 6));
  });
  // Hash-map order is arbitrary; sort this label's entries by key for a stable display.
  std::sort(out.begin() + static_cast<std::ptrdiff_t>(first), out.end());
}

} // namespace

AssemblyIndex::AssemblyIndex(const DocumentPtr& document) : _document(document) {
  if (!document || document->ocaf().IsNull()) {
    return;
  }
  const TDF_Label main = document->ocaf()->Main();
  OccHandle<XCAFDoc_ShapeTool> shapeTool = XCAFDoc_DocumentTool::ShapeTool(main);

  occ::LabelSequence freeShapes;
  shapeTool->GetFreeShapes(freeShapes);
  for (const TDF_Label& root : freeShapes) {
    addNode(root, NoNode, TopLoc_Location(), std::nullopt, true, 0);
  }

  std::set<std::string> prototypes;
  for (const NodeId id : _partInstances) {
    TCollection_AsciiString entry;
    TDF_Tool::Entry(_nodes[static_cast<size_t>(id)].prototypeLabel, entry);
    prototypes.insert(entry.ToCString());
  }
  _uniquePartCount = static_cast<int>(prototypes.size());
}

void AssemblyIndex::addNode(const TDF_Label& label, NodeId parent, const TopLoc_Location& parentLocation,
                            const std::optional<Quantity_ColorRGBA>& parentColor, bool parentVisible,
                            int depth) {
  OccHandle<XCAFDoc_ColorTool> colors = XCAFDoc_DocumentTool::ColorTool(label);

  AssemblyNode node;
  node.id = static_cast<NodeId>(_nodes.size());
  node.parent = parent;
  node.depth = depth;
  node.instanceLabel = label;
  node.prototypeLabel = label;
  node.location = parentLocation;

  if (XCAFDoc_ShapeTool::IsReference(label)) {
    TDF_Label referred;
    if (XCAFDoc_ShapeTool::GetReferredShape(label, referred)) {
      node.prototypeLabel = referred;
    }
    node.location = parentLocation * XCAFDoc_ShapeTool::GetLocation(label);
  }

  node.kind = XCAFDoc_ShapeTool::IsAssembly(node.prototypeLabel) ? NodeKind::Assembly : NodeKind::Part;
  node.prototypeName = labelName(node.prototypeLabel);
  node.name = labelName(node.instanceLabel);
  // XCAF auto-names component instances "=>[0:1:1:2]"; those mean nothing to users.
  if (node.name.empty() || node.name.rfind("=>", 0) == 0) {
    node.name = node.prototypeName;
  }
  if (node.name.empty()) {
    node.name = node.kind == NodeKind::Assembly ? "Unnamed assembly" : "Unnamed part";
  }

  // Most specific wins: this instance's color, else whatever the parent passes down.
  const std::optional<Quantity_ColorRGBA> instanceColor = ownColor(colors, node.instanceLabel);
  node.inheritedColor = instanceColor ? instanceColor : parentColor;
  node.visibleInFile =
      parentVisible && colors->IsVisible(node.instanceLabel) && colors->IsVisible(node.prototypeLabel);

  const NodeId id = node.id;
  const NodeKind kind = node.kind;
  const TDF_Label prototype = node.prototypeLabel;
  const TopLoc_Location location = node.location;
  const bool visible = node.visibleInFile;

  _nodes.push_back(std::move(node));
  if (parent == NoNode) {
    _roots.push_back(id);
  } else {
    _nodes[static_cast<size_t>(parent)].children.push_back(id);
  }

  if (kind == NodeKind::Part) {
    _partInstances.push_back(id);
    return;
  }

  // Children inherit: this assembly instance's color, else the assembly definition's, else ours.
  std::optional<Quantity_ColorRGBA> childColor = instanceColor;
  if (!childColor) {
    childColor = ownColor(colors, prototype);
  }
  if (!childColor) {
    childColor = parentColor;
  }
  occ::LabelSequence components;
  XCAFDoc_ShapeTool::GetComponents(prototype, components, false);
  for (const TDF_Label& component : components) {
    addNode(component, id, location, childColor, visible, depth + 1);
  }
}

std::vector<NodeId> AssemblyIndex::subtree(NodeId id) const {
  std::vector<NodeId> result;
  std::vector<NodeId> stack{id};
  while (!stack.empty()) {
    const NodeId current = stack.back();
    stack.pop_back();
    result.push_back(current);
    const auto& children = node(current).children;
    stack.insert(stack.end(), children.rbegin(), children.rend());
  }
  return result;
}

AssemblyIndex::AssemblyIndex(const DocumentPtr& document, Identity identity) : AssemblyIndex(document) {
  if (identity.pathIds.size() != _nodes.size() || identity.prototypeIds.size() != _nodes.size()) {
    throw std::invalid_argument("AssemblyIndex: one id per node expected");
  }
  _identity = std::move(identity);
}

AssemblyIndex AssemblyIndex::withPlacementsOf(const AssemblyIndex& placed) const {
  if (placed._nodes.size() != _nodes.size()) {
    throw std::invalid_argument("AssemblyIndex: placements of another structure");
  }
  AssemblyIndex copy(*this);
  for (size_t i = 0; i < _nodes.size(); ++i) {
    if (placed._nodes[i].parent != _nodes[i].parent || placed._nodes[i].kind != _nodes[i].kind) {
      throw std::invalid_argument("AssemblyIndex: placements of another structure");
    }
    copy._nodes[i].location = placed._nodes[i].location;
  }
  copy._documentHasPlacements = false;
  return copy;
}

std::vector<std::string> AssemblyIndex::pathIds() const {
  if (!_identity.pathIds.empty()) {
    return _identity.pathIds;
  }
  std::vector<std::string> ids(_nodes.size());
  // Nodes are stored in tree order, so a parent's id is always ready before its children's.
  for (const AssemblyNode& node : _nodes) {
    TCollection_AsciiString entry;
    TDF_Tool::Entry(node.instanceLabel, entry);
    std::string& id = ids[static_cast<size_t>(node.id)];
    if (node.parent != NoNode) {
      id = ids[static_cast<size_t>(node.parent)] + '/';
    }
    id += entry.ToCString();
  }
  return ids;
}

std::string AssemblyIndex::pathId(NodeId id) const {
  if (id < 0 || static_cast<size_t>(id) >= _nodes.size()) {
    return {};
  }
  if (!_identity.pathIds.empty()) {
    return _identity.pathIds[static_cast<size_t>(id)];
  }
  std::vector<NodeId> chain;
  for (NodeId current = id; current != NoNode; current = node(current).parent) {
    chain.push_back(current);
  }
  std::string out;
  for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
    TCollection_AsciiString entry;
    TDF_Tool::Entry(node(*it).instanceLabel, entry);
    if (!out.empty()) {
      out += '/';
    }
    out += entry.ToCString();
  }
  return out;
}

NodeId AssemblyIndex::nodeForPathId(const std::string& id) const {
  if (id.empty()) {
    return NoNode;
  }
  const std::vector<std::string> ids = pathIds();
  const auto it = std::find(ids.begin(), ids.end(), id);
  return it == ids.end() ? NoNode : static_cast<NodeId>(it - ids.begin());
}

std::string AssemblyIndex::prototypeId(NodeId id) const {
  if (id < 0 || static_cast<size_t>(id) >= _nodes.size()) {
    return {};
  }
  if (!_identity.prototypeIds.empty()) {
    return _identity.prototypeIds[static_cast<size_t>(id)];
  }
  TCollection_AsciiString entry;
  TDF_Tool::Entry(node(id).prototypeLabel, entry);
  return entry.ToCString();
}

namespace {

// The material a shape label refers to, with a positive density.
std::optional<Material> materialOf(const TDF_Label& shapeLabel) {
  OccHandle<TDataStd_TreeNode> reference;
  if (shapeLabel.IsNull() || !shapeLabel.FindAttribute(XCAFDoc::MaterialRefGUID(), reference) ||
      !reference->HasFather()) {
    return std::nullopt;
  }
  const TDF_Label materialLabel = reference->Father()->Label();
  OccHandle<TCollection_HAsciiString> name, description, densityName, densityType;
  double density = 0.0;
  if (!XCAFDoc_DocumentTool::MaterialTool(materialLabel)
           ->GetMaterial(materialLabel, name, description, density, densityName, densityType)) {
    return std::nullopt;
  }
  // GetDensityForShape hands the density over in g/mm³ whatever the file's length unit (checked
  // by a STEP round trip in millimetres and inches); g/mm³ is 1e6 kg/m³.
  const double gramsPerMm3 = XCAFDoc_MaterialTool::GetDensityForShape(shapeLabel);
  if (gramsPerMm3 <= 0.0) {
    return std::nullopt;
  }
  return Material{name.IsNull() ? std::string() : std::string(name->ToCString()), gramsPerMm3 * 1e6};
}

} // namespace

std::optional<Material> AssemblyIndex::fileMaterial(NodeId id) const {
  if (id < 0 || static_cast<size_t>(id) >= _nodes.size()) {
    return std::nullopt;
  }
  const AssemblyNode& entry = node(id);
  std::optional<Material> material = materialOf(entry.instanceLabel);
  if (!material) {
    material = materialOf(entry.prototypeLabel);
  }
  if (material) {
    // OCCT's reader (STEPCAFControl_Reader::ReadMaterials) takes the name of whichever descriptive
    // item it meets last among all the product's properties, so a part with user-defined
    // attributes can get an attribute's name ("Part number") as its material name (seen with
    // OCCT 8). The density is read from the measure item and stays right; drop such a name.
    for (const auto& [key, value] : attributes(id)) {
      if (key == material->name) {
        material->name.clear();
        break;
      }
    }
  }
  return material;
}

std::vector<NodeId> AssemblyIndex::partsBelow(NodeId id) const {
  std::vector<NodeId> result;
  for (const NodeId nodeId : subtree(id)) {
    if (node(nodeId).kind == NodeKind::Part) {
      result.push_back(nodeId);
    }
  }
  return result;
}

int AssemblyIndex::instanceCount(NodeId id) const {
  const TDF_Label& prototype = node(id).prototypeLabel;
  return static_cast<int>(
      std::count_if(_nodes.begin(), _nodes.end(), [&prototype](const AssemblyNode& assemblyNode) {
        return assemblyNode.prototypeLabel == prototype;
      }));
}

std::string AssemblyIndex::displayPath(NodeId id) const {
  std::vector<const std::string*> names;
  for (NodeId current = id; current != NoNode; current = node(current).parent) {
    names.push_back(&node(current).name);
  }
  std::string path;
  for (auto it = names.rbegin(); it != names.rend(); ++it) {
    if (!path.empty()) {
      path += " / ";
    }
    path += **it;
  }
  return path;
}

TopoDS_Shape AssemblyIndex::prototypeShape(NodeId id) const {
  return XCAFDoc_ShapeTool::GetShape(node(id).prototypeLabel);
}

TopoDS_Shape AssemblyIndex::worldShape(NodeId id) const {
  TopoDS_Shape shape = prototypeShape(id);
  if (!shape.IsNull()) {
    shape.Location(node(id).location * shape.Location());
  }
  return shape;
}

std::vector<std::pair<std::string, std::string>> AssemblyIndex::attributes(NodeId id) const {
  std::vector<std::pair<std::string, std::string>> result;
  const AssemblyNode& assemblyNode = node(id);
  appendAttributes(assemblyNode.instanceLabel, result);
  if (!(assemblyNode.prototypeLabel == assemblyNode.instanceLabel)) {
    appendAttributes(assemblyNode.prototypeLabel, result);
  }
  return result;
}

ValidationProperties AssemblyIndex::validationProperties(NodeId id) const {
  ValidationProperties result;
  const AssemblyNode& assemblyNode = node(id);
  for (const TDF_Label* label : {&assemblyNode.instanceLabel, &assemblyNode.prototypeLabel}) {
    if (label->IsNull()) {
      continue;
    }
    double value = 0.0;
    gp_Pnt point;
    if (!result.volume && XCAFDoc_Volume::Get(*label, value)) {
      result.volume = value;
    }
    if (!result.area && XCAFDoc_Area::Get(*label, value)) {
      result.area = value;
    }
    if (!result.centroid && XCAFDoc_Centroid::Get(*label, point)) {
      result.centroid = point;
    }
  }
  return result;
}

std::vector<std::string> AssemblyIndex::layers(NodeId id) const {
  std::vector<std::string> result;
  const AssemblyNode& assemblyNode = node(id);
  OccHandle<XCAFDoc_LayerTool> layerTool = XCAFDoc_DocumentTool::LayerTool(assemblyNode.instanceLabel);
  appendLayers(layerTool, assemblyNode.instanceLabel, result);
  appendLayers(layerTool, assemblyNode.prototypeLabel, result);
  return result;
}

} // namespace sc::core
