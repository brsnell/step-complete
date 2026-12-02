// PlacementGizmo tests: the steps a drag snaps to, and a real mouse drag on a handle
// (docs/designs/assembly-editor.md, decision 8).

#include "RenderTestUtils.h"
#include "TestModels.h"

#include "core/AssemblyIndex.h"
#include "render/OcctViewport.h"
#include "render/PlacementGizmo.h"
#include "render/SceneManager.h"

#include <AIS_InteractiveContext.hxx>
#include <Bnd_Box.hxx>
#include <V3d_View.hxx>
#include <gp_Ax1.hxx>

#include <QSignalSpy>
#include <QTest>

#include <cmath>
#include <memory>

using sc::core::AssemblyIndex;
using sc::core::NodeId;
using sc::render::PlacementGizmo;
using sc::render::SceneManager;

namespace {

constexpr double Pi = 3.14159265358979323846;

NodeId findNode(const AssemblyIndex& index, const std::string& name) {
  for (const auto& node : index.nodes()) {
    if (node.name == name) {
      return node.id;
    }
  }
  return sc::core::NoNode;
}

} // namespace

class PlacementGizmoTest : public QObject {
  Q_OBJECT

private:
  std::unique_ptr<sc::render::OcctViewport> _viewport;
  std::unique_ptr<SceneManager> _scene;
  std::shared_ptr<AssemblyIndex> _index;
  std::unique_ptr<PlacementGizmo> _gizmo;

  // Where a world point is on screen, in the widget's coordinates.
  QPointF onScreen(const gp_Pnt& point) const {
    int x = 0;
    int y = 0;
    _viewport->view()->Convert(point.X(), point.Y(), point.Z(), x, y);
    return QPointF(x, y) / _viewport->devicePixelRatioF();
  }

  void settle() {
    _viewport->invalidateScene();
    _viewport->grabFramebuffer(); // a frame: the view handles the queued mouse events
    QTest::qWait(30);
  }

private Q_SLOTS:
  void init() {
    _viewport = std::make_unique<sc::render::OcctViewport>();
    _viewport->resize(500, 400);
    _viewport->show();
    QVERIFY(QTest::qWaitForWindowExposed(_viewport.get()));
    _viewport->grabFramebuffer();
    QVERIFY(_viewport->isGlReady());
    _index = std::make_shared<AssemblyIndex>(sc::test::buildFixtureAssembly(false));
    _scene = std::make_unique<SceneManager>(_viewport->context());
    _scene->setModel(_index);
    _gizmo = std::make_unique<PlacementGizmo>(_viewport.get());
  }

  void cleanup() {
    _gizmo.reset();
    _scene.reset();
    _viewport.reset();
    _index.reset();
  }

  void snapsMovesAndTurnsToSteps() {
    const gp_Ax2 frame(gp_Pnt(5, 0, 0), gp::DZ(), gp::DX());
    gp_Trsf moved;
    moved.SetTranslation(gp_Vec(1.4, 2.6, -0.4));
    const gp_Vec snapped = _gizmo->snap(moved, AIS_MM_Translation, frame, false).TranslationPart();
    QCOMPARE(snapped.X(), 1.0);
    QCOMPARE(snapped.Y(), 3.0);
    QCOMPARE(snapped.Z(), 0.0);
    QCOMPARE(_gizmo->snap(moved, AIS_MM_Translation, frame, true).TranslationPart().X(), 1.4); // Shift

    // 20° about Z becomes 15°, about the gizmo's centre.
    gp_Trsf turned;
    turned.SetRotation(gp_Ax1(frame.Location(), gp::DZ()), 20.0 * Pi / 180.0);
    const gp_Trsf stepped = _gizmo->snap(turned, AIS_MM_Rotation, frame, false);
    gp_XYZ axis;
    double angle = 0.0;
    QVERIFY(stepped.GetRotation(axis, angle));
    QVERIFY(std::abs(angle - 15.0 * Pi / 180.0) < 1e-9);
    QVERIFY(gp_Pnt(5, 0, 0).Transformed(stepped).Distance(gp_Pnt(5, 0, 0)) < 1e-9); // the centre stays

    _gizmo->setSteps(0.5, 0.0);
    QCOMPARE(_gizmo->snap(moved, AIS_MM_Translation, frame, false).TranslationPart().X(), 1.5);
    const gp_Pnt probe(9, 4, 1); // no angle step: turned as dragged
    QVERIFY(probe.Transformed(_gizmo->snap(turned, AIS_MM_Rotation, frame, false))
                .Distance(probe.Transformed(turned)) < 1e-12);
  }

