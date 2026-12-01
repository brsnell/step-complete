// Several viewports in one window, one per tab: the Phase 0 spike of
// docs/designs/multiple-files.md. Each tab shows its own part; switching tabs, closing a tab,
// exporting an image and moving a viewport to another window must keep every view rendering
// its own model. Also logs the memory one more viewport costs, with a shared OpenGL driver and
// with one driver per viewport.
//
// Needs a display with OpenGL; in CI this runs under Xvfb with Mesa llvmpipe.

#include "core/Memory.h"
#include "render/OcctViewport.h"

#include <AIS_Shape.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeSphere.hxx>

#include <QFile>
#include <QHBoxLayout>
#include <QImage>
#include <QMainWindow>
#include <QSignalSpy>
#include <QTabWidget>
#include <QVBoxLayout>
#include <QtTest>

#include <functional>
#include <memory>
#include <vector>

#include "RenderTestUtils.h"

using sc::OccHandle;
using sc::render::OcctViewport;

namespace {

// Share of the image's pixels where one channel clearly dominates.
double fractionWhere(const QImage& image, const std::function<bool(QRgb)>& matches) {
  if (image.isNull()) {
    return 0.0;
  }
  qint64 count = 0;
  for (int y = 0; y < image.height(); ++y) {
    for (int x = 0; x < image.width(); ++x) {
      count += matches(image.pixel(x, y)) ? 1 : 0;
    }
  }
  return double(count) / double(qint64(image.width()) * image.height());
}

double redFraction(const QImage& image) {
  return fractionWhere(image, [](QRgb c) { return qRed(c) > qGreen(c) + 50 && qRed(c) > qBlue(c) + 50; });
}

double greenFraction(const QImage& image) {
  return fractionWhere(image, [](QRgb c) { return qGreen(c) > qRed(c) + 50 && qGreen(c) > qBlue(c) + 50; });
}

OccHandle<AIS_Shape> coloredShape(const TopoDS_Shape& shape, Quantity_NameOfColor color) {
  OccHandle<AIS_Shape> presentation = new AIS_Shape(shape);
  presentation->SetColor(color);
  return presentation;
}

OccHandle<AIS_Shape> redBox() {
  return coloredShape(BRepPrimAPI_MakeBox(10.0, 10.0, 10.0).Shape(), Quantity_NOC_RED);
}

OccHandle<AIS_Shape> greenSphere() {
  return coloredShape(BRepPrimAPI_MakeSphere(6.0).Shape(), Quantity_NOC_GREEN);
}

// Makes the tab current, waits for its GL to be ready, and returns a fresh frame.
QImage showTab(QTabWidget& tabs, OcctViewport* viewport) {
  tabs.setCurrentWidget(viewport);
  QTest::qWait(50);
  return viewport->grabFramebuffer();
}

void showPart(OcctViewport* viewport, const OccHandle<AIS_Shape>& part) {
  viewport->context()->Display(part, AIS_Shaded, 0, false);
  viewport->fitAll();
  viewport->invalidateScene();
}

qint64 residentKb() {
  QFile status(QStringLiteral("/proc/self/status"));
  if (!status.open(QIODevice::ReadOnly)) {
    return -1;
  }
  for (const QByteArray& line : status.readAll().split('\n')) {
    if (line.startsWith("VmRSS:")) {
      return line.mid(6).trimmed().split(' ').value(0).toLongLong();
    }
  }
  return -1;
}

} // namespace

class MultiViewportTest : public QObject {
  Q_OBJECT

private Q_SLOTS:
  void tabsShowTheirOwnModel_data() {
    QTest::addColumn<bool>("sharedDriver");
    QTest::newRow("shared driver") << true;
    QTest::newRow("driver per viewport") << false;
  }

