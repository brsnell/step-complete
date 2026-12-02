#pragma once

#include "core/Pattern.h"
#include "core/Units.h"

#include <gp_Pnt.hxx>

#include <QDialog>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPushButton;
class QSpinBox;
class QStackedWidget;

namespace sc::app {

// Edit > Pattern (docs/designs/assembly-editor.md, decision 14): linear copies along an axis
// (a grid with a second one) or circular copies about an axis through the selection's middle or
// the origin. The window previews spec() in the view while the dialog is open.
class PatternDialog : public QDialog {
  Q_OBJECT

public:
  PatternDialog(int instances, const gp_Pnt& centre, core::LengthUnit unit, int decimals,
                QWidget* parent = nullptr);

  core::PatternSpec spec() const;
  int copyCount() const; // new instances, for every selected one

Q_SIGNALS:
  void specChanged();

private:
  void update();

  int _instances;
  gp_Pnt _centre;
  core::LengthUnit _unit;
  QComboBox* _kind = nullptr;
  QStackedWidget* _pages = nullptr;
  QComboBox* _direction = nullptr;
  QSpinBox* _count = nullptr;
  QDoubleSpinBox* _spacing = nullptr;
  QCheckBox* _second = nullptr;
  QComboBox* _direction2 = nullptr;
  QSpinBox* _count2 = nullptr;
  QDoubleSpinBox* _spacing2 = nullptr;
  QComboBox* _axis = nullptr;
  QComboBox* _through = nullptr;
  QSpinBox* _countAround = nullptr;
  QCheckBox* _fullCircle = nullptr;
  QDoubleSpinBox* _angle = nullptr;
  QLabel* _summary = nullptr;
  QPushButton* _ok = nullptr;
};

} // namespace sc::app