  void draggingAHandleMovesThePartsInWholeSteps() {
    const NodeId plate = findNode(*_index, "Base plate");
    QVERIFY(plate != sc::core::NoNode);
    _viewport->setStandardView(V3d_XposYnegZpos); // no handle is seen edge-on
    _viewport->fitAll();
    settle();
    const Bnd_Box box = _scene->boundingBox({plate});
    const gp_Pnt centre((box.CornerMin().XYZ() + box.CornerMax().XYZ()) / 2.0);
    _gizmo->attach(_scene->presentationsOf({plate}), centre);
    QVERIFY(_gizmo->isShown());
    QCOMPARE(_gizmo->centre().Distance(centre), 0.0);
    settle();
    _viewport->invalidateScene();
    sc::test::dumpImage(_viewport->grabFramebuffer(), "placement_gizmo");

    // Near the tip of the X arrow (the handles are 110 px long in the view plane, past the rings),
    // then 60 px further along it on screen.
    const double arrow = _viewport->view()->Convert(int(std::lround(110 * _viewport->devicePixelRatioF())));
    const QPointF from = onScreen(centre);
    const QPointF tip = onScreen(centre.Translated(gp_Vec(0.92 * arrow, 0, 0)));
    QPointF along = tip - from;
    along /= std::hypot(along.x(), along.y());
    const QPoint grab = tip.toPoint();
    QSignalSpy started(_gizmo.get(), &PlacementGizmo::dragStarted);
    QSignalSpy released(_gizmo.get(), &PlacementGizmo::released);
    QTest::mouseMove(_viewport.get(), grab);
    settle();
    QTest::mousePress(_viewport.get(), Qt::LeftButton, Qt::NoModifier, grab);
    settle();
    for (int step = 1; step <= 6; ++step) {
      QTest::mouseMove(_viewport.get(), (QPointF(grab) + along * (10.0 * step)).toPoint());
      settle();
    }
    QTest::mouseRelease(_viewport.get(), Qt::LeftButton, Qt::NoModifier,
                        (QPointF(grab) + along * 60.0).toPoint());
    settle();

    QCOMPARE(started.count(), 1);
    QCOMPARE(released.count(), 1);
    // Near the arrow's tip the press may take the arrow or a plane handle (a move in the XZ
    // plane): either way the move is along X, in whole millimetres, and Y never changes.
    const gp_Trsf world = released.front().front().value<gp_Trsf>();
    const gp_Vec moved = world.TranslationPart();
    qInfo("dragged %.3f, %.3f, %.3f mm", moved.X(), moved.Y(), moved.Z());
    QVERIFY(moved.X() > 5.0);
    QCOMPARE(moved.X(), std::round(moved.X()));
    QCOMPARE(moved.Y(), 0.0);
    QCOMPARE(moved.Z(), std::round(moved.Z()));
    QVERIFY(!_gizmo->isDragging());
    // The plate was moved live, by the same transform.
    const gp_Trsf shown = _scene->presentationsOf({plate}).front()->LocalTransformation();
    const gp_Vec offset =
        shown.TranslationPart() - _index->node(plate).location.Transformation().TranslationPart();
    QVERIFY(offset.IsEqual(moved, 1e-9, 1e-9));
  }

  void aPatternPreviewShowsCopiesUntilCleared() {
    const NodeId plate = findNode(*_index, "Base plate");
    gp_Trsf right;
    right.SetTranslation(gp_Vec(120, 0, 0));
    gp_Trsf further;
    further.SetTranslation(gp_Vec(240, 0, 0));
    _scene->showPreview({plate}, {right, further});
    QCOMPARE(_scene->previewCount(), 2);
    _viewport->fitAll();
    _viewport->invalidateScene();
    sc::test::dumpImage(_viewport->grabFramebuffer(), "pattern_preview");
    _scene->showPreview({_index->roots().front()}, {right}); // every visible part, once
    QCOMPARE(_scene->previewCount(), static_cast<int>(_index->partInstances().size()));
    _scene->clearPreview();
    QCOMPARE(_scene->previewCount(), 0);
    _scene->showPreview({plate}, {right});
    _scene->setModel(_index); // a new model drops the preview
    QCOMPARE(_scene->previewCount(), 0);
  }

  void nothingToMoveHidesTheHandles() {
    _gizmo->attach(_scene->presentationsOf({findNode(*_index, "Base plate")}), gp_Pnt());
    QVERIFY(_gizmo->isShown());
    _gizmo->attach({}, gp_Pnt());
    QVERIFY(!_gizmo->isShown());
  }
};

int sc::test::runPlacementGizmoTests(int argc, char** argv) {
  PlacementGizmoTest test;
  return QTest::qExec(&test, argc, argv);
}

#include "test_placement_gizmo.moc"