  void tabsShowTheirOwnModel() {
    QFETCH(bool, sharedDriver);
    const OccHandle<Graphic3d_GraphicDriver> driver =
        sharedDriver ? OcctViewport::createGraphicDriver() : OccHandle<Graphic3d_GraphicDriver>();

    QMainWindow window;
    auto* tabs = new QTabWidget(&window);
    tabs->setDocumentMode(true);
    tabs->setTabsClosable(true);
    window.setCentralWidget(tabs);
    auto* first = new OcctViewport(nullptr, driver);
    auto* second = new OcctViewport(nullptr, driver);
    tabs->addTab(first, QStringLiteral("box.step"));
    tabs->addTab(second, QStringLiteral("sphere.step"));
    window.resize(480, 360);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    // The first tab initializes as soon as the window shows; the second only once current.
    showTab(*tabs, first);
    QVERIFY2(first->isGlReady(), "first tab's viewport failed to initialize");
    showPart(first, redBox());
    QImage firstImage = first->grabFramebuffer();
    sc::test::dumpImage(firstImage, sharedDriver ? "multi_shared_first" : "multi_own_first");

    QImage secondImage = showTab(*tabs, second);
    QVERIFY2(second->isGlReady(), "second tab's viewport failed to initialize");
    showPart(second, greenSphere());
    secondImage = second->grabFramebuffer();
    sc::test::dumpImage(secondImage, sharedDriver ? "multi_shared_second" : "multi_own_second");

    qInfo("first: red %.1f%%, green %.1f%%; second: red %.1f%%, green %.1f%%", redFraction(firstImage) * 100,
          greenFraction(firstImage) * 100, redFraction(secondImage) * 100, greenFraction(secondImage) * 100);
    QVERIFY2(redFraction(firstImage) > 0.05, "the first tab does not show its box");
    QVERIFY2(greenFraction(firstImage) < 0.001, "the first tab shows the second tab's sphere");
    QVERIFY2(greenFraction(secondImage) > 0.05, "the second tab does not show its sphere");
    QVERIFY2(redFraction(secondImage) < 0.001, "the second tab shows the first tab's box");

    // Back to the first tab: its scene and camera are as they were.
    const QImage firstAgain = showTab(*tabs, first);
    QVERIFY2(sc::test::changedPixelFraction(firstImage, firstAgain) < 0.01,
             "the first tab changed while hidden");

    // Export Image of the current tab; and of a hidden one, which the app never does but
    // a later "export all tabs" might.
    const QImage exported = first->renderImage(400, 300, sc::render::ExportBackground::White);
    QVERIFY2(redFraction(exported) > 0.05, "the current tab's export lacks its box");
    const QImage hiddenExport = second->renderImage(400, 300, sc::render::ExportBackground::White);
    qInfo("export of the hidden tab: %s (green %.1f%%)", hiddenExport.isNull() ? "null" : "image",
          greenFraction(hiddenExport) * 100);

    // Close the first tab: the second keeps rendering its own model.
    tabs->removeTab(tabs->indexOf(first));
    delete first;
    const QImage afterClose = showTab(*tabs, second);
    QVERIFY2(greenFraction(afterClose) > 0.05, "the remaining tab stopped rendering after a close");

    // A tab opened after a close initializes and renders too.
    auto* third = new OcctViewport(nullptr, driver);
    tabs->addTab(third, QStringLiteral("box2.step"));
    showTab(*tabs, third);
    QVERIFY2(third->isGlReady(), "a tab opened after a close failed to initialize");
    showPart(third, redBox());
    const QImage thirdImage = third->grabFramebuffer();
    QVERIFY2(redFraction(thirdImage) > 0.05, "a tab opened after a close does not render");
    QVERIFY2(greenFraction(showTab(*tabs, second)) > 0.05, "the older tab broke when a new one opened");
  }

  // What a torn-off tab would do: the viewport moves to another top-level window, Qt recreates
  // its context, and OCCT must render the same model there (and again once it moves back).
  void viewportMovesToAnotherWindow_data() { tabsShowTheirOwnModel_data(); }

  void viewportMovesToAnotherWindow() {
    QFETCH(bool, sharedDriver);
    const OccHandle<Graphic3d_GraphicDriver> driver =
        sharedDriver ? OcctViewport::createGraphicDriver() : OccHandle<Graphic3d_GraphicDriver>();

    QMainWindow window;
    auto* tabs = new QTabWidget(&window);
    window.setCentralWidget(tabs);
    auto* stays = new OcctViewport(nullptr, driver);
    auto* moves = new OcctViewport(nullptr, driver);
    tabs->addTab(stays, QStringLiteral("box.step"));
    tabs->addTab(moves, QStringLiteral("sphere.step"));
    window.resize(480, 360);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    showTab(*tabs, stays);
    showPart(stays, redBox());
    showTab(*tabs, moves);
    showPart(moves, greenSphere());
    QVERIFY(greenFraction(moves->grabFramebuffer()) > 0.05);

    int initializations = 0;
    connect(moves, &OcctViewport::glInitialized, this, [&initializations] { ++initializations; });

    QWidget torn;
    auto* layout = new QVBoxLayout(&torn);
    layout->setContentsMargins(0, 0, 0, 0);
    tabs->removeTab(tabs->indexOf(moves));
    layout->addWidget(moves);
    torn.resize(400, 300);
    torn.show();
    QVERIFY(QTest::qWaitForWindowExposed(&torn));
    QTest::qWait(50);
    const QImage tornImage = moves->grabFramebuffer();
    sc::test::dumpImage(tornImage, sharedDriver ? "multi_shared_torn" : "multi_own_torn");
    qInfo("torn-off view: re-initialized %d time(s), green %.1f%%", initializations,
          greenFraction(tornImage) * 100);
    QVERIFY2(greenFraction(tornImage) > 0.05, "the moved viewport lost its model");
    QVERIFY2(redFraction(showTab(*tabs, stays)) > 0.05, "the tab left behind stopped rendering");

    // And back into the tab bar.
    tabs->addTab(moves, QStringLiteral("sphere.step"));
    const QImage backImage = showTab(*tabs, moves);
    QVERIFY2(greenFraction(backImage) > 0.05, "the viewport lost its model when moved back");
  }

