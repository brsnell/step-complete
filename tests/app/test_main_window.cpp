// MainWindow wiring between the Measurements panel and the 3D witnesses. Needs an
// OpenGL-capable display (Xvfb + Mesa), like the render tests: MainWindow owns a viewport.

#include "TestModels.h"

#include "app/AssemblyTreeModel.h"
#include "app/ClashJob.h"
#include "app/ClashPanel.h"
#include "app/ComparisonJob.h"
#include "app/ComparisonPanel.h"
#include "app/CrashHandler.h"
#include "app/ExportJob.h"
#include "app/GeometryCheckJob.h"
#include "app/GeometryCheckPanel.h"
#include "app/ImportJob.h"
#include "app/MainWindow.h"
#include "app/MarkupPanel.h"
#include "app/MeasurementsPanel.h"
#include "app/ModelTab.h"
#include "app/PlacementPanel.h"
#include "app/SectionPanel.h"
#include "app/TabPane.h"
#include "app/ThicknessJob.h"
#include "app/ThicknessPanel.h"
#include "core/AssemblyEditor.h"
#include "core/Measure.h"
#include "core/StepImporter.h"
#include "core/Version.h"
#include "render/AisCompat.h"
#include "render/MarkupScene.h"
#include "render/MeasureTool.h"
#include "render/OcctViewport.h"
#include "render/PlacementGizmo.h"
#include "render/SceneManager.h"
#include "render/SectionTool.h"
#include "render/ThicknessScene.h"

#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <StlAPI_Writer.hxx>
#include <TDataStd_Name.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_ShapeTool.hxx>
#include <gp_Dir.hxx>

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QDir>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QDropEvent>
#include <QFile>
#include <QFileInfo>
#include <QGroupBox>
#include <QInputDialog>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QSlider>
#include <QSortFilterProxyModel>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QTest>
#include <QTimer>
#include <QTreeView>
#include <QTreeWidget>

#include <AIS_InteractiveContext.hxx>
#include <TopExp_Explorer.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <memory>

using sc::app::MainWindow;
using sc::app::MeasurementsPanel;
using sc::render::MeasureTool;

namespace {

QAction* menuAction(const MainWindow& window, const QString& menuTitle, const QString& text) {
  for (QAction* top : window.menuBar()->actions()) {
    if (top->menu() != nullptr && top->text() == menuTitle) {
      for (QAction* action : top->menu()->actions()) {
        if (action->text() == text) {
          return action;
        }
      }
    }
  }
  return nullptr;
}

} // namespace

class MainWindowTest : public QObject {
  Q_OBJECT

private Q_SLOTS:
  void initTestCase() {
    QStandardPaths::setTestModeEnabled(true); // keep QSettings (recent files) out of the user's profile
    // Saved views live in the (test-mode) app data folder, keyed by file content: every run writes
    // the same fixture, so start each run without the previous run's views.
    QDir(sc::app::ModelDataStore::defaultDirectory()).removeRecursively();
    auto fixture = sc::test::buildFixtureAssembly(false);
    _path = QString::fromStdString(sc::test::tempPath("main_window_fixture.step"));
    QVERIFY(sc::test::writeStep(fixture, _path.toStdString()));
    _igesPath = QString::fromStdString(sc::test::tempPath("main_window_fixture.igs"));
    QVERIFY(sc::test::writeIges(fixture, _igesPath.toStdString()));
    const TopoDS_Shape box = BRepPrimAPI_MakeBox(10.0, 20.0, 30.0).Shape();
    BRepMesh_IncrementalMesh mesher(box, 0.1);
    _stlPath = QString::fromStdString(sc::test::tempPath("main_window_box.stl"));
    QVERIFY(StlAPI_Writer().Write(box, _stlPath.toStdString().c_str()));
    // Another revision for File > Compare With: the plate alone, 2 mm thicker.
    auto revision = std::make_shared<sc::core::Document>();
    const auto shapes = XCAFDoc_DocumentTool::ShapeTool(revision->ocaf()->Main());
    const TDF_Label root = shapes->NewShape();
    TDataStd_Name::Set(root, "Fixture");
    const TDF_Label plate = shapes->AddShape(BRepPrimAPI_MakeBox(100.0, 60.0, 12.0).Shape(), false);
    TDataStd_Name::Set(plate, "Base plate");
    shapes->AddComponent(root, plate, TopLoc_Location());
    shapes->UpdateAssemblies();
    _revisionPath = QString::fromStdString(sc::test::tempPath("main_window_revision.step"));
    QVERIFY(sc::test::writeStep(revision, _revisionPath.toStdString()));
    // Two parts in the same place: an assembly whose parts cannot move apart.
    auto samePlace = std::make_shared<sc::core::Document>();
    const auto sameShapes = XCAFDoc_DocumentTool::ShapeTool(samePlace->ocaf()->Main());
    const TDF_Label sameRoot = sameShapes->NewShape();
    TDataStd_Name::Set(sameRoot, "Stack");
    const TDF_Label cube = sameShapes->AddShape(BRepPrimAPI_MakeBox(10.0, 10.0, 10.0).Shape(), false);
    TDataStd_Name::Set(cube, "Cube");
    sameShapes->AddComponent(sameRoot, cube, TopLoc_Location());
    sameShapes->AddComponent(sameRoot, cube, TopLoc_Location());
    sameShapes->UpdateAssemblies();
    _samePlacePath = QString::fromStdString(sc::test::tempPath("main_window_same_place.step"));
    QVERIFY(sc::test::writeStep(samePlace, _samePlacePath.toStdString()));
  }

  void init() {
    _window = new MainWindow();
    _window->resize(1000, 700);
    _window->show();
    QVERIFY(QTest::qWaitForWindowExposed(_window));
    auto* viewport = _window->currentTab()->viewport();
    QVERIFY(viewport != nullptr);
    QTRY_VERIFY_WITH_TIMEOUT(viewport->isGlReady(), 30000);
    _panel = _window->findChild<MeasurementsPanel*>();
    _close = menuAction(*_window, QStringLiteral("&File"), QStringLiteral("&Close"));
    _mass = menuAction(*_window, QStringLiteral("&Measure"), QStringLiteral("Mass &Properties"));
    QVERIFY(_panel != nullptr);
    QVERIFY(_close != nullptr);
    QVERIFY(_mass != nullptr);
  }

  void cleanup() {
    delete _window;
    _window = nullptr;
  }

  // Generated by /ship test coverage audit.
  // Value: protects=opening another model or closing clears the Measurements panel and every drawn witness;
  // fails_when=onImportFinished or closeModel stops clearing panel results or MeasureTool witnesses (reported
  // bug); why_new=no MainWindow test existed; seam=none; no_claim=pixels on screen (checks MeasureTool state;
  // synthetic STEP fixture, Mesa GL)
  void openingOrClosingAModelClearsMeasurements() {
    openFixture();
    _mass->trigger();
    QCOMPARE(_panel->measurements().size(), size_t(1));
    QVERIFY(_panel->isShown(0));
    QCOMPARE(tool()->witnessCount(), 1);

    MeasureTool* fixtureTool = tool();

    // Another file opens in its own tab, with no results; the fixture's stay with the fixture.
    openModel(_igesPath);
    QCOMPARE(_window->openTabCount(), 2);
    QVERIFY(_panel->measurements().empty());
    QCOMPARE(tool()->witnessCount(), 0);
    QVERIFY(tool() != fixtureTool);
    QCOMPARE(fixtureTool->witnessCount(), 1);

    // Back to the fixture (opening it again shows its tab): its result and witness are there.
    openFixture();
    QCOMPARE(_window->openTabCount(), 2);
    QCOMPARE(_panel->measurements().size(), size_t(1));
    QCOMPARE(tool()->witnessCount(), 1);

    // Closing a file takes its results with it.
    _close->trigger();
    QCOMPARE(_window->openTabCount(), 1);
    QVERIFY(_panel->measurements().empty());
    QCOMPARE(tool()->witnessCount(), 0);
    _close->trigger();
    QCOMPARE(_window->openTabCount(), 0);
    QVERIFY(!_close->isEnabled());
    QVERIFY(_panel->measurements().empty());
  }

  // Generated by /ship test coverage audit.
  // Value: protects=checked panel rows map to MeasureTool witnesses by id, the current row emphasized,
  // unchecked rows not drawn; fails_when=syncMeasurementWitnesses drops the isShown filter, mixes ids or
  // emphasizes the wrong row; why_new=panel and tool are tested apart, never wired; seam=none;
  // no_claim=rendering of emphasis (state only)
  void checkedResultsAreDrawnAndTheCurrentOneEmphasized() {
    openFixture();
    _mass->trigger();
    _mass->trigger();
    const int first = _panel->idAt(0);
    const int second = _panel->idAt(1);
    QCOMPARE(_panel->currentIndex(), 1);
    QCOMPARE(tool()->witnessCount(), 2);
    QVERIFY(tool()->hasWitness(first));
    QVERIFY(tool()->hasWitness(second));
    QVERIFY(!tool()->isEmphasized(first));
    QVERIFY(tool()->isEmphasized(second));

    _panel->setShown(1, false);
    QCOMPARE(tool()->witnessCount(), 1);
    QVERIFY(tool()->hasWitness(first));
    QVERIFY(!tool()->hasWitness(second));

    _panel->setShown(1, true);
    _panel->setShown(0, false);
    QCOMPARE(tool()->witnessCount(), 1);
    QVERIFY(tool()->hasWitness(second));
    QVERIFY(tool()->isEmphasized(second));
  }

  // Value: protects=removing a result in the window also removes its witness from the 3D view and moves
  // the emphasis to the result that becomes current; fails_when=removeSelected stops emitting displayChanged
  // or the sync keys witnesses by row instead of id; why_new=removal and drawing were tested apart;
  // seam=none; no_claim=pixels on screen (checks MeasureTool state)
  void removingAResultDropsItsWitness() {
    openFixture();
    _mass->trigger();
    _mass->trigger();
    const int first = _panel->idAt(0);
    const int second = _panel->idAt(1); // current
    _panel->removeSelected();
    QCOMPARE(_panel->measurements().size(), size_t(1));
    QCOMPARE(tool()->witnessCount(), 1);
    QVERIFY(!tool()->hasWitness(second));
    QVERIFY2(tool()->isEmphasized(first), "the remaining result became current and is emphasized");
  }

  // Value: protects=closing the Measurements panel hides every witness and reopening it restores exactly
  // the checked ones; fails_when=the sync ignores the panel's open state or the toggle is not wired;
  // why_new=new behavior (review finding: witnesses stuck on screen with the panel closed); seam=none;
  // no_claim=tabbed-behind docks (counted as open by design)
  void closingThePanelHidesWitnesses() {
    openFixture();
    _mass->trigger();
    _mass->trigger();
    _panel->setShown(0, false);
    QCOMPARE(tool()->witnessCount(), 1);
    auto* dock = qobject_cast<QDockWidget*>(_panel->parentWidget());
    QVERIFY(dock != nullptr);

    dock->toggleViewAction()->trigger(); // close, as Measure > Measurements or the dock's X does
    QVERIFY(dock->isHidden());
    QCOMPARE(tool()->witnessCount(), 0);
    QCOMPARE(_panel->measurements().size(), size_t(2)); // results are kept

    dock->toggleViewAction()->trigger(); // reopen
    QCOMPARE(tool()->witnessCount(), 1);
    QVERIFY(tool()->hasWitness(_panel->idAt(1)));
    QVERIFY(!tool()->hasWitness(_panel->idAt(0)));

    // A pick measurement finishing while the panel is closed reopens it, so its witness shows.
    const sc::core::Measurement picked = _panel->measurements().back();
    dock->toggleViewAction()->trigger();
    QVERIFY(dock->isHidden());
    Q_EMIT tool() -> measured(picked);
    QVERIFY(!dock->isHidden());
    QCOMPARE(_panel->measurements().size(), size_t(3));
    QVERIFY(tool()->hasWitness(_panel->idAt(2)));
  }

  // Value: protects=a device-pixel-ratio change (window moved to a screen with other scaling)
  // re-syncs the witnesses; fails_when=the viewport's devicePixelRatioChanged is not connected
  // to the sync; why_new=new wiring; seam=none; no_claim=detecting a real scale change (Xvfb
  // offers one scale; the detection is checked by hand on a mixed-DPI desktop)
  void scaleChangeResyncsWitnesses() {
    openFixture();
    _mass->trigger();
    QCOMPARE(tool()->witnessCount(), 1);
    auto* dock = qobject_cast<QDockWidget*>(_panel->parentWidget());
    QVERIFY(dock != nullptr);
    {
      // Close the panel without its own sync, so only the scale signal can remove the witness.
      const QSignalBlocker blocker(dock->toggleViewAction());
      dock->hide();
    }
    QVERIFY(!dock->toggleViewAction()->isChecked());
    QCOMPARE(tool()->witnessCount(), 1);

    auto* viewport = _window->currentTab()->viewport();
    Q_EMIT viewport->devicePixelRatioChanged();
    QCOMPARE(tool()->witnessCount(), 0);
  }

