#pragma once

#include "core/Mate.h"
#include "core/Units.h"
#include "render/TrsfMetaType.h"

#include <gp_Pnt.hxx>
#include <gp_Trsf.hxx>

#include <QString>
#include <QWidget>

#include <optional>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QGroupBox;
class QLabel;
class QPushButton;

namespace sc::app {

// The Placement dock (docs/designs/assembly-editor.md, decision 8): where the selected instance
// of an assembly sits, as a position and three rotations about fixed X, Y and Z axes, relative
// to its parent assembly (what STEP stores) or to the world, and relative moves and turns for
// one or several instances. Typing a value and pressing Enter asks for that placement; the window
// makes the edit and shows the result with setTarget.
class PlacementPanel : public QWidget {
  Q_OBJECT

public:
  // What is selected.
  struct Target {
    int count = 0;       // instances selected (0: nothing to place)
    QString name;        // the one instance's name
    gp_Trsf local;       // its placement in its parent (count == 1)
    gp_Trsf parentWorld; // its parent's world placement
    gp_Pnt centre;       // middle of the selection, in world coordinates: turns go about it
    int sharedBy = 1;    // instances of the sub-assembly it sits in (decision 6)
  };

  explicit PlacementPanel(QWidget* parent = nullptr);

  void setTarget(const Target& target);
  void clear() { setTarget(Target()); }
  const Target& target() const { return _target; }
  void setUnit(core::LengthUnit unit, int decimals);
  bool showsWorld() const; // values relative to the world rather than the parent

  // Right after a mate, its gap (or shift along the axis) and Flip, until the next edit
  // (decision 8); nothing hides them. A point-to-point mate has neither.
  void setMate(const std::optional<core::MateOptions>& options, core::MateKind kind);

  // Fixed-axis rotation angles (about X, then Y, then Z), in radians, and back.
  static gp_XYZ anglesOf(const gp_Trsf& placement);
  static gp_Trsf placementOf(const gp_XYZ& position, const gp_XYZ& angles);

Q_SIGNALS:
  // A typed position or rotation: the one instance's new placement in its parent.
  void placementRequested(const gp_Trsf& local);
  // Move by or Rotate by: a world transform applied after the selected instances' placements.
  void moveRequested(const gp_Trsf& world);
  // The last mate again, with these options.
  void mateChanged(const core::MateOptions& options);
  void patternRequested(); // Pattern... (decision 14)

private:
  void showValues();
  void applyTyped();
  void moveBy();
  void rotateBy();
  QDoubleSpinBox* lengthBox(const QString& objectName);
  QDoubleSpinBox* angleBox(const QString& objectName);

  Target _target;
  core::LengthUnit _unit = core::LengthUnit::Millimeter;
  int _decimals = 3;

  QLabel* _title = nullptr;
  QLabel* _shared = nullptr;
  QComboBox* _frame = nullptr;
  QGroupBox* _absolute = nullptr;
  QDoubleSpinBox* _position[3] = {};
  QDoubleSpinBox* _rotation[3] = {};
  QGroupBox* _relative = nullptr;
  QDoubleSpinBox* _moveBy[3] = {};
  QDoubleSpinBox* _turnAngle = nullptr;
  QComboBox* _turnAxis = nullptr;
  QPushButton* _moveButton = nullptr;
  QPushButton* _turnButton = nullptr;
  QPushButton* _patternButton = nullptr;
  QGroupBox* _mate = nullptr;
  QDoubleSpinBox* _mateOffset = nullptr;
  QCheckBox* _mateFlip = nullptr;
};

} // namespace sc::app
