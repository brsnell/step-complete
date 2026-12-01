#include "render/PlacementGizmo.h"

#include "render/OcctViewport.h"

#include <AIS_InteractiveContext.hxx>
#include <AIS_Manipulator.hxx>
#include <Graphic3d_ZLayerId.hxx>
#include <NCollection_HSequence.hxx>
#include <V3d_View.hxx>
#include <gp_Ax1.hxx>
#include <gp_Dir.hxx>
#include <gp_Vec.hxx>

#include <QGuiApplication>

#include <cmath>

namespace sc::render {

namespace {

constexpr double Pi = 3.14159265358979323846;
constexpr float HandleSize = 110.0f; // pixels: the handles keep their size on screen

double roundTo(double value, double step) {
  return step > 0.0 ? std::round(value / step) * step : value;
}

} // namespace

// The manipulator, snapping each update of a drag to the gizmo's steps before applying it.
class PlacementGizmo::Handles : public AIS_Manipulator {
public:
  explicit Handles(PlacementGizmo* gizmo) : _gizmo(gizmo) {}

  bool ProcessDragging(const OccHandle<AIS_InteractiveContext>& context, const OccHandle<V3d_View>& view,
                       const OccHandle<SelectMgr_EntityOwner>& owner, const NCollection_Vec2<int>& from,
                       const NCollection_Vec2<int>& to, const AIS_DragAction action) override {
    switch (action) {
    case AIS_DragAction_Start:
      if (!AIS_Manipulator::ProcessDragging(context, view, owner, from, to, action) || !HasActiveMode()) {
        return false;
      }
      _frame = Position();
      _delta = gp_Trsf();
      _begun = false;
      _gizmo->_dragging = true;
      Q_EMIT _gizmo->dragStarted();
      return true;
    case AIS_DragAction_Update: {
      if (!HasActiveMode()) {
        return false;
      }
      // Once per drag: OCCT marks the transformation as started only on its first computation.
      if (!_begun) {
        StartTransform(from.x(), from.y(), view);
        _begun = true;
      }
      gp_Trsf trsf;
      if (!ObjectTransformation(to.x(), to.y(), view, trsf)) {
        return false;
      }
      const bool free = (QGuiApplication::queryKeyboardModifiers() & Qt::ShiftModifier) != 0;
      _delta = _gizmo->snap(trsf, ActiveMode(), _frame, free);
      Transform(_delta);
      return true;
    }
    case AIS_DragAction_Stop: {
      const bool moved = _begun && _delta.Form() != gp_Identity;
      const bool result = AIS_Manipulator::ProcessDragging(context, view, owner, from, to, action);
      _gizmo->_dragging = false;
      if (moved) {
        Q_EMIT _gizmo->released(_delta);
      }
      return result;
    }
    case AIS_DragAction_Abort: {
      const bool result = AIS_Manipulator::ProcessDragging(context, view, owner, from, to, action);
      _gizmo->_dragging = false;
      Q_EMIT _gizmo->cancelled();
      return result;
    }
    default:
      return AIS_Manipulator::ProcessDragging(context, view, owner, from, to, action);
    }
  }

private:
  PlacementGizmo* _gizmo;
  gp_Ax2 _frame;
  gp_Trsf _delta;
  bool _begun = false; // StartTransform was called for this drag
};

PlacementGizmo::PlacementGizmo(OcctViewport* viewport, QObject* parent)
    : QObject(parent), _viewport(viewport), _handles(new Handles(this)) {
  _handles->SetPart(AIS_MM_Scaling, false);     // placing never scales a part
  _handles->SetModeActivationOnDetection(true); // a press on a handle drags it, without selecting it first
  _handles->SetZoomPersistence(true);
  _handles->SetSize(HandleSize);
  _handles->SetZLayer(Graphic3d_ZLayerId_Topmost);
}

PlacementGizmo::~PlacementGizmo() {
  detach();
}

void PlacementGizmo::attach(const std::vector<OccHandle<AIS_InteractiveObject>>& objects,
                            const gp_Pnt& centre) {
  if (objects.empty()) {
    detach();
    return;
  }
  if (_dragging) {
    return; // the drag in progress keeps its objects
  }
  auto sequence = new NCollection_HSequence<OccHandle<AIS_InteractiveObject>>();
  for (const OccHandle<AIS_InteractiveObject>& object : objects) {
    sequence->Append(object);
  }
  AIS_Manipulator::OptionsForAttach options;
  options.SetAdjustPosition(false).SetAdjustSize(false).SetEnableModes(true);
  if (_handles->IsAttached()) {
    _handles->Detach();
  }
  _handles->Attach(sequence, options);                       // displays the handles in the objects' context
  _handles->SetPosition(gp_Ax2(centre, gp::DZ(), gp::DX())); // world axes, whatever the parts' own
  _handles->SetSize(HandleSize);
  _viewport->context()->Redisplay(_handles, false);
}

void PlacementGizmo::detach() {
  if (_handles->IsAttached()) {
    _handles->Detach();
  }
  const OccHandle<AIS_InteractiveContext>& context = _viewport->context();
  if (!context.IsNull() && context->IsDisplayed(_handles)) {
    context->Remove(_handles, false);
  }
  _dragging = false;
}

bool PlacementGizmo::isShown() const {
  return _handles->IsAttached() && _viewport->context()->IsDisplayed(_handles);
}

gp_Pnt PlacementGizmo::centre() const {
  return _handles->Position().Location();
}

void PlacementGizmo::setSteps(double millimetres, double degrees) {
  _lengthStep = std::max(0.0, millimetres);
  _angleStep = std::max(0.0, degrees);
}

gp_Trsf PlacementGizmo::snap(const gp_Trsf& delta, AIS_ManipulatorMode mode, const gp_Ax2& frame,
                             bool free) const {
  if (free) {
    return delta;
  }
  if (mode == AIS_MM_Rotation) {
    gp_XYZ axis;
    double angle = 0.0;
    if (_angleStep <= 0.0 || !delta.GetRotation(axis, angle) || axis.Modulus() < 1e-12) {
      return delta;
    }
    gp_Trsf turned;
    turned.SetRotation(gp_Ax1(frame.Location(), gp_Dir(axis)), roundTo(angle, _angleStep * Pi / 180.0));
    return turned;
  }
  if (mode == AIS_MM_Translation || mode == AIS_MM_TranslationPlane) {
    // Whole steps along each of the gizmo's axes (one for an arrow, two for a plane).
    const gp_Vec moved = delta.TranslationPart();
    gp_Vec snapped;
    for (const gp_Dir& direction : {frame.XDirection(), frame.YDirection(), frame.Direction()}) {
      snapped += gp_Vec(direction) * roundTo(moved.Dot(gp_Vec(direction)), _lengthStep);
    }
    gp_Trsf translated;
    translated.SetTranslation(snapped);
    return translated;
  }
  return delta;
}

} // namespace sc::render