  void filteringTheTreeExpandsToMatchesAndNarrowsTheSelection() {
    openFixture();
    auto* filter = _window->findChild<QLineEdit*>(QStringLiteral("assemblyFilterEdit"));
    auto* tree = _window->findChild<QTreeView*>(QStringLiteral("assemblyTreeView"));
    auto* viewport = _window->currentTab()->viewport();
    QVERIFY(filter != nullptr);
    QVERIFY(tree != nullptr);
    QAbstractItemModel* model = tree->model();
    const QModelIndex fixture = model->index(0, 0);
    QCOMPARE(model->rowCount(fixture), 3); // Base plate and two pin pairs

    // Select the plate, in the tree and so in 3D.
    QModelIndex plate;
    for (int row = 0; row < model->rowCount(fixture); ++row) {
      if (model->index(row, 0, fixture).data().toString() == QStringLiteral("Base plate")) {
        plate = model->index(row, 0, fixture);
      }
    }
    QVERIFY(plate.isValid());
    tree->selectionModel()->select(plate, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    QCOMPARE(viewport->context()->NbSelected(), 1);

    // View > Find Part puts the cursor in the filter box.
    QAction* find = menuAction(*_window, QStringLiteral("&View"), QStringLiteral("Fi&nd Part..."));
    QVERIFY(find != nullptr);
    _window->activateWindow();
    find->trigger();
    QTRY_COMPARE(QApplication::focusWidget(), filter);

    // Filtering for the pins keeps both pairs, expanded to show their pins, and drops
    // the plate: its row is gone, so it is no longer selected in 3D either.
    // Typed, not set: "p" and "i" are also View shortcuts (perspective, isolate).
    QTest::keyClicks(filter, QStringLiteral("pin"));
    QCOMPARE(filter->text(), QStringLiteral("pin"));
    QCOMPARE(model->rowCount(fixture), 2);
    for (int row = 0; row < 2; ++row) {
      const QModelIndex pair = model->index(row, 0, fixture);
      QVERIFY2(tree->isExpanded(pair), qPrintable(pair.data().toString()));
      QCOMPARE(model->rowCount(pair), 2);
    }
    QCOMPARE(viewport->context()->NbSelected(), 0);

    // Clearing the filter brings every row back, collapsed to the first level.
    filter->clear();
    QCOMPARE(model->rowCount(fixture), 3);
    QVERIFY(tree->isExpanded(fixture));
    QVERIFY(!tree->isExpanded(model->index(1, 0, fixture)));

    // The filter belongs to the file: another file's tab has none, and coming back restores it.
    filter->setText(QStringLiteral("pin"));
    openModel(_igesPath);
    QVERIFY(filter->text().isEmpty());
    openFixture();
    QCOMPARE(filter->text(), QStringLiteral("pin"));
    QCOMPARE(tree->model()->rowCount(tree->model()->index(0, 0)), 2);
  }

  // File > Export Geometry: enabled with a model, and the job writes the visible parts.
  void exportGeometryWritesTheVisibleParts() {
    QAction* exportGeometry =
        menuAction(*_window, QStringLiteral("&File"), QStringLiteral("Export &Geometry..."));
    QVERIFY(exportGeometry != nullptr);
    QVERIFY(!exportGeometry->isEnabled());
    openFixture();
    QVERIFY(exportGeometry->isEnabled());

    const QString path = QString::fromStdString(sc::test::tempPath("main_window_export.stl"));
    _window->exportGeometryTo(path, sc::core::GeometryExportOptions(), false);
    QVERIFY(_window->findChild<sc::app::ExportJob*>() != nullptr);
    // Value: protects=the crash report's Activity line while an export runs and after;
    // fails_when=updateCrashActivity stops naming this job, or the line is not refreshed when it starts
    // or once it is gone (the start and finish handlers refresh it through updateActions);
    // why_new=only the import and wall thickness jobs' activity was checked; seam=none; no_claim=a real crash
    // in the job.
    QVERIFY2(sc::app::crashContextText().contains(QStringLiteral("exporting geometry")),
             qPrintable(sc::app::crashContextText()));
    QVERIFY(!exportGeometry->isEnabled()); // one export at a time
    QTRY_VERIFY_WITH_TIMEOUT(_window->findChild<sc::app::ExportJob*>() == nullptr, 60000);
    QTRY_VERIFY(!sc::app::crashContextText().contains(QStringLiteral("exporting geometry")));
    QVERIFY(exportGeometry->isEnabled());
    QVERIFY(QFileInfo(path).size() > 84 + 50); // an STL header and at least one triangle
    QVERIFY2(_window->statusBar()->currentMessage().startsWith(QStringLiteral("Exported 5 part")),
             qPrintable(_window->statusBar()->currentMessage()));
  }

  // A section plane's face pick and measuring never run together, and Esc cancels a pick.
  void sectionFacePickAndMeasuringExcludeEachOther() {
    openFixture();
    auto* section = _window->currentTab()->sectionTool();
    QAction* distance = menuAction(*_window, QStringLiteral("&Measure"), QStringLiteral("&Distance"));
    QVERIFY(section != nullptr);
    QVERIFY(distance != nullptr);

    distance->trigger();
    QVERIFY(tool()->isActive());
    section->pickFace(0); // stops measuring first
    QVERIFY(section->isPicking());
    QVERIFY(!tool()->isActive());
    QVERIFY(_window->statusBar()->currentMessage().contains(QStringLiteral("plane 1")));

    distance->trigger(); // starting a measurement cancels the pick
    QVERIFY(tool()->isActive());
    QVERIFY(!section->isPicking());

    menuAction(*_window, QStringLiteral("&Measure"), QStringLiteral("&Stop Measuring"))->trigger();
    QVERIFY(!tool()->isActive());
    section->pickFace(1);
    QVERIFY(section->isPicking());
    QAction* cancel = nullptr;
    for (QAction* action : _window->actions()) {
      if (action->shortcut() == QKeySequence(Qt::Key_Escape) && action->isEnabled()) {
        QVERIFY2(cancel == nullptr, "two enabled Esc actions would be ambiguous");
        cancel = action;
      }
    }
    QVERIFY(cancel != nullptr); // Esc is live while a plane waits for a face
    auto* viewport = _window->currentTab()->viewport();
    _window->activateWindow();
    viewport->setFocus();
    QTRY_VERIFY(QApplication::focusWidget() == viewport);
    QTest::keyClick(viewport, Qt::Key_Escape);
    QTRY_VERIFY(!section->isPicking());
    QVERIFY(!cancel->isEnabled());
  }

  // View > Saved Views (docs/designs/user-saved-views.md): a saved view brings back the camera,
  // the hidden parts and the section planes, and is still there when the file is opened again.
  void savedViewsRestoreCameraPartsAndSectionsAndPersist() {
    openFixture();
    auto* tree = _window->findChild<QTreeView*>(QStringLiteral("assemblyTreeView"));
    auto* viewport = _window->currentTab()->viewport();
    auto* section = _window->currentTab()->sectionTool();
    QAction* hide = menuAction(*_window, QStringLiteral("&View"), QStringLiteral("&Hide"));
    QAction* showAll = menuAction(*_window, QStringLiteral("&View"), QStringLiteral("Show &All"));
    QVERIFY(tree && viewport && section && hide && showAll);
    // Looked up each time: closing the file rebuilds the tree, so an old index would dangle.
    const auto plateRow = [tree] {
      QAbstractItemModel* model = tree->model();
      const QModelIndex fixture = model->index(0, 0);
      for (int row = 0; row < model->rowCount(fixture); ++row) {
        if (model->index(row, 0, fixture).data().toString() == QStringLiteral("Base plate")) {
          return model->index(row, 0, fixture);
        }
      }
      return QModelIndex();
    };
    const auto plateShown = [&plateRow] {
      const QModelIndex plate = plateRow();
      return plate.isValid() && plate.data(Qt::CheckStateRole).toInt() == Qt::Checked;
    };
    QVERIFY(plateRow().isValid());

    // Hide the plate, cut along Y and look from the side in perspective.
    tree->selectionModel()->select(plateRow(),
                                   QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    hide->trigger();
    QVERIFY(!plateShown());
    sc::render::SectionPlane cut = section->plane(1);
    cut.enabled = true;
    cut.normal = gp_Dir(0, 1, 0);
    cut.offset = 12.5;
    section->setPlane(1, cut);
    viewport->setStandardView(V3d_Xpos);
    viewport->setPerspective(true);
    const sc::render::CameraState saved = viewport->cameraState();
    QVERIFY(_window->saveCurrentViewAs(QStringLiteral("  Side cut  ")));
    QCOMPARE(_window->userViews().size(), size_t(1));
    QCOMPARE(_window->userViews().front().name, QStringLiteral("Side cut"));

    // Change all three, then restore.
    showAll->trigger();
    section->reset();
    viewport->setPerspective(false);
    viewport->setStandardView(V3d_Zpos);
    QVERIFY(plateShown());
    _window->restoreUserView(0);
    QVERIFY(!plateShown());
    QVERIFY(section->plane(1).enabled);
    QVERIFY(section->plane(1).normal.IsEqual(gp_Dir(0, 1, 0), 1e-9));
    QCOMPARE(section->plane(1).offset, 12.5);
    QVERIFY(!section->plane(0).enabled);
    const sc::render::CameraState restored = viewport->cameraState();
    QVERIFY(restored.perspective);
    QVERIFY(restored.eye.IsEqual(saved.eye, 1e-6));
    QVERIFY(restored.center.IsEqual(saved.center, 1e-6));
    QVERIFY(restored.up.IsEqual(saved.up, 1e-9));
    QVERIFY(_window->statusBar()->currentMessage().contains(QStringLiteral("Side cut")));

    // The same name replaces the view rather than adding one.
    QVERIFY(_window->saveCurrentViewAs(QStringLiteral("side CUT")));
    QCOMPARE(_window->userViews().size(), size_t(1));

    // Close and open the file again: the view is still there and still works.
    _close->trigger();
    QVERIFY(_window->userViews().empty());
    openFixture();
    QCOMPARE(_window->userViews().size(), size_t(1));
    QVERIFY(plateRow().isValid());
    QVERIFY(plateShown());
    _window->restoreUserView(0);
    QVERIFY(!plateShown());
  }

  // View > Exploded View (docs/designs/exploded-view.md): the parts move apart by the panel's
  // distance, the tools that work on the assembled model put them back, and they put it back.
  void explodedViewMovesPartsAndYieldsToOtherTools() {
    QAction* explode = menuAction(*_window, QStringLiteral("&View"), QStringLiteral("E&xploded View"));
    QAction* section = menuAction(*_window, QStringLiteral("&View"), QStringLiteral("Se&ction View"));
    QAction* distance = menuAction(*_window, QStringLiteral("&Measure"), QStringLiteral("&Distance"));
    QVERIFY(explode != nullptr);
    QVERIFY(section != nullptr);
    QVERIFY(distance != nullptr);
    QVERIFY(!explode->isEnabled()); // no model
    auto* dock = _window->findChild<QDockWidget*>(QStringLiteral("ExplodeDock"));
    QVERIFY(dock != nullptr);

    openFixture();
    auto* viewport = _window->currentTab()->viewport();
    QVERIFY(explode->isEnabled());
    // Where each displayed object is placed (the parts are connected instances).
    const auto placements = [viewport] {
      std::map<const AIS_InteractiveObject*, gp_XYZ> result;
      sc::occ::InteractiveList objects;
      viewport->context()->DisplayedObjects(objects);
      for (sc::occ::InteractiveList::Iterator it(objects); it.More(); it.Next()) {
        result[it.Value().get()] = it.Value()->LocalTransformation().TranslationPart();
      }
      return result;
    };
    const auto spread = [](const std::map<const AIS_InteractiveObject*, gp_XYZ>& from,
                           const std::map<const AIS_InteractiveObject*, gp_XYZ>& to) {
      double most = 0.0;
      for (const auto& [object, at] : from) {
        const auto it = to.find(object);
        if (it != to.end()) {
          most = std::max(most, (it->second - at).Modulus());
        }
      }
      return most;
    };
    const auto assembled = placements();
    _mass->trigger();
    QCOMPARE(tool()->witnessCount(), 1);

    explode->trigger();
    QVERIFY(_window->isExploded());
    QVERIFY(explode->isChecked());
    QVERIFY(dock->isVisible());
    QCOMPARE(tool()->witnessCount(), 0); // drawn on the assembled model: hidden
    QVERIFY(sc::app::crashContextText().contains(QStringLiteral("exploded view")));
    const double half = spread(assembled, placements());
    QVERIFY2(half > 1.0, qPrintable(QString::number(half)));
    _window->setExplodeDistance(100);
    const double full = spread(assembled, placements());
    QVERIFY2(std::abs(full - 2.0 * half) < 1e-6, qPrintable(QStringLiteral("%1 vs %2").arg(full).arg(half)));

    // Measuring collapses it; exploding stops measuring.
    distance->trigger();
    QVERIFY(tool()->isActive());
    QVERIFY(!_window->isExploded());
    QVERIFY(!explode->isChecked());
    QCOMPARE(tool()->witnessCount(), 1);
    QCOMPARE(spread(assembled, placements()), 0.0);
    explode->trigger();
    QVERIFY(_window->isExploded());
    QVERIFY(!tool()->isActive());
    QVERIFY2(_window->statusBar()->currentMessage().contains(QStringLiteral("turned off measuring")),
             qPrintable(_window->statusBar()->currentMessage())); // says what it stopped

    // The section view and the exploded view exclude each other too.
    section->trigger();
    QVERIFY(section->isChecked());
    QVERIFY(!_window->isExploded());
    explode->trigger();
    QVERIFY(_window->isExploded());
    QVERIFY(!section->isChecked());

    // Picking a face for a section plane collapses it too.
    auto* sectionTool = _window->currentTab()->sectionTool();
    QVERIFY(sectionTool != nullptr);
    sectionTool->pickFace(0);
    QVERIFY(sectionTool->isPicking());
    QVERIFY(!_window->isExploded());
    sectionTool->cancelPick();
    explode->trigger();
    QVERIFY(_window->isExploded());

    // Moving the slider while collapsed explodes; Collapse and closing put the parts back.
    explode->trigger();
    QVERIFY(!_window->isExploded());
    _window->setExplodeDistance(30);
    QVERIFY(_window->isExploded());
    QCOMPARE(_window->explodeDistance(), 30);

    // 0 % is the assembled model: it collapses (the witnesses come back), and exploding again from
    // the menu starts at the default distance rather than at 0 %.
    _window->setExplodeDistance(0);
    QVERIFY(!_window->isExploded());
    QVERIFY(!explode->isChecked());
    QCOMPARE(tool()->witnessCount(), 1);
    QCOMPARE(spread(assembled, placements()), 0.0);
    explode->trigger();
    QVERIFY(_window->isExploded());
    QCOMPARE(_window->explodeDistance(), 50);
    QVERIFY(spread(assembled, placements()) > 1.0);
    _close->trigger();
    QVERIFY(!_window->isExploded());
    QVERIFY(!explode->isEnabled());
  }

  // Generated by /ship test coverage audit.
  // Value: protects=a new model opens assembled and a single-part mesh cannot be exploded (menu, slider);
  // fails_when=onImportFinished stops calling resetExplode, keeps the old model's layout, or setExploded
  // skips its canExplode check; why_new=only Close was checked, and only on an explodable model; seam=none;
  // no_claim=other mesh formats or a multi-body STL
  void explodeResetsForANewModelAndIsOffForASinglePart() {
    QAction* explode = menuAction(*_window, QStringLiteral("&View"), QStringLiteral("E&xploded View"));
    QVERIFY(explode != nullptr);
    openFixture();
    explode->trigger();
    QVERIFY(_window->isExploded());

    // Another file, without closing first: it opens assembled, with a layout of its own.
    _window->openFileWhenReady(_stlPath);
    QTRY_VERIFY_WITH_TIMEOUT(_window->findChild<sc::app::ImportJob*>() == nullptr, 60000);
    QVERIFY(!_window->isExploded());
    QVERIFY(!explode->isChecked());
    QVERIFY(!explode->isEnabled()); // one part: nothing to move apart

    _window->setExploded(true);
    QVERIFY(!_window->isExploded());
    QVERIFY(!explode->isChecked());
    QVERIFY2(_window->statusBar()->currentMessage().contains(QStringLiteral("no parts to move apart")),
             qPrintable(_window->statusBar()->currentMessage()));
    _window->setExplodeDistance(80); // the slider does not explode it either
    QVERIFY(!_window->isExploded());

    // Regression (pre-landing review): a section face pick still waiting when another file loads
    // ends while the previous model is shown; the layout must not be computed for that model and
    // kept for the new one, which would let a single part "explode" with the old model's offsets.
    openFixture();
    auto* sectionTool = _window->currentTab()->sectionTool();
    QVERIFY(sectionTool != nullptr);
    sectionTool->pickFace(0);
    QVERIFY(sectionTool->isPicking());
    _window->openFileWhenReady(_stlPath);
    QTRY_VERIFY_WITH_TIMEOUT(_window->findChild<sc::app::ImportJob*>() == nullptr, 60000);
    QVERIFY(!sectionTool->isPicking());
    QVERIFY(!explode->isEnabled());
    _window->setExploded(true);
    QVERIFY(!_window->isExploded());
  }

  // Generated by /ship test coverage audit.
  // Value: protects=a saved view with a section plane collapses the exploded view, one without keeps it, and
  // so does a plane switched on in the Section panel; fails_when=restoreUserView or the sectionChanged hook
  // stop collapsing, or collapse unconditionally; why_new=only View > Section View was checked; seam=none;
  // no_claim=camera or hidden parts while exploded
  void sectionPlanesFromSavedViewsAndThePanelCollapseTheExplodedView() {
    openFixture();
    auto* section = _window->currentTab()->sectionTool();
    auto* sectionPanel = _window->findChild<sc::app::SectionPanel*>();
    QVERIFY(section != nullptr && sectionPanel != nullptr);
    QVERIFY(_window->saveCurrentViewAs(QStringLiteral("Explode audit plain")));
    sc::render::SectionPlane cut = section->plane(0);
    cut.enabled = true;
    section->setPlane(0, cut);
    QVERIFY(_window->saveCurrentViewAs(QStringLiteral("Explode audit cut")));
    section->reset();
    QVERIFY(!section->isActive());
    const auto viewIndex = [this](const QString& name) {
      for (size_t i = 0; i < _window->userViews().size(); ++i) {
        if (_window->userViews()[i].name == name) {
          return static_cast<int>(i);
        }
      }
      return -1;
    };
    const int plain = viewIndex(QStringLiteral("Explode audit plain"));
    const int withCut = viewIndex(QStringLiteral("Explode audit cut"));
    QVERIFY(plain >= 0 && withCut >= 0);

    _window->setExploded(true);
    _window->restoreUserView(plain); // no plane: stays exploded
    QVERIFY(_window->isExploded());
    QVERIFY(!section->isActive());
    _window->restoreUserView(withCut);
    QVERIFY(section->isActive());
    QVERIFY(!_window->isExploded());

    // A plane switched on in the Section panel.
    section->reset();
    _window->setExploded(true);
    QVERIFY(_window->isExploded());
    QCheckBox* plane1 = nullptr;
    for (QCheckBox* box : sectionPanel->findChildren<QCheckBox*>()) {
      if (box->text() == QStringLiteral("Plane 1")) {
        plane1 = box;
      }
    }
    QVERIFY(plane1 != nullptr);
    plane1->click();
    QVERIFY(section->isActive());
    QVERIFY(!_window->isExploded());
  }

  // Generated by /ship test coverage audit.
  // Value: protects=Add Note and Sketch collapse the exploded view, and exploding ends a note pick and
  // sketching; fails_when=startAddNote or setSketching stop collapsing, or setExploded stops cancelling them;
  // why_new=only measuring and the section view were checked against exploding; seam=none; no_claim=placing a
  // note by clicking
  void markupToolsAndTheExplodedViewExcludeEachOther() {
    QAction* addNote = menuAction(*_window, QStringLiteral("Mar&kup"), QStringLiteral("Add &Note"));
    QAction* sketch = menuAction(*_window, QStringLiteral("Mar&kup"), QStringLiteral("&Sketch"));
    QVERIFY(addNote != nullptr && sketch != nullptr);
    openFixture();
    auto* markup = _window->currentTab()->markupScene();

    _window->setExploded(true);
    addNote->trigger();
    QVERIFY(markup->isPickingNote());
    QVERIFY(!_window->isExploded());
    _window->setExploded(true);
    QVERIFY(_window->isExploded());
    QVERIFY(!markup->isPickingNote());

    sketch->trigger();
    QVERIFY(markup->isSketching());
    QVERIFY(!_window->isExploded());
    _window->setExploded(true);
    QVERIFY(_window->isExploded());
    QVERIFY(!markup->isSketching());
    QVERIFY(!sketch->isChecked());
  }

  // Generated by /ship test coverage audit.
  // Value: protects=wall thickness and Compare With collapse the exploded view, and exploding stops them;
  // fails_when=showWallThickness or startComparison stop collapsing, or setExploded stops ending a running
  // job; why_new=the coloring views were only checked against measuring; seam=none; no_claim=a finished
  // thickness or comparison view
  void coloringViewsAndTheExplodedViewExcludeEachOther() {
    QAction* thickness = menuAction(*_window, QStringLiteral("&Measure"), QStringLiteral("Wall &Thickness"));
    QVERIFY(thickness != nullptr);
    openFixture();

    _window->setExploded(true);
    thickness->trigger();
    QVERIFY(_window->isMeasuringThickness());
    QVERIFY(!_window->isExploded());
    _window->setExploded(true);
    QVERIFY(_window->isExploded());
    QVERIFY(!_window->isMeasuringThickness());
    QVERIFY(!thickness->isChecked());
    QTRY_VERIFY(_window->findChild<sc::app::ThicknessJob*>() == nullptr);

    _window->compareWith(_revisionPath);
    QVERIFY(_window->isComparing());
    QVERIFY(!_window->isExploded());
    _window->setExploded(true);
    QVERIFY(_window->isExploded());
    QVERIFY(!_window->isComparing());
    QVERIFY(!_window->isComparisonShown());
    QTRY_VERIFY(_window->findChild<sc::app::ComparisonJob*>() == nullptr);
  }

  // Generated by /ship test coverage audit.
  // Value: protects=showing a clash collapses the exploded view (its witness is where the assembled parts
  // are) and exploding removes the clash highlight; fails_when=showHighlight stops collapsing, or setExploded
  // stops clearing the clash highlight; why_new=no test combined clashes with exploding; seam=none;
  // no_claim=geometry check issues (same showHighlight path, not run here)
  void showingAClashCollapsesTheExplodedView() {
    openFixture();
    auto* panel = _window->findChild<sc::app::ClashPanel*>();
    auto* viewport = _window->currentTab()->viewport();
    QVERIFY(panel != nullptr && viewport != nullptr);
    sc::core::ClashOptions options;
    options.touching = true;
    _window->checkClashesWith(options);
    QTRY_VERIFY_WITH_TIMEOUT(!_window->isCheckingClashes(), 60000);
    QCOMPARE(panel->rowCount(), 4);
    const auto displayed = [viewport] {
      sc::occ::InteractiveList objects;
      viewport->context()->DisplayedObjects(objects);
      return static_cast<int>(objects.Size());
    };
    const int plain = displayed();

    _window->setExploded(true);
    panel->setCurrentIndex(0);
    QVERIFY(!_window->isExploded());
    QCOMPARE(displayed(), plain + 1); // the red witness
    _window->setExploded(true);
    QVERIFY(_window->isExploded());
    QCOMPARE(displayed(), plain);
  }

  // An assembly whose parts all share their assembly's center has nothing to move apart: the first
  // try says so once, then the menu item and the slider are off (no message on every slider step).
  void explodingAModelThatCannotSaysSoOnce() {
    QAction* explode = menuAction(*_window, QStringLiteral("&View"), QStringLiteral("E&xploded View"));
    auto* slider = _window->findChild<QSlider*>(QStringLiteral("explodeDistance"));
    QVERIFY(explode != nullptr);
    QVERIFY(slider != nullptr);
    _window->openFileWhenReady(_samePlacePath);
    QTRY_VERIFY_WITH_TIMEOUT(_window->findChild<sc::app::ImportJob*>() == nullptr, 60000);
    QVERIFY(explode->isEnabled()); // two parts: worth a try
    QVERIFY(slider->isEnabled());

    explode->trigger();
    QVERIFY(!_window->isExploded());
    QVERIFY(_window->statusBar()->currentMessage().contains(QStringLiteral("no parts to move apart")));
    QVERIFY(!explode->isEnabled());
    QVERIFY(!slider->isEnabled());
    _window->statusBar()->clearMessage();
    _window->setExplodeDistance(80);
    QVERIFY(!_window->isExploded());
    QVERIFY(_window->statusBar()->currentMessage().isEmpty());

    // Another model starts afresh.
    openFixture();
    QVERIFY(explode->isEnabled());
    QVERIFY(slider->isEnabled());
  }

  // Several open files (docs/designs/multiple-files.md): each file's section planes, exploded
  // view, measure mode, display style and panel options stay with its tab, and the panels and
  // menu follow the tab shown.
  void tabsKeepEachFilesState() {
    auto* tabs = _window->findChild<QTabWidget*>(QStringLiteral("modelTabs"));
    QAction* section = menuAction(*_window, QStringLiteral("&View"), QStringLiteral("Se&ction View"));
    QAction* explode = menuAction(*_window, QStringLiteral("&View"), QStringLiteral("E&xploded View"));
    QAction* wireframe = menuAction(*_window, QStringLiteral("&View"), QStringLiteral("&Wireframe"));
    QAction* shaded = menuAction(*_window, QStringLiteral("&View"), QStringLiteral("S&haded"));
    QAction* distance = menuAction(*_window, QStringLiteral("&Measure"), QStringLiteral("&Distance"));
    auto* slider = _window->findChild<QSlider*>(QStringLiteral("explodeDistance"));
    auto* unchanged = _window->findChild<QCheckBox*>(QStringLiteral("comparisonShowUnchanged"));
    QVERIFY(tabs && section && explode && wireframe && shaded && distance && slider && unchanged);

    // The fixture: exploded at 80 %, wireframe, "Show unchanged" on.
    openFixture();
    sc::app::ModelTab* fixture = _window->currentTab();
    QCOMPARE(tabs->count(), 1);
    QCOMPARE(tabs->tabText(0), QFileInfo(_path).fileName());
    QCOMPARE(QDir::fromNativeSeparators(tabs->tabToolTip(0)), QFileInfo(_path).absoluteFilePath());
    _window->setExplodeDistance(80);
    QVERIFY(_window->isExploded());
    wireframe->trigger();
    unchanged->setChecked(true);

    // Another file: assembled. It starts in the style chosen last, then gets its own; it is cut
    // and measures Distance.
    openModel(_samePlacePath);
    sc::app::ModelTab* other = _window->currentTab();
    QVERIFY(other != fixture);
    QCOMPARE(tabs->count(), 2);
    QCOMPARE(tabs->currentWidget(), static_cast<QWidget*>(other));
    QVERIFY(_window->windowTitle().startsWith(QFileInfo(_samePlacePath).fileName()));
    QVERIFY(!explode->isChecked());
    QVERIFY(!_window->isExploded());
    QCOMPARE(_window->explodeDistance(), 50);
    QVERIFY(!unchanged->isChecked());
    QVERIFY(wireframe->isChecked());
    shaded->trigger();
    QVERIFY(!section->isChecked());
    section->trigger();
    QVERIFY(other->sectionTool()->isActive());
    distance->trigger();
    QVERIFY(other->measureTool()->isActive());
    // The fixture keeps its exploded parts while hidden.
    QVERIFY(fixture->isExploded());
    QVERIFY(!fixture->sectionTool()->isActive());

    // Back to the fixture by its tab.
    tabs->setCurrentWidget(fixture);
    QCOMPARE(_window->currentTab(), fixture);
    QVERIFY(_window->windowTitle().startsWith(QFileInfo(_path).fileName()));
    QVERIFY(!section->isChecked());
    QVERIFY(explode->isChecked());
    QVERIFY(_window->isExploded());
    QCOMPARE(_window->explodeDistance(), 80);
    QCOMPARE(slider->value(), 80);
    QVERIFY(wireframe->isChecked());
    QVERIFY(unchanged->isChecked());
    QVERIFY(!distance->isChecked()); // the other file measures, not this one
    QVERIFY(other->measureTool()->isActive());
    QVERIFY(other->sectionTool()->isActive());

    // And to the other file with View > Next File: cut, measuring, shaded.
    QAction* next = menuAction(*_window, QStringLiteral("&View"), QStringLiteral("Ne&xt File"));
    QVERIFY(next != nullptr && next->isEnabled());
    next->trigger();
    QCOMPARE(_window->currentTab(), other);
    QVERIFY(section->isChecked());
    QVERIFY(distance->isChecked());
    QVERIFY(shaded->isChecked());
    QVERIFY(!explode->isChecked());
    QCOMPARE(_window->explodeDistance(), 50);
  }

  // Checks per file (docs/designs/multiple-files.md, Phase 4): a check keeps running while
  // another file's tab is shown, its result stays with its file, and the panels show only the
  // shown file's checks.
  void checksRunPerTabAndKeepTheirResults() {
    auto* clashes = _window->findChild<sc::app::ClashPanel*>();
    auto* geometry = _window->findChild<sc::app::GeometryCheckPanel*>();
    auto* thicknessPanel = _window->findChild<sc::app::ThicknessPanel*>();
    auto* tabs = _window->findChild<QTabWidget*>(QStringLiteral("modelTabs"));
    QAction* thickness = menuAction(*_window, QStringLiteral("&Measure"), QStringLiteral("Wall &Thickness"));
    QVERIFY(clashes && geometry && thicknessPanel && tabs && thickness);

    openFixture();
    sc::app::ModelTab* fixture = _window->currentTab();
    openModel(_igesPath);
    sc::app::ModelTab* other = _window->currentTab();

    // On the fixture: check its geometry and clashes and measure its wall thickness, then show
    // the other file at once (switching is immediate), so all three finish in the background.
    tabs->setCurrentWidget(fixture);
    _window->checkGeometry();
    sc::core::ClashOptions options;
    options.touching = true;
    _window->checkClashesWith(options);
    thickness->trigger();
    QVERIFY(_window->isCheckingGeometry() && _window->isCheckingClashes() && _window->isMeasuringThickness());
    tabs->setCurrentWidget(other);

    // The other file shows none of the fixture's checks, running or done.
    QCOMPARE(_window->currentTab(), other);
    QVERIFY(!_window->isCheckingGeometry() && !_window->isCheckingClashes() &&
            !_window->isMeasuringThickness());
    QVERIFY(!clashes->isRunning());
    QVERIFY(!geometry->isRunning());
    QVERIFY(!thickness->isChecked());
    QVERIFY(fixture->isChecking());
    QTRY_VERIFY_WITH_TIMEOUT(!fixture->isChecking(), 120000);
    QCOMPARE(clashes->rowCount(), 0);
    QCOMPARE(geometry->rowCount(), 0);
    QVERIFY(!thickness->isChecked());
    QVERIFY(!_window->isThicknessShown());
    // Each finished check said so in the status bar, naming the file it is about.
    QVERIFY2(_window->statusBar()->currentMessage().startsWith(QFileInfo(_path).fileName() + ": "),
             qPrintable(_window->statusBar()->currentMessage()));
    // The results went to the fixture: its parts are colored while hidden.
    QVERIFY(fixture->checks().clashResult.has_value());
    QVERIFY(fixture->checks().geometryResult.has_value());
    QVERIFY(fixture->thicknessScene()->isShown());
    QVERIFY(!other->thicknessScene()->isShown());

    // Back to the fixture: every result is in its panel.
    tabs->setCurrentWidget(fixture);
    QVERIFY(clashes->rowCount() > 0);
    QCOMPARE(clashes->rowCount(), int(fixture->checks().clashResult->clashes.size()));
    const int problems = int(fixture->checks().geometryResult->issues.size());
    QCOMPARE(geometry->rowCount(), problems);
    QVERIFY(thickness->isChecked());
    QVERIFY(_window->isThicknessShown());
    const QString thicknessSummary = thicknessPanel->summary();
    QVERIFY(thicknessSummary.startsWith(QStringLiteral("Wall thickness")));

    // The rows chosen come back too, and another tab shows its own idle panels.
    clashes->setCurrentIndex(clashes->rowCount() - 1);
    tabs->setCurrentWidget(other);
    QCOMPARE(clashes->rowCount(), 0);
    QVERIFY(thicknessPanel->summary() != thicknessSummary); // its idle hint, not the fixture's result
    tabs->setCurrentWidget(fixture);
    QCOMPARE(clashes->currentIndex(), clashes->rowCount() - 1);
    QCOMPARE(thicknessPanel->summary(), thicknessSummary);

    // Closing the other file leaves the fixture's results alone.
    tabs->setCurrentWidget(other);
    _close->trigger();
    QCOMPARE(_window->currentTab(), fixture);
    QVERIFY(clashes->rowCount() > 0);
    QVERIFY(_window->isThicknessShown());
  }

  // The tab menu (right click on a tab): Close Others, Close Tabs to the Right and Copy Path act
  // on the tab clicked, not the current one.
  void tabMenuClosesOthersAndCopiesThePath() {
    auto* tabs = _window->findChild<QTabWidget*>(QStringLiteral("modelTabs"));
    QVERIFY(tabs != nullptr);
    openFixture();
    openModel(_igesPath);
    openModel(_stlPath);
    QCOMPARE(tabs->count(), 3);

    // The menu of the middle tab: every item, Close Tabs to the Right enabled.
    QStringList items;
    QVERIFY(chooseFromTabMenu(tabs, 1, QString(), &items));
    QCOMPARE(items.size(), 6);
    QVERIFY(items.contains(QStringLiteral("Close Tabs to the &Right")));
    QVERIFY(items.contains(QStringLiteral("&Move to Other Pane")));

    // Copy Path copies the clicked tab's file, wherever the current tab is.
    QVERIFY(chooseFromTabMenu(tabs, 1, QStringLiteral("Copy &Path")));
    QCOMPARE(QApplication::clipboard()->text(),
             QDir::toNativeSeparators(QFileInfo(_igesPath).absoluteFilePath()));
    QCOMPARE(tabs->currentIndex(), 2);

    // Close Tabs to the Right of the first tab: the current (last) one goes, the first is shown.
    QVERIFY(chooseFromTabMenu(tabs, 0, QStringLiteral("Close Tabs to the &Right")));
    QCOMPARE(tabs->count(), 1);
    QCOMPARE(QFileInfo(_window->currentTab()->path()).fileName(), QFileInfo(_path).fileName());

    // Close Others keeps only the tab clicked.
    openModel(_igesPath);
    openModel(_stlPath);
    QVERIFY(chooseFromTabMenu(tabs, 1, QStringLiteral("Close &Others")));
    QCOMPARE(tabs->count(), 1);
    QCOMPARE(QFileInfo(_window->currentTab()->path()).fileName(), QFileInfo(_igesPath).fileName());

    // With one tab, only Close and the path items are enabled; Close empties the window.
    QStringList enabled;
    QVERIFY(chooseFromTabMenu(tabs, 0, QString(), nullptr, &enabled));
    QVERIFY(!enabled.contains(QStringLiteral("Close &Others")));
    QVERIFY(!enabled.contains(QStringLiteral("Close Tabs to the &Right")));
    QVERIFY(!enabled.contains(QStringLiteral("&Move to Other Pane")));
    QVERIFY(chooseFromTabMenu(tabs, 0, QStringLiteral("&Close")));
    QCOMPARE(tabs->count(), 0);
  }

  // Opening, queuing and closing tabs (docs/designs/multiple-files.md).
  void tabsOpenInTurnAndCloseToTheirNeighbor() {
    auto* tabs = _window->findChild<QTabWidget*>(QStringLiteral("modelTabs"));
    QAction* closeAll = menuAction(*_window, QStringLiteral("&File"), QStringLiteral("Close A&ll"));
    QAction* previous = menuAction(*_window, QStringLiteral("&View"), QStringLiteral("Pre&vious File"));
    QVERIFY(tabs && closeAll && previous);
    QVERIFY(!closeAll->isEnabled());
    QCOMPARE(_window->currentTab()->objectName(), QStringLiteral("emptyModelTab"));

    // Three files asked for at once (a drop, several command-line files): one import at a time,
    // each in its own tab, in order; asking twice for one file opens it once.
    _window->openFileWhenReady(_path);
    _window->openFileWhenReady(_igesPath);
    _window->openFileWhenReady(_path);
    _window->openFileWhenReady(_stlPath);
    QTRY_COMPARE_WITH_TIMEOUT(tabs->count(), 3, 120000);
    QTRY_VERIFY_WITH_TIMEOUT(_window->findChild<sc::app::ImportJob*>() == nullptr, 60000);
    QCOMPARE(tabs->tabText(0), QFileInfo(_path).fileName());
    QCOMPARE(tabs->tabText(1), QFileInfo(_igesPath).fileName());
    QCOMPARE(tabs->tabText(2), QFileInfo(_stlPath).fileName());
    QCOMPARE(tabs->currentIndex(), 2);
    QVERIFY(closeAll->isEnabled());

    // Previous File wraps around from the first tab to the last.
    tabs->setCurrentIndex(0);
    previous->trigger();
    QCOMPARE(tabs->currentIndex(), 2);

    // Closing the current tab shows its right neighbor, else its left one.
    tabs->setCurrentIndex(1);
    auto* first = qobject_cast<sc::app::ModelTab*>(tabs->widget(0));
    auto* last = qobject_cast<sc::app::ModelTab*>(tabs->widget(2));
    _close->trigger();
    QCOMPARE(tabs->count(), 2);
    QCOMPARE(_window->currentTab(), last);
    _close->trigger();
    QCOMPARE(_window->currentTab(), first);
    QCOMPARE(_window->openTabCount(), 1);

    // A middle click on a tab closes it, even when it is not the current one.
    openModel(_stlPath);
    QCOMPARE(tabs->count(), 2);
    QTest::mouseClick(tabs->tabBar(), Qt::MiddleButton, Qt::NoModifier, tabs->tabBar()->tabRect(0).center());
    QCOMPARE(tabs->count(), 1);
    QCOMPARE(QFileInfo(_window->currentTab()->path()).fileName(), QFileInfo(_stlPath).fileName());

    // Closing a tab while its check runs stops the check (and does not crash).
    openFixture();
    _window->checkGeometry();
    QVERIFY(_window->isCheckingGeometry());
    closeAll->trigger();
    QVERIFY(!_window->isCheckingGeometry());
    QCOMPARE(tabs->count(), 0);
    QCOMPARE(_window->currentTab()->objectName(), QStringLiteral("emptyModelTab"));
    QVERIFY(!closeAll->isEnabled());
    QVERIFY(!_close->isEnabled());
    QCOMPARE(_window->windowTitle(), QString::fromUtf8(sc::core::AppName));
  }

  // Side-by-side views (docs/designs/side-by-side-views.md): two files on screen, the docks and
  // menus follow the pane last pressed in, and each file keeps its own tools.
  void splitMovesTheCurrentFileAcrossAndTheDocksFollowTheActivePane() {
    auto* tabsA = _window->findChild<QTabWidget*>(QStringLiteral("modelTabs"));
    QAction* splitRight = menuAction(*_window, QStringLiteral("&View"), QStringLiteral("Split Ri&ght"));
    QAction* otherPane = menuAction(*_window, QStringLiteral("&View"), QStringLiteral("Oth&er Pane"));
    QAction* next = menuAction(*_window, QStringLiteral("&View"), QStringLiteral("Ne&xt File"));
    QAction* section = menuAction(*_window, QStringLiteral("&View"), QStringLiteral("Se&ction View"));
    QAction* distance = menuAction(*_window, QStringLiteral("&Measure"), QStringLiteral("&Distance"));
    QVERIFY(tabsA && splitRight && otherPane && next && section && distance);
    QVERIFY(!splitRight->isEnabled()); // nothing open
    QCOMPARE(splitRight->shortcut(), QKeySequence(Qt::CTRL | Qt::Key_Backslash));

    openFixture();
    sc::app::ModelTab* fixture = _window->currentTab();
    openModel(_samePlacePath);
    sc::app::ModelTab* other = _window->currentTab();
    QVERIFY(splitRight->isEnabled());
    QVERIFY(!otherPane->isEnabled());

    // Split Right: the current file moves to the new pane on the right, which is active.
    splitRight->trigger();
    QVERIFY(_window->isSplit());
    auto* tabsB = _window->findChild<QTabWidget*>(QStringLiteral("modelTabs2"));
    QVERIFY(tabsB != nullptr);
    QCOMPARE(tabsA->count(), 1);
    QCOMPARE(tabsB->count(), 1);
    QCOMPARE(tabsA->currentWidget(), static_cast<QWidget*>(fixture));
    QCOMPARE(tabsB->currentWidget(), static_cast<QWidget*>(other));
    QCOMPARE(_window->currentTab(), other);
    QCOMPARE(_window->activePane()->objectName(), QStringLiteral("paneB"));
    QVERIFY(_window->windowTitle().startsWith(QFileInfo(_samePlacePath).fileName()));
    QTRY_VERIFY(fixture->viewport()->isVisible() && other->viewport()->isVisible());
    QVERIFY(fixture->viewport()->mapTo(_window, QPoint()).x() <
            other->viewport()->mapTo(_window, QPoint()).x());
    QVERIFY(_window->findChild<QWidget*>(QStringLiteral("paneB"))
                ->findChild<QWidget*>(QStringLiteral("activePaneAccent"))
                ->isVisible());
    QVERIFY(!_window->findChild<QWidget*>(QStringLiteral("paneA"))
                 ->findChild<QWidget*>(QStringLiteral("activePaneAccent"))
                 ->isVisible());
    QVERIFY(!splitRight->isEnabled());
    QVERIFY(otherPane->isEnabled());
    QVERIFY(!next->isEnabled()); // one file in this pane

    // The right file measures; a press in the left view makes the left file current first, so
    // the menus show its state, and the right file keeps measuring.
    distance->trigger();
    QVERIFY(other->measureTool()->isActive());
    const QPoint centre = fixture->viewport()->rect().center();
    QTest::mousePress(fixture->viewport(), Qt::MiddleButton, Qt::NoModifier, centre);
    QTest::mouseRelease(fixture->viewport(), Qt::MiddleButton, Qt::NoModifier, centre);
    QCOMPARE(_window->currentTab(), fixture);
    QCOMPARE(_window->activePane()->objectName(), QStringLiteral("paneA"));
    QVERIFY(_window->windowTitle().startsWith(QFileInfo(_path).fileName()));
    QVERIFY(!distance->isChecked());
    QVERIFY(other->measureTool()->isActive());
    section->trigger();
    QVERIFY(fixture->sectionTool()->isActive());

    // Other Pane (F6) goes back: measuring, not cut.
    otherPane->trigger();
    QCOMPARE(_window->currentTab(), other);
    QVERIFY(distance->isChecked());
    QVERIFY(!section->isChecked());
    QVERIFY(fixture->sectionTool()->isActive());

    // Opening adds to the active pane; a file already open shows its pane.
    openModel(_stlPath);
    QCOMPARE(tabsB->count(), 2);
    QVERIFY(next->isEnabled());
    next->trigger(); // cycles this pane's files only
    QCOMPARE(_window->currentTab(), other);
    _window->openFileWhenReady(_path);
    QCOMPARE(_window->currentTab(), fixture);
    QCOMPARE(_window->activePane()->objectName(), QStringLiteral("paneA"));

    // Closing the last file of a pane unsplits: the other pane's files fill the area.
    _close->trigger();
    QVERIFY(!_window->isSplit());
    QCOMPARE(tabsA->count(), 2);
    QCOMPARE(_window->openTabCount(), 2);
    QCOMPARE(_window->currentTab(), other);
    QTRY_VERIFY(_window->findChild<QTabWidget*>(QStringLiteral("modelTabs2")) == nullptr);
    QVERIFY(splitRight->isEnabled());
  }

  // Link Cameras: while split, the two shown views share one camera; a file newly shown in a
  // pane takes the camera of the view it is linked to; Unsplit turns it off.
  void linkedCamerasFollowEachOther() {
    QAction* splitRight = menuAction(*_window, QStringLiteral("&View"), QStringLiteral("Split Ri&ght"));
    QAction* unsplit = menuAction(*_window, QStringLiteral("&View"), QStringLiteral("&Unsplit"));
    QAction* link = menuAction(*_window, QStringLiteral("&View"), QStringLiteral("Lin&k Cameras"));
    QVERIFY(splitRight && unsplit && link);
    QCOMPARE(link->shortcut(), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_L));
    QVERIFY(!link->isEnabled());

    openFixture();
    sc::app::ModelTab* fixture = _window->currentTab();
    openModel(_samePlacePath);
    sc::app::ModelTab* other = _window->currentTab();
    splitRight->trigger();
    QVERIFY(link->isEnabled());
    QTRY_VERIFY(fixture->viewport()->isGlReady() && other->viewport()->isGlReady());
    fixture->viewport()->setStandardView(V3d_Xpos);
    QTest::qWait(100);
    const auto sameCamera = [](sc::app::ModelTab* a, sc::app::ModelTab* b) {
      return a->viewport()->cameraState().approximatelyEquals(b->viewport()->cameraState());
    };
    QVERIFY(!sameCamera(fixture, other));

    // Linking: the view that is not active (the fixture's, on the left) takes the active one's camera.
    link->trigger();
    QVERIFY(_window->areCamerasLinked());
    QVERIFY(sameCamera(fixture, other));
    const sc::render::CameraState linked = other->viewport()->cameraState();

    // A move in either view moves the other: a standard view on the right, a fit on the left.
    other->viewport()->setStandardView(V3d_Zpos);
    QTRY_VERIFY(sameCamera(fixture, other));
    QVERIFY(!fixture->viewport()->cameraState().approximatelyEquals(linked));
    sc::render::CameraState zoomed = fixture->viewport()->cameraState();
    zoomed.scale /= 3.0;
    fixture->viewport()->setCameraState(zoomed); // as a saved view does
    QTRY_VERIFY(other->viewport()->cameraState().approximatelyEquals(zoomed));

    // A file opened on the right takes the left view's camera instead of its own fit.
    openModel(_stlPath);
    sc::app::ModelTab* third = _window->currentTab();
    QVERIFY(third != other);
    QTRY_VERIFY(third->viewport()->isGlReady());
    QTest::qWait(100);
    QVERIFY(sameCamera(third, fixture));
    QVERIFY(_window->areCamerasLinked());
    third->viewport()->setStandardView(V3d_Ypos);
    QTRY_VERIFY(sameCamera(fixture, third));
    QVERIFY(!sameCamera(fixture, other)); // hidden behind its tab: no longer linked

    // Unlinked, each view keeps its own camera.
    link->trigger();
    QVERIFY(!_window->areCamerasLinked());
    const sc::render::CameraState left = fixture->viewport()->cameraState();
    third->viewport()->setStandardView(V3d_Zneg);
    QTest::qWait(100);
    QVERIFY(fixture->viewport()->cameraState().approximatelyEquals(left));

    // Unsplit turns it off.
    link->trigger();
    QVERIFY(_window->areCamerasLinked());
    unsplit->trigger();
    QVERIFY(!link->isChecked());
    QVERIFY(!link->isEnabled());
    QVERIFY(!_window->areCamerasLinked());
  }

  // Splitting with one file opens an empty pane for the next file; moving and unsplitting keep
  // every file, and closing everything leaves one pane.
  void splitWithOneFileMoveAndUnsplit() {
    auto* tabsA = _window->findChild<QTabWidget*>(QStringLiteral("modelTabs"));
    QAction* splitDown = menuAction(*_window, QStringLiteral("&View"), QStringLiteral("Split &Down"));
    QAction* splitRight = menuAction(*_window, QStringLiteral("&View"), QStringLiteral("Split Ri&ght"));
    QAction* unsplit = menuAction(*_window, QStringLiteral("&View"), QStringLiteral("&Unsplit"));
    QAction* move = menuAction(*_window, QStringLiteral("&View"), QStringLiteral("&Move to Other Pane"));
    QAction* closeAll = menuAction(*_window, QStringLiteral("&File"), QStringLiteral("Close A&ll"));
    QVERIFY(tabsA && splitDown && splitRight && unsplit && move && closeAll);
    QVERIFY(!unsplit->isEnabled());

    openFixture();
    sc::app::ModelTab* fixture = _window->currentTab();
    QVERIFY(!move->isEnabled()); // its pane would be left empty

    // Split Down with one file: an empty, active pane below it; no file is current.
    splitDown->trigger();
    QVERIFY(_window->isSplit());
    QCOMPARE(_window->activePane()->objectName(), QStringLiteral("paneB"));
    QCOMPARE(_window->currentTab()->objectName(), QStringLiteral("emptyModelTab"));
    QTRY_VERIFY(fixture->viewport()->isVisible()); // still shown above
    auto* hint = _window->findChild<QWidget*>(QStringLiteral("paneB"))
                     ->findChild<QWidget*>(QStringLiteral("emptyPaneHint"));
    QVERIFY(hint != nullptr && hint->isVisible());
    QVERIFY(unsplit->isEnabled());
    QCOMPARE(unsplit->shortcut(), QKeySequence(Qt::CTRL | Qt::Key_Backslash));
    QVERIFY(splitRight->shortcut().isEmpty());

    // The next file opens in the empty pane, below.
    openModel(_samePlacePath);
    sc::app::ModelTab* other = _window->currentTab();
    auto* tabsB = _window->findChild<QTabWidget*>(QStringLiteral("modelTabs2"));
    QVERIFY(tabsB != nullptr);
    QCOMPARE(tabsB->currentWidget(), static_cast<QWidget*>(other));
    QVERIFY(!hint->isVisible());
    QVERIFY(fixture->viewport()->mapTo(_window, QPoint()).y() <
            other->viewport()->mapTo(_window, QPoint()).y());

    // A press on the other pane's tab bar makes that pane active too.
    QTest::mousePress(tabsA->tabBar(), Qt::LeftButton, Qt::NoModifier, tabsA->tabBar()->tabRect(0).center());
    QTest::mouseRelease(tabsA->tabBar(), Qt::LeftButton, Qt::NoModifier,
                        tabsA->tabBar()->tabRect(0).center());
    QCOMPARE(_window->currentTab(), fixture);

    // Moving the top pane's only file down leaves it empty: one pane, both files, the moved one
    // current.
    QVERIFY(chooseFromTabMenu(tabsA, 0, QStringLiteral("&Move to Other Pane")));
    QVERIFY(!_window->isSplit());
    QCOMPARE(tabsA->count(), 2);
    QCOMPARE(_window->currentTab(), fixture);

    // Move to Other Pane with one pane splits it; Unsplit puts the active pane's files first.
    move->trigger();
    QVERIFY(_window->isSplit());
    QCOMPARE(_window->currentTab(), fixture);
    QCOMPARE(_window->activePane()->objectName(), QStringLiteral("paneB"));
    unsplit->trigger();
    QVERIFY(!_window->isSplit());
    QCOMPARE(tabsA->count(), 2);
    QCOMPARE(tabsA->widget(0), static_cast<QWidget*>(fixture));
    QCOMPARE(tabsA->widget(1), static_cast<QWidget*>(other));
    QCOMPARE(_window->currentTab(), fixture);

    // Close All while split: the empty page, one pane.
    splitRight->trigger();
    QVERIFY(_window->isSplit());
    closeAll->trigger();
    QVERIFY(!_window->isSplit());
    QCOMPARE(_window->openTabCount(), 0);
    QCOMPARE(_window->currentTab()->objectName(), QStringLiteral("emptyModelTab"));
    QVERIFY(!splitRight->isEnabled());
  }

  // Crash reports (docs/designs/crash-reporting.md): the context a report would contain follows
  // the app, including while a background job runs, and never names the file.
  void crashContextFollowsTheApp() {
    _window->openFileWhenReady(_path);
    QVERIFY(_window->findChild<sc::app::ImportJob*>() != nullptr);
    QVERIFY2(sc::app::crashContextText().contains(QStringLiteral("Activity: importing")),
             qPrintable(sc::app::crashContextText()));
    QTRY_VERIFY_WITH_TIMEOUT(_window->findChild<sc::app::ImportJob*>() == nullptr, 60000);
    QTRY_VERIFY_WITH_TIMEOUT(sc::app::crashContextText().contains(QStringLiteral("Activity: viewing")), 5000);
    const QString context = sc::app::crashContextText();
    QVERIFY2(context.contains(QStringLiteral("Model: STEP, ")), qPrintable(context));
    QVERIFY2(context.contains(QStringLiteral("5 part instances")), qPrintable(context));
    QVERIFY(!context.contains(QFileInfo(_path).fileName()));
    _close->trigger();
    QVERIFY(sc::app::crashContextText().contains(QStringLiteral("Model: none")));
  }

  // Markup (docs/designs/markup.md): a note placed by clicking a face, a stroke, hidden with their
  // part, kept with the model across a reopen, exported, deleted and imported again.
  void markupPersistsExportsAndImports() {
    QDir(sc::app::ModelDataStore::defaultDirectory()).removeRecursively();
    openFixture();
    auto* viewport = _window->currentTab()->viewport();
    auto* tree = _window->findChild<QTreeView*>(QStringLiteral("assemblyTreeView"));
    auto* markupPanel = _window->findChild<sc::app::MarkupPanel*>();
    auto* markupDock = _window->findChild<QDockWidget*>(QStringLiteral("MarkupDock"));
    sc::render::MarkupScene* scene = _window->markupScene();
    QAction* addNote = menuAction(*_window, QStringLiteral("Mar&kup"), QStringLiteral("Add &Note"));
    QAction* sketch = menuAction(*_window, QStringLiteral("Mar&kup"), QStringLiteral("&Sketch"));
    QAction* showMarkup = menuAction(*_window, QStringLiteral("Mar&kup"), QStringLiteral("S&how Markup"));
    QAction* hide = menuAction(*_window, QStringLiteral("&View"), QStringLiteral("&Hide"));
    QAction* showAll = menuAction(*_window, QStringLiteral("&View"), QStringLiteral("Show &All"));
    QVERIFY(viewport && tree && markupPanel && markupDock && scene && addNote && sketch && showMarkup &&
            hide && showAll);
    QVERIFY(_window->markup().empty());

    // Add Note, click the plate's top away from the pins, type the text.
    addNote->trigger();
    QVERIFY(scene->isPickingNote());
    viewport->setStandardView(V3d_Zpos);
    viewport->fitAll();
    viewport->grabFramebuffer();
    QTimer typer;
    typer.setInterval(20);
    connect(&typer, &QTimer::timeout, this, [&typer] {
      if (auto* dialog = qobject_cast<QInputDialog*>(QApplication::activeModalWidget())) {
        typer.stop();
        dialog->setTextValue(QStringLiteral("Deburr\nall edges"));
        dialog->accept();
      }
    });
    typer.start();
    const auto& context = viewport->context();
    int x = 0;
    int y = 0;
    viewport->view()->Convert(85.0, 45.0, 10.0, x, y);
    context->MoveTo(x, y, viewport->view(), false);
    QVERIFY(context->HasDetected());
    context->SelectDetected(AIS_SelectionScheme_Replace);
    Q_EMIT viewport->selectionChanged();
    typer.stop();
    QVERIFY(!scene->isPickingNote());
    QCOMPARE(_window->markup().notes().size(), size_t(1));
    const sc::core::MarkupNote note = _window->markup().notes().front();
    QCOMPARE(note.text, std::string("Deburr\nall edges"));
    QVERIFY(!note.part.empty());
    QVERIFY2(
        note.point.Distance(gp_Pnt(85, 45, 10)) < 1.0,
        qPrintable(QStringLiteral("%1 %2 %3").arg(note.point.X()).arg(note.point.Y()).arg(note.point.Z())));
    QVERIFY(markupDock->isVisible());
    QCOMPARE(markupPanel->rowText(0), QStringLiteral("Deburr ..."));

    // A stroke on the same part; both are drawn, hidden with the plate, and by Show Markup.
    QVERIFY(_window->addMarkupStroke({0, note.part, {gp_Pnt(10, 50, 10), gp_Pnt(90, 50, 10)}}) != 0);
    QCOMPARE(scene->displayedCount(), 2);
    const QModelIndex fixture = tree->model()->index(0, 0);
    QModelIndex plate;
    for (int row = 0; row < tree->model()->rowCount(fixture); ++row) {
      if (tree->model()->index(row, 0, fixture).data().toString() == QStringLiteral("Base plate")) {
        plate = tree->model()->index(row, 0, fixture);
      }
    }
    QVERIFY(plate.isValid());
    tree->selectionModel()->select(plate, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    hide->trigger();
    QCOMPARE(scene->displayedCount(), 0);
    showAll->trigger();
    QCOMPARE(scene->displayedCount(), 2);
    showMarkup->trigger();
    QCOMPARE(scene->displayedCount(), 0);
    showMarkup->trigger();
    QCOMPARE(scene->displayedCount(), 2);

    // Editing and an empty edit.
    QVERIFY(_window->setMarkupNoteText(note.id, QStringLiteral("Deburr")));
    QVERIFY(!_window->setMarkupNoteText(note.id, QStringLiteral("   ")));
    QCOMPARE(_window->markup().notes().front().text, std::string("Deburr"));

    // Sketch mode takes the left button; Add Note ends it.
    sketch->trigger();
    QVERIFY(scene->isSketching());
    QCOMPARE(viewport->pressHandler(), static_cast<sc::render::DragHandler*>(scene));
    addNote->trigger();
    QVERIFY(!scene->isSketching());
    QVERIFY(!sketch->isChecked());
    QVERIFY(scene->isPickingNote());
    scene->cancelNotePick();

    // Kept with the model.
    _close->trigger();
    QVERIFY(_window->markup().empty());
    QCOMPARE(_window->markupScene()->displayedCount(), 0);
    openFixture();
    scene = _window->markupScene(); // the file's new tab
    viewport = _window->currentTab()->viewport();
    QCOMPARE(_window->markup().size(), 2);
    QCOMPARE(scene->displayedCount(), 2);

    // Export, delete everything (also kept), import again.
    const QString file = QString::fromStdString(sc::test::tempPath("main_window_fixture.scmarkup"));
    QVERIFY(_window->exportMarkupTo(file));
    _window->deleteAllMarkup();
    QVERIFY(_window->markup().empty());
    _close->trigger();
    openFixture();
    scene = _window->markupScene();
    viewport = _window->currentTab()->viewport();
    QVERIFY(_window->markup().empty());
    QCOMPARE(_window->importMarkupFrom(file), 2);
    QCOMPARE(_window->markup().size(), 2);
    QCOMPARE(scene->displayedCount(), 2);
    QCOMPARE(markupPanel->rowCount(), 2);

    QString error;
    QCOMPARE(_window->importMarkupFrom(_path, &error), -1); // a STEP file is not markup
    QVERIFY(!error.isEmpty());

    // Deleting the chosen rows.
    _window->deleteMarkup({_window->markup().strokes().front().id});
    QCOMPARE(_window->markup().size(), 1);
    QCOMPARE(markupPanel->rowCount(), 1);
  }

  // Measure > Set Material (docs/designs/material-density.md): mass properties of a part with a
  // material report its mass; parts without one say so; the material outlives a reopen.
  void materialsGiveMassAndPersist() {
    QDir(sc::app::ModelDataStore::defaultDirectory()).removeRecursively();
    openFixture();
    auto* tree = _window->findChild<QTreeView*>(QStringLiteral("assemblyTreeView"));
    sc::app::AssemblyTreeModel* treeModel = _window->currentTab()->treeModel();
    auto* proxy = qobject_cast<QSortFilterProxyModel*>(tree->model());
    QVERIFY(tree && treeModel && proxy);
    const auto plateRow = [tree] {
      QAbstractItemModel* model = tree->model();
      const QModelIndex fixture = model->index(0, 0);
      for (int row = 0; row < model->rowCount(fixture); ++row) {
        if (model->index(row, 0, fixture).data().toString() == QStringLiteral("Base plate")) {
          return model->index(row, 0, fixture);
        }
      }
      return QModelIndex();
    };
    const auto measurePlate = [&] {
      tree->selectionModel()->select(plateRow(),
                                     QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
      _mass->trigger();
      return _panel->measurements().back();
    };
    const auto detail = [](const sc::core::Measurement& measurement, const std::string& key) {
      for (const auto& [k, v] : measurement.details) {
        if (k == key) {
          return v;
        }
      }
      return std::string("<missing>");
    };

    const sc::core::Measurement before = measurePlate();
    QVERIFY(before.ok);
    QCOMPARE(detail(before, "Mass"), std::string("no material set (Measure > Set Material)"));

    // Aluminium on the plate (100 x 60 x 10 mm = 60000 mm³): 0.162 kg.
    const sc::core::NodeId plate = treeModel->nodeId(proxy->mapToSource(plateRow()));
    QVERIFY(plate != sc::core::NoNode);
    _window->setMaterial({plate}, sc::core::Material{"Aluminium", 2700.0});
    QVERIFY(_window->materialOf(plate).has_value());
    QVERIFY(!_window->materialOf(plate)->fromFile);
    const sc::core::Measurement after = measurePlate();
    QCOMPARE(after.headline, std::string("0.162 kg"));
    QCOMPARE(detail(after, "Material"), std::string("Aluminium"));

    // Reopened: still aluminium. Cleared: back to no material.
    _close->trigger();
    openFixture();
    treeModel = _window->currentTab()->treeModel(); // the file's new tab
    proxy = qobject_cast<QSortFilterProxyModel*>(tree->model());
    const sc::core::NodeId reopened = treeModel->nodeId(proxy->mapToSource(plateRow()));
    QVERIFY(_window->materialOf(reopened).has_value());
    QCOMPARE(measurePlate().headline, std::string("0.162 kg"));
    _window->setMaterial({reopened}, std::nullopt);
    QVERIFY(!_window->materialOf(reopened).has_value());
    QCOMPARE(detail(measurePlate(), "Mass"), std::string("no material set (Measure > Set Material)"));
  }

  // View > Part Color (docs/designs/part-color-overrides.md): a color on the selected parts (an
  // assembly's parts too), drawn, kept with the model and back after reopening; Reset clears it.
  void partColorsAreDrawnAndPersist() {
    QDir(sc::app::ModelDataStore::defaultDirectory()).removeRecursively();
    QAction* partColor = menuAction(*_window, QStringLiteral("&View"), QStringLiteral("Part &Color..."));
    QAction* reset = menuAction(*_window, QStringLiteral("&View"), QStringLiteral("Reset Part C&olor"));
    QVERIFY(partColor != nullptr);
    QVERIFY(reset != nullptr);
    openFixture();
    auto* tree = _window->findChild<QTreeView*>(QStringLiteral("assemblyTreeView"));
    sc::app::AssemblyTreeModel* treeModel = _window->currentTab()->treeModel();
    auto* proxy = qobject_cast<QSortFilterProxyModel*>(tree->model());
    auto* viewport = _window->currentTab()->viewport();
    QVERIFY(tree && treeModel && proxy && viewport);
    const auto node = [&](const QString& name) {
      QAbstractItemModel* model = tree->model();
      const QModelIndex fixture = model->index(0, 0);
      for (int row = 0; row < model->rowCount(fixture); ++row) {
        const QModelIndex child = model->index(row, 0, fixture);
        if (child.data().toString() == name) {
          return std::make_pair(treeModel->nodeId(proxy->mapToSource(child)), child);
        }
      }
      return std::make_pair(sc::core::NoNode, QModelIndex());
    };
    const auto magentaPixels = [&viewport] {
      viewport->invalidateScene();
      const QImage image = viewport->grabFramebuffer();
      int count = 0;
      for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
          const QColor color = image.pixelColor(x, y);
          count += color.red() > 140 && color.blue() > 140 &&
                   color.green() + 80 < std::min(color.red(), color.blue());
        }
      }
      return count;
    };
    QVERIFY(!partColor->isEnabled()); // nothing selected
    tree->selectionModel()->select(node(QStringLiteral("Base plate")).second,
                                   QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    QVERIFY(partColor->isEnabled());
    QVERIFY(reset->isEnabled());
    tree->clearSelection(); // a selected part is drawn in the highlight color
    QCOMPARE(magentaPixels(), 0);

    const QColor magenta(220, 30, 210); // nothing in the fixture or the background is magenta
    const sc::core::NodeId plate = node(QStringLiteral("Base plate")).first;
    const sc::core::NodeId pair = node(QStringLiteral("Pin pair")).first;
    QVERIFY(plate != sc::core::NoNode && pair != sc::core::NoNode);
    _window->setPartColor({plate}, magenta);
    QCOMPARE(_window->partColorOf(plate), std::optional<QColor>(magenta));
    const int plateMagenta = magentaPixels();
    QVERIFY2(plateMagenta > 500, qPrintable(QString::number(plateMagenta)));

    // An assembly: every part below it.
    _window->setPartColor({pair}, magenta);
    const QModelIndex pairRow = node(QStringLiteral("Pin pair")).second;
    QCOMPARE(tree->model()->rowCount(pairRow), 2);
    for (int row = 0; row < 2; ++row) {
      const sc::core::NodeId pin =
          treeModel->nodeId(proxy->mapToSource(tree->model()->index(row, 0, pairRow)));
      QCOMPARE(_window->partColorOf(pin), std::optional<QColor>(magenta));
    }
    QVERIFY(magentaPixels() > plateMagenta);

    // Kept with the model: back after closing and opening the file again.
    _close->trigger();
    openFixture();
    treeModel = _window->currentTab()->treeModel(); // the file's new tab
    proxy = qobject_cast<QSortFilterProxyModel*>(tree->model());
    viewport = _window->currentTab()->viewport();
    const sc::core::NodeId reopened = node(QStringLiteral("Base plate")).first;
    QCOMPARE(_window->partColorOf(reopened), std::optional<QColor>(magenta));
    QVERIFY(magentaPixels() > plateMagenta);

    // Wall thickness draws its own colors; the part's color is back when it ends.
    _window->showWallThickness(true);
    QTRY_VERIFY_WITH_TIMEOUT(_window->isThicknessShown(), 120000);
    QVERIFY(magentaPixels() < plateMagenta / 10);
    _window->showWallThickness(false);
    _window->findChild<QDockWidget*>(QStringLiteral("ThicknessDock"))->hide(); // the view's full size again
    QTRY_VERIFY(magentaPixels() > plateMagenta);

    // Reset: the file's colors, and so it stays after reopening.
    _window->setPartColor({reopened, node(QStringLiteral("Pin pair")).first}, std::nullopt);
    QVERIFY(!_window->partColorOf(reopened).has_value());
    QCOMPARE(magentaPixels(), 0);
    _close->trigger();
    openFixture();
    treeModel = _window->currentTab()->treeModel(); // the file's new tab
    proxy = qobject_cast<QSortFilterProxyModel*>(tree->model());
    viewport = _window->currentTab()->viewport();
    QVERIFY(!_window->partColorOf(node(QStringLiteral("Base plate")).first).has_value());
  }

  // File > Export Parts List (docs/designs/parts-list-export.md): the fixture's bill of materials,
  // and only the visible parts when asked.
  void exportPartsListWritesOneRowPerPart() {
    openFixture();
    QAction* exportList =
        menuAction(*_window, QStringLiteral("&File"), QStringLiteral("Export &Parts List..."));
    QVERIFY(exportList != nullptr);
    QVERIFY(exportList->isEnabled());
    const auto readLines = [](const QString& path) {
      QFile file(path);
      if (!file.open(QIODevice::ReadOnly)) {
        return QStringList();
      }
      QByteArray bytes = file.readAll();
      if (!bytes.startsWith("\xEF\xBB\xBF")) {
        return QStringList(QStringLiteral("<no BOM>"));
      }
      return QString::fromUtf8(bytes.mid(3)).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    };

    const QString all = QString::fromStdString(sc::test::tempPath("parts_all.csv"));
    QVERIFY(_window->exportPartsListTo(all, sc::core::PartsListOptions(), false));
    const QStringList rows = readLines(all);
    QCOMPARE(rows.size(), 4); // header, plate, pin, total
    QVERIFY2(rows[0].startsWith(QStringLiteral("Item,Quantity,Part,Instance names,Used in,")),
             qPrintable(rows[0]));
    QVERIFY2(rows[1].startsWith(QStringLiteral("1,1,Base plate,")), qPrintable(rows[1]));
    QVERIFY2(rows[2].startsWith(QStringLiteral("2,4,Pin ")), qPrintable(rows[2]));
    QVERIFY2(rows[3].startsWith(QStringLiteral("Total,5,")), qPrintable(rows[3]));
    QVERIFY(_window->statusBar()->currentMessage().contains(QStringLiteral("2 part")));

    // Hide the plate: the visible-only list has the pins alone.
    auto* tree = _window->findChild<QTreeView*>(QStringLiteral("assemblyTreeView"));
    QAbstractItemModel* model = tree->model();
    const QModelIndex fixture = model->index(0, 0);
    for (int row = 0; row < model->rowCount(fixture); ++row) {
      const QModelIndex child = model->index(row, 0, fixture);
      if (child.data().toString() == QStringLiteral("Base plate")) {
        tree->selectionModel()->select(child,
                                       QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
      }
    }
    menuAction(*_window, QStringLiteral("&View"), QStringLiteral("&Hide"))->trigger();
    const QString visible = QString::fromStdString(sc::test::tempPath("parts_visible.csv"));
    QVERIFY(_window->exportPartsListTo(visible, sc::core::PartsListOptions(), true));
    const QStringList visibleRows = readLines(visible);
    QCOMPARE(visibleRows.size(), 3);
    QVERIFY2(visibleRows[1].startsWith(QStringLiteral("1,4,Pin ")), qPrintable(visibleRows[1]));
  }

  // Measure > Check Geometry (docs/designs/geometry-check.md): the fixture checks clean in the
  // background, the panel and status bar say so, and closing the model clears the panel.
  void checkGeometryRunsInTheBackground() {
    QAction* check = menuAction(*_window, QStringLiteral("&Measure"), QStringLiteral("Check &Geometry"));
    QVERIFY(check != nullptr);
    QVERIFY(!check->isEnabled()); // no model yet
    openFixture();
    QVERIFY(check->isEnabled());

    auto* dock = _window->findChild<QDockWidget*>(QStringLiteral("GeometryCheckDock"));
    auto* panel = _window->findChild<sc::app::GeometryCheckPanel*>();
    QVERIFY(dock != nullptr && panel != nullptr);
    check->trigger();
    QVERIFY(_window->isCheckingGeometry());
    // Value: protects=the crash report's Activity line while a geometry check runs and after;
    // fails_when=updateCrashActivity stops naming this job, or the line is not refreshed when it starts
    // or once it is gone (the start and finish handlers refresh it through updateActions);
    // why_new=only the import and wall thickness jobs' activity was checked; seam=none; no_claim=a real crash
    // in the job.
    QVERIFY2(sc::app::crashContextText().contains(QStringLiteral("checking geometry")),
             qPrintable(sc::app::crashContextText()));
    QVERIFY(!check->isEnabled()); // one check at a time
    QVERIFY(dock->isVisible());
    QTRY_VERIFY_WITH_TIMEOUT(!_window->isCheckingGeometry(), 60000);
    QTRY_VERIFY(_window->findChild<sc::app::GeometryCheckJob*>() == nullptr);
    QTRY_VERIFY(!sc::app::crashContextText().contains(QStringLiteral("checking geometry")));
    // 3 visible instances (the second pin pair is hidden) of 2 parts.
    QCOMPARE(panel->summary(), QStringLiteral("No problems found in 2 parts."));
    QCOMPARE(panel->rowCount(), 0);
    QCOMPARE(_window->statusBar()->currentMessage(), QStringLiteral("No problems found in 2 parts."));
    QVERIFY(check->isEnabled());

    // A check still running when the model closes is cancelled, and the panel is cleared.
    check->trigger();
    _close->trigger();
    QVERIFY(!_window->isCheckingGeometry());
    QVERIFY(_window->findChild<sc::app::GeometryCheckJob*>() == nullptr);
    QVERIFY(panel->summary().startsWith(QStringLiteral("Measure > Check Geometry")));
    QVERIFY(!check->isEnabled());
  }

  // Measure > Check Clashes (docs/designs/clash-detection.md): the four pins stand on the plate
  // (this file has no hidden instance), so with Touching on there are four pairs; choosing one
  // selects both parts.
  void checkClashesListsTouchingPairs() {
    QAction* check = menuAction(*_window, QStringLiteral("&Measure"), QStringLiteral("Check &Clashes..."));
    QVERIFY(check != nullptr);
    QVERIFY(!check->isEnabled());
    openFixture();
    QVERIFY(check->isEnabled());

    auto* panel = _window->findChild<sc::app::ClashPanel*>();
    auto* dock = _window->findChild<QDockWidget*>(QStringLiteral("ClashDock"));
    QVERIFY(panel != nullptr && dock != nullptr);
    sc::core::ClashOptions options;
    options.touching = true;
    _window->checkClashesWith(options);
    QVERIFY(_window->isCheckingClashes());
    // Value: protects=the crash report's Activity line while a clash check runs and after;
    // fails_when=updateCrashActivity stops naming this job, or the line is not refreshed when it starts
    // or once it is gone (the start and finish handlers refresh it through updateActions);
    // why_new=only the import and wall thickness jobs' activity was checked; seam=none; no_claim=a real crash
    // in the job.
    QVERIFY2(sc::app::crashContextText().contains(QStringLiteral("checking clashes")),
             qPrintable(sc::app::crashContextText()));
    QVERIFY(!check->isEnabled());
    QVERIFY(dock->isVisible());
    QTRY_VERIFY_WITH_TIMEOUT(!_window->isCheckingClashes(), 60000);
    QTRY_VERIFY(_window->findChild<sc::app::ClashJob*>() == nullptr);
    QTRY_VERIFY(!sc::app::crashContextText().contains(QStringLiteral("checking clashes")));
    QCOMPARE(panel->summary(), QStringLiteral("4 touching pairs among 5 parts (4 pairs checked)."));
    QCOMPARE(panel->rowCount(), 4);
    QCOMPARE(_window->statusBar()->currentMessage(), panel->summary());

    panel->setCurrentIndex(0);
    auto* tree = _window->findChild<QTreeView*>(QStringLiteral("assemblyTreeView"));
    const QModelIndexList rows = tree->selectionModel()->selectedRows();
    QCOMPARE(rows.size(), 2);
    QStringList names;
    for (const QModelIndex& row : rows) {
      names << row.data().toString();
    }
    QVERIFY2(names.contains(QStringLiteral("Base plate")), qPrintable(names.join(QLatin1Char(','))));

    // A new check covers the selection (now that pair); without Touching it is clean.
    _window->checkClashesWith(sc::core::ClashOptions());
    QTRY_VERIFY_WITH_TIMEOUT(!_window->isCheckingClashes(), 60000);
    QCOMPARE(panel->summary(), QStringLiteral("No clashes among 2 parts (1 pair checked)."));

    // Check Again repeats the last check's parts and options, whatever is selected now.
    Q_EMIT panel->rerunRequested();
    QVERIFY(_window->isCheckingClashes());
    QTRY_VERIFY_WITH_TIMEOUT(!_window->isCheckingClashes(), 60000);
    QCOMPARE(panel->summary(), QStringLiteral("No clashes among 2 parts (1 pair checked)."));

    _close->trigger();
    QCOMPARE(panel->rowCount(), 0);
    QVERIFY(!check->isEnabled());
  }

  // Measure > Wall Thickness (docs/designs/wall-thickness.md): measures the fixture in the
  // background, colors it, and turns off for measuring and when the model closes.
  void wallThicknessColorsThePartsAndTurnsOff() {
    QAction* thickness = menuAction(*_window, QStringLiteral("&Measure"), QStringLiteral("Wall &Thickness"));
    QVERIFY(thickness != nullptr);
    QVERIFY(!thickness->isEnabled());
    openFixture();
    QVERIFY(thickness->isEnabled());
    auto* panel = _window->findChild<sc::app::ThicknessPanel*>();
    auto* dock = _window->findChild<QDockWidget*>(QStringLiteral("ThicknessDock"));
    QVERIFY(panel != nullptr && dock != nullptr);

    thickness->trigger();
    QVERIFY(thickness->isChecked());
    QVERIFY(dock->isVisible());
    // Value: protects=the crash report's Activity line while and after wall thickness measures;
    // fails_when=showWallThickness stops tracking its job, because nothing else refreshes the line
    // for this job (neither showWallThickness nor onThicknessFinished calls updateActions); why_new=only the
    // import job's activity was checked; seam=none; no_claim=a real crash inside ThicknessJob.
    QVERIFY(_window->findChild<sc::app::ThicknessJob*>() != nullptr);
    QVERIFY2(sc::app::crashContextText().contains(QStringLiteral("Activity: measuring wall thickness")),
             qPrintable(sc::app::crashContextText()));
    QTRY_VERIFY_WITH_TIMEOUT(!_window->isMeasuringThickness(), 120000);
    QTRY_VERIFY(_window->findChild<sc::app::ThicknessJob*>() == nullptr);
    QVERIFY(_window->isThicknessShown());
    QTRY_VERIFY_WITH_TIMEOUT(
        sc::app::crashContextText().contains(QStringLiteral("Activity: wall thickness view\n")), 5000);
    // The plate (10 mm thick, 100 mm long) and the 6 mm pins.
    QVERIFY2(panel->summary().startsWith(QStringLiteral("Wall thickness ")), qPrintable(panel->summary()));
    QVERIFY2(panel->summary().contains(QStringLiteral(" in 2 parts.")), qPrintable(panel->summary()));
    QVERIFY(panel->thinLimit() > 5.5 && panel->thinLimit() < 6.01);
    QVERIFY(panel->thickLimit() > 99.0);

    // Measuring needs the parts' own faces and edges: the view turns off.
    menuAction(*_window, QStringLiteral("&Measure"), QStringLiteral("&Distance"))->trigger();
    QVERIFY(!_window->isThicknessShown());
    QVERIFY(!thickness->isChecked());
    menuAction(*_window, QStringLiteral("&Measure"), QStringLiteral("&Stop Measuring"))->trigger();

    // On again, then closing the model turns it off.
    thickness->trigger();
    QTRY_VERIFY_WITH_TIMEOUT(_window->isThicknessShown(), 120000);
    _close->trigger();
    QVERIFY(!_window->isThicknessShown());
    QVERIFY(!thickness->isChecked());
    QVERIFY(!thickness->isEnabled());
  }

  // IGES (docs/designs/iges-import.md): opens like STEP, and Properties names the format.
  void opensAnIgesFile() {
    _window->openFileWhenReady(_igesPath);
    QTRY_VERIFY_WITH_TIMEOUT(_window->findChild<sc::app::ImportJob*>() == nullptr, 60000);
    QVERIFY(_close->isEnabled());
    QVERIFY2(_window->windowTitle().startsWith(QFileInfo(_igesPath).fileName()),
             qPrintable(_window->windowTitle()));
    QVERIFY2(_window->statusBar()->currentMessage().startsWith(QStringLiteral("Loaded ")),
             qPrintable(_window->statusBar()->currentMessage()));
    // IGES has no assembly structure: OCCT's writer flattened the fixture into one shape.
    auto* tree = _window->findChild<QTreeView*>(QStringLiteral("assemblyTreeView"));
    QVERIFY(tree->model()->rowCount() >= 1);

    QString format;
    for (QTreeWidget* properties : _window->findChildren<QTreeWidget*>()) {
      const QList<QTreeWidgetItem*> rows =
          properties->findItems(QStringLiteral("Format"), Qt::MatchExactly | Qt::MatchRecursive);
      if (!rows.isEmpty()) {
        format = rows.front()->text(1);
      }
    }
    QCOMPARE(format, QStringLiteral("IGES"));
    QVERIFY(_mass->isEnabled());
  }

  // Mesh files (docs/designs/mesh-import.md): an STL opens, the exact-geometry tools are off and
  // say why, and mass properties come from the triangles.
  void meshFilesTurnOffExactMeasuring() {
    _window->openFileWhenReady(_stlPath);
    QTRY_VERIFY_WITH_TIMEOUT(_window->findChild<sc::app::ImportJob*>() == nullptr, 60000);
    QVERIFY(_close->isEnabled());
    QVERIFY2(_window->statusBar()->currentMessage().contains(QStringLiteral("mesh files (STL)")),
             qPrintable(_window->statusBar()->currentMessage()));
    QVERIFY(!menuAction(*_window, QStringLiteral("&Measure"), QStringLiteral("&Distance"))->isEnabled());
    QVERIFY(
        !menuAction(*_window, QStringLiteral("&Measure"), QStringLiteral("Check &Geometry"))->isEnabled());
    QVERIFY(
        !menuAction(*_window, QStringLiteral("&Measure"), QStringLiteral("Check &Clashes..."))->isEnabled());
    QVERIFY(menuAction(*_window, QStringLiteral("&Measure"), QStringLiteral("Wall &Thickness"))->isEnabled());

    QVERIFY(_mass->isEnabled());
    _mass->trigger();
    QVERIFY(!_panel->measurements().empty());
    const sc::core::Measurement& result = _panel->measurements().back();
    QVERIFY2(result.ok, result.error.c_str());
    bool fromMesh = false;
    for (const auto& [key, value] : result.details) {
      fromMesh = fromMesh || (key == "From" && value.rfind("mesh", 0) == 0);
    }
    QVERIFY(fromMesh);
    QVERIFY2(QString::fromStdString(result.headline).startsWith(QStringLiteral("6000")),
             result.headline.c_str()); // 10 x 20 x 30 mm

    // Back to a STEP file: measuring is on again.
    openFixture();
    QVERIFY(menuAction(*_window, QStringLiteral("&Measure"), QStringLiteral("&Distance"))->isEnabled());
  }

  // File > Compare With (docs/designs/model-comparison.md): the other revision's plate is 2 mm
  // thicker and it has no pins, so the plate changed and the four pins were added.
  void compareWithListsTheChanges() {
    QAction* compare = menuAction(*_window, QStringLiteral("&File"), QStringLiteral("Compare &With..."));
    QVERIFY(compare != nullptr);
    QVERIFY(!compare->isEnabled());
    openFixture();
    QVERIFY(compare->isEnabled());
    auto* panel = _window->findChild<sc::app::ComparisonPanel*>();
    auto* dock = _window->findChild<QDockWidget*>(QStringLiteral("ComparisonDock"));
    QVERIFY(panel != nullptr && dock != nullptr);

    _window->compareWith(_revisionPath);
    QVERIFY(_window->isComparing());
    // Value: protects=the crash report's Activity line while a comparison runs and after;
    // fails_when=updateCrashActivity stops naming this job, or the line is not refreshed when it starts
    // or once it is gone (the start and finish handlers refresh it through updateActions);
    // why_new=only the import and wall thickness jobs' activity was checked; seam=none; no_claim=a real crash
    // in the job.
    QVERIFY2(sc::app::crashContextText().contains(QStringLiteral("comparing revisions")),
             qPrintable(sc::app::crashContextText()));
    QVERIFY(dock->isVisible());
    QTRY_VERIFY_WITH_TIMEOUT(!_window->isComparing(), 120000);
    QTRY_VERIFY(_window->findChild<sc::app::ComparisonJob*>() == nullptr);
    QTRY_VERIFY(!sc::app::crashContextText().contains(QStringLiteral("comparing revisions")));
    QVERIFY2(_window->isComparisonShown(), qPrintable(panel->summary()));
    QCOMPARE(panel->summary(), QStringLiteral("Compared with %1: 1 changed, 4 added, 0 unchanged.")
                                   .arg(QFileInfo(_revisionPath).fileName()));
    QCOMPARE(panel->rowCount(), 5);

    panel->setCurrentRow(0); // the plate: selected in the tree too
    auto* tree = _window->findChild<QTreeView*>(QStringLiteral("assemblyTreeView"));
    const QModelIndexList rows = tree->selectionModel()->selectedRows();
    QCOMPARE(rows.size(), 1);
    QCOMPARE(rows.front().data().toString(), QStringLiteral("Base plate"));

    // Measuring needs the parts' own faces: it ends the comparison. So does End Comparison.
    menuAction(*_window, QStringLiteral("&Measure"), QStringLiteral("&Distance"))->trigger();
    QVERIFY(!_window->isComparisonShown());
    menuAction(*_window, QStringLiteral("&Measure"), QStringLiteral("&Stop Measuring"))->trigger();
    _window->compareWith(_revisionPath);
    QTRY_VERIFY_WITH_TIMEOUT(_window->isComparisonShown(), 120000);
    Q_EMIT panel->endRequested();
    QVERIFY(!_window->isComparisonShown());
    QCOMPARE(panel->rowCount(), 0);

    // A file that is not a model.
    const QString text = QString::fromStdString(sc::test::tempPath("notes.txt"));
    QFile file(text);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("not a model\n");
    file.close();
    _window->compareWith(text);
    QTRY_VERIFY_WITH_TIMEOUT(!_window->isComparing(), 60000);
    QVERIFY(!_window->isComparisonShown());
    QVERIFY2(panel->summary().startsWith(QStringLiteral("Could not open notes")) ||
                 panel->summary().contains(QStringLiteral("not a STEP or IGES")),
             qPrintable(panel->summary()));
  }

  // docs/designs/assembly-editor.md, Phase 2: an assembly built from an open model, with undo.
  void assembliesAreBuiltFromOpenModelsWithUndo() {
    auto* tabs = _window->findChild<QTabWidget*>(QStringLiteral("modelTabs"));
    auto* tree = _window->findChild<QTreeView*>(QStringLiteral("assemblyTreeView"));
    auto* undo = _window->findChild<QAction*>(QStringLiteral("undoAction"));
    auto* redo = _window->findChild<QAction*>(QStringLiteral("redoAction"));
    QAction* duplicate = menuAction(*_window, QStringLiteral("&Edit"), QStringLiteral("D&uplicate"));
    QAction* remove = menuAction(*_window, QStringLiteral("&Edit"), QStringLiteral("&Delete"));
    QAction* hide = menuAction(*_window, QStringLiteral("&View"), QStringLiteral("&Hide"));
    QAction* editAsNew =
        menuAction(*_window, QStringLiteral("&File"), QStringLiteral("Edit as New &Assembly"));
    QAction* compare = menuAction(*_window, QStringLiteral("&File"), QStringLiteral("Compare &With..."));
    QVERIFY(tabs && tree && undo && redo && duplicate && remove && hide && editAsNew && compare);
    // Selects the rows under the root with these names.
    const auto selectRows = [tree](const QStringList& names) {
      QAbstractItemModel* model = tree->model();
      const QModelIndex root = model->index(0, 0);
      QItemSelection selection;
      for (int row = 0; row < model->rowCount(root); ++row) {
        const QModelIndex child = model->index(row, 0, root);
        if (names.contains(child.data().toString())) {
          selection.select(child, child);
        }
      }
      tree->selectionModel()->select(selection,
                                     QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
      return selection.indexes().size();
    };
    const auto parts = [this] { return _window->currentTab()->model()->partInstances().size(); };

    openFixture();
    sc::app::ModelTab* fixture = _window->currentTab();
    QVERIFY(!undo->isEnabled());
    QVERIFY(!duplicate->isEnabled());
    QCOMPARE(selectRows({QStringLiteral("Base plate"), QStringLiteral("Pin pair")}), 3); // two pairs
    QVERIFY(!duplicate->isEnabled()); // the file is not an assembly being edited

    // Add to Assembly > New Assembly: an untitled, modified assembly holding the copies.
    sc::app::ModelTab* assembly = _window->addSelectionToAssembly(nullptr);
    QVERIFY(assembly != nullptr && assembly->isAssembly());
    QCOMPARE(_window->currentTab(), assembly);
    QCOMPARE(tabs->count(), 2);
    QCOMPARE(tabs->tabText(1), QStringLiteral("Assembly 1*"));
    QVERIFY(_window->isWindowModified());
    QVERIFY(_window->windowTitle().startsWith(QStringLiteral("Assembly 1")));
    QCOMPARE(parts(), size_t(5));
    QCOMPARE(fixture->model()->partInstances().size(), size_t(5)); // the file is not changed
    QVERIFY(undo->isEnabled());
    QVERIFY(undo->text().contains(QStringLiteral("Add")));
    QVERIFY(!compare->isEnabled());
    QVERIFY(!editAsNew->isEnabled());
    QCOMPARE(tree->selectionModel()->selectedRows().size(), 3); // the copies

    // Duplicate the copies; then hide the plate: it stays hidden through the next edits.
    QVERIFY(duplicate->isEnabled());
    duplicate->trigger();
    QCOMPARE(parts(), size_t(10));
    QCOMPARE(tree->selectionModel()->selectedRows().size(), 3); // the new copies
    QCOMPARE(selectRows({QStringLiteral("Base plate")}), 2);
    hide->trigger();
    const auto hiddenParts = [this] {
      int hidden = 0;
      for (const sc::core::NodeId part : _window->currentTab()->model()->partInstances()) {
        hidden += _window->currentTab()->scene()->isVisible(part) ? 0 : 1;
      }
      return hidden;
    };
    QCOMPARE(hiddenParts(), 2);
    QCOMPARE(selectRows({QStringLiteral("Pin pair")}), 4);
    remove->trigger();
    QCOMPARE(parts(), size_t(2));
    QCOMPARE(hiddenParts(), 2);

    // Undo: the pairs come back, the plates stay hidden; then redo, and undo to the start.
    undo->trigger();
    QCOMPARE(parts(), size_t(10));
    QCOMPARE(hiddenParts(), 2);
    redo->trigger();
    QCOMPARE(parts(), size_t(2));
    undo->trigger();
    undo->trigger();
    QCOMPARE(parts(), size_t(5));
    undo->trigger();
    QCOMPARE(parts(), size_t(0));
    QVERIFY(!undo->isEnabled());
    QCOMPARE(tabs->tabText(1), QStringLiteral("Assembly 1")); // back at the (empty) start
    QVERIFY(!_window->isWindowModified());

    // From the file's tab into the open assembly: the file's tab stays current.
    tabs->setCurrentIndex(0);
    QCOMPARE(_window->currentTab(), fixture);
    QVERIFY(!undo->isEnabled()); // a file has no undo
    QVERIFY(editAsNew->isEnabled());
    QCOMPARE(selectRows({QStringLiteral("Base plate")}), 1);
    QCOMPARE(_window->addSelectionToAssembly(assembly), assembly);
    QCOMPARE(_window->currentTab(), fixture);
    QCOMPARE(assembly->model()->partInstances().size(), size_t(1));
    QCOMPARE(tabs->tabText(1), QStringLiteral("Assembly 1*"));

    // Edit as New Assembly: the whole file, as the starting point (nothing to undo or save).
    editAsNew->trigger();
    sc::app::ModelTab* copy = _window->currentTab();
    QVERIFY(copy != fixture && copy != assembly && copy->isAssembly());
    QCOMPARE(tabs->tabText(2), QStringLiteral("Assembly 2"));
    QCOMPARE(parts(), size_t(5));
    QVERIFY(!undo->isEnabled());
    QVERIFY(!copy->isModified());
  }

  // docs/designs/assembly-editor.md, Phase 2: inserting a file, saving, reopening, and the prompts.
  void assembliesSaveReopenAndAskBeforeClosing() {
    QDir(sc::app::ModelDataStore::defaultDirectory()).removeRecursively();
    auto* tabs = _window->findChild<QTabWidget*>(QStringLiteral("modelTabs"));
    auto* undo = _window->findChild<QAction*>(QStringLiteral("undoAction"));
    QAction* remove = menuAction(*_window, QStringLiteral("&Edit"), QStringLiteral("&Delete"));
    QAction* save = menuAction(*_window, QStringLiteral("&File"), QStringLiteral("&Save"));
    auto* tree = _window->findChild<QTreeView*>(QStringLiteral("assemblyTreeView"));
    QVERIFY(tabs && undo && remove && save && tree);
    QVERIFY(!save->isEnabled());
    const QString savedPath = QString::fromStdString(sc::test::tempPath("main_window_assembly.step"));

    // Insert File reads the fixture without a tab of its own.
    sc::app::ModelTab* assembly = _window->newAssembly();
    QVERIFY(save->isEnabled());
    _window->insertFile(_path);
    QTRY_VERIFY_WITH_TIMEOUT(_window->findChild<sc::app::ImportJob*>() == nullptr, 60000);
    QCOMPARE(tabs->count(), 1);
    QCOMPARE(assembly->model()->partInstances().size(), size_t(5));
    QVERIFY(assembly->isModified());
    QVERIFY(undo->text().contains(QFileInfo(_path).fileName()));

    // Save: the tab is the file's now, and not modified.
    QVERIFY(_window->saveAssembly(assembly, savedPath, sc::core::LengthUnit::Millimeter));
    QCOMPARE(QFileInfo(assembly->path()).canonicalFilePath(), QFileInfo(savedPath).canonicalFilePath());
    QCOMPARE(tabs->tabText(0), QFileInfo(savedPath).fileName());
    QVERIFY(!assembly->isModified());
    QVERIFY(!_window->isWindowModified());
    QVERIFY(_window->windowTitle().startsWith(QFileInfo(savedPath).fileName()));

    // A change, then Close: Cancel keeps the tab; Don't Save closes it.
    tree->selectionModel()->select(tree->model()->index(0, 0, tree->model()->index(0, 0)),
                                   QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    remove->trigger();
    QVERIFY(assembly->isModified());
    QVERIFY(answerSavePrompt(QMessageBox::Cancel, [this] { _close->trigger(); }));
    QCOMPARE(tabs->count(), 1);
    QVERIFY(answerSavePrompt(QMessageBox::Cancel, [this] { _window->close(); }));
    QVERIFY(_window->isVisible()); // quitting was cancelled too
    QVERIFY(answerSavePrompt(QMessageBox::Discard, [this] { _close->trigger(); }));
    QCOMPARE(tabs->count(), 0);

    // The saved file opens as an assembly again, as it was saved.
    openModel(savedPath);
    sc::app::ModelTab* reopened = _window->currentTab();
    QVERIFY(reopened->isAssembly());
    QCOMPARE(reopened->model()->partInstances().size(), size_t(5));
    QCOMPARE(tabs->tabText(0), QFileInfo(savedPath).fileName());
    QVERIFY(!reopened->isModified());
    QVERIFY(!undo->isEnabled());

    // An open file is inserted from its tab, without reading it again; saving over that file is
    // refused.
    openFixture();
    sc::app::ModelTab* fixture = _window->currentTab();
    tabs->setCurrentIndex(0);
    QCOMPARE(_window->currentTab(), reopened);
    _window->insertFile(_path);
    QVERIFY(_window->findChild<sc::app::ImportJob*>() == nullptr);
    QCOMPARE(reopened->model()->partInstances().size(), size_t(10));
    bool refused = false;
    QTimer::singleShot(0, this, [&refused] { refused = closeMessageBox(QMessageBox::Ok); });
    QVERIFY(!_window->saveAssembly(reopened, _path, sc::core::LengthUnit::Millimeter));
    QVERIFY(refused);
    QCOMPARE(fixture->model()->partInstances().size(), size_t(5));

    // Save (Ctrl+S) writes the same file again.
    save->trigger();
    QVERIFY(!reopened->isModified());
    const auto reread = sc::core::importStep(savedPath.toStdString(), {false, false, {}});
    QVERIFY(reread.ok);
    QCOMPARE(sc::core::AssemblyIndex(reread.document).partInstances().size(), size_t(10));
  }

  // docs/designs/assembly-editor.md, Phase 2: rows dragged from the tree onto an assembly in the
  // other pane; editing and the exploded view exclude each other (decision 15).
  void dragOntoAnAssemblyAndExplodeExcludeEditing() {
    auto* undo = _window->findChild<QAction*>(QStringLiteral("undoAction"));
    QAction* duplicate = menuAction(*_window, QStringLiteral("&Edit"), QStringLiteral("D&uplicate"));
    auto* tree = _window->findChild<QTreeView*>(QStringLiteral("assemblyTreeView"));
    QVERIFY(undo && duplicate && tree);
    openFixture();
    sc::app::ModelTab* fixture = _window->currentTab();
    sc::app::ModelTab* assembly = _window->newAssembly();
    _window->splitView(Qt::Horizontal); // the assembly goes to the right
    auto* tabsA = _window->findChild<QTabWidget*>(QStringLiteral("modelTabs"));
    QVERIFY(tabsA != nullptr);
    _window->activatePane(_window->findChild<sc::app::TabPane*>(QStringLiteral("paneA")));
    QCOMPARE(_window->currentTab(), fixture);

    const auto drop = [this](sc::app::ModelTab* from, const QStringList& names, sc::app::ModelTab* onto) {
      const auto& model = *from->model();
      QModelIndexList rows;
      for (const sc::core::AssemblyNode& node : model.nodes()) {
        if (node.depth == 1 && names.contains(QString::fromStdString(node.name))) {
          rows.append(from->treeModel()->indexOf(node.id));
        }
      }
      std::unique_ptr<QMimeData> data(from->treeModel()->mimeData(rows));
      const QPoint at = onto->viewport()->mapTo(_window, onto->viewport()->rect().center());
      // A drop arrives after the drag entered and moved, as with the mouse.
      QDragEnterEvent enter(at, Qt::CopyAction, data.get(), Qt::LeftButton, Qt::NoModifier);
      QApplication::sendEvent(_window, &enter);
      QDragMoveEvent move(at, Qt::CopyAction, data.get(), Qt::LeftButton, Qt::NoModifier);
      QApplication::sendEvent(_window, &move);
      QDropEvent event(QPointF(at), Qt::CopyAction, data.get(), Qt::LeftButton, Qt::NoModifier);
      QApplication::sendEvent(_window, &event);
      return move.isAccepted() && event.isAccepted();
    };
    QVERIFY(drop(fixture, {QStringLiteral("Base plate"), QStringLiteral("Pin pair")}, assembly));
    QCOMPARE(assembly->model()->partInstances().size(), size_t(5));
    QCOMPARE(_window->currentTab(), fixture);                         // the drag's source stays current
    QVERIFY(!drop(fixture, {QStringLiteral("Base plate")}, fixture)); // onto a file: refused
    QCOMPARE(fixture->model()->partInstances().size(), size_t(5));

    // Exploded: the edit commands are off; an undo puts the parts back together first.
    QTabWidget* tabsB = _window->findChild<QTabWidget*>(QStringLiteral("modelTabs2"));
    QVERIFY(tabsB != nullptr);
    _window->activatePane(_window->findChild<sc::app::TabPane*>(QStringLiteral("paneB")));
    QCOMPARE(_window->currentTab(), assembly);
    tree->selectionModel()->select(tree->model()->index(0, 0, tree->model()->index(0, 0)),
                                   QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    QVERIFY(duplicate->isEnabled());
    _window->setExploded(true);
    QVERIFY(_window->isExploded());
    QVERIFY(!duplicate->isEnabled());
    undo->trigger();
    QVERIFY(!_window->isExploded());
    QCOMPARE(assembly->model()->partInstances().size(), size_t(0));
  }

  // docs/designs/assembly-editor.md, Phase 3: the Placement dock and the gizmo move instances.
  void placementDockAndGizmoPlaceInstances() {
    auto* undo = _window->findChild<QAction*>(QStringLiteral("undoAction"));
    auto* tree = _window->findChild<QTreeView*>(QStringLiteral("assemblyTreeView"));
    auto* dock = _window->findChild<QDockWidget*>(QStringLiteral("PlacementDock"));
    auto* panel = _window->findChild<sc::app::PlacementPanel*>();
    QAction* distance = menuAction(*_window, QStringLiteral("&Measure"), QStringLiteral("&Distance"));
    QVERIFY(undo && tree && dock && panel && distance);
    const auto spin = [panel](const char* name) {
      return panel->findChild<QDoubleSpinBox*>(QLatin1String(name));
    };

    openFixture();
    QVERIFY(!dock->isVisible()); // a file has nothing to place
    {                            // the plate and the pairs, each its own instance in the assembly
      QItemSelection rows;
      const QModelIndex fixtureRoot = tree->model()->index(0, 0);
      rows.select(tree->model()->index(0, 0, fixtureRoot),
                  tree->model()->index(tree->model()->rowCount(fixtureRoot) - 1, 0, fixtureRoot));
      tree->selectionModel()->select(rows, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    }
    sc::app::ModelTab* assembly = _window->addSelectionToAssembly(nullptr);
    QVERIFY(assembly != nullptr);
    QVERIFY(dock->isVisible());
    QVERIFY(assembly->placementGizmo()->isShown()); // on what was added
    tree->clearSelection();
    QVERIFY(!assembly->placementGizmo()->isShown());
    QCOMPARE(panel->target().count, 0);

    // The first pair: at (10, 10, 10) under the root.
    const auto pairRow = [tree] {
      QAbstractItemModel* model = tree->model();
      const QModelIndex root = model->index(0, 0);
      for (int row = 0; row < model->rowCount(root); ++row) {
        if (model->index(row, 0, root).data().toString() == QStringLiteral("Pin pair")) {
          return model->index(row, 0, root);
        }
      }
      return QModelIndex();
    };
    tree->selectionModel()->select(pairRow(),
                                   QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    QCOMPARE(panel->target().count, 1);
    QCOMPARE(spin("placementX")->value(), 10.0);
    QVERIFY(assembly->placementGizmo()->isShown());
    auto* proxy = qobject_cast<QSortFilterProxyModel*>(tree->model());
    QVERIFY(proxy != nullptr);
    const std::string pairId =
        assembly->model()->pathId(assembly->treeModel()->nodeId(proxy->mapToSource(pairRow())));
    const auto pairAt = [&] {
      const auto& model = *assembly->model();
      return model.node(model.nodeForPathId(pairId)).location.Transformation().TranslationPart();
    };

    // Typed: X 40, one undo step, and a move keeps the snapshot's document.
    const auto document = assembly->model()->document();
    spin("placementX")->setValue(40.0);
    Q_EMIT spin("placementX")->editingFinished();
    QCOMPARE(pairAt().X(), 40.0);
    QVERIFY(undo->text().contains(QStringLiteral("Place Pin pair")));
    QCOMPARE(assembly->model()->document(), document);
    QCOMPARE(panel->target().count, 1); // still selected
    QCOMPARE(spin("placementX")->value(), 40.0);

    // Move by 5 along Y.
    spin("placementMoveY")->setValue(5.0);
    panel->findChild<QPushButton*>(QStringLiteral("placementMoveButton"))->click();
    QCOMPARE(pairAt().Y(), 15.0);
    undo->trigger();
    QCOMPARE(pairAt().Y(), 10.0);
    QCOMPARE(pairAt().X(), 40.0);

    // A pin picked in the view selects its pair: that is what the handles move.
    const auto& model = *assembly->model();
    const sc::core::NodeId pin = model.node(model.nodeForPathId(pairId)).children.at(1);
    assembly->scene()->select({pin});
    Q_EMIT assembly->viewportSelectionChanged();
    QCOMPARE(panel->target().count, 1);
    QCOMPARE(panel->target().name, QStringLiteral("Pin pair"));

    // Measuring takes the clicks: the handles go, and come back after.
    distance->trigger();
    QVERIFY(!assembly->placementGizmo()->isShown());
    menuAction(*_window, QStringLiteral("&Measure"), QStringLiteral("&Stop Measuring"))->trigger();
    tree->selectionModel()->select(pairRow(),
                                   QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    QVERIFY(assembly->placementGizmo()->isShown());

    // Saved after moves: the file has the new placement.
    const QString savedPath = QString::fromStdString(sc::test::tempPath("main_window_placed.step"));
    QVERIFY(_window->saveAssembly(assembly, savedPath, sc::core::LengthUnit::Millimeter));
    const auto reread = sc::core::importStep(savedPath.toStdString(), {false, false, {}});
    QVERIFY(reread.ok);
    const sc::core::AssemblyIndex rereadIndex(reread.document);
    bool found = false;
    for (const sc::core::AssemblyNode& node : rereadIndex.nodes()) {
      if (node.depth == 1 && node.name == "Pin pair" && !found) {
        found = true;
        QCOMPARE(node.location.Transformation().TranslationPart().X(), 40.0);
      }
    }
    QVERIFY(found);
  }

  // docs/designs/assembly-editor.md, Phase 4: Mate moves a part's instance onto another, once.
  void mateMovesAnInstanceOntoAnotherPart() {
    auto* undo = _window->findChild<QAction*>(QStringLiteral("undoAction"));
    auto* tree = _window->findChild<QTreeView*>(QStringLiteral("assemblyTreeView"));
    auto* panel = _window->findChild<sc::app::PlacementPanel*>();
    QAction* mate = menuAction(*_window, QStringLiteral("&Edit"), QStringLiteral("&Mate"));
    QVERIFY(undo && tree && panel && mate);
    openFixture();
    QVERIFY(!mate->isEnabled()); // a file is not edited
    {
      QItemSelection rows; // the plate and the first pair
      const QModelIndex fixtureRoot = tree->model()->index(0, 0);
      rows.select(tree->model()->index(0, 0, fixtureRoot), tree->model()->index(1, 0, fixtureRoot));
      tree->selectionModel()->select(rows, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    }
    sc::app::ModelTab* assembly = _window->addSelectionToAssembly(nullptr);
    QVERIFY(assembly != nullptr);
    QVERIFY(mate->isEnabled());
    const auto node = [assembly](const std::string& name) {
      for (const sc::core::AssemblyNode& candidate : assembly->model()->nodes()) {
        if (candidate.name == name) {
          return candidate.id;
        }
      }
      return sc::core::NoNode;
    };
    const std::string pairId = assembly->model()->pathId(node("Pin pair"));
    const auto pairZ = [&] {
      const auto& model = *assembly->model();
      return model.node(model.nodeForPathId(pairId)).location.Transformation().TranslationPart().Z();
    };
    // Lift the pair off the plate first.
    QVERIFY(assembly->editor()->transform({pairId}, [] {
      gp_Trsf up;
      up.SetTranslation(gp_Vec(0, 0, 50));
      return up;
    }()));
    assembly->recordEdit(QStringLiteral("Lift"));
    QCOMPARE(pairZ(), 60.0);

    // A flat face of a part, facing 'normal', as the measure tool would pick it.
    const auto faceFacing = [assembly](sc::core::NodeId part, const gp_Dir& normal) {
      sc::core::Pick pick;
      pick.part = part;
      for (TopExp_Explorer face(assembly->model()->worldShape(part), TopAbs_FACE); face.More(); face.Next()) {
        const auto plane = sc::core::measure::planeOfFace(face.Current());
        if (plane && plane->Axis().Direction().Angle(normal) < 1e-9) {
          pick.shape = face.Current();
          pick.point = plane->Location();
        }
      }
      return pick;
    };
    const sc::core::NodeId plate = node("Base plate");
    const sc::core::NodeId pin = assembly->model()->node(node("Pin pair")).children.at(0);
    const sc::core::Pick pinBottom = faceFacing(pin, gp::DZ().Reversed());
    const sc::core::Pick plateTop = faceFacing(plate, gp::DZ());
    QVERIFY(!pinBottom.shape.IsNull() && !plateTop.shape.IsNull());

    mate->trigger();
    QVERIFY(assembly->measureTool()->isCollecting());
    _window->onMatePicked({plateTop, faceFacing(plate, gp::DZ().Reversed())}); // both on the plate
    QCOMPARE(pairZ(), 60.0);
    QVERIFY(assembly->measureTool()->isCollecting()); // still picking

    // The pin's bottom onto the plate's top: the pair moves, back down onto the plate.
    _window->onMatePicked({pinBottom, plateTop});
    QVERIFY(!assembly->measureTool()->isCollecting());
    QCOMPARE(pairZ(), 10.0);
    QVERIFY(undo->text().contains(QStringLiteral("Mate Pin pair")));
    auto* mateBox = panel->findChild<QGroupBox*>(QStringLiteral("placementMate"));
    QVERIFY(mateBox != nullptr && mateBox->isVisibleTo(panel));

    // An offset: the same mate, 5 mm apart, still one undo step.
    auto* offset = panel->findChild<QDoubleSpinBox*>(QStringLiteral("placementMateOffset"));
    offset->setValue(5.0);
    Q_EMIT offset->editingFinished();
    QCOMPARE(pairZ(), 15.0);
    QVERIFY(mateBox->isVisibleTo(panel));
    // Flip: the pin's bottom faces up, on the plate's top plane: the pins hang below it.
    panel->findChild<QCheckBox*>(QStringLiteral("placementMateFlip"))->setChecked(true);
    const auto& flipped = *assembly->model();
    const gp_Dir pinAxis =
        gp::DZ().Transformed(flipped.node(flipped.nodeForPathId(pairId)).location.Transformation());
    QVERIFY(pinAxis.Angle(gp::DZ().Reversed()) < 1e-9);
    undo->trigger();
    QCOMPARE(pairZ(), 60.0); // back where it was before the mate
    QVERIFY(undo->text().contains(QStringLiteral("Lift")));
    QVERIFY(!mateBox->isVisibleTo(panel)); // the mate is no longer the last edit
  }

  // docs/designs/assembly-editor.md, Phase 5: sub-assemblies in the tree, and Make Unique.
  void subAssembliesAreGroupedRenamedMovedAndMadeUnique() {
    auto* undo = _window->findChild<QAction*>(QStringLiteral("undoAction"));
    auto* tree = _window->findChild<QTreeView*>(QStringLiteral("assemblyTreeView"));
    QAction* group = menuAction(*_window, QStringLiteral("&Edit"), QStringLiteral("&Group"));
    QAction* ungroup = menuAction(*_window, QStringLiteral("&Edit"), QStringLiteral("U&ngroup"));
    QAction* unique = menuAction(*_window, QStringLiteral("&Edit"), QStringLiteral("Make &Unique"));
    QVERIFY(undo && tree && group && ungroup && unique);
    // The rows under the root, by name (the first with that name).
    const auto rows = [tree](const QStringList& names) {
      QItemSelection selection;
      QAbstractItemModel* model = tree->model();
      const QModelIndex root = model->index(0, 0);
      QStringList found;
      for (int row = 0; row < model->rowCount(root); ++row) {
        const QModelIndex child = model->index(row, 0, root);
        if (names.contains(child.data().toString()) && !found.contains(child.data().toString())) {
          found.append(child.data().toString());
          selection.select(child, child);
        }
      }
      return selection;
    };
    const auto select = [tree](const QItemSelection& selection) {
      tree->selectionModel()->select(selection,
                                     QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    };
    const auto rootRows = [tree] { return tree->model()->rowCount(tree->model()->index(0, 0)); };

    openFixture();
    QVERIFY(!group->isEnabled());
    { // the plate and both pairs
      QItemSelection all;
      const QModelIndex fixtureRoot = tree->model()->index(0, 0);
      all.select(tree->model()->index(0, 0, fixtureRoot), tree->model()->index(2, 0, fixtureRoot));
      select(all);
    }
    sc::app::ModelTab* assembly = _window->addSelectionToAssembly(nullptr);
    QVERIFY(assembly != nullptr);
    QCOMPARE(rootRows(), 3);

    // Group the plate and the first pair: two rows under the root, the group selected.
    select(rows({QStringLiteral("Base plate"), QStringLiteral("Pin pair")}));
    QVERIFY(group->isEnabled());
    QVERIFY(ungroup->isEnabled() == false); // two instances
    group->trigger();
    QCOMPARE(rootRows(), 2);
    QCOMPARE(tree->selectionModel()->selectedRows().size(), 1);
    QCOMPARE(tree->selectionModel()->selectedRows().front().data().toString(), QStringLiteral("Group 1"));
    QVERIFY(undo->text().contains(QStringLiteral("Group")));
    QCOMPARE(assembly->model()->partInstances().size(), size_t(5));

    // Rename it; then ungroup: three rows again, the parts selected.
    QVERIFY(_window->renameSelected(QStringLiteral("Clamp"), false));
    QCOMPARE(tree->selectionModel()->selectedRows().front().data().toString(), QStringLiteral("Clamp"));
    QVERIFY(ungroup->isEnabled());
    ungroup->trigger();
    QCOMPARE(rootRows(), 3);
    QCOMPARE(tree->selectionModel()->selectedRows().size(), 2);

    // The pairs share a definition: Make Unique is offered, and stops the sharing.
    select(rows({QStringLiteral("Pin pair")}));
    QVERIFY(unique->isEnabled());
    const sc::core::NodeId before =
        assembly->treeModel()->nodeId(qobject_cast<QSortFilterProxyModel*>(tree->model())
                                          ->mapToSource(tree->selectionModel()->selectedRows().front()));
    QCOMPARE(assembly->model()->instanceCount(before), 2);
    unique->trigger();
    const sc::core::NodeId after =
        assembly->treeModel()->nodeId(qobject_cast<QSortFilterProxyModel*>(tree->model())
                                          ->mapToSource(tree->selectionModel()->selectedRows().front()));
    QCOMPARE(assembly->model()->instanceCount(after), 1);
    QVERIFY(!unique->isEnabled()); // nothing shared any more

    // Drop the plate on a pair's row in the tree: it moves into the pair.
    QAbstractItemModel* proxy = tree->model();
    const QModelIndexList plateRows = rows({QStringLiteral("Base plate")}).indexes();
    QVERIFY(!plateRows.isEmpty());
    std::unique_ptr<QMimeData> data(proxy->mimeData({plateRows.front()}));
    const QModelIndex pairRow = rows({QStringLiteral("Pin pair")}).indexes().front();
    // A drop onto a row arrives as row -1, column -1 (what QTreeView sends; the proxy maps it).
    QVERIFY(proxy->canDropMimeData(data.get(), Qt::CopyAction, -1, -1, pairRow));
    QVERIFY(!proxy->canDropMimeData(data.get(), Qt::CopyAction, -1, -1, plateRows.front())); // onto a part
    QVERIFY(proxy->dropMimeData(data.get(), Qt::CopyAction, -1, -1, pairRow));
    QCOMPARE(rootRows(), 2);
    QVERIFY(undo->text().contains(QStringLiteral("Move into Pin pair")));
    QCOMPARE(assembly->model()->partInstances().size(), size_t(5));
    undo->trigger();
    QCOMPARE(rootRows(), 3);
  }

  // docs/designs/assembly-editor.md, Phase 6: pattern copies, one undo step, the copies selected.
  void patternsCopyTheSelectedInstances() {
    auto* undo = _window->findChild<QAction*>(QStringLiteral("undoAction"));
    auto* tree = _window->findChild<QTreeView*>(QStringLiteral("assemblyTreeView"));
    QAction* pattern = menuAction(*_window, QStringLiteral("&Edit"), QStringLiteral("&Pattern..."));
    QVERIFY(undo && tree && pattern);
    openFixture();
    QVERIFY(!pattern->isEnabled());
    tree->selectionModel()->select(tree->model()->index(1, 0, tree->model()->index(0, 0)), // the first pair
                                   QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    sc::app::ModelTab* assembly = _window->addSelectionToAssembly(nullptr);
    QVERIFY(assembly != nullptr);
    QVERIFY(pattern->isEnabled()); // the pair is selected
    sc::core::PatternSpec spec;
    spec.direction = gp::DY();
    spec.count = 4;
    spec.spacing = 30.0;
    QVERIFY(_window->patternSelected(spec));
    QCOMPARE(assembly->model()->partInstances().size(), size_t(8));
    QCOMPARE(tree->selectionModel()->selectedRows().size(), 3); // the copies
    QVERIFY(undo->text().contains(QStringLiteral("Pattern 3 copies")));
    undo->trigger();
    QCOMPARE(assembly->model()->partInstances().size(), size_t(2));
  }

  // The Delete key removes assembly instances only from the tree or the view: the Markup and
  // Measurements panels keep it for their rows (docs/designs/assembly-editor.md).
  void deleteKeyActsWhereTheFocusIs() {
    auto* tree = _window->findChild<QTreeView*>(QStringLiteral("assemblyTreeView"));
    QVERIFY(tree != nullptr);
    openFixture();
    tree->selectionModel()->select(tree->model()->index(0, 0, tree->model()->index(0, 0)), // the plate
                                   QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    sc::app::ModelTab* assembly = _window->addSelectionToAssembly(nullptr);
    QVERIFY(assembly != nullptr);
    QCOMPARE(assembly->model()->partInstances().size(), size_t(1));

    // A note, chosen in the Markup panel: Delete there removes the note, not the plate.
    sc::core::MarkupNote note;
    note.text = "Check the fit";
    note.part = assembly->model()->pathId(assembly->model()->partInstances().front());
    note.point = gp_Pnt(50, 30, 10);
    const int id = _window->addMarkupNote(note);
    QVERIFY(id > 0);
    tree->selectionModel()->select(tree->model()->index(0, 0, tree->model()->index(0, 0)),
                                   QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    auto* dock = _window->findChild<QDockWidget*>(QStringLiteral("MarkupDock"));
    QVERIFY(dock != nullptr);
    dock->show();
    dock->raise(); // it shares its place with the PMI panel
    _window->activateWindow();
    QVERIFY(QTest::qWaitForWindowActive(_window));
    auto* list = dock->findChild<QListWidget*>();
    QVERIFY(list != nullptr);
    QVERIFY(list->count() >= 1);
    list->setCurrentRow(0);
    list->setFocus();
    QTRY_VERIFY(list->hasFocus());
    QTest::keyClick(list, Qt::Key_Delete);
    QCOMPARE(assembly->model()->partInstances().size(), size_t(1)); // the plate is still there
    QVERIFY(_window->markup().empty());

    // In the tree, Delete removes the selected instance.
    tree->setFocus();
    QTRY_VERIFY(tree->hasFocus());
    tree->selectionModel()->select(tree->model()->index(0, 0, tree->model()->index(0, 0)),
                                   QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    QTest::keyClick(tree, Qt::Key_Delete);
    QCOMPARE(assembly->model()->partInstances().size(), size_t(0));
  }

private:
  // The current tab's measure tool: each open file has its own.
  MeasureTool* tool() const { return _window->currentTab()->measureTool(); }

  // Opens the menu of the tab at 'index' and chooses the item 'text' (none: closes the menu),
  // listing its items and the enabled ones. False when no menu or item was found.
  bool chooseFromTabMenu(QTabWidget* tabs, int index, const QString& text, QStringList* items = nullptr,
                         QStringList* enabled = nullptr) {
    bool found = false;
    QTimer chooser;
    chooser.setInterval(10);
    connect(&chooser, &QTimer::timeout, this, [&] {
      auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
      if (menu == nullptr) {
        return;
      }
      chooser.stop();
      QAction* chosen = nullptr;
      for (QAction* action : menu->actions()) {
        if (action->isSeparator()) {
          continue;
        }
        if (items != nullptr) {
          items->append(action->text());
        }
        if (enabled != nullptr && action->isEnabled()) {
          enabled->append(action->text());
        }
        if (action->text() == text) {
          chosen = action;
        }
      }
      found = text.isEmpty() || chosen != nullptr;
      menu->close();
      if (chosen != nullptr) {
        chosen->trigger();
      }
    });
    chooser.start();
    QTabBar* bar = tabs->tabBar();
    const QPoint pos = bar->tabRect(index).center();
    QContextMenuEvent event(QContextMenuEvent::Mouse, pos, bar->mapToGlobal(pos));
    QApplication::sendEvent(bar, &event); // returns once the menu has closed
    chooser.stop();
    return found;
  }

  // Clicks 'button' on the message box shown now, if any. True if one was there.
  static bool closeMessageBox(QMessageBox::StandardButton button) {
    auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
    if (box == nullptr || box->button(button) == nullptr) {
      return false;
    }
    box->button(button)->click();
    return true;
  }

  // Runs 'action', answering the save prompt it shows with 'button'. False without a prompt.
  bool answerSavePrompt(QMessageBox::StandardButton button, const std::function<void()>& action) {
    bool answered = false;
    QTimer answer;
    answer.setInterval(20);
    connect(&answer, &QTimer::timeout, this, [&] {
      auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
      if (box != nullptr && box->objectName() == QStringLiteral("savePrompt")) {
        answer.stop();
        answered = closeMessageBox(button);
      }
    });
    answer.start();
    action();
    answer.stop();
    return answered;
  }

  // Opens the fixture in a tab of its own, or shows its tab if it is open already.
  void openFixture() { openModel(_path); }

  void openModel(const QString& path) {
    _window->openFileWhenReady(path); // GL is ready (init), so the import starts now
    // The finished job is deleted; that is the end of onImportFinished.
    QTRY_VERIFY_WITH_TIMEOUT(_window->findChild<sc::app::ImportJob*>() == nullptr, 60000);
    QVERIFY(_close->isEnabled());
    QCOMPARE(QFileInfo(_window->currentTab()->path()).canonicalFilePath(),
             QFileInfo(path).canonicalFilePath());
  }

  QString _path;
  QString _igesPath;
  QString _stlPath;
  QString _revisionPath;
  QString _samePlacePath;
  MainWindow* _window = nullptr;
  MeasurementsPanel* _panel = nullptr;
  QAction* _close = nullptr;
  QAction* _mass = nullptr;
};

int main(int argc, char** argv) {
#if defined(__linux__)
  if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) {
    qputenv("QT_QPA_PLATFORM", "xcb");
  }
  if (qEnvironmentVariableIsEmpty("QT_XCB_GL_INTEGRATION")) {
    qputenv("QT_XCB_GL_INTEGRATION", "xcb_glx");
  }
#endif
  QCoreApplication::setAttribute(Qt::AA_ShareOpenGLContexts);
  sc::render::OcctViewport::configureDefaultSurfaceFormat();
  QApplication app(argc, argv);
  MainWindowTest test;
  return QTest::qExec(&test, argc, argv);
}

#include "test_main_window.moc"
