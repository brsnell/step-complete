#include "render/SceneManager.h"

#include <AIS_ConnectedInteractive.hxx>
#include <AIS_DisplayMode.hxx>
#include <AIS_Shape.hxx>
#include <Graphic3d_ZLayerId.hxx>
#include <Prs3d_Drawer.hxx>
#include <Prs3d_LineAspect.hxx>
#include <Prs3d_PointAspect.hxx>
#include <Quantity_NameOfColor.hxx>
#include <StdSelect_BRepOwner.hxx>
#include <StdSelect_ViewerSelector3d.hxx>
#include <TCollection_AsciiString.hxx>
#include <TopExp_Explorer.hxx>
#include <XCAFPrs_AISObject.hxx>
#include <XCAFPrs_Style.hxx>

#include <algorithm>
#include <cstdio>
#include <optional>
#include <type_traits>

namespace sc::render {

namespace {

const Quantity_ColorRGBA DefaultPartColor(Quantity_Color(0.72, 0.75, 0.80, Quantity_TOC_sRGB), 1.0f);
const Quantity_Color EdgeColor(0.15, 0.16, 0.18, Quantity_TOC_sRGB);

// Part presentation whose fallback color is the color inherited from the
// assembly structure (or a neutral gray), instead of XCAFPrs's white.
class PartPresentation : public XCAFPrs_AISObject {
public:
  PartPresentation(const TDF_Label& label, const Quantity_ColorRGBA& fallback)
      : XCAFPrs_AISObject(label), _fallback(fallback) {}

  void DefaultStyle(XCAFPrs_Style& style) const override {
    const Quantity_ColorRGBA color = _override ? Quantity_ColorRGBA(*_override, 1.0f) : _fallback;
    style.SetColorSurf(color);
    style.SetColorCurv(color.GetRGB());
  }

  // The user's color for the whole part (docs/designs/part-color-overrides.md), or nullopt for
  // the file's colors. The caller redisplays.
  void setOverride(const std::optional<Quantity_Color>& color) {
    const double transparency = Transparency();
    if (_override && !color) {
      UnsetColor(); // the file's styles only fill what has no color of its own
    }
    _override = color;
    DispatchStyles(true);
    if (transparency > 0.0) {
      SetTransparency(transparency);
    }
  }

  // Rebuilding the per-face styles from the document resets their colors, so the
  // hidden-line look is laid over them again each time.
  // The rebuild drops the part's transparency too, so it is put back.
  void DispatchStyles(const bool toSyncStyles) override {
    const double transparency = Transparency();
    XCAFPrs_AISObject::DispatchStyles(toSyncStyles);
    if (_override) {
      myShapeColors.Clear(); // the file's per-face colors give way to the part's one color
      SetColor(*_override);
      // SetColor colors the edges too: they keep their dark outline, as on every other part.
      if (myDrawer->FaceBoundaryDraw()) {
        myDrawer->SetFaceBoundaryAspect(new Prs3d_LineAspect(EdgeColor, Aspect_TOL_SOLID, 1.0));
      }
    }
    if (_hiddenLine) {
      forEachDrawer([](const OccHandle<Prs3d_Drawer>& drawer) { configureHiddenLineFaces(drawer, true); });
    }
    if (transparency > 0.0) {
      SetTransparency(transparency);
    }
  }

  void setHiddenLine(bool hiddenLine) {
    if (hiddenLine == _hiddenLine) {
      return;
    }
    _hiddenLine = hiddenLine;
    if (!hiddenLine) {
      forEachDrawer([](const OccHandle<Prs3d_Drawer>& drawer) { configureHiddenLineFaces(drawer, false); });
    }
    DispatchStyles(true); // restores the file's colors, or applies hidden line over them
  }

private:
  template <typename Function>
  void forEachDrawer(Function function) {
    function(myDrawer);
    // OCCT 8 has no typedef for the map, so take the type from the member.
    using ShapeDrawerMap = std::decay_t<decltype(myShapeColors)>;
    for (ShapeDrawerMap::Iterator it(myShapeColors); it.More(); it.Next()) {
      function(it.Value());
    }
  }