  // Informational: what one more open viewport costs in resident memory (llvmpipe keeps GL
  // buffers in the process, so this includes them), and whether closing tabs gives it back:
  // several rounds of opening and closing six tabs must not grow without bound.
  void memoryPerViewport_data() { tabsShowTheirOwnModel_data(); }

  // Linked cameras (docs/designs/side-by-side-views.md): a view reports its camera moving once
  // the frame showing it is drawn, and does not report a camera it took from a linked view.
  void cameraChangedReportsMovesButNotFollowedCameras() {
    QMainWindow window;
    auto* central = new QWidget(&window);
    auto* layout = new QHBoxLayout(central);
    auto* first = new OcctViewport(central);
    auto* second = new OcctViewport(central);
    layout->addWidget(first);
    layout->addWidget(second);
    window.setCentralWidget(central);
    window.resize(800, 400);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QTRY_VERIFY(first->isGlReady() && second->isGlReady());
    showPart(first, redBox());
    showPart(second, greenSphere());
    QTest::qWait(100);

    QSignalSpy firstMoved(first, &OcctViewport::cameraChanged);
    QSignalSpy secondMoved(second, &OcctViewport::cameraChanged);

    // A standard view moves the camera.
    first->setStandardView(V3d_Zpos);
    QTRY_COMPARE(firstMoved.count(), 1);

    // A redraw without a move is not a change.
    first->invalidateScene();
    QTest::qWait(100);
    QCOMPARE(firstMoved.count(), 1);

    // A camera taken from a linked view is not reported back.
    second->followCamera(first->cameraState());
    QTest::qWait(100);
    QCOMPARE(secondMoved.count(), 0);
    QVERIFY(second->cameraState().approximatelyEquals(first->cameraState()));

    // A camera set on purpose (a saved view) is reported.
    sc::render::CameraState zoomedOut = first->cameraState();
    zoomedOut.scale *= 2.0;
    first->setCameraState(zoomedOut);
    QTRY_COMPARE(firstMoved.count(), 2);
    QVERIFY(!second->cameraState().approximatelyEquals(first->cameraState()));
  }

  void memoryPerViewport() {
    QFETCH(bool, sharedDriver);
    if (residentKb() < 0) {
      // (Not QSKIP: its one-argument form trips -Wpedantic with Qt 6.8 on clang.)
      QTest::qSkip("no /proc/self/status", __FILE__, __LINE__);
      return;
    }
    const OccHandle<Graphic3d_GraphicDriver> driver =
        sharedDriver ? OcctViewport::createGraphicDriver() : OccHandle<Graphic3d_GraphicDriver>();
    QMainWindow window;
    auto* tabs = new QTabWidget(&window);
    window.setCentralWidget(tabs);
    window.resize(480, 360);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    constexpr int Count = 6;
    constexpr int Rounds = 4;
    std::vector<qint64> afterClose;
    for (int round = 0; round < Rounds; ++round) {
      const qint64 before = residentKb();
      for (int i = 0; i < Count; ++i) {
        auto* viewport = new OcctViewport(nullptr, driver);
        tabs->addTab(viewport, QStringLiteral("model %1").arg(i));
        showTab(*tabs, viewport);
        QVERIFY(viewport->isGlReady());
        showPart(viewport, i % 2 == 0 ? redBox() : greenSphere());
        viewport->grabFramebuffer();
      }
      const qint64 open = residentKb();
      while (tabs->count() > 0) {
        QWidget* page = tabs->widget(0);
        tabs->removeTab(0);
        delete page;
      }
      QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
      sc::core::releaseFreedMemory();
      afterClose.push_back(residentKb());
      qInfo("%s, round %d: %d tabs +%lld KB (%lld KB each); after closing all %+lld KB",
            sharedDriver ? "shared driver" : "own driver", round + 1, Count,
            static_cast<long long>(open - before), static_cast<long long>((open - before) / Count),
            static_cast<long long>(afterClose.back() - before));
    }
    qInfo("growth from round 2 to round %d after closing: %+lld KB", Rounds,
          static_cast<long long>(afterClose.back() - afterClose[1]));
  }
};

int sc::test::runMultiViewportTests(int argc, char** argv) {
  MultiViewportTest test;
  return QTest::qExec(&test, argc, argv);
}

#include "test_multi_viewport.moc"
