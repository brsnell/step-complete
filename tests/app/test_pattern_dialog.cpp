// PatternDialog tests (docs/designs/assembly-editor.md, decision 14): the spec it builds, the copy
// count, and when OK is offered.

#include "app/PatternDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QPushButton>
#include <QSignalSpy>
#include <QSpinBox>
#include <QTest>

#include <cmath>

using sc::app::PatternDialog;

class PatternDialogTest : public QObject {
  Q_OBJECT

private:
  template <typename Widget>
  static Widget* child(PatternDialog& dialog, const char* name) {
    return dialog.findChild<Widget*>(QLatin1String(name));
  }

  static QPushButton* ok(PatternDialog& dialog) {
    return dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
  }

private Q_SLOTS:
  void linearAndGridCopies() {
    PatternDialog dialog(2, gp_Pnt(), sc::core::LengthUnit::Millimeter, 3);
    // The defaults: three along X, 20 mm apart: two copies of each of the two instances.
    sc::core::PatternSpec spec = dialog.spec();
    QCOMPARE(spec.kind, sc::core::PatternSpec::Kind::Linear);
    QCOMPARE(spec.count, 3);
    QCOMPARE(dialog.copyCount(), 4);
    QVERIFY(child<QLabel>(dialog, "patternSummary")->text().contains(QStringLiteral("4")));
    QVERIFY(ok(dialog)->isEnabled());

    QSignalSpy changed(&dialog, &PatternDialog::specChanged);
    child<QComboBox>(dialog, "patternDirection")->setCurrentIndex(2);
    child<QCheckBox>(dialog, "patternSecond")->setChecked(true);
    QVERIFY(changed.count() >= 2);
    spec = dialog.spec();
    QVERIFY(spec.direction.IsEqual(gp::DZ(), 1e-12));
    QVERIFY(spec.secondDirection);
    QCOMPARE(dialog.copyCount(), 2 * (3 * 2 - 1));

    child<QSpinBox>(dialog, "patternCount")->setValue(1);
    child<QCheckBox>(dialog, "patternSecond")->setChecked(false);
    QCOMPARE(dialog.copyCount(), 0);
    QVERIFY(!ok(dialog)->isEnabled()); // nothing to make
  }

  void circularCopiesAboutTheSelection() {
    PatternDialog dialog(1, gp_Pnt(5, 6, 7), sc::core::LengthUnit::Millimeter, 3);
    child<QComboBox>(dialog, "patternKind")->setCurrentIndex(1);
    sc::core::PatternSpec spec = dialog.spec();
    QCOMPARE(spec.kind, sc::core::PatternSpec::Kind::Circular);
    QVERIFY(spec.axis.Location().Distance(gp_Pnt(5, 6, 7)) < 1e-12); // through the selection
    QVERIFY(spec.axis.Direction().IsEqual(gp::DZ(), 1e-12));
    QCOMPARE(dialog.copyCount(), 5);
    child<QComboBox>(dialog, "patternThrough")->setCurrentIndex(1);
    QVERIFY(dialog.spec().axis.Location().Distance(gp_Pnt()) < 1e-12);
    child<QCheckBox>(dialog, "patternFullCircle")->setChecked(false);
    child<QDoubleSpinBox>(dialog, "patternAngle")->setValue(180.0);
    spec = dialog.spec();
    QVERIFY(!spec.fullCircle);
    QVERIFY(std::abs(spec.totalAngle - 3.14159265358979323846) < 1e-9);
  }

  void spacingIsInTheDisplayUnit() {
    PatternDialog dialog(1, gp_Pnt(), sc::core::LengthUnit::Inch, 4);
    child<QDoubleSpinBox>(dialog, "patternSpacing")->setValue(2.0);
    QVERIFY(std::abs(dialog.spec().spacing - 50.8) < 1e-9);
  }
};

int runPatternDialogTests(int argc, char** argv) {
  PatternDialogTest test;
  return QTest::qExec(&test, argc, argv);
}

#include "test_pattern_dialog.moc"