  Quantity_ColorRGBA _fallback;
  std::optional<Quantity_Color> _override;
  bool _hiddenLine = false;
};

int aisMode(DisplayStyle style) {
  return style == DisplayStyle::Wireframe ? AIS_WireFrame : AIS_Shaded;
}

void configureDrawer(const OccHandle<Prs3d_Drawer>& drawer, DisplayStyle style) {
  const bool edges = drawsFaceEdges(style);
  drawer->SetFaceBoundaryDraw(edges);
  if (edges) {
    drawer->SetFaceBoundaryAspect(new Prs3d_LineAspect(EdgeColor, Aspect_TOL_SOLID, 1.0));
    // Only sharp (C0) edges: skipping tangent edges between fillets and faces keeps
    // filleted parts readable and draws far fewer lines on large models.
    drawer->SetFaceBoundaryUpperContinuity(GeomAbs_C0);
  }
}

// The prototypeId, not the label entry: an assembly editor's snapshots copy the labels, and its
// next snapshot must find the same presentations (for a file the two are the same).
std::string prototypeKey(const core::AssemblyIndex& index, const core::AssemblyNode& node) {
  std::string key = index.prototypeId(node.id);
  if (node.inheritedColor) {
    const Quantity_Color& rgb = node.inheritedColor->GetRGB();
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "|%.4f,%.4f,%.4f,%.4f", rgb.Red(), rgb.Green(), rgb.Blue(),
                  static_cast<double>(node.inheritedColor->Alpha()));
    key += buffer;
  }
  return key;
}

} // namespace

SceneManager::SceneManager(const OccHandle<AIS_InteractiveContext>& context) : _context(context) {
  applyHighlightMode();
}

SceneManager::~SceneManager() {
  clear();
}

void SceneManager::clear() {
  clearPreview();
  removeParts();
  _prototypes.clear();
  _index.reset();
}

void SceneManager::removeParts() {
  clearPreview();
  clearIssue();
  for (const PartEntry& part : _parts) {
    if (!part.object.IsNull()) {
      _context->Remove(part.object, false);
    }
  }
  _parts.clear();
  _objectToPart.clear();
  _offsets.clear();
}

gp_Trsf SceneManager::displayedPlacement(core::NodeId part) const {
  gp_Trsf placement;
  if (_index && part >= 0 && static_cast<size_t>(part) < _index->nodes().size()) {
    placement = _index->node(part).location.Transformation();
  }
  if (part >= 0 && static_cast<size_t>(part) < _offsets.size()) {
    gp_Trsf offset;
    offset.SetTranslation(_offsets[static_cast<size_t>(part)]);
    placement = offset * placement;
  }
  return placement;
}

void SceneManager::place(const OccHandle<AIS_InteractiveObject>& object, const gp_Trsf& placement) {
  if (_context->IsDisplayed(object)) {
    _context->SetLocation(object, TopLoc_Location(placement)); // moves its selection too
  } else {
    object->SetLocalTransformation(placement);
  }
}

void SceneManager::setPartOffsets(std::vector<gp_Vec> offsets) {
  if (!_index) {
    return;
  }
  _offsets = std::move(offsets);
  for (const core::NodeId id : _index->partInstances()) {
    PartEntry* part = entry(id);
    if (part == nullptr || part->object.IsNull()) {
      continue;
    }
    // An overridden part shows another presentation with its own placement; its own one is
    // placed for when it comes back.
    place(part->own.IsNull() ? part->object : part->own, displayedPlacement(id));
  }
}

void SceneManager::showIssue(const TopoDS_Shape& worldShape) {
  clearIssue();
  if (worldShape.IsNull()) {
    return;
  }
  OccHandle<AIS_Shape> issue = new AIS_Shape(worldShape);
  issue->SetColor(Quantity_NOC_RED);
  issue->SetWidth(3.0);
  issue->SetZLayer(Graphic3d_ZLayerId_Topmost); // drawn over the part it belongs to
  // Contact points of a clash are vertices: draw them as dots large enough to see.
  issue->Attributes()->SetPointAspect(new Prs3d_PointAspect(Aspect_TOM_BALL, Quantity_NOC_RED, 2.5));
  const bool hasFaces = TopExp_Explorer(worldShape, TopAbs_FACE).More();
  _context->Display(issue, hasFaces ? AIS_Shaded : AIS_WireFrame, -1, false);
  _context->Deactivate(issue);
  _issue = issue;
}

void SceneManager::clearIssue() {
  if (!_issue.IsNull()) {
    _context->Remove(_issue, false);
    _issue.Nullify();
  }
}

void SceneManager::setModel(std::shared_ptr<const core::AssemblyIndex> index) {
  clear();
  _index = std::move(index);
  buildParts();
}

