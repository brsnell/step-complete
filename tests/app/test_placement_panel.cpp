// PlacementPanel tests (docs/designs/assembly-editor.md, decision 8): values relative to the parent
// or the world, typed placements, relative moves and turns, units.

#include "app/PlacementPanel.h"

#include <gp_Ax1.hxx>

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QGroupBox>
#include <QLabel>
#include <QPushButton>
#include <QSignalSpy>
#include <QTest>

#include <cmath>

using sc::app::PlacementPanel;

namespace {

constexpr double Pi = 3.14159265358979323846;

gp_Trsf turnedAndMoved() {
  gp_Trsf placement;
  placement.SetRotation(gp_Ax1(gp_Pnt(0, 0, 0), gp::DZ()), Pi / 2.0);
  placement.SetTranslationPart(gp_Vec(10, 20, 30));
  return placement;
}

} // namespace

class PlacementPanelTest : public QObject {
  Q_OBJECT

private:
  QDoubleSpinBox* box(PlacementPanel& panel, const char* name) {
    return panel.findChild<QDoubleSpinBox*>(QLatin1String(name));
  }

  // Types a value into a box and leaves it, as Enter does.
  void type(QDoubleSpinBox* spin, double value) {
    spin->setValue(value);
    Q_EMIT spin->editingFinished();
  }

private Q_SLOTS:
  void anglesRoundTrip() {
    const gp_XYZ angles(0.3, -0.7, 1.9);
    const gp_XYZ back = PlacementPanel::anglesOf(PlacementPanel::placementOf(gp_XYZ(1, 2, 3), angles));
    QVERIFY((back - angles).Modulus() < 1e-9);
  }

  void showsAndTypesThePlacementInEitherFrame() {
    PlacementPanel panel;
    PlacementPanel::Target target;
    target.count = 1;
    target.name = QStringLiteral("Bolt M6");
    target.local = turnedAndMoved();
    target.parentWorld.SetTranslation(gp_Vec(100, 0, 0));
    panel.setTarget(target);
    QCOMPARE(panel.findChild<QLabel*>(QStringLiteral("placementTitle"))->text(), QStringLiteral("Bolt M6"));
    QCOMPARE(box(panel, "placementX")->value(), 10.0);
    QCOMPARE(box(panel, "placementZ")->value(), 30.0);
    QCOMPARE(box(panel, "placementRz")->value(), 90.0);
    QVERIFY(!panel.findChild<QLabel*>(QStringLiteral("placementShared"))->isVisibleTo(&panel));

    panel.findChild<QComboBox*>(QStringLiteral("placementFrame"))->setCurrentIndex(1); // world
    QVERIFY(panel.showsWorld());
    QCOMPARE(box(panel, "placementX")->value(), 110.0);

    QSignalSpy requested(&panel, &PlacementPanel::placementRequested);
    type(box(panel, "placementY"), 20.0); // unchanged: no edit
    QCOMPARE(requested.count(), 0);
    type(box(panel, "placementX"), 50.0); // world X 50 is parent X -50
    QCOMPARE(requested.count(), 1);
    const gp_Trsf local = requested.front().front().value<gp_Trsf>();
    QVERIFY(std::abs(local.TranslationPart().X() + 50.0) < 1e-9);
    QVERIFY(std::abs(PlacementPanel::anglesOf(local).Z() - Pi / 2.0) < 1e-9); // the turn is kept
  }

  void unitsConvertBothWays() {
    PlacementPanel panel;
    PlacementPanel::Target target;
    target.count = 1;
    target.local.SetTranslation(gp_Vec(25.4, 0, 0));
    panel.setTarget(target);
    panel.setUnit(sc::core::LengthUnit::Inch, 4);
    QCOMPARE(box(panel, "placementX")->value(), 1.0);
    QVERIFY(box(panel, "placementX")->suffix().contains(QStringLiteral("in")));
    QSignalSpy requested(&panel, &PlacementPanel::placementRequested);
    type(box(panel, "placementX"), 2.0);
    QCOMPARE(requested.count(), 1);
    QVERIFY(std::abs(requested.front().front().value<gp_Trsf>().TranslationPart().X() - 50.8) < 1e-9);
  }

  void movesAndTurnsSeveralInstances() {
    PlacementPanel panel;
    PlacementPanel::Target target;
    target.count = 3;
    target.centre = gp_Pnt(10, 0, 0);
    target.sharedBy = 2;
    panel.setTarget(target);
    QVERIFY(panel.findChild<QLabel*>(QStringLiteral("placementTitle"))->text().contains(QStringLiteral("3")));
    QVERIFY(panel.findChild<QLabel*>(QStringLiteral("placementShared"))->isVisibleTo(&panel));
    QVERIFY(!box(panel, "placementX")->isEnabled()); // no single placement to type

    QSignalSpy moved(&panel, &PlacementPanel::moveRequested);
    box(panel, "placementMoveY")->setValue(5.0);
    panel.findChild<QPushButton*>(QStringLiteral("placementMoveButton"))->click();
    QCOMPARE(moved.count(), 1);
    QVERIFY(gp_Vec(moved.front().front().value<gp_Trsf>().TranslationPart())
                .IsEqual(gp_Vec(0, 5, 0), 1e-12, 1e-12));

    // Turn 90° about world Z through the selection's middle: (20, 0, 0) goes to (10, 10, 0).
    panel.findChild<QPushButton*>(QStringLiteral("placementTurnButton"))->click();
    QCOMPARE(moved.count(), 2);
    const gp_Pnt turned = gp_Pnt(20, 0, 0).Transformed(moved.back().front().value<gp_Trsf>());
    QVERIFY(turned.Distance(gp_Pnt(10, 10, 0)) < 1e-9);

    panel.clear();
    QVERIFY(!panel.findChild<QGroupBox*>()->isEnabled());
    panel.findChild<QPushButton*>(QStringLiteral("placementMoveButton"))->click();
    QCOMPARE(moved.count(), 2); // nothing selected: nothing moves
  }
};

int runPlacementPanelTests(int argc, char** argv) {
  PlacementPanelTest test;
  return QTest::qExec(&test, argc, argv);
}

#include "test_placement_panel.moc"
