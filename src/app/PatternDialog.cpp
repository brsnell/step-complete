#include "app/PatternDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QStackedWidget>
#include <QVBoxLayout>

namespace sc::app {

namespace {

constexpr double Pi = 3.14159265358979323846;

QComboBox* axisBox(QWidget* parent, const QString& objectName, int current) {
  auto* box = new QComboBox(parent);
  box->setObjectName(objectName);
  box->addItems({QStringLiteral("X"), QStringLiteral("Y"), QStringLiteral("Z")});
  box->setCurrentIndex(current);
  return box;
}

gp_Dir axisOf(const QComboBox* box) {
  const gp_Dir axes[] = {gp::DX(), gp::DY(), gp::DZ()};
  return axes[std::max(0, box->currentIndex())];
}

} // namespace

PatternDialog::PatternDialog(int instances, const gp_Pnt& centre, core::LengthUnit unit, int decimals,
                             QWidget* parent)
    : QDialog(parent), _instances(instances), _centre(centre), _unit(unit) {
  setWindowTitle(tr("Pattern"));
  setObjectName(QStringLiteral("patternDialog"));
  auto* layout = new QVBoxLayout(this);
  auto* top = new QFormLayout();
  _kind = new QComboBox(this);
  _kind->setObjectName(QStringLiteral("patternKind"));
  _kind->addItems({tr("Linear"), tr("Circular")});
  top->addRow(tr("Kind"), _kind);
  layout->addLayout(top);

  const QString suffix = QLatin1Char(' ') + QString::fromUtf8(core::symbol(unit).data());
  const auto lengthBox = [this, &suffix, decimals](const QString& objectName, double mm) {
    auto* box = new QDoubleSpinBox(this);
    box->setObjectName(objectName);
    box->setRange(-1.0e6, 1.0e6);
    box->setDecimals(decimals);
    box->setSuffix(suffix);
    box->setValue(core::fromMillimeters(mm, _unit));
    return box;
  };
  const auto countBox = [this](const QString& objectName, int value) {
    auto* box = new QSpinBox(this);
    box->setObjectName(objectName);
    box->setRange(1, core::MaxPatternCopies + 1);
    box->setValue(value);
    return box;
  };

  _pages = new QStackedWidget(this);
  auto* linear = new QWidget(_pages);
  auto* linearForm = new QFormLayout(linear);
  _direction = axisBox(linear, QStringLiteral("patternDirection"), 0);
  _count = countBox(QStringLiteral("patternCount"), 3);
  _spacing = lengthBox(QStringLiteral("patternSpacing"), 20.0);
  linearForm->addRow(tr("Along"), _direction);
  linearForm->addRow(tr("Count"), _count);
  linearForm->addRow(tr("Spacing"), _spacing);
  _second = new QCheckBox(tr("And along a second axis (a grid)"), linear);
  _second->setObjectName(QStringLiteral("patternSecond"));
  linearForm->addRow(_second);
  _direction2 = axisBox(linear, QStringLiteral("patternDirection2"), 1);
  _count2 = countBox(QStringLiteral("patternCount2"), 2);
  _spacing2 = lengthBox(QStringLiteral("patternSpacing2"), 20.0);
  linearForm->addRow(tr("Along"), _direction2);
  linearForm->addRow(tr("Count"), _count2);
  linearForm->addRow(tr("Spacing"), _spacing2);
  _pages->addWidget(linear);

  auto* circular = new QWidget(_pages);
  auto* circularForm = new QFormLayout(circular);
  _axis = axisBox(circular, QStringLiteral("patternAxis"), 2);
  _through = new QComboBox(circular);
  _through->setObjectName(QStringLiteral("patternThrough"));
  _through->addItems({tr("the middle of the selection"), tr("the origin")});
  _countAround = countBox(QStringLiteral("patternCountAround"), 6);
  _fullCircle = new QCheckBox(tr("Spread around the whole circle"), circular);
  _fullCircle->setObjectName(QStringLiteral("patternFullCircle"));
  _fullCircle->setChecked(true);
  _angle = new QDoubleSpinBox(circular);
  _angle->setObjectName(QStringLiteral("patternAngle"));
  _angle->setRange(-360.0, 360.0);
  _angle->setDecimals(2);
  _angle->setSuffix(QStringLiteral("°"));
  _angle->setValue(90.0);
  circularForm->addRow(tr("About axis"), _axis);
  circularForm->addRow(tr("Through"), _through);
  circularForm->addRow(tr("Count"), _countAround);
  circularForm->addRow(_fullCircle);
  circularForm->addRow(tr("Total angle"), _angle);
  _pages->addWidget(circular);
  layout->addWidget(_pages);

  _summary = new QLabel(this);
  _summary->setObjectName(QStringLiteral("patternSummary"));
  layout->addWidget(_summary);
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
  _ok = buttons->button(QDialogButtonBox::Ok);
  connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
  layout->addWidget(buttons);

  connect(_kind, &QComboBox::currentIndexChanged, this, &PatternDialog::update);
  for (QComboBox* box : {_direction, _direction2, _axis, _through}) {
    connect(box, &QComboBox::currentIndexChanged, this, &PatternDialog::update);
  }
  for (QSpinBox* box : {_count, _count2, _countAround}) {
    connect(box, &QSpinBox::valueChanged, this, &PatternDialog::update);
  }
  for (QDoubleSpinBox* box : {_spacing, _spacing2, _angle}) {
    connect(box, &QDoubleSpinBox::valueChanged, this, &PatternDialog::update);
  }
  for (QCheckBox* box : {_second, _fullCircle}) {
    connect(box, &QCheckBox::toggled, this, &PatternDialog::update);
  }
  update();
}

core::PatternSpec PatternDialog::spec() const {
  core::PatternSpec spec;
  if (_kind->currentIndex() == 1) {
    spec.kind = core::PatternSpec::Kind::Circular;
    spec.axis = gp_Ax1(_through->currentIndex() == 0 ? _centre : gp_Pnt(), axisOf(_axis));
    spec.count = _countAround->value();
    spec.fullCircle = _fullCircle->isChecked();
    spec.totalAngle = _angle->value() * Pi / 180.0;
    return spec;
  }
  spec.direction = axisOf(_direction);
  spec.count = _count->value();
  spec.spacing = core::toMillimeters(_spacing->value(), _unit);
  spec.secondDirection = _second->isChecked();
  spec.direction2 = axisOf(_direction2);
  spec.count2 = _count2->value();
  spec.spacing2 = core::toMillimeters(_spacing2->value(), _unit);
  return spec;
}

int PatternDialog::copyCount() const {
  return static_cast<int>(core::patternTransforms(spec()).size()) * _instances;
}

void PatternDialog::update() {
  const bool circular = _kind->currentIndex() == 1;
  _pages->setCurrentIndex(circular ? 1 : 0);
  for (QWidget* widget : {static_cast<QWidget*>(_direction2), static_cast<QWidget*>(_count2),
                          static_cast<QWidget*>(_spacing2)}) {
    widget->setEnabled(_second->isChecked());
  }
  _angle->setEnabled(!_fullCircle->isChecked());
  const int copies = copyCount();
  const bool tooMany = copies > core::MaxPatternCopies;
  _summary->setText(tooMany  ? tr("Too many copies: at most %1.").arg(core::MaxPatternCopies)
                    : copies ? tr("%n new instances.", nullptr, copies)
                             : tr("No copies: set a count of 2 or more and a spacing or angle."));
  _ok->setEnabled(copies > 0 && !tooMany);
  Q_EMIT specChanged();
}

} // namespace sc::app