void SceneManager::updateModel(std::shared_ptr<const core::AssemblyIndex> index) {
  removeParts();
  _index = std::move(index);
  std::map<std::string, Prototype> previous;
  previous.swap(_prototypes);
  if (_index) {
    // Keep what the new model still uses; the rest goes with its old snapshot.
    for (const core::NodeId id : _index->partInstances()) {
      const std::string key = prototypeKey(*_index, _index->node(id));
      if (const auto it = previous.find(key); it != previous.end()) {
        _prototypes.insert(*it);
      }
    }
  }
  buildParts();
}

void SceneManager::updatePlacements(std::shared_ptr<const core::AssemblyIndex> index) {
  if (!_index || !index || index->nodes().size() != _index->nodes().size()) {
    updateModel(std::move(index));
    return;
  }
  _index = std::move(index);
  setPartOffsets({}); // places every part from the new index
}

std::vector<OccHandle<AIS_InteractiveObject>>
SceneManager::presentationsOf(const std::vector<core::NodeId>& nodes) const {
  std::vector<OccHandle<AIS_InteractiveObject>> out;
  for (const core::NodeId id : expandToParts(nodes)) {
    const PartEntry* part = entry(id);
    if (part != nullptr && part->visible && !part->object.IsNull()) {
      out.push_back(part->object);
    }
  }
  return out;
}

void SceneManager::showPreview(const std::vector<core::NodeId>& nodes,
                               const std::vector<gp_Trsf>& transforms) {
  clearPreview();
  if (!_index) {
    return;
  }
  for (const core::NodeId id : expandToParts(nodes)) {
    const PartEntry* part = entry(id);
    if (part == nullptr || !part->visible || part->object.IsNull()) {
      continue;
    }
    const OccHandle<XCAFPrs_AISObject> prototype = prototypeFor(_index->node(id));
    for (const gp_Trsf& transform : transforms) {
      OccHandle<AIS_ConnectedInteractive> copy = new AIS_ConnectedInteractive();
      copy->Connect(prototype, transform * displayedPlacement(id));
      // Wireframe, so the copies read as a preview rather than parts already there.
      copy->SetDisplayMode(AIS_WireFrame);
      copy->SetClipPlanes(_clipPlanes);
      _context->Display(copy, AIS_WireFrame, -1, false); // shown, never picked
      _preview.push_back(copy);
    }
  }
}

void SceneManager::clearPreview() {
  for (const OccHandle<AIS_InteractiveObject>& copy : _preview) {
    _context->Remove(copy, false);
  }
  _preview.clear();
}

void SceneManager::buildParts() {
  if (!_index) {
    return;
  }
  _parts.resize(_index->nodes().size());
  for (const core::NodeId id : _index->partInstances()) {
    const core::AssemblyNode& node = _index->node(id);
    PartEntry& part = _parts[static_cast<size_t>(id)];
    part.object = createInstance(node);
    if (part.object.IsNull()) {
      continue;
    }
    _objectToPart[part.object.get()] = id;
    part.visible = node.visibleInFile;
    if (part.visible) {
      displayPart(part.object);
    }
  }
}

OccHandle<XCAFPrs_AISObject> SceneManager::prototypeFor(const core::AssemblyNode& node) {
  const std::string key = prototypeKey(*_index, node);
  auto it = _prototypes.find(key);
  if (it != _prototypes.end()) {
    return it->second.presentation;
  }
  OccHandle<XCAFPrs_AISObject> prototype =
      new PartPresentation(node.prototypeLabel, node.inheritedColor.value_or(DefaultPartColor));
  applyStyleTo(prototype);
  _prototypes.emplace(key, Prototype{prototype, _index});
  return prototype;
}

OccHandle<AIS_InteractiveObject> SceneManager::createInstance(const core::AssemblyNode& node) {
  OccHandle<XCAFPrs_AISObject> prototype = prototypeFor(node);
  OccHandle<AIS_ConnectedInteractive> instance = new AIS_ConnectedInteractive();
  instance->Connect(prototype, displayedPlacement(node.id));
  instance->SetDisplayMode(aisMode(_style));
  return instance;
}

