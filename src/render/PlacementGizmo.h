#pragma once

#include "core/OccHandle.h"

#include <AIS_InteractiveObject.hxx>
#include <AIS_ManipulatorMode.hxx>
#include <gp_Ax2.hxx>
#include <gp_Pnt.hxx>
#include <gp_Trsf.hxx>

#include <QMetaType>
#include <QObject>

#include <vector>

namespace sc::render {

class OcctViewport;

// The handles that move an assembly's selected instances (docs/designs/assembly-editor.md,
// decision 8): OCCT's AIS_Manipulator, with world-aligned arrows (move along an axis), planes
// (move in a plane) and rings (turn about an axis), drawn on top of the model at a fixed size on
// screen. Dragging moves the instances' presentations live, in steps (1 mm and 15° unless set
// otherwise; holding Shift while dragging moves freely); releasing reports the whole move as one
// world transform, which the caller makes an edit. The view's own dragging (AIS_ViewController)
// drives it: a left press on a handle drags it rather than orbiting.
class PlacementGizmo : public QObject {
  Q_OBJECT

public:
  explicit PlacementGizmo(OcctViewport* viewport, QObject* parent = nullptr);
  ~PlacementGizmo() override; // removes the handles

  PlacementGizmo(const PlacementGizmo&) = delete;
  PlacementGizmo& operator=(const PlacementGizmo&) = delete;

  // Shows the handles at 'centre', moving 'objects' when dragged. Nothing to move hides them.
  // The caller redraws.
  void attach(const std::vector<OccHandle<AIS_InteractiveObject>>& objects, const gp_Pnt& centre);
  void detach();
  bool isShown() const;
  bool isDragging() const { return _dragging; }
  gp_Pnt centre() const;

  // Steps a drag snaps to: a length in millimetres and an angle in degrees (0: free).
  void setSteps(double millimetres, double degrees);
  double lengthStep() const { return _lengthStep; }
  double angleStep() const { return _angleStep; }

  // What a drag's transform 'delta' becomes in steps, for handle 'mode' of a gizmo whose axes
  // are 'frame' (rotations turn about its origin). 'free': as dragged.
  gp_Trsf snap(const gp_Trsf& delta, AIS_ManipulatorMode mode, const gp_Ax2& frame, bool free) const;

Q_SIGNALS:
  void dragStarted();
  // The drag ended: 'world' moves the instances from where they were (applied after their world
  // placement). Not emitted for a drag that moved nothing.
  void released(const gp_Trsf& world);
  void cancelled(); // the drag was aborted; the instances are back where they were

private:
  class Handles;
  friend class Handles;

  OcctViewport* _viewport;
  OccHandle<Handles> _handles;
  double _lengthStep = 1.0;
  double _angleStep = 15.0;
  bool _dragging = false;
};

} // namespace sc::render

Q_DECLARE_METATYPE(gp_Trsf)
