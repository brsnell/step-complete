#include "app/PlacementPanel.h"

#include <gp_Ax1.hxx>
#include <gp_EulerSequence.hxx>
#include <gp_Quaternion.hxx>
#include <gp_Vec.hxx>

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <cmath>

namespace sc::app {

namespace {

constexpr double Pi = 3.14159265358979323846;
constexpr double Limit = 1.0e7; // spin box range, in the display unit

double degrees(double radians) {
  return radians * 180.0 / Pi;
}

double radians(double degrees) {
  return degrees * Pi / 180.0;
}

} // namespace

PlacementPanel::PlacementPanel(QWidget* parent) : QWidget(parent) {
  auto* layout = new QVBoxLayout(this);
  _title = new QLabel(this);
  _title->setObjectName(QStringLiteral("placementTitle"));
  _title->setWordWrap(true);
  layout->addWidget(_title);
  _shared = new QLabel(this);
  _shared->setObjectName(QStringLiteral("placementShared"));
  _shared->setWordWrap(true);
  layout->addWidget(_shared);

  auto* frameRow = new QHBoxLayout();
  frameRow->addWidget(new QLabel(tr("Relative to:"), this));
  _frame = new QComboBox(this);
  _frame->setObjectName(QStringLiteral("placementFrame"));
  _frame->addItem(tr("Parent assembly"));
  _frame->addItem(tr("World"));
  frameRow->addWidget(_frame, 1);
  layout->addLayout(frameRow);
  connect(_frame, &QComboBox::currentIndexChanged, this, &PlacementPanel::showValues);

  _absolute = new QGroupBox(tr("Placement"), this);
  auto* grid = new QGridLayout(_absolute);
  const char* axes[] = {"X", "Y", "Z"};
  grid->addWidget(new QLabel(tr("Position"), _absolute), 0, 0);
  grid->addWidget(new QLabel(tr("Rotation"), _absolute), 1, 0);
  for (int i = 0; i < 3; ++i) {
    _position[i] = lengthBox(QStringLiteral("placement%1").arg(QLatin1String(axes[i])));
    _rotation[i] = angleBox(QStringLiteral("placementR%1").arg(QString::fromLatin1(axes[i]).toLower()));
    _position[i]->setToolTip(tr("%1 position").arg(QLatin1String(axes[i])));
    _rotation[i]->setToolTip(
        tr("Rotation about %1, in degrees (applied about X, then Y, then Z)").arg(QLatin1String(axes[i])));
    grid->addWidget(_position[i], 0, i + 1);
    grid->addWidget(_rotation[i], 1, i + 1);
    connect(_position[i], &QDoubleSpinBox::editingFinished, this, &PlacementPanel::applyTyped);
    connect(_rotation[i], &QDoubleSpinBox::editingFinished, this, &PlacementPanel::applyTyped);
  }
  layout->addWidget(_absolute);

  _relative = new QGroupBox(tr("Move and turn"), this);
  auto* relative = new QGridLayout(_relative);
  relative->addWidget(new QLabel(tr("Move by"), _relative), 0, 0);
  for (int i = 0; i < 3; ++i) {
    _moveBy[i] = lengthBox(QStringLiteral("placementMove%1").arg(QLatin1String(axes[i])));
    _moveBy[i]->setToolTip(tr("Distance along world %1").arg(QLatin1String(axes[i])));
    relative->addWidget(_moveBy[i], 0, i + 1);
  }
  _moveButton = new QPushButton(tr("&Move"), _relative);
  _moveButton->setObjectName(QStringLiteral("placementMoveButton"));
  relative->addWidget(_moveButton, 0, 4);
  connect(_moveButton, &QPushButton::clicked, this, &PlacementPanel::moveBy);

  relative->addWidget(new QLabel(tr("Turn by"), _relative), 1, 0);
  _turnAngle = angleBox(QStringLiteral("placementTurnAngle"));
  _turnAngle->setValue(90.0);
  relative->addWidget(_turnAngle, 1, 1);
  _turnAxis = new QComboBox(_relative);
  _turnAxis->setObjectName(QStringLiteral("placementTurnAxis"));
  _turnAxis->addItems({tr("about X"), tr("about Y"), tr("about Z")});
  _turnAxis->setCurrentIndex(2);
  _turnAxis->setToolTip(tr("A world axis through the middle of the selection"));
  relative->addWidget(_turnAxis, 1, 2, 1, 2);
  _turnButton = new QPushButton(tr("&Turn"), _relative);
  _turnButton->setObjectName(QStringLiteral("placementTurnButton"));
  relative->addWidget(_turnButton, 1, 4);
  connect(_turnButton, &QPushButton::clicked, this, &PlacementPanel::rotateBy);
  _patternButton = new QPushButton(tr("&Pattern..."), _relative);
  _patternButton->setObjectName(QStringLiteral("placementPatternButton"));
  _patternButton->setToolTip(tr("Copies in a row, a grid or around an axis"));
  relative->addWidget(_patternButton, 2, 4);
  connect(_patternButton, &QPushButton::clicked, this, &PlacementPanel::patternRequested);
  layout->addWidget(_relative);

  _mate = new QGroupBox(tr("Mate"), this);
  _mate->setObjectName(QStringLiteral("placementMate"));
  auto* mate = new QFormLayout(_mate);
  _mateOffset = lengthBox(QStringLiteral("placementMateOffset"));
  _mateOffset->setToolTip(tr("Gap between the faces, or shift along the shared axis"));
  mate->addRow(tr("Offset"), _mateOffset);
  _mateFlip = new QCheckBox(tr("&Flip"), _mate);
  _mateFlip->setObjectName(QStringLiteral("placementMateFlip"));
  _mateFlip->setToolTip(tr("Faces facing the same way rather than each other; the axis reversed"));
  mate->addRow(QString(), _mateFlip);
  const auto changed = [this] {
    core::MateOptions options;
    options.offset = core::toMillimeters(_mateOffset->value(), _unit);
    options.flip = _mateFlip->isChecked();
    Q_EMIT mateChanged(options);
  };
  connect(_mateOffset, &QDoubleSpinBox::editingFinished, this, [this, changed] {
    if (_mateOffset->property("shown").toDouble() != _mateOffset->value()) {
      changed();
    }
  });
  connect(_mateFlip, &QCheckBox::toggled, this, changed);
  layout->addWidget(_mate);
  _mate->hide();
  layout->addStretch(1);

  setUnit(core::LengthUnit::Millimeter, 3);
}

QDoubleSpinBox* PlacementPanel::lengthBox(const QString& objectName) {
  auto* box = new QDoubleSpinBox(this);
  box->setObjectName(objectName);
  box->setRange(-Limit, Limit);
  box->setKeyboardTracking(false); // a value is applied with Enter or on leaving the box
  box->setButtonSymbols(QAbstractSpinBox::NoButtons);
  box->setMinimumWidth(70);
  return box;
}

QDoubleSpinBox* PlacementPanel::angleBox(const QString& objectName) {
  auto* box = new QDoubleSpinBox(this);
  box->setObjectName(objectName);
  box->setRange(-360.0, 360.0);
  box->setDecimals(2);
  box->setSuffix(QStringLiteral("°"));
  box->setKeyboardTracking(false);
  box->setButtonSymbols(QAbstractSpinBox::NoButtons);
  box->setMinimumWidth(70);
  return box;
}

void PlacementPanel::setUnit(core::LengthUnit unit, int decimals) {
  _unit = unit;
  _decimals = decimals;
  const QString suffix = QLatin1Char(' ') + QString::fromUtf8(core::symbol(unit).data());
  for (QDoubleSpinBox* box :
       {_position[0], _position[1], _position[2], _moveBy[0], _moveBy[1], _moveBy[2], _mateOffset}) {
    const QSignalBlocker blocker(box);
    box->setDecimals(decimals);
    box->setSuffix(suffix);
  }
  showValues();
}

bool PlacementPanel::showsWorld() const {
  return _frame->currentIndex() == 1;
}

gp_XYZ PlacementPanel::anglesOf(const gp_Trsf& placement) {
  double x = 0.0;
  double y = 0.0;
  double z = 0.0;
  placement.GetRotation().GetEulerAngles(gp_Extrinsic_XYZ, x, y, z);
  return gp_XYZ(x, y, z);
}

gp_Trsf PlacementPanel::placementOf(const gp_XYZ& position, const gp_XYZ& angles) {
  gp_Quaternion rotation;
  rotation.SetEulerAngles(gp_Extrinsic_XYZ, angles.X(), angles.Y(), angles.Z());
  gp_Trsf placement;
  placement.SetRotation(rotation);
  placement.SetTranslationPart(gp_Vec(position));
  return placement;
}

void PlacementPanel::setTarget(const Target& target) {
  _target = target;
  if (target.count == 0) {
    _title->setText(tr("Select instances in an assembly to place them."));
  } else if (target.count == 1) {
    _title->setText(target.name);
  } else {
    _title->setText(tr("%n instances", nullptr, target.count));
  }
  _shared->setText(
      target.sharedBy > 1
          ? tr("Inside a sub-assembly used %n times: this moves it in every copy.", nullptr, target.sharedBy)
          : QString());
  _shared->setVisible(target.sharedBy > 1);
  _absolute->setEnabled(target.count == 1);
  _frame->setEnabled(target.count == 1);
  _relative->setEnabled(target.count > 0);
  showValues();
}

void PlacementPanel::showValues() {
  const gp_Trsf shown = showsWorld() ? _target.parentWorld * _target.local : _target.local;
  const gp_XYZ position = shown.TranslationPart();
  const gp_XYZ angles = anglesOf(shown);
  for (int i = 0; i < 3; ++i) {
    const QSignalBlocker positionBlocker(_position[i]);
    const QSignalBlocker rotationBlocker(_rotation[i]);
    _position[i]->setValue(_target.count == 1 ? core::fromMillimeters(position.Coord(i + 1), _unit) : 0.0);
    _rotation[i]->setValue(_target.count == 1 ? degrees(angles.Coord(i + 1)) : 0.0);
  }
}

void PlacementPanel::applyTyped() {
  if (_target.count != 1) {
    return;
  }
  gp_XYZ position;
  gp_XYZ angles;
  for (int i = 0; i < 3; ++i) {
    position.SetCoord(i + 1, core::toMillimeters(_position[i]->value(), _unit));
    angles.SetCoord(i + 1, radians(_rotation[i]->value()));
  }
  const gp_Trsf typed = placementOf(position, angles);
  const gp_Trsf local = showsWorld() ? _target.parentWorld.Inverted() * typed : typed;
  // Leaving a box without a change is no edit: compare with what is shown, at the shown precision.
  const gp_Trsf before = _target.local;
  const double tolerance = core::toMillimeters(0.5 * std::pow(10.0, -_decimals), _unit);
  const gp_Pnt probes[] = {gp_Pnt(0, 0, 0), gp_Pnt(1000, 0, 0), gp_Pnt(0, 1000, 0), gp_Pnt(0, 0, 1000)};
  bool changed = false;
  for (const gp_Pnt& probe : probes) {
    changed = changed || probe.Transformed(local).Distance(probe.Transformed(before)) > tolerance;
  }
  if (changed) {
    Q_EMIT placementRequested(local);
  }
}

void PlacementPanel::setMate(const std::optional<core::MateOptions>& options, core::MateKind kind) {
  _mate->setVisible(options.has_value() && kind != core::MateKind::PointToPoint);
  if (!options) {
    return;
  }
  const QSignalBlocker offsetBlocker(_mateOffset);
  const QSignalBlocker flipBlocker(_mateFlip);
  _mateOffset->setValue(core::fromMillimeters(options->offset, _unit));
  _mateOffset->setProperty("shown", _mateOffset->value()); // leaving the box unchanged is no edit
  _mateFlip->setChecked(options->flip);
}

void PlacementPanel::moveBy() {
  gp_Vec by;
  for (int i = 0; i < 3; ++i) {
    by.SetCoord(i + 1, core::toMillimeters(_moveBy[i]->value(), _unit));
  }
  if (_target.count == 0 || by.Magnitude() == 0.0) {
    return;
  }
  gp_Trsf move;
  move.SetTranslation(by);
  Q_EMIT moveRequested(move);
}

void PlacementPanel::rotateBy() {
  if (_target.count == 0 || _turnAngle->value() == 0.0) {
    return;
  }
  const gp_Dir axes[] = {gp::DX(), gp::DY(), gp::DZ()};
  gp_Trsf turn;
  turn.SetRotation(gp_Ax1(_target.centre, axes[_turnAxis->currentIndex()]), radians(_turnAngle->value()));
  Q_EMIT moveRequested(turn);
}

} // namespace sc::app