void SceneManager::detach(core::NodeId id) {
  PartEntry* part = entry(id);
  if (part == nullptr || part->detached || part->object.IsNull()) {
    return;
  }
  const core::AssemblyNode& node = _index->node(id);
  if (!part->own.IsNull()) {
    // Overridden (another presentation is shown): detach the own one it comes back to.
    OccHandle<XCAFPrs_AISObject> own =
        new PartPresentation(node.prototypeLabel, node.inheritedColor.value_or(DefaultPartColor));
    own->SetLocalTransformation(displayedPlacement(id));
    applyStyleTo(own);
    own->SetDisplayMode(aisMode(_style));
    part->own = own;
    part->detached = true;
    return;
  }
  const bool wasSelected = _context->IsSelected(part->object);

  OccHandle<XCAFPrs_AISObject> own =
      new PartPresentation(node.prototypeLabel, node.inheritedColor.value_or(DefaultPartColor));
  own->SetLocalTransformation(displayedPlacement(id));
  applyStyleTo(own);
  own->SetDisplayMode(aisMode(_style));

  _objectToPart.erase(part->object.get());
  _context->Remove(part->object, false);
  part->object = own;
  part->detached = true;
  _objectToPart[own.get()] = id;
  if (part->visible) {
    displayPart(own);
    if (wasSelected) {
      _context->AddOrRemoveSelected(own, false);
    }
  }
}

void SceneManager::replaceObject(core::NodeId id, PartEntry& part,
                                 const OccHandle<AIS_InteractiveObject>& object) {
  const bool wasSelected = _context->IsSelected(part.object);
  _objectToPart.erase(part.object.get());
  _context->Remove(part.object, false);
  part.object = object;
  _objectToPart[object.get()] = id;
  if (part.visible) {
    displayPart(object);
    if (wasSelected) {
      _context->AddOrRemoveSelected(object, false);
    }
  }
}

void SceneManager::setPartOverride(core::NodeId id, const OccHandle<AIS_InteractiveObject>& presentation) {
  PartEntry* part = entry(id);
  if (part == nullptr) {
    return;
  }
  if (presentation.IsNull()) {
    if (!part->own.IsNull()) {
      const OccHandle<AIS_InteractiveObject> own = part->own;
      part->own.Nullify();
      if (part->detached) {
        applyStyleTo(own); // the display style may have changed while it was away
      }
      own->SetDisplayMode(aisMode(_style));
      replaceObject(id, *part, own);
    }
    return;
  }
  if (part->own.IsNull()) {
    part->own = part->object;
  }
  replaceObject(id, *part, presentation);
}

void SceneManager::clearPartOverrides() {
  for (size_t i = 0; i < _parts.size(); ++i) {
    if (!_parts[i].own.IsNull()) {
      setPartOverride(static_cast<core::NodeId>(i), nullptr);
    }
  }
}

void SceneManager::setPartColor(const std::vector<core::NodeId>& nodes,
                                const std::optional<Quantity_Color>& color) {
  for (const core::NodeId id : expandToParts(nodes)) {
    PartEntry* part = entry(id);
    if (part == nullptr || part->object.IsNull() || (!color && !part->color)) {
      continue;
    }
    part->color = color;
    if (color) {
      detach(id); // connected instances share their prototype's aspects
    }
    const OccHandle<AIS_InteractiveObject>& presentation = part->own.IsNull() ? part->object : part->own;
    if (auto* own = dynamic_cast<PartPresentation*>(presentation.get())) {
      own->setOverride(color);
      applyStyleTo(presentation); // edges and hidden line, which a color change resets
      if (_context->IsDisplayed(presentation)) {
        _context->Redisplay(presentation, false);
      }
    }
  }
}

std::optional<Quantity_Color> SceneManager::partColor(core::NodeId id) const {
  const PartEntry* part = entry(id);
  return part != nullptr ? part->color : std::nullopt;
}

bool SceneManager::hasOverride(core::NodeId id) const {
  const PartEntry* part = entry(id);
  return part != nullptr && !part->own.IsNull();
}

void SceneManager::applyStyleTo(const OccHandle<AIS_InteractiveObject>& object) {
  configureDrawer(object->Attributes(), _style);
  if (auto* presentation = dynamic_cast<PartPresentation*>(object.get())) {
    presentation->setHiddenLine(_style == DisplayStyle::HiddenLine);
  }
}

void SceneManager::applyHighlightMode() {
  // The context's highlight styles default to display mode 0 (wireframe), which
  // on shaded parts only recolors edges. Highlight in the displayed mode so the
  // faces light up. (Per-object SetHilightMode() is avoided on purpose: it
  // creates per-object highlight drawers with hard-coded colors.)
  for (const Prs3d_TypeOfHighlight type :
       {Prs3d_TypeOfHighlight_Selected, Prs3d_TypeOfHighlight_Dynamic, Prs3d_TypeOfHighlight_LocalSelected,
        Prs3d_TypeOfHighlight_LocalDynamic}) {
    _context->HighlightStyle(type)->SetDisplayMode(aisMode(_style));
  }
}

void SceneManager::setDisplayStyle(DisplayStyle style) {
  _style = style;
  applyHighlightMode();
  for (auto& [key, prototype] : _prototypes) {
    applyStyleTo(prototype.presentation);
    prototype.presentation->SetToUpdate(); // connected instances recompute from it
  }
  for (const PartEntry& part : _parts) {
    if (part.object.IsNull()) {
      continue;
    }
    if (part.detached) {
      applyStyleTo(part.object);
    }
    _context->SetDisplayMode(part.object, aisMode(style), false);
    _context->Redisplay(part.object, false);
  }
}

std::vector<core::NodeId> SceneManager::expandToParts(const std::vector<core::NodeId>& nodes) const {
  std::vector<core::NodeId> parts;
  if (!_index) {
    return parts;
  }
  for (const core::NodeId node : nodes) {
    if (node < 0 || static_cast<size_t>(node) >= _index->nodes().size()) {
      continue;
    }
    const auto below = _index->partsBelow(node);
    parts.insert(parts.end(), below.begin(), below.end());
  }
  std::sort(parts.begin(), parts.end());
  parts.erase(std::unique(parts.begin(), parts.end()), parts.end());
  return parts;
}

SceneManager::PartEntry* SceneManager::entry(core::NodeId part) {
  if (part < 0 || static_cast<size_t>(part) >= _parts.size() ||
      _parts[static_cast<size_t>(part)].object.IsNull()) {
    return nullptr;
  }
  return &_parts[static_cast<size_t>(part)];
}

const SceneManager::PartEntry* SceneManager::entry(core::NodeId part) const {
  return const_cast<SceneManager*>(this)->entry(part);
}

void SceneManager::setVisible(const std::vector<core::NodeId>& nodes, bool visible) {
  for (const core::NodeId id : expandToParts(nodes)) {
    PartEntry* part = entry(id);
    if (part == nullptr || part->visible == visible) {
      continue;
    }
    part->visible = visible;
    if (visible) {
      displayPart(part->object);
    } else {
      _context->Erase(part->object, false);
    }
  }
}

void SceneManager::isolate(const std::vector<core::NodeId>& nodes) {
  if (!_index) {
    return;
  }
  const std::vector<core::NodeId> keep = expandToParts(nodes);
  std::vector<core::NodeId> hide;
  for (const core::NodeId id : _index->partInstances()) {
    if (!std::binary_search(keep.begin(), keep.end(), id)) {
      hide.push_back(id);
    }
  }
  setVisible(hide, false);
  setVisible(keep, true);
}

void SceneManager::showAll() {
  if (_index) {
    setVisible(_index->roots(), true);
  }
}

bool SceneManager::isVisible(core::NodeId node) const {
  for (const core::NodeId id : expandToParts({node})) {
    const PartEntry* part = entry(id);
    if (part != nullptr && part->visible) {
      return true;
    }
  }
  return false;
}

void SceneManager::setTransparency(const std::vector<core::NodeId>& nodes, double transparency) {
  transparency = std::clamp(transparency, 0.0, 1.0);
  for (const core::NodeId id : expandToParts(nodes)) {
    if (transparency > 0.0) {
      detach(id); // connected instances share their prototype's aspects
    }
    PartEntry* part = entry(id);
    if (part == nullptr) {
      continue;
    }
    if (transparency > 0.0) {
      _context->SetTransparency(part->object, transparency, false);
    } else if (part->detached) {
      _context->UnsetTransparency(part->object, false);
    }
  }
}

core::NodeId SceneManager::partOf(const OccHandle<AIS_InteractiveObject>& object) const {
  if (object.IsNull()) {
    return core::NoNode;
  }
  const auto it = _objectToPart.find(object.get());
  return it == _objectToPart.end() ? core::NoNode : it->second;
}

void SceneManager::setClipPlanes(const OccHandle<Graphic3d_SequenceOfHClipPlane>& planes) {
  _clipPlanes = planes;
  for (const PartEntry& part : _parts) {
    if (!part.object.IsNull()) {
      part.object->SetClipPlanes(_clipPlanes);
    }
  }
}

void SceneManager::displayPart(const OccHandle<AIS_InteractiveObject>& object) {
  object->SetClipPlanes(_clipPlanes);
  // Display with the first active selection mode (which also loads the object
  // into the selector; per-object Activate() does nothing for objects that are
  // not loaded), then activate the remaining modes the current tool wants.
  const std::vector<int> modes = activeSelectionModes();
  _context->Display(object, aisMode(_style), modes.front(), false);
  for (size_t i = 1; i < modes.size(); ++i) {
    _context->Activate(object, modes[i]);
  }
}

std::vector<int> SceneManager::activeSelectionModes() const {
  return _selectionModes.empty() ? std::vector<int>{0} : _selectionModes;
}

void SceneManager::setSelectionModes(const std::vector<int>& modes) {
  if (modes == _selectionModes) {
    return;
  }
  _context->ClearSelected(false);
  _selectionModes = modes;
  const std::vector<int> active = activeSelectionModes();
  for (const PartEntry& part : _parts) {
    if (part.object.IsNull() || !part.visible) {
      continue;
    }
    _context->Deactivate(part.object);
    for (const int mode : active) {
      _context->Activate(part.object, mode);
    }
  }
}

std::vector<int> SceneManager::subShapeModes(bool vertices, bool edges, bool faces) {
  std::vector<int> modes;
  if (vertices) {
    modes.push_back(AIS_Shape::SelectionMode(TopAbs_VERTEX));
  }
  if (edges) {
    modes.push_back(AIS_Shape::SelectionMode(TopAbs_EDGE));
  }
  if (faces) {
    modes.push_back(AIS_Shape::SelectionMode(TopAbs_FACE));
  }
  return modes;
}

std::optional<SceneManager::PickedEntity>
SceneManager::pickedEntity(const OccHandle<SelectMgr_EntityOwner>& owner) const {
  const OccHandle<StdSelect_BRepOwner> brepOwner = OccHandle<StdSelect_BRepOwner>::DownCast(owner);
  if (brepOwner.IsNull() || !brepOwner->HasShape() || !_index) {
    return std::nullopt;
  }
  const core::NodeId part = partOf(OccHandle<AIS_InteractiveObject>::DownCast(brepOwner->Selectable()));
  if (part == core::NoNode) {
    return std::nullopt;
  }
  // Owners of connected and detached instances hold the prototype-space shape;
  // the instance placement is the node's accumulated location.
  return PickedEntity{part, brepOwner->Shape().Moved(_index->node(part).location)};
}

gp_Pnt SceneManager::pickedPoint(const OccHandle<AIS_InteractiveContext>& context,
                                 const OccHandle<SelectMgr_EntityOwner>& owner) {
  const OccHandle<StdSelect_ViewerSelector3d>& selector = context->MainSelector();
  for (int rank = 1; rank <= selector->NbPicked(); ++rank) {
    if (selector->Picked(rank) == owner) {
      return selector->PickedPoint(rank);
    }
  }
  return selector->NbPicked() > 0 ? selector->PickedPoint(1) : gp_Pnt();
}

std::vector<core::NodeId> SceneManager::selectedParts() const {
  std::vector<core::NodeId> parts;
  for (_context->InitSelected(); _context->MoreSelected(); _context->NextSelected()) {
    const core::NodeId id = partOf(_context->SelectedInteractive());
    if (id != core::NoNode && std::find(parts.begin(), parts.end(), id) == parts.end()) {
      parts.push_back(id);
    }
  }
  return parts;
}

void SceneManager::select(const std::vector<core::NodeId>& nodes) {
  _context->ClearSelected(false);
  for (const core::NodeId id : expandToParts(nodes)) {
    const PartEntry* part = entry(id);
    if (part != nullptr && part->visible && !_context->IsSelected(part->object)) {
      _context->AddOrRemoveSelected(part->object, false);
    }
  }
}

Bnd_Box SceneManager::boundingBox(const std::vector<core::NodeId>& nodes) const {
  Bnd_Box total;
  for (const core::NodeId id : expandToParts(nodes)) {
    const PartEntry* part = entry(id);
    if (part != nullptr && part->visible) {
      Bnd_Box box;
      part->object->BoundingBox(box);
      total.Add(box);
    }
  }
  return total;
}

int SceneManager::detachedCount() const {
  return static_cast<int>(
      std::count_if(_parts.begin(), _parts.end(), [](const PartEntry& part) { return part.detached; }));
}

} // namespace sc::render
