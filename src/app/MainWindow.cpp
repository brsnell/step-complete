#include "app/MainWindow.h"

#include "app/AboutDialog.h"
#include "app/AssemblyFilterProxy.h"
#include "app/AssemblyTreeModel.h"
#include "app/CameraLink.h"
#include "app/ClashDialog.h"
#include "app/ClashJob.h"
#include "app/ClashPanel.h"
#include "app/ComparisonJob.h"
#include "app/ComparisonPanel.h"
#include "app/CrashHandler.h"
#include "app/CrashReports.h"
#include "app/ExplodePanel.h"
#include "app/ExportGeometryDialog.h"
#include "app/ExportImageDialog.h"
#include "app/ExportJob.h"
#include "app/GeometryCheckJob.h"
#include "app/GeometryCheckPanel.h"
#include "app/ImportJob.h"
#include "app/MarkupJson.h"
#include "app/MarkupPanel.h"
#include "app/MaterialDialog.h"
#include "app/MeasurementsPanel.h"
#include "app/PartsListDialog.h"
#include "app/PatternDialog.h"
#include "app/PlacementPanel.h"
#include "app/PmiPanel.h"
#include "app/PreferencesDialog.h"
#include "app/PropertiesPanel.h"
#include "app/SaveJob.h"
#include "app/SavedViewsDialog.h"
#include "app/SectionPanel.h"
#include "app/TabPane.h"
#include "app/ThicknessJob.h"
#include "app/ThicknessPanel.h"
#include "core/AssemblyEditor.h"
#include "core/FileFormat.h"
#include "core/Memory.h"
#include "core/OcctInfo.h"
#include "core/Version.h"
#include "render/ComparisonScene.h"
#include "render/MarkupScene.h"
#include "render/MeasureTool.h"
#include "render/OcctViewport.h"
#include "render/PlacementGizmo.h"
#include "render/PmiScene.h"
#include "render/SceneManager.h"
#include "render/SceneStyle.h"
#include "render/SectionTool.h"
#include "render/ThicknessScene.h"

#include <BRepBndLib.hxx>
#include <Bnd_Box.hxx>
#include <Graphic3d_Camera.hxx>
#include <StdSelect_ViewerSelector3d.hxx>
#include <V3d_View.hxx>

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QColorDialog>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDockWidget>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QEventLoop>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QHeaderView>
#include <QInputDialog>
#include <QJsonDocument>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QProcess>
#include <QProgressDialog>
#include <QPushButton>
#include <QSaveFile>
#include <QSettings>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTimer>
#include <QTreeView>
#include <QUndoGroup>
#include <QUndoStack>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <set>
#include <unordered_map>
#include <utility>

namespace sc::app {

namespace {

constexpr int MaxRecentFiles = 10;
constexpr double Transparency = 0.6;
const char* const RecentFilesKey = "recentFiles";
const char* const LastDirKey = "lastOpenDir";
const char* const MeasureUnitKey = "measure/lengthUnit";
const char* const MeasureDecimalsKey = "measure/decimals";
const char* const MeasureMassUnitKey = "measure/massUnit";
const char* const MeasureAngleUnitKey = "measure/angleUnit";

// The Open dialog's filters, also used by File > Compare With.
QString openFilters() {
  return MainWindow::tr("Models (*.step *.stp *.stpz *.p21 *.igs *.iges *.stl *.obj *.gltf *.glb);;"
                        "STEP files (*.step *.stp *.stpz *.p21);;IGES files (*.igs *.iges);;"
                        "Mesh files (*.stl *.obj *.gltf *.glb);;All files (*)");
}

// A file the importer reads, by its name (the importer itself goes by the content).
bool isCadFile(const QString& path) {
  return core::formatFromExtension(path.toUtf8().toStdString()) != core::FileFormat::Unknown;
}

QString severityLabel(core::ImportMessage::Severity severity) {
  switch (severity) {
  case core::ImportMessage::Severity::Error:
    return QObject::tr("Error");
  case core::ImportMessage::Severity::Warning:
    return QObject::tr("Warning");
  default:
    return QObject::tr("Info");
  }
}

} // namespace

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
  setWindowTitle(QString::fromUtf8(core::AppName));
  resize(1280, 800);
  setAcceptDrops(true);

  // Each open file is a tab; with none open, the window shows the empty page: a tab without a
  // model, whose viewport also tells at startup whether OpenGL works.
  _emptyTab = new ModelTab(this);
  _emptyTab->setObjectName(QStringLiteral("emptyModelTab"));
  _tab = _emptyTab;
  connectTab(_emptyTab);
  connect(_emptyTab->viewport(), &render::OcctViewport::glInitialized, this, &MainWindow::onGlInitialized);
  // The open files' tabs are in panes (docs/designs/side-by-side-views.md): one, until split.
  _panes = new QSplitter(Qt::Horizontal, this);
  _panes->setObjectName(QStringLiteral("modelPanes"));
  _panes->setChildrenCollapsible(false);
  _paneA = createPane(QStringLiteral("modelTabs"));
  _paneA->setObjectName(QStringLiteral("paneA"));
  _activePane = _paneA;
  _cameraLink = new CameraLink(this);
  _pages = new QStackedWidget(this);
  _pages->addWidget(_emptyTab);
  _pages->addWidget(_panes);
  setCentralWidget(_pages);

  // Centered hint on the empty page.
  _emptyHint = new QLabel(tr("Open a STEP file (%1) or drop one here")
                              .arg(QKeySequence(QKeySequence::Open).toString(QKeySequence::NativeText)),
                          _emptyTab->viewport());
  _emptyHint->setAlignment(Qt::AlignCenter);
  _emptyHint->setAttribute(Qt::WA_TransparentForMouseEvents);
  _emptyHint->setStyleSheet(QStringLiteral("color: #3c4450; font-size: 15px; background: transparent;"));
  auto* hintLayout = new QVBoxLayout(_emptyTab->viewport());
  hintLayout->addWidget(_emptyHint);

  _glStatus = new QLabel(this);
  _unitStatus = new QLabel(this);
  statusBar()->addPermanentWidget(_unitStatus);
  statusBar()->addPermanentWidget(_glStatus);

  createDocks();
  createActions();
  updateActions();
}

// Connects a tab's view and tools to the window. The handlers act on the current tab.
void MainWindow::connectTab(ModelTab* tab) {
  connect(tab->measureTool(), &render::MeasureTool::measured, this, &MainWindow::onMeasured);
  connect(tab->measureTool(), &render::MeasureTool::picksCollected, this, &MainWindow::onMatePicked);
  connect(tab->measureTool(), &render::MeasureTool::pickProgress, this, &MainWindow::onPickProgress);
  connect(tab->treeModel(), &AssemblyTreeModel::visibilityRequested, this, &MainWindow::setNodeVisible);
  connect(tab, &ModelTab::viewportSelectionChanged, this, &MainWindow::onViewportSelectionChanged);
  // A press in the other pane's view: that file becomes current before the press acts.
  connect(tab, &ModelTab::viewPressed, this, [this, tab] {
    if (tab != _tab && paneOf(tab) != nullptr) {
      activateTab(tab);
    }
  });
  // After the connection above: the window ignores a note pick's face selection first.
  tab->createMarkupScene();
  // Witnesses and PMI are sized in device pixels: rebuild them on a screen with other scaling.
  connect(tab->viewport(), &render::OcctViewport::devicePixelRatioChanged, this,
          [this, tab] { onDevicePixelRatioChanged(tab); });
  tab->viewport()->setContextMenuPolicy(Qt::CustomContextMenu);
  connect(tab->viewport(), &QWidget::customContextMenuRequested, this,
          [this](const QPoint& pos) { showContextMenu(_tab->viewport(), pos); });

  // Plane on a picked face (docs/designs/angled-section-planes.md). One tool owns clicks at a
  // time: a pick stops measuring, and starting a measurement cancels a pick (setMeasureMode).
  connect(tab->sectionTool(), &render::SectionTool::pickStarted, this, [this](int index) {
    collapseExplode(); // the face is picked on the assembled model
    if (_tab->measureTool()->isActive()) {
      setMeasureMode(-1); // before the tool makes faces pickable
    }
    _tab->markupScene()->cancelNotePick();
    setSketching(false);
    statusBar()->showMessage(tr("Click a flat face for plane %1 (Esc cancels).").arg(index + 1));
    updateActions();
  });
  connect(tab->sectionTool(), &render::SectionTool::pickRejected, this, [this] {
    statusBar()->showMessage(
        tr("Pick a flat face for plane %1 (Esc cancels).").arg(_tab->sectionTool()->pickingPlane() + 1));
  });
  connect(tab->sectionTool(), &render::SectionTool::pickEnded, this, [this](int index, bool picked) {
    if (picked) {
      statusBar()->showMessage(tr("Plane %1 is on the picked face.").arg(index + 1), 5000);
      if (_sectionAction != nullptr) {
        const QSignalBlocker blocker(_sectionAction);
        _sectionAction->setChecked(_tab->sectionTool()->isActive());
      }
    } else {
      statusBar()->clearMessage();
    }
    _tab->viewport()->invalidateScene();
    updateActions();
  });
  connect(tab->viewport(), &render::OcctViewport::hoverUpdated, this, &MainWindow::onThicknessHover);

  // One tool owns clicks at a time: placing a note stops measuring and the section pick, and
  // the colored views, whose parts have no faces to pick.
  connect(tab->markupScene(), &render::MarkupScene::notePickStarted, this, [this] {
    if (_tab->measureTool()->isActive()) {
      setMeasureMode(-1);
    }
    _tab->sectionTool()->cancelPick();
    setSketching(false);
    if (_tab->thicknessScene()->isShown() || _tab->checks().thicknessJob) {
      stopThickness();
    }
    if (_tab->comparisonScene()->isShown() || _tab->checks().comparisonJob) {
      stopComparison();
    }
    statusBar()->showMessage(tr("Click a face to pin the note to (Esc cancels)."));
    updateActions();
  });
  connect(tab->markupScene(), &render::MarkupScene::notePicked, this, &MainWindow::onNotePicked);
  connect(tab->markupScene(), &render::MarkupScene::notePickEnded, this, [this](bool picked) {
    if (!picked) {
      statusBar()->clearMessage();
    }
    _tab->viewport()->invalidateScene();
    updateActions();
  });
  connect(tab->markupScene(), &render::MarkupScene::strokeDrawn, this,
          [this](const core::MarkupStroke& stroke) { addMarkupStroke(stroke); });
}

void MainWindow::showTreeOf(ModelTab* tab) {
  if (_treeView->model() == tab->treeProxy()) {
    return;
  }
  // A new model gets a new selection model; the old one is no longer used.
  QItemSelectionModel* previous = _treeView->selectionModel();
  _treeView->setModel(tab->treeProxy());
  delete previous;
  connect(_treeView->selectionModel(), &QItemSelectionModel::selectionChanged, this,
          &MainWindow::onTreeSelectionChanged);
}

void MainWindow::showImportSummaryOf(ModelTab* tab) {
  const ModelTab::ImportSummary& summary = tab->importSummary();
  if (tab->model()) {
    _properties->setModel(tab->model(), summary.stats, summary.elapsedSeconds);
  } else {
    _properties->clear();
  }
  _messages->clear();
  _messages->addItems(summary.messages);
  _unitStatus->setText(summary.unit.isEmpty() ? QString() : tr("File unit: %1").arg(summary.unit));
}

MainWindow::~MainWindow() {
  delete _import; // cancels and waits for a running import; each tab cancels its own checks
  // The panel and its dock still emit while child widgets are torn down; nothing may reach
  // syncMeasurementWitnesses once the tool is gone.
  disconnect(_measurements, nullptr, this, nullptr);
  disconnect(_undoGroup, nullptr, this, nullptr); // each tab's undo stack leaves it as the tab goes
  disconnect(_measurementsDock->toggleViewAction(), nullptr, this, nullptr);
  disconnect(_geometryCheck, nullptr, this, nullptr);
  disconnect(_geometryCheckDock->toggleViewAction(), nullptr, this, nullptr);
  disconnect(_clashPanel, nullptr, this, nullptr);
  disconnect(_clashDock->toggleViewAction(), nullptr, this, nullptr);
  disconnect(_thicknessPanel, nullptr, this, nullptr);
  disconnect(_comparisonPanel, nullptr, this, nullptr);
  disconnect(_markupPanel, nullptr, this, nullptr);
  for (TabPane* pane : panes()) {
    disconnect(pane, nullptr, this, nullptr);
  }
  // Each tab removes its presentations while its viewer exists; nothing of it may reach the
  // window meanwhile.
  _tab = nullptr;
  for (TabPane* pane : panes()) {
    while (pane->count() > 0) {
      deleteTab(pane->tabAt(0));
    }
  }
  deleteTab(_emptyTab);
}

// ---------------------------------------------------------------------------------
// Tabs (docs/designs/multiple-files.md)
// ---------------------------------------------------------------------------------

int MainWindow::openTabCount() const {
  int count = 0;
  for (TabPane* pane : panes()) {
    count += pane->count();
  }
  return count;
}

std::vector<ModelTab*> MainWindow::allTabs() const {
  std::vector<ModelTab*> tabs{_emptyTab};
  for (TabPane* pane : panes()) {
    for (ModelTab* tab : pane->modelTabs()) {
      tabs.push_back(tab);
    }
  }
  return tabs;
}

std::vector<TabPane*> MainWindow::panes() const {
  std::vector<TabPane*> result;
  for (int i = 0; i < _panes->count(); ++i) {
    if (auto* pane = qobject_cast<TabPane*>(_panes->widget(i))) {
      result.push_back(pane);
    }
  }
  return result;
}

TabPane* MainWindow::otherPane(TabPane* pane) const {
  if (!isSplit()) {
    return nullptr;
  }
  return pane == _paneA ? _paneB : _paneA;
}

TabPane* MainWindow::createPane(const QString& tabsObjectName) {
  auto* pane = new TabPane(tabsObjectName, _panes);
  connect(pane, &TabPane::currentChanged, this, &MainWindow::activateTab);
  connect(pane, &TabPane::closeRequested, this, &MainWindow::closeTab);
  connect(pane, &TabPane::menuRequested, this, &MainWindow::showTabMenu);
  connect(pane, &TabPane::activated, this, &MainWindow::activatePane);
  _panes->addWidget(pane);
  return pane;
}

void MainWindow::createSecondPane(Qt::Orientation orientation) {
  _panes->setOrientation(orientation);
  _paneB = createPane(QStringLiteral("modelTabs2"));
  _paneB->setObjectName(QStringLiteral("paneB"));
  const int length = orientation == Qt::Horizontal ? _panes->width() : _panes->height();
  _panes->setSizes({length / 2, length - length / 2});
}

void MainWindow::setActivePane(TabPane* pane) {
  _activePane = pane;
  for (TabPane* each : panes()) {
    each->setActive(isSplit() && each == pane);
  }
}

void MainWindow::updateCentralPage() {
  _pages->setCurrentWidget(_tab == _emptyTab && !isSplit() ? static_cast<QWidget*>(_emptyTab) : _panes);
}

void MainWindow::activatePane(TabPane* pane) {
  if (pane == nullptr || pane == _activePane) {
    return;
  }
  if (ModelTab* tab = pane->currentTab()) {
    activateTab(tab);
    return;
  }
  // An empty pane: no file is current, and the next one opened lands here.
  setActivePane(pane);
  activateTab(nullptr);
  updateActions();
}

void MainWindow::splitView(Qt::Orientation orientation) {
  if (isSplit() || openTabCount() == 0) {
    return;
  }
  TabPane* source = _activePane;
  createSecondPane(orientation);
  if (source->count() > 1 && source->contains(_tab)) {
    moveTab(_tab, _paneB);
  } else {
    activatePane(_paneB);
  }
  updateActions();
}

void MainWindow::moveToOtherPane(ModelTab* tab) {
  TabPane* from = paneOf(tab);
  if (from == nullptr) {
    return;
  }
  if (!isSplit()) {
    if (from->count() < 2) {
      return; // the pane it leaves would be empty at once
    }
    createSecondPane(Qt::Horizontal);
  }
  moveTab(tab, otherPane(from));
  updateActions();
}

void MainWindow::showOtherPane() {
  activatePane(otherPane(_activePane));
}

void MainWindow::setCamerasLinked(bool linked) {
  if (_linkCamerasAction->isChecked() != linked) {
    _linkCamerasAction->setChecked(linked); // updates the link
  }
}

bool MainWindow::areCamerasLinked() const {
  return _cameraLink->isLinked();
}

void MainWindow::updateCameraLink() {
  const auto shownView = [](TabPane* pane) -> render::OcctViewport* {
    ModelTab* tab = pane != nullptr ? pane->currentTab() : nullptr;
    return tab != nullptr ? tab->viewport() : nullptr;
  };
  render::OcctViewport* viewA = shownView(_paneA);
  render::OcctViewport* viewB = shownView(_paneB);
  if (_linkCamerasAction == nullptr || !_linkCamerasAction->isChecked() || viewA == nullptr ||
      viewB == nullptr) {
    _cameraLink->unlink();
    return;
  }
  const bool keepsA = _cameraLink->contains(viewA);
  const bool keepsB = _cameraLink->contains(viewB);
  if (keepsA && keepsB) {
    return;
  }
  // The view newly shown follows; when both are new (the link was just turned on), the view
  // that is not active follows the active one.
  render::OcctViewport* follower = nullptr;
  if (keepsA) {
    follower = viewB;
  } else if (keepsB) {
    follower = viewA;
  } else {
    follower = _activePane == _paneA ? viewB : viewA;
  }
  _cameraLink->link(follower == viewA ? viewB : viewA, follower);
}

void MainWindow::moveTab(ModelTab* tab, TabPane* to) {
  TabPane* from = paneOf(tab);
  if (from == nullptr || to == nullptr || from == to) {
    return;
  }
  from->removeTab(tab);
  to->addTab(tab, QString(), QString());
  refreshTabTitle(tab);
  activateTab(tab); // the moved file is current, in its new pane
  if (from->count() == 0) {
    unsplit(); // nothing is left on that side
  }
}

void MainWindow::unsplit() {
  if (!isSplit()) {
    return;
  }
  ModelTab* current = _tab;
  // The active pane's tabs first, then the other's, all in the first pane.
  std::vector<ModelTab*> order = _activePane->modelTabs();
  for (ModelTab* tab : otherPane(_activePane)->modelTabs()) {
    order.push_back(tab);
  }
  for (TabPane* pane : panes()) {
    for (ModelTab* tab : pane->modelTabs()) {
      pane->removeTab(tab);
    }
  }
  for (ModelTab* tab : order) {
    _paneA->addTab(tab, QString(), QString());
    refreshTabTitle(tab);
  }
  setCamerasLinked(false); // nothing to link
  // Deleted later: this may run inside one of the pane's own signals (a tab closed on its bar).
  TabPane* removed = _paneB;
  _paneB = nullptr;
  disconnect(removed, nullptr, this, nullptr);
  removed->hide();
  removed->setParent(nullptr);
  removed->deleteLater();
  setActivePane(_paneA);
  if (current != _emptyTab) {
    _paneA->setCurrentTab(current);
  } else {
    activateTab(_paneA->currentTab()); // the empty pane was active
  }
  updateCentralPage();
  updateActions();
}

TabPane* MainWindow::paneOf(ModelTab* tab) const {
  for (TabPane* pane : panes()) {
    if (pane->contains(tab)) {
      return pane;
    }
  }
  return nullptr;
}

ModelTab* MainWindow::tabForPath(const QString& path) const {
  const QString canonical = QFileInfo(path).canonicalFilePath();
  if (canonical.isEmpty()) {
    return nullptr;
  }
  for (ModelTab* tab : allTabs()) {
    if (tab != _emptyTab && QFileInfo(tab->path()).canonicalFilePath() == canonical) {
      return tab;
    }
  }
  return nullptr;
}

ModelTab* MainWindow::createTab() {
  auto* tab = new ModelTab(_activePane);
  connectTab(tab);
  connect(tab->viewport(), &render::OcctViewport::glInitialized, this,
          [this, tab](bool ok, const QString& message) { onTabGlInitialized(tab, ok, message); });
  tab->panelState().measurements.hint = tr("Choose a measurement from the Measure menu.");
  // What the window applies to every model: preferences, units, display style, frame rate.
  const ViewPreferences preferences = ViewPreferences::load();
  tab->viewport()->setBackground(preferences.background);
  tab->viewport()->setLighting(preferences.lighting);
  tab->viewport()->setMsaaSamples(preferences.antialiasing ? 4 : 0);
  tab->viewport()->setShowFrameRate(_frameRateAction->isChecked());
  if (QAction* style = _styleGroup->checkedAction()) {
    tab->scene()->setDisplayStyle(static_cast<render::DisplayStyle>(style->data().toInt()));
  }
  tab->measureTool()->setDisplayOptions(_measureOptions);
  tab->thicknessScene()->setUnit(_measureOptions.lengthUnit, _measureOptions.decimals);
  tab->comparisonScene()->setUnit(_measureOptions.lengthUnit, _measureOptions.decimals);
  return tab;
}

void MainWindow::onTabGlInitialized(ModelTab* tab, bool ok, const QString& message) {
  if (!ok) {
    QMessageBox::critical(this, tr("Graphics Error"), message);
    return;
  }
  tab->scheduleDeclutter(); // the PMI labels were laid out before the view had a size
}

void MainWindow::activateTab(ModelTab* tab) {
  ModelTab* target = tab != nullptr ? tab : _emptyTab;
  if (TabPane* pane = paneOf(target)) {
    if (pane != _activePane) {
      setActivePane(pane);
      updateActions(); // Next and Previous File count this pane's tabs
    }
    pane->setCurrentTab(target);
  }
  updateCameraLink();
  if (target == _tab) {
    return;
  }
  leaveTab();
  _tab = target;
  updateCentralPage();
  enterTab();
}

void MainWindow::leaveTab() {
  ModelTab* tab = _tab;
  // The tab's checks keep running and keep their results; the rows the panels showed come back
  // with the tab.
  ModelTab::Checks& checks = tab->checks();
  checks.geometryRow = _geometryCheck->currentIndex();
  checks.clashRow = _clashPanel->currentIndex();
  checks.comparisonRow = _comparisonPanel->currentRow();
  if (tab->thicknessScene()->isShown()) {
    checks.thicknessLimits = std::make_pair(_thicknessPanel->thinLimit(), _thicknessPanel->thickLimit());
  }
  if (_thicknessMarker) {
    tab->viewport()->setOverlayMarker(std::nullopt);
    _thicknessMarker = false;
  }
  // A face pick waits for a click in this view: it ends with the view.
  tab->sectionTool()->cancelPick();
  tab->markupScene()->cancelNotePick();
  ModelTab::PanelState& state = tab->panelState();
  state.measurements = _measurements->state();
  state.pmiFilter = _pmiPanel->filter();
  state.treeFilter = _treeFilter->text();
  state.treeExpanded = expandedTreeNodes();
  state.explodeDistance = _explodePanel->distance();
  state.showUnchanged = _comparisonPanel->showUnchanged();
}

void MainWindow::enterTab() {
  ModelTab* tab = _tab;
  const ModelTab::PanelState& state = tab->panelState();

  // Assembly tree: the tab's model, filter and expanded rows.
  showTreeOf(tab);
  {
    const QSignalBlocker blocker(_treeFilter);
    _treeFilter->setText(state.treeFilter);
  }
  restoreTreeExpansion(state.treeExpanded);
  showImportSummaryOf(tab);

  // PMI: the panel shows what the tab's PMI scene shows.
  _pmiPanel->setModel(tab->pmi());
  if (tab->pmi()) {
    std::vector<core::PmiId> hidden;
    for (const core::PmiItem& item : tab->pmi()->items()) {
      if (!tab->pmiScene()->isVisible(item.id)) {
        hidden.push_back(item.id);
      }
    }
    _pmiPanel->setVisible(hidden, false);
  }
  _pmiPanel->setFilter(state.pmiFilter);
  _pmiPanel->selectPmi(tab->pmiScene()->highlighted());

  _sectionPanel->setTool(tab->sectionTool());
  _measurements->setState(state.measurements); // and so the tab's witnesses
  _explodePanel->setDistance(state.explodeDistance);
  _explodePanel->setExploded(tab->isExploded());
  _explodePanel->setAvailable(!tab->cannotExplode());
  _comparisonPanel->setShowUnchanged(state.showUnchanged);
  showChecksOf(tab);
  refreshMarkup();
  onViewportSelectionChanged(); // the tree and Properties follow the tab's selection

  syncActionsToTab();
  rebuildSavedViewsMenu();
  _undoGroup->setActiveStack(tab->undoStack()); // null: Undo and Redo are disabled
  _placementDock->setVisible(tab->isAssembly());
  updatePlacement();
  refreshWindowTitle();
  setCrashContext(CrashContext::Model, crashModelContext(tab));
  statusBar()->clearMessage();
  updateActions();
}

void MainWindow::showChecksOf(ModelTab* tab) {
  const ModelTab::Checks& checks = tab->checks();
  // Restoring a row must not act as if the user chose it (zooming, the highlight): the tab's
  // highlight is still drawn in its scene.
  {
    const QSignalBlocker blocker(_geometryCheck);
    if (checks.geometryJob) {
      _geometryCheck->setRunning(checks.geometryProgress.percent, checks.geometryProgress.stage);
    } else if (checks.geometryResult && checks.checkedIndex) {
      _geometryCheck->setResult(*checks.geometryResult, *checks.checkedIndex);
      _geometryCheck->setCurrentIndex(checks.geometryRow);
    } else {
      _geometryCheck->clear();
    }
  }
  {
    const QSignalBlocker blocker(_clashPanel);
    if (checks.clashJob) {
      _clashPanel->setRunning(checks.clashProgress.percent, checks.clashProgress.stage);
    } else if (checks.clashResult && checks.clashIndex) {
      _clashPanel->setResult(*checks.clashResult, *checks.clashIndex, _measureOptions);
      _clashPanel->setCurrentIndex(checks.clashRow);
    } else {
      _clashPanel->clear();
    }
  }
  {
    const QSignalBlocker blocker(_thicknessPanel);
    if (checks.thicknessJob) {
      _thicknessPanel->setRunning(checks.thicknessProgress.percent, checks.thicknessProgress.stage);
    } else if (tab->thicknessScene()->isShown() && tab->thicknessScene()->result()) {
      _thicknessPanel->setResult(*tab->thicknessScene()->result(), _measureOptions);
      if (checks.thicknessLimits) {
        _thicknessPanel->setLimits(checks.thicknessLimits->first, checks.thicknessLimits->second);
      }
    } else {
      _thicknessPanel->clear();
    }
  }
  {
    const QSignalBlocker blocker(_comparisonPanel);
    if (checks.comparisonJob) {
      _comparisonPanel->setRunning(checks.comparisonProgress.percent, checks.comparisonProgress.stage);
    } else if (tab->comparisonScene()->isShown() && tab->comparisonScene()->result()) {
      _comparisonPanel->setResult(tab->comparisonScene()->result(),
                                  QFileInfo(checks.comparisonPath).fileName(), _measureOptions);
      _comparisonPanel->setCurrentRow(checks.comparisonRow);
    } else if (!checks.comparisonError.isEmpty()) {
      _comparisonPanel->setError(checks.comparisonError);
    } else {
      _comparisonPanel->clear();
    }
  }
}

void MainWindow::syncActionsToTab() {
  ModelTab* tab = _tab;
  const std::optional<core::MeasureMode> mode =
      tab->measureTool()->isCollecting() ? std::nullopt : tab->measureTool()->mode(); // Mate is not measuring
  for (QAction* action : _measureGroup->actions()) {
    action->setChecked(mode && action->data().toInt() == int(*mode));
  }
  const auto setChecked = [](QAction* action, bool checked) {
    const QSignalBlocker blocker(action);
    action->setChecked(checked);
  };
  setChecked(_sectionAction, tab->sectionTool()->isActive());
  setChecked(_explodeAction, tab->isExploded());
  setChecked(_sketchAction, tab->markupScene()->isSketching());
  setChecked(_showMarkupAction, tab->markupScene()->isShown());
  setChecked(_perspectiveAction, tab->viewport()->isPerspective());
  setChecked(_semanticLabelsAction, tab->pmiScene()->semanticLabelsVisible());
  setChecked(_thicknessAction, tab->thicknessScene()->isShown() || tab->checks().thicknessJob);
  for (QAction* action : _styleGroup->actions()) {
    setChecked(action, action->data().toInt() == int(tab->scene()->displayStyle()));
  }
  _measurements->setHint(mode ? _measurements->state().hint
                              : tr("Choose a measurement from the Measure menu."));
}

std::vector<core::NodeId> MainWindow::expandedTreeNodes() const {
  std::vector<core::NodeId> nodes;
  QAbstractItemModel* model = _treeView->model();
  std::vector<QModelIndex> pending{QModelIndex()};
  while (!pending.empty()) {
    const QModelIndex parent = pending.back();
    pending.pop_back();
    for (int row = 0; row < model->rowCount(parent); ++row) {
      const QModelIndex index = model->index(row, 0, parent);
      if (_treeView->isExpanded(index)) {
        nodes.push_back(_tab->treeModel()->nodeId(_tab->treeProxy()->mapToSource(index)));
        pending.push_back(index); // only expanded rows show children worth visiting
      }
    }
  }
  return nodes;
}

void MainWindow::restoreTreeExpansion(const std::vector<core::NodeId>& nodes) {
  _treeView->collapseAll();
  for (const core::NodeId node : nodes) {
    const QModelIndex index = _tab->treeProxy()->mapFromSource(_tab->treeModel()->indexOf(node));
    if (index.isValid()) {
      _treeView->setExpanded(index, true);
    }
  }
}

QString MainWindow::crashModelContext(const ModelTab* tab) const {
  // What a crash report says about the model: never its name (docs/designs/crash-reporting.md).
  const std::shared_ptr<const core::AssemblyIndex>& index = tab->model();
  if (!index) {
    return QStringLiteral("none");
  }
  return QStringLiteral("%1, %2 MB, %3 part instances, %4 unique parts")
      .arg(QString::fromLatin1(core::displayName(index->document()->format())))
      .arg(double(QFileInfo(tab->path()).size()) / (1024.0 * 1024.0), 0, 'f', 1)
      .arg(index->partInstances().size())
      .arg(index->uniquePartCount());
}

void MainWindow::closeTab(ModelTab* tab) {
  TabPane* pane = paneOf(tab);
  if (pane == nullptr || !confirmClose({tab})) {
    return;
  }
  if (tab == _tab) {
    // The neighbor to the right becomes current, else the one to the left, else the other pane's
    // file, else the empty page.
    ModelTab* next = pane->neighborOf(tab);
    if (next == nullptr && isSplit()) {
      next = otherPane(pane)->currentTab();
    }
    activateTab(next);
  }
  deleteTab(tab);
  if (isSplit() && pane->count() == 0) {
    unsplit(); // the other pane fills the area
  }
  updateCameraLink(); // the pane may show another file now
  updateCentralPage();
  updateActions();
  core::releaseFreedMemory();
}

void MainWindow::closeAllTabs() {
  if (!confirmClose(allTabs())) {
    return;
  }
  activateTab(nullptr);
  for (TabPane* pane : panes()) {
    while (pane->count() > 0) {
      deleteTab(pane->tabAt(0));
    }
  }
  unsplit();
  updateCentralPage();
  updateActions();
  core::releaseFreedMemory();
}

void MainWindow::closeOtherTabs(ModelTab* keep) {
  TabPane* pane = paneOf(keep);
  if (pane == nullptr) {
    return;
  }
  std::vector<ModelTab*> closing = pane->modelTabs();
  closing.erase(std::remove(closing.begin(), closing.end(), keep), closing.end());
  if (!confirmClose(closing)) {
    return;
  }
  activateTab(keep);
  for (ModelTab* tab : pane->modelTabs()) {
    if (tab != keep) {
      deleteTab(tab);
    }
  }
  updateCameraLink();
  updateActions();
  core::releaseFreedMemory();
}

void MainWindow::closeTabsToTheRightOf(ModelTab* tab) {
  TabPane* pane = paneOf(tab);
  if (pane == nullptr) {
    return;
  }
  const int index = pane->indexOf(tab);
  std::vector<ModelTab*> closing;
  for (int i = index + 1; i < pane->count(); ++i) {
    closing.push_back(pane->tabAt(i));
  }
  if (!confirmClose(closing)) {
    return;
  }
  if (pane->indexOf(_tab) > index) {
    activateTab(tab); // the current tab is one of those closing
  }
  while (pane->count() > index + 1) {
    deleteTab(pane->tabAt(pane->count() - 1));
  }
  updateCameraLink();
  updateActions();
  core::releaseFreedMemory();
}

namespace {

// Shows the file in the system's file manager, selected where the platform allows it.
void showInFolder(const QString& path) {
  const QFileInfo file(path);
#if defined(Q_OS_WIN)
  if (QProcess::startDetached(
          QStringLiteral("explorer.exe"),
          {QStringLiteral("/select,"), QDir::toNativeSeparators(file.absoluteFilePath())})) {
    return;
  }
#elif defined(Q_OS_MACOS)
  if (QProcess::startDetached(QStringLiteral("/usr/bin/open"),
                              {QStringLiteral("-R"), file.absoluteFilePath()})) {
    return;
  }
#endif
  // Linux file managers have no common way to select a file: open its folder.
  QDesktopServices::openUrl(QUrl::fromLocalFile(file.absolutePath()));
}

} // namespace

void MainWindow::showTabMenu(ModelTab* tab, const QPoint& globalPos) {
  TabPane* pane = paneOf(tab);
  if (pane == nullptr) {
    return;
  }
  const int index = pane->indexOf(tab);
  QMenu menu(this);
  menu.addAction(tr("&Close"), this, [this, tab] { closeTab(tab); });
  menu.addAction(tr("Close &Others"), this, [this, tab] { closeOtherTabs(tab); })
      ->setEnabled(pane->count() > 1);
  menu.addAction(tr("Close Tabs to the &Right"), this, [this, tab] { closeTabsToTheRightOf(tab); })
      ->setEnabled(index + 1 < pane->count());
  menu.addSeparator();
  menu.addAction(tr("&Move to Other Pane"), this, [this, tab] { moveToOtherPane(tab); })
      ->setEnabled(isSplit() || pane->count() > 1);
  menu.addSeparator();
  const QString path = tab->path();
  menu.addAction(tr("Copy &Path"), this,
                 [path] { QGuiApplication::clipboard()->setText(QDir::toNativeSeparators(path)); });
#if defined(Q_OS_MACOS)
  menu.addAction(tr("Show in &Finder"), this, [path] { showInFolder(path); });
#elif defined(Q_OS_WIN)
  menu.addAction(tr("Show in &Explorer"), this, [path] { showInFolder(path); });
#else
  menu.addAction(tr("Show in &Folder"), this, [path] { showInFolder(path); });
#endif
  menu.exec(globalPos);
}

void MainWindow::deleteTab(ModelTab* tab) {
  for (QObject* object :
       std::initializer_list<QObject*>{tab, tab->viewport(), tab->markupScene(), tab->measureTool(),
                                       tab->sectionTool(), tab->treeModel()}) {
    disconnect(object, nullptr, this, nullptr);
  }
  if (TabPane* pane = paneOf(tab)) {
    pane->removeTab(tab); // the current tab is already another one
  }
  delete tab;
}

void MainWindow::showNeighborTab(int step) {
  if (ModelTab* next = _activePane->tabAfterCurrent(step)) {
    activateTab(next);
  }
}

// ---------------------------------------------------------------------------------
// Layout
// ---------------------------------------------------------------------------------

void MainWindow::createDocks() {
  _treeFilter = new QLineEdit(this);
  _treeFilter->setObjectName(QStringLiteral("assemblyFilterEdit"));
  _treeFilter->setPlaceholderText(tr("Filter parts\xE2\x80\xA6"));
  _treeFilter->setClearButtonEnabled(true);
  connect(_treeFilter, &QLineEdit::textChanged, this, &MainWindow::applyTreeFilter);
  _treeView = new QTreeView(this);
  _treeView->setObjectName(QStringLiteral("assemblyTreeView"));
  _treeView->setHeaderHidden(true);
  _treeView->setSelectionMode(QAbstractItemView::ExtendedSelection);
  _treeView->setUniformRowHeights(true); // fast scrolling in large assemblies
  _treeView->setContextMenuPolicy(Qt::CustomContextMenu);
  _treeView->setDragEnabled(true); // rows onto an assembly's view (Add to Assembly)
  // An assembly's own tree also takes its rows, dropped on a sub-assembly (AssemblyTreeModel).
  _treeView->setDragDropMode(QAbstractItemView::DragDrop);
  _treeView->setDefaultDropAction(Qt::CopyAction);
  _treeView->setDropIndicatorShown(true);
  connect(_treeView, &QWidget::customContextMenuRequested, this,
          [this](const QPoint& pos) { showContextMenu(_treeView->viewport(), pos); });
  showTreeOf(_tab);

  auto* treeDock = new QDockWidget(tr("Assembly"), this);
  treeDock->setObjectName(QStringLiteral("AssemblyDock"));
  auto* treePanel = new QWidget(treeDock);
  auto* treeLayout = new QVBoxLayout(treePanel);
  treeLayout->setContentsMargins(0, 0, 0, 0);
  treeLayout->setSpacing(2);
  treeLayout->addWidget(_treeFilter);
  treeLayout->addWidget(_treeView);
  treeDock->setWidget(treePanel);
  _treeDock = treeDock;
  addDockWidget(Qt::LeftDockWidgetArea, treeDock);

  _properties = new PropertiesPanel(this);
  _properties->setMaterialLookup([this](core::NodeId part) { return materialOf(part); });
  auto* propertiesDock = new QDockWidget(tr("Properties"), this);
  propertiesDock->setObjectName(QStringLiteral("PropertiesDock"));
  propertiesDock->setWidget(_properties);
  addDockWidget(Qt::LeftDockWidgetArea, propertiesDock);
  splitDockWidget(treeDock, propertiesDock, Qt::Vertical);
  resizeDocks({treeDock}, {300}, Qt::Horizontal);

  _messages = new QListWidget(this);
  _messages->setAlternatingRowColors(true);
  _messagesDock = new QDockWidget(tr("Import Messages"), this);
  _messagesDock->setObjectName(QStringLiteral("MessagesDock"));
  _messagesDock->setWidget(_messages);
  addDockWidget(Qt::BottomDockWidgetArea, _messagesDock);
  _messagesDock->hide();

  _pmiPanel = new PmiPanel(this);
  _pmiDock = new QDockWidget(tr("PMI"), this);
  _pmiDock->setObjectName(QStringLiteral("PmiDock"));
  _pmiDock->setWidget(_pmiPanel);
  addDockWidget(Qt::RightDockWidgetArea, _pmiDock);
  _pmiDock->hide();
  connect(_pmiPanel, &PmiPanel::pmiSelected, this, &MainWindow::onPmiSelected);
  connect(_pmiPanel, &PmiPanel::viewActivated, this, &MainWindow::activateSavedView);
  connect(_pmiPanel, &PmiPanel::visibilityRequested, this,
          [this](const std::vector<core::PmiId>& ids, bool visible) {
            _tab->pmiScene()->setVisible(ids, visible);
            _tab->viewport()->invalidateScene();
          });

  _sectionPanel = new SectionPanel(_tab->sectionTool(), this);
  _sectionDock = new QDockWidget(tr("Section"), this);
  _sectionDock->setObjectName(QStringLiteral("SectionDock"));
  _sectionDock->setWidget(_sectionPanel);
  addDockWidget(Qt::RightDockWidgetArea, _sectionDock);
  _sectionDock->hide();
  connect(_sectionPanel, &SectionPanel::sectionChanged, this, [this] {
    if (_tab->sectionTool()->isActive()) {
      collapseExplode(); // a plane cuts the assembled model
    }
    if (_sectionAction != nullptr) {
      const QSignalBlocker blocker(_sectionAction);
      _sectionAction->setChecked(_tab->sectionTool()->isActive());
    }
    _tab->viewport()->invalidateScene();
  });

  _cancelPickAction = new QAction(tr("Cancel Face Pick"), this);
  _cancelPickAction->setShortcut(Qt::Key_Escape); // never enabled together with Stop Measuring
  _cancelPickAction->setEnabled(false);
  connect(_cancelPickAction, &QAction::triggered, this, [this] {
    _tab->sectionTool()->cancelPick();
    _tab->markupScene()->cancelNotePick();
    setSketching(false);
  });
  addAction(_cancelPickAction);

  _measurements = new MeasurementsPanel(this);
  _measurementsDock = new QDockWidget(tr("Measurements"), this);
  _measurementsDock->setObjectName(QStringLiteral("MeasurementsDock"));
  _measurementsDock->setWidget(_measurements);
  addDockWidget(Qt::RightDockWidgetArea, _measurementsDock);
  tabifyDockWidget(_pmiDock, _measurementsDock);
  tabifyDockWidget(_pmiDock, _sectionDock);
  resizeDocks({_pmiDock}, {340}, Qt::Horizontal);
  _measurementsDock->hide();
  connect(_measurements, &MeasurementsPanel::displayChanged, this, &MainWindow::syncMeasurementWitnesses);
  // Closing the panel hides the results' witnesses; reopening it shows them again.
  connect(_measurementsDock->toggleViewAction(), &QAction::toggled, this,
          &MainWindow::syncMeasurementWitnesses);

  _geometryCheck = new GeometryCheckPanel(this);
  _geometryCheckDock = new QDockWidget(tr("Geometry Check"), this);
  _geometryCheckDock->setObjectName(QStringLiteral("GeometryCheckDock"));
  _geometryCheckDock->setWidget(_geometryCheck);
  addDockWidget(Qt::BottomDockWidgetArea, _geometryCheckDock);
  tabifyDockWidget(_messagesDock, _geometryCheckDock);
  _geometryCheckDock->hide();
  connect(_geometryCheck, &GeometryCheckPanel::issueChosen, this,
          [this](int index) { showGeometryIssue(index, false); });
  connect(_geometryCheck, &GeometryCheckPanel::issueActivated, this,
          [this](int index) { showGeometryIssue(index, true); });
  connect(_geometryCheck, &GeometryCheckPanel::cancelRequested, this, [this] {
    if (_tab->checks().geometryJob) {
      _tab->checks().geometryJob->cancel();
    }
  });
  connect(_geometryCheck, &GeometryCheckPanel::rerunRequested, this, &MainWindow::checkGeometry);
  // The highlight belongs to the panel: closing it removes the highlight, reopening restores it.
  connect(_geometryCheckDock->toggleViewAction(), &QAction::toggled, this,
          [this] { showGeometryIssue(_geometryCheck->currentIndex(), false); });

  _clashPanel = new ClashPanel(this);
  _clashDock = new QDockWidget(tr("Clashes"), this);
  _clashDock->setObjectName(QStringLiteral("ClashDock"));
  _clashDock->setWidget(_clashPanel);
  addDockWidget(Qt::BottomDockWidgetArea, _clashDock);
  tabifyDockWidget(_messagesDock, _clashDock);
  _clashDock->hide();
  connect(_clashPanel, &ClashPanel::clashChosen, this, [this](int index) { showClash(index, false); });
  connect(_clashPanel, &ClashPanel::clashActivated, this, [this](int index) { showClash(index, true); });
  connect(_clashPanel, &ClashPanel::cancelRequested, this, [this] {
    if (_tab->checks().clashJob) {
      _tab->checks().clashJob->cancel();
    }
  });
  connect(_clashPanel, &ClashPanel::rerunRequested, this, [this] {
    if (_tab->checks().clashIndex && _tab->checks().clashIndex == _tab->scene()->model() &&
        !_tab->checks().clashJob) {
      startClashJob(_tab->checks().clashParts, _tab->checks().clashOptions);
    }
  });
  // Both panels draw with the same red highlight: whichever is closed stops drawing it.
  connect(_clashDock->toggleViewAction(), &QAction::toggled, this,
          [this] { showClash(_clashPanel->currentIndex(), false); });

  _thicknessPanel = new ThicknessPanel(this);
  _thicknessDock = new QDockWidget(tr("Wall Thickness"), this);
  _thicknessDock->setObjectName(QStringLiteral("ThicknessDock"));
  _thicknessDock->setWidget(_thicknessPanel);
  addDockWidget(Qt::RightDockWidgetArea, _thicknessDock);
  tabifyDockWidget(_pmiDock, _thicknessDock);
  _thicknessDock->hide();
  connect(_thicknessPanel, &ThicknessPanel::cancelRequested, this, [this] {
    if (_tab->checks().thicknessJob) {
      _tab->checks().thicknessJob->cancel();
    }
  });
  connect(_thicknessPanel, &ThicknessPanel::limitsChanged, this, [this](double thin, double thick) {
    _tab->thicknessScene()->setLimits(thin, thick);
    _tab->viewport()->invalidateScene();
  });

  _comparisonPanel = new ComparisonPanel(this);
  _comparisonDock = new QDockWidget(tr("Comparison"), this);
  _comparisonDock->setObjectName(QStringLiteral("ComparisonDock"));
  _comparisonDock->setWidget(_comparisonPanel);
  addDockWidget(Qt::BottomDockWidgetArea, _comparisonDock);
  tabifyDockWidget(_messagesDock, _comparisonDock);
  _comparisonDock->hide();
  connect(_comparisonPanel, &ComparisonPanel::cancelRequested, this, [this] {
    if (_tab->checks().comparisonJob) {
      _tab->checks().comparisonJob->cancel();
    }
  });
  connect(_comparisonPanel, &ComparisonPanel::endRequested, this, [this] {
    stopComparison();
    statusBar()->showMessage(tr("Comparison ended."), 4000);
  });
  connect(_comparisonPanel, &ComparisonPanel::compareAgainRequested, this, [this](double tolerance) {
    if (_tab->comparisonScene()->isShown() && !_tab->checks().comparisonJob) {
      startComparison(_tab->checks().comparisonPath, _tab->comparisonScene()->other(), tolerance);
    }
  });
  connect(_comparisonPanel, &ComparisonPanel::changeChosen, this,
          [this](int index) { showChange(index, false); });
  connect(_comparisonPanel, &ComparisonPanel::changeActivated, this,
          [this](int index) { showChange(index, true); });

  _explodePanel = new ExplodePanel(this);
  _explodeDock = new QDockWidget(tr("Exploded View"), this);
  _explodeDock->setObjectName(QStringLiteral("ExplodeDock"));
  _explodeDock->setWidget(_explodePanel);
  addDockWidget(Qt::RightDockWidgetArea, _explodeDock);
  tabifyDockWidget(_sectionDock, _explodeDock);
  _explodeDock->hide();
  connect(_explodePanel, &ExplodePanel::distanceChanged, this, &MainWindow::setExplodeDistance);
  connect(_explodePanel, &ExplodePanel::collapseRequested, this, [this] { setExploded(false); });

  // Assemblies (docs/designs/assembly-editor.md): shown while an assembly is current.
  _placementPanel = new PlacementPanel(this);
  _placementDock = new QDockWidget(tr("Placement"), this);
  _placementDock->setObjectName(QStringLiteral("PlacementDock"));
  _placementDock->setWidget(_placementPanel);
  addDockWidget(Qt::RightDockWidgetArea, _placementDock);
  _placementDock->hide();
  connect(_placementPanel, &PlacementPanel::placementRequested, this, &MainWindow::placeSelectedInstance);
  connect(_placementPanel, &PlacementPanel::moveRequested, this, &MainWindow::moveSelectedInstances);
  connect(_placementPanel, &PlacementPanel::mateChanged, this, &MainWindow::adjustMate);
  connect(_placementPanel, &PlacementPanel::patternRequested, this, &MainWindow::patternSelectedDialog);

  _markupPanel = new MarkupPanel(this);
  _markupDock = new QDockWidget(tr("Markup"), this);
  _markupDock->setObjectName(QStringLiteral("MarkupDock"));
  _markupDock->setWidget(_markupPanel);
  addDockWidget(Qt::RightDockWidgetArea, _markupDock);
  tabifyDockWidget(_pmiDock, _markupDock);
  _markupDock->hide();
  connect(_markupPanel, &MarkupPanel::itemChosen, this, [this](int id) {
    _tab->markupScene()->setEmphasized(id);
    _tab->viewport()->invalidateScene();
  });
  connect(_markupPanel, &MarkupPanel::itemActivated, this, [this](int id) {
    if (_tab->markup().note(id) != nullptr) {
      editMarkupNote(id);
    } else {
      zoomToMarkup(id);
    }
  });
  connect(_markupPanel, &MarkupPanel::deleteRequested, this,
          [this] { deleteMarkup(_markupPanel->selectedIds()); });
}

void MainWindow::onDevicePixelRatioChanged(ModelTab* tab) {
  if (tab == _tab) {
    syncMeasurementWitnesses(); // another tab's are rebuilt when it is shown again
  }
  tab->pmiScene()->setDevicePixelRatio(tab->viewport()->devicePixelRatioF());
  tab->markupScene()->refresh();
  tab->viewport()->invalidateScene();
  tab->declutterPmi(); // the rebuilt labels start from their base positions
}

// Draws every checked result's witness while the Measurements panel is open; the one the
// user is looking at is emphasized.
void MainWindow::syncMeasurementWitnesses() {
  const auto& results = _measurements->measurements();
  const int current = _measurements->currentIndex();
  const bool panelOpen = _measurementsDock->toggleViewAction()->isChecked(); // open, even if tabbed behind
  std::vector<render::MeasureTool::ShownWitness> shown;
  // Witnesses are drawn on the assembled model: hidden while exploded, back on collapse.
  for (int i = 0; i < static_cast<int>(results.size()) && panelOpen && !_tab->isExploded(); ++i) {
    if (_measurements->isShown(i)) {
      shown.push_back({_measurements->idAt(i), results[static_cast<size_t>(i)].witness, i == current});
    }
  }
  _tab->measureTool()->setWitnesses(shown);
  _tab->viewport()->invalidateScene();
}

void MainWindow::createActions() {
  // --- File -----------------------------------------------------------------
  QMenu* fileMenu = menuBar()->addMenu(tr("&File"));
  _newAssemblyAction = fileMenu->addAction(tr("&New Assembly"), this, [this] { newAssembly(); });
  _newAssemblyAction->setShortcut(QKeySequence::New);
  _newAssemblyAction->setStatusTip(tr("Start an assembly from parts of open models"));
  QAction* open = fileMenu->addAction(tr("&Open..."), this, &MainWindow::openFileDialog);
  open->setShortcut(QKeySequence::Open);
  _recentMenu = fileMenu->addMenu(tr("Open &Recent"));
  connect(_recentMenu, &QMenu::aboutToShow, this, &MainWindow::rebuildRecentMenu);
  _saveAction = fileMenu->addAction(tr("&Save"), this, [this] { saveCurrentAssembly(); });
  _saveAction->setShortcut(QKeySequence::Save);
  _saveAction->setStatusTip(tr("Save the assembly as a STEP file"));
  _saveAsAction = fileMenu->addAction(tr("Save &As..."), this, [this] { saveAssemblyAs(_tab); });
  _saveAsAction->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_S));
  _saveAsAction->setStatusTip(tr("Save the assembly as a new STEP file"));
  _closeAction = fileMenu->addAction(tr("&Close"), this, &MainWindow::closeModel);
  _closeAction->setShortcut(QKeySequence::Close);
  _closeAction->setStatusTip(tr("Close the current file's tab"));
  _closeAllAction = fileMenu->addAction(tr("Close A&ll"), this, &MainWindow::closeAllTabs);
  _closeAllAction->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_W));
  _compareAction = fileMenu->addAction(tr("Compare &With..."), this, &MainWindow::compareWithDialog);
  _compareAction->setStatusTip(tr("Open another revision of this model and show what changed"));
  _editAsAssemblyAction =
      fileMenu->addAction(tr("Edit as New &Assembly"), this, [this] { editAsNewAssembly(); });
  _editAsAssemblyAction->setStatusTip(tr("Copy this model into a new assembly; the file is not changed"));
  fileMenu->addSeparator();
  _exportImageAction = fileMenu->addAction(tr("&Export Image..."), this, &MainWindow::exportImage);
  _exportImageAction->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_E));
  _exportImageAction->setStatusTip(tr("Save the current 3D view as a PNG or JPEG image"));
  _exportGeometryAction = fileMenu->addAction(tr("Export &Geometry..."), this, &MainWindow::exportGeometry);
  _exportGeometryAction->setStatusTip(tr("Save the visible or selected parts as STL, OBJ or glTF"));
  _exportPartsListAction =
      fileMenu->addAction(tr("Export &Parts List..."), this, &MainWindow::exportPartsList);
  _exportPartsListAction->setStatusTip(tr("Save a bill of materials (one row per part) as CSV"));
  QAction* preferences = fileMenu->addAction(tr("&Preferences..."), this, &MainWindow::showPreferences);
  preferences->setMenuRole(QAction::PreferencesRole); // application menu on macOS
  fileMenu->addSeparator();
  // Closing the window asks to save modified assemblies first; the app ends with its last window.
  QAction* quit = fileMenu->addAction(tr("&Quit"), this, &QWidget::close);
  quit->setShortcut(QKeySequence::Quit);

  // --- Edit (assemblies, docs/designs/assembly-editor.md) -----------------------------
  QMenu* editMenu = menuBar()->addMenu(tr("&Edit"));
  _undoGroup = new QUndoGroup(this);
  // QUndoStack moves its index after the command ran (and the snapshot was shown): what depends on
  // the history (Mate's offset and Flip) is shown again once it has.
  connect(_undoGroup, &QUndoGroup::indexChanged, this, [this] {
    if (_tab != nullptr && _tab->undoStack() != nullptr && _tab->undoStack() == _undoGroup->activeStack()) {
      updatePlacement();
    }
  });
  _undoAction = _undoGroup->createUndoAction(this, tr("&Undo"));
  _undoAction->setShortcuts(QKeySequence::Undo);
  _undoAction->setObjectName(QStringLiteral("undoAction"));
  editMenu->addAction(_undoAction);
  _redoAction = _undoGroup->createRedoAction(this, tr("&Redo"));
  _redoAction->setShortcuts(QKeySequence::Redo);
  _redoAction->setObjectName(QStringLiteral("redoAction"));
  editMenu->addAction(_redoAction);
  editMenu->addSeparator();
  _addToAssemblyMenu = editMenu->addMenu(tr("&Add to Assembly"));
  _addToAssemblyMenu->setStatusTip(tr("Copy the selected parts into an assembly"));
  connect(_addToAssemblyMenu, &QMenu::aboutToShow, this,
          [this] { fillAddToAssemblyMenu(_addToAssemblyMenu); });
  _duplicateAction = editMenu->addAction(tr("D&uplicate"), this, &MainWindow::duplicateSelected);
  _duplicateAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_D));
  _duplicateAction->setStatusTip(tr("Add a copy of each selected instance at the same place"));
  _deleteAction = editMenu->addAction(tr("&Delete"), this, &MainWindow::deleteSelected);
  _deleteAction->setShortcut(QKeySequence::Delete);
  _deleteAction->setStatusTip(tr("Remove the selected instances from the assembly"));
  // Only where instances are chosen, the Assembly tree and the 3D views: the Measurements and
  // Markup panels take the Delete key for their own rows.
  _deleteAction->setShortcutContext(Qt::WidgetWithChildrenShortcut);
  _treeView->addAction(_deleteAction);
  _panes->addAction(_deleteAction);
  editMenu->addSeparator();
  _groupAction = editMenu->addAction(tr("&Group"), this, [this] { groupSelected(nextGroupName()); });
  _groupAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_G));
  _groupAction->setStatusTip(tr("Put the selected instances into a new sub-assembly"));
  _ungroupAction = editMenu->addAction(tr("U&ngroup"), this, &MainWindow::ungroupSelected);
  _ungroupAction->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_G));
  _ungroupAction->setStatusTip(tr("Move a sub-assembly's contents up a level and remove it"));
  _renameAction = editMenu->addAction(tr("&Rename..."), this, [this] { renameSelectedDialog(false); });
  _renameAction->setShortcut(Qt::Key_F2);
  _renameAction->setStatusTip(tr("Name this instance"));
  _renameDefinitionAction =
      editMenu->addAction(tr("Rename De&finition..."), this, [this] { renameSelectedDialog(true); });
  _renameDefinitionAction->setStatusTip(
      tr("Name the part or sub-assembly every one of its instances shares"));
  _makeUniqueAction = editMenu->addAction(tr("Make &Unique"), this, &MainWindow::makeSelectedUnique);
  _makeUniqueAction->setStatusTip(
      tr("Give this sub-assembly a definition of its own, so editing inside it leaves its copies alone"));
  editMenu->addSeparator();
  _mateAction = editMenu->addAction(tr("&Mate"), this, &MainWindow::startMate);
  _patternAction = editMenu->addAction(tr("&Pattern..."), this, &MainWindow::patternSelectedDialog);
  _patternAction->setStatusTip(tr("Copy the selected instances in a row, a grid or around an axis"));
  _mateAction->setShortcut(Qt::Key_J); // M is Measure > Entity Info
  _mateAction->setStatusTip(tr("Move a part so that a face, axis or point of it meets one of another part"));
  editMenu->addSeparator();
  _insertFileAction = editMenu->addAction(tr("&Insert File..."), this, &MainWindow::insertFileDialog);
  _insertFileAction->setStatusTip(tr("Copy a whole model file into the assembly without opening it"));

  // --- View -----------------------------------------------------------------
  QMenu* viewMenu = menuBar()->addMenu(tr("&View"));

  QAction* fit = viewMenu->addAction(tr("&Fit All"), this, [this] { _tab->viewport()->fitAll(); });
  fit->setShortcut(Qt::Key_F);
  _fitSelectionAction = viewMenu->addAction(tr("Fit &Selection"), this, &MainWindow::fitSelection);
  _fitSelectionAction->setShortcut(QKeySequence(Qt::SHIFT | Qt::Key_F));
  QAction* findPart = viewMenu->addAction(tr("Fi&nd Part..."), this, &MainWindow::focusTreeFilter);
  findPart->setShortcut(QKeySequence::Find);

  QMenu* standardViews = viewMenu->addMenu(tr("Standard &Views"));
  struct NamedView {
    const char* label;
    V3d_TypeOfOrientation orientation;
    Qt::Key key;
  };
  const NamedView views[] = {
      {QT_TR_NOOP("&Front"), V3d_Yneg, Qt::Key_1},
      {QT_TR_NOOP("&Back"), V3d_Ypos, Qt::Key_2},
      {QT_TR_NOOP("&Top"), V3d_Zpos, Qt::Key_3},
      {QT_TR_NOOP("B&ottom"), V3d_Zneg, Qt::Key_4},
      {QT_TR_NOOP("&Left"), V3d_Xneg, Qt::Key_5},
      {QT_TR_NOOP("&Right"), V3d_Xpos, Qt::Key_6},
      {QT_TR_NOOP("&Isometric"), V3d_XposYnegZpos, Qt::Key_0},
  };
  for (const NamedView& v : views) {
    QAction* action = standardViews->addAction(tr(v.label));
    action->setShortcut(v.key);
    const V3d_TypeOfOrientation orientation = v.orientation;
    connect(action, &QAction::triggered, this,
            [this, orientation] { _tab->viewport()->setStandardView(orientation); });
  }

  _perspectiveAction = viewMenu->addAction(tr("&Perspective Projection"));
  _perspectiveAction->setCheckable(true);
  _perspectiveAction->setShortcut(Qt::Key_P);
  connect(_perspectiveAction, &QAction::toggled, this,
          [this](bool on) { _tab->viewport()->setPerspective(on); });

  _savedViewsMenu = viewMenu->addMenu(tr("Sa&ved Views"));
  connect(_savedViewsMenu, &QMenu::aboutToShow, this, &MainWindow::rebuildSavedViewsMenu);
  rebuildSavedViewsMenu(); // so its actions (and their shortcuts) exist before it is first shown

  viewMenu->addSeparator();
  _styleGroup = new QActionGroup(this);
  struct NamedStyle {
    const char* label;
    render::DisplayStyle style;
    Qt::Key key;
  };
  const NamedStyle styles[] = {
      {QT_TR_NOOP("S&haded"), render::DisplayStyle::Shaded, Qt::Key_S},
      {QT_TR_NOOP("Shaded with &Edges"), render::DisplayStyle::ShadedWithEdges, Qt::Key_E},
      {QT_TR_NOOP("&Wireframe"), render::DisplayStyle::Wireframe, Qt::Key_W},
      {QT_TR_NOOP("Hidden &Line"), render::DisplayStyle::HiddenLine, Qt::Key_L},
  };
  for (const NamedStyle& namedStyle : styles) {
    QAction* action = viewMenu->addAction(tr(namedStyle.label));
    action->setCheckable(true);
    action->setShortcut(namedStyle.key);
    action->setChecked(namedStyle.style == _tab->scene()->displayStyle());
    action->setData(int(namedStyle.style)); // for a tab's style, see syncActionsToTab
    _styleGroup->addAction(action);
    const render::DisplayStyle style = namedStyle.style;
    connect(action, &QAction::triggered, this, [this, style] {
      _tab->scene()->setDisplayStyle(style);
      _tab->viewport()->invalidateScene();
    });
  }

  viewMenu->addSeparator();
  _hideAction = viewMenu->addAction(tr("&Hide"), this, &MainWindow::hideSelected);
  _hideAction->setShortcut(Qt::Key_H);
  _isolateAction = viewMenu->addAction(tr("&Isolate"), this, &MainWindow::isolateSelected);
  _isolateAction->setShortcut(Qt::Key_I);
  _showAllAction = viewMenu->addAction(tr("Show &All"), this, &MainWindow::showAll);
  _showAllAction->setShortcut(QKeySequence(Qt::SHIFT | Qt::Key_H));
  _transparentAction = viewMenu->addAction(tr("&Transparent"), this, &MainWindow::toggleTransparencySelected);
  _transparentAction->setShortcut(Qt::Key_T);
  _partColorAction = viewMenu->addAction(tr("Part &Color..."), this, &MainWindow::choosePartColor);
  _partColorAction->setShortcut(Qt::Key_C);
  _partColorAction->setStatusTip(tr("Give the selected parts a color of your own (kept with this model)"));
  _resetPartColorAction = viewMenu->addAction(tr("Reset Part C&olor"), this,
                                              [this] { setPartColor(selectedNodes(), std::nullopt); });
  _resetPartColorAction->setStatusTip(tr("Give the selected parts the file's colors back"));

  _sectionAction = viewMenu->addAction(tr("Se&ction View"));
  _sectionAction->setCheckable(true);
  _sectionAction->setShortcut(Qt::Key_X);
  _sectionAction->setStatusTip(
      tr("Cut the model with up to three planes (drag a plane's handle to move it)"));
  connect(_sectionAction, &QAction::toggled, this, &MainWindow::setSectionView);
  _explodeAction = viewMenu->addAction(tr("E&xploded View"));
  _explodeAction->setCheckable(true);
  _explodeAction->setShortcut(QKeySequence(Qt::SHIFT | Qt::Key_E));
  _explodeAction->setStatusTip(tr("Move the parts apart to see how the assembly goes together"));
  connect(_explodeAction, &QAction::toggled, this, &MainWindow::setExploded);
  _showAllPmiAction = viewMenu->addAction(tr("Show All &PMI"), this, &MainWindow::showAllPmi);
  _showAllPmiAction->setStatusTip(tr("Show every annotation and remove saved-view clipping"));
  _semanticLabelsAction = viewMenu->addAction(tr("PMI &Labels from Semantics"));
  _semanticLabelsAction->setCheckable(true);
  _semanticLabelsAction->setStatusTip(
      tr("Draw annotations that have no graphics in the file as labels, dimension lines and arrows"));
  connect(_semanticLabelsAction, &QAction::toggled, this, [this](bool on) {
    _tab->pmiScene()->setSemanticLabelsVisible(on);
    _tab->scheduleDeclutter();
    _tab->viewport()->invalidateScene();
  });

  viewMenu->addSeparator();
  _antialiasingAction = viewMenu->addAction(tr("&Antialiasing (4x MSAA)"));
  _antialiasingAction->setCheckable(true);
  // Same setting as in the Preferences dialog; persisted in QSettings.
  _antialiasingAction->setChecked(ViewPreferences::load().antialiasing);
  connect(_antialiasingAction, &QAction::toggled, this, [this](bool on) {
    ViewPreferences preferences = ViewPreferences::load();
    preferences.antialiasing = on;
    preferences.save();
    applyViewPreferences(preferences);
  });
  _frameRateAction = viewMenu->addAction(tr("Show Frame &Rate"));
  _frameRateAction->setCheckable(true);
  connect(_frameRateAction, &QAction::toggled, this, [this](bool on) {
    for (ModelTab* tab : allTabs()) {
      tab->viewport()->setShowFrameRate(on);
    }
  });

  viewMenu->addSeparator();
  _nextTabAction = viewMenu->addAction(tr("Ne&xt File"), this, [this] { showNeighborTab(1); });
  _nextTabAction->setShortcuts(
      {QKeySequence(Qt::CTRL | Qt::Key_Tab), QKeySequence(Qt::CTRL | Qt::Key_PageDown)});
  _nextTabAction->setStatusTip(tr("Show the next open file's tab"));
  _previousTabAction = viewMenu->addAction(tr("Pre&vious File"), this, [this] { showNeighborTab(-1); });
  _previousTabAction->setShortcuts(
      {QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Tab), QKeySequence(Qt::CTRL | Qt::Key_PageUp)});
  _previousTabAction->setStatusTip(tr("Show the previous open file's tab"));

  // Two files side by side (docs/designs/side-by-side-views.md).
  viewMenu->addSeparator();
  _splitRightAction = viewMenu->addAction(tr("Split Ri&ght"), this, [this] { splitView(Qt::Horizontal); });
  _splitRightAction->setStatusTip(tr("Show two open files side by side"));
  _splitDownAction = viewMenu->addAction(tr("Split &Down"), this, [this] { splitView(Qt::Vertical); });
  _splitDownAction->setStatusTip(tr("Show two open files, one above the other"));
  _unsplitAction = viewMenu->addAction(tr("&Unsplit"), this, &MainWindow::unsplit);
  _unsplitAction->setStatusTip(tr("Show one file at a time again"));
  _moveToOtherPaneAction =
      viewMenu->addAction(tr("&Move to Other Pane"), this, [this] { moveToOtherPane(_tab); });
  _moveToOtherPaneAction->setShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_Backslash));
  _moveToOtherPaneAction->setStatusTip(tr("Move the current file to the other side"));
  _otherPaneAction = viewMenu->addAction(tr("Oth&er Pane"), this, &MainWindow::showOtherPane);
  _otherPaneAction->setShortcut(Qt::Key_F6);
  _otherPaneAction->setStatusTip(tr("Make the other side's file current"));
  _linkCamerasAction = viewMenu->addAction(tr("Lin&k Cameras"));
  _linkCamerasAction->setCheckable(true);
  _linkCamerasAction->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_L));
  _linkCamerasAction->setStatusTip(tr("Turn, pan and zoom both sides together"));
  connect(_linkCamerasAction, &QAction::toggled, this, &MainWindow::updateCameraLink);

  viewMenu->addSeparator();
  QMenu* panels = viewMenu->addMenu(tr("&Panels"));
  for (QDockWidget* dock : findChildren<QDockWidget*>()) {
    panels->addAction(dock->toggleViewAction());
  }

  createMeasureMenu();
  createMarkupMenu();
  _measurements->setHint(tr("Choose a measurement from the Measure menu."));

  // --- Help -----------------------------------------------------------------
  QMenu* helpMenu = menuBar()->addMenu(tr("&Help"));
  helpMenu->addAction(tr("&Graphics Information..."), this, &MainWindow::showGraphicsInfo);
  helpMenu->addAction(tr("&Crash Reports..."), this, &MainWindow::openCrashReports);
  helpMenu->addSeparator();
  helpMenu->addAction(tr("&About %1").arg(QString::fromUtf8(core::AppName)), this, &MainWindow::showAbout);
  helpMenu->addAction(tr("About &Qt"), qApp, &QApplication::aboutQt);
}

void MainWindow::createMeasureMenu() {
  QSettings settings;
  _measureOptions.lengthUnit = static_cast<core::LengthUnit>(
      settings.value(MeasureUnitKey, int(core::LengthUnit::Millimeter)).toInt());
  _measureOptions.decimals = std::clamp(settings.value(MeasureDecimalsKey, 3).toInt(), 0, 8);
  _measureOptions.massUnit =
      static_cast<core::MassUnit>(settings.value(MeasureMassUnitKey, int(core::MassUnit::Kilogram)).toInt());
  _measureOptions.angleUnit =
      static_cast<core::AngleUnit>(settings.value(MeasureAngleUnitKey, int(core::AngleUnit::Degree)).toInt());
  _tab->measureTool()->setDisplayOptions(_measureOptions);

  QMenu* menu = menuBar()->addMenu(tr("&Measure"));
  _measureGroup = new QActionGroup(this);
  struct NamedMode {
    const char* label;
    core::MeasureMode mode;
    QKeySequence key;
    const char* tip;
  };
  const NamedMode modes[] = {
      {QT_TR_NOOP("Entity &Info"), core::MeasureMode::EntityInfo, QKeySequence(Qt::Key_M),
       QT_TR_NOOP("Type, size and position of a vertex, edge or face")},
      {QT_TR_NOOP("&Distance"), core::MeasureMode::Distance, QKeySequence(Qt::Key_D),
       QT_TR_NOOP("Minimum distance between two entities, plus center and parallel distances")},
      {QT_TR_NOOP("&Point to Point"), core::MeasureMode::PointToPoint, QKeySequence(Qt::SHIFT | Qt::Key_D),
       QT_TR_NOOP("Distance between two snapped points: vertices, edge midpoints, circle centers")},
      {QT_TR_NOOP("&Angle"), core::MeasureMode::Angle, QKeySequence(Qt::Key_A),
       QT_TR_NOOP("Angle between straight edges, planar faces or axes")},
      {QT_TR_NOOP("&Radius / Diameter"), core::MeasureMode::Radius, QKeySequence(Qt::Key_R),
       QT_TR_NOOP("Radius of a circular edge or a cylindrical, spherical or toroidal face")},
  };
  for (const NamedMode& namedMode : modes) {
    QAction* action = menu->addAction(tr(namedMode.label));
    action->setCheckable(true);
    action->setShortcut(namedMode.key);
    action->setStatusTip(tr(namedMode.tip));
    action->setData(int(namedMode.mode));
    _measureGroup->addAction(action);
    const int mode = int(namedMode.mode);
    connect(action, &QAction::triggered, this, [this, mode] { setMeasureMode(mode); });
  }
  menu->addSeparator();
  _massPropertiesAction = menu->addAction(tr("Mass &Properties"), this, [this] { measureMassProperties(); });
  _massPropertiesAction->setShortcut(QKeySequence(Qt::SHIFT | Qt::Key_M));
  _massPropertiesAction->setStatusTip(
      tr("Volume, surface area, centroid, inertia and bounding box of the selected parts (all visible "
         "parts when nothing is selected)"));
  _setMaterialAction = menu->addAction(tr("Set &Material..."), this, &MainWindow::setMaterialOfSelection);
  _setMaterialAction->setStatusTip(tr("Give the selected parts a material, for their mass"));
  _clearMaterialAction =
      menu->addAction(tr("C&lear Material"), this, [this] { setMaterial(selectedNodes(), std::nullopt); });
  _clearMaterialAction->setStatusTip(tr("Remove the material set on the selected parts"));
  menu->addSeparator();
  _checkGeometryAction = menu->addAction(tr("Check &Geometry"), this, &MainWindow::checkGeometry);
  _checkGeometryAction->setStatusTip(
      tr("Look for invalid geometry, open shells and tiny edges in the selected parts (all visible parts "
         "when nothing is selected)"));
  _checkClashesAction = menu->addAction(tr("Check &Clashes..."), this, &MainWindow::checkClashes);
  _thicknessAction = menu->addAction(tr("Wall &Thickness"));
  _thicknessAction->setCheckable(true);
  _thicknessAction->setStatusTip(
      tr("Color the selected parts (all visible parts when nothing is selected) by their wall thickness"));
  connect(_thicknessAction, &QAction::toggled, this, &MainWindow::showWallThickness);
  _checkClashesAction->setStatusTip(
      tr("Find parts that overlap, touch or come too close among the selected parts (all visible parts "
         "when nothing is selected)"));
  menu->addSeparator();
  _stopMeasureAction = menu->addAction(tr("&Stop Measuring"), this, [this] { setMeasureMode(-1); });
  _stopMeasureAction->setShortcut(Qt::Key_Escape);

  menu->addSeparator();
  QMenu* units = menu->addMenu(tr("Length &Unit"));
  auto* unitGroup = new QActionGroup(this);
  for (const core::LengthUnit unit :
       {core::LengthUnit::Micrometer, core::LengthUnit::Millimeter, core::LengthUnit::Centimeter,
        core::LengthUnit::Meter, core::LengthUnit::Inch, core::LengthUnit::Foot}) {
    QAction* action = units->addAction(QString::fromUtf8(core::displayName(unit).data()));
    action->setCheckable(true);
    action->setChecked(unit == _measureOptions.lengthUnit);
    unitGroup->addAction(action);
    connect(action, &QAction::triggered, this, [this, unit] {
      _measureOptions.lengthUnit = unit;
      QSettings().setValue(MeasureUnitKey, int(unit));
      applyMeasureOptions();
    });
  }
  QMenu* masses = menu->addMenu(tr("Mass Uni&t"));
  auto* massGroup = new QActionGroup(this);
  const std::pair<core::MassUnit, const char*> massUnits[] = {
      {core::MassUnit::Gram, QT_TR_NOOP("Grams")},
      {core::MassUnit::Kilogram, QT_TR_NOOP("Kilograms")},
      {core::MassUnit::Pound, QT_TR_NOOP("Pounds")}};
  for (const auto& [unit, name] : massUnits) {
    QAction* action = masses->addAction(tr(name));
    action->setCheckable(true);
    action->setChecked(unit == _measureOptions.massUnit);
    massGroup->addAction(action);
    connect(action, &QAction::triggered, this, [this, unit = unit] {
      _measureOptions.massUnit = unit;
      QSettings().setValue(MeasureMassUnitKey, int(unit));
      applyMeasureOptions();
    });
  }
  QMenu* precision = menu->addMenu(tr("&Precision"));
  auto* precisionGroup = new QActionGroup(this);
  for (int decimals = 0; decimals <= 6; ++decimals) {
    QAction* action = precision->addAction(tr("%n decimal(s)", nullptr, decimals));
    action->setCheckable(true);
    action->setChecked(decimals == _measureOptions.decimals);
    precisionGroup->addAction(action);
    connect(action, &QAction::triggered, this, [this, decimals] {
      _measureOptions.decimals = decimals;
      QSettings().setValue(MeasureDecimalsKey, decimals);
      applyMeasureOptions();
    });
  }
  QMenu* angles = menu->addMenu(tr("A&ngle Unit"));
  auto* angleGroup = new QActionGroup(this);
  const std::pair<core::AngleUnit, const char*> angleUnits[] = {
      {core::AngleUnit::Degree, QT_TR_NOOP("Degrees")}, {core::AngleUnit::Radian, QT_TR_NOOP("Radians")}};
  for (const auto& [unit, label] : angleUnits) {
    QAction* action = angles->addAction(tr(label));
    action->setCheckable(true);
    action->setChecked(unit == _measureOptions.angleUnit);
    angleGroup->addAction(action);
    const core::AngleUnit angleUnit = unit;
    connect(action, &QAction::triggered, this, [this, angleUnit] {
      _measureOptions.angleUnit = angleUnit;
      QSettings().setValue(MeasureAngleUnitKey, int(angleUnit));
      applyMeasureOptions();
    });
  }
  menu->addSeparator();
  menu->addAction(_measurementsDock->toggleViewAction());
  menu->addAction(_geometryCheckDock->toggleViewAction());
  menu->addAction(_clashDock->toggleViewAction());
  menu->addAction(_thicknessDock->toggleViewAction());
}

void MainWindow::applyMeasureOptions() {
  _placementPanel->setUnit(_measureOptions.lengthUnit, _measureOptions.decimals);
  // New results use the new units; existing results keep the text they were measured with.
  for (ModelTab* tab : allTabs()) {
    tab->measureTool()->setDisplayOptions(_measureOptions);
    tab->thicknessScene()->setUnit(_measureOptions.lengthUnit, _measureOptions.decimals);
    tab->comparisonScene()->setUnit(_measureOptions.lengthUnit, _measureOptions.decimals);
  }
  if (_tab->comparisonScene()->isShown()) {
    _comparisonPanel->setResult(_tab->comparisonScene()->result(),
                                QFileInfo(_tab->checks().comparisonPath).fileName(), _measureOptions);
    _tab->viewport()->invalidateScene();
  }
  if (_tab->thicknessScene()->isShown()) {
    const double thin = _thicknessPanel->thinLimit();
    const double thick = _thicknessPanel->thickLimit();
    _thicknessPanel->setResult(*_tab->thicknessScene()->result(), _measureOptions);
    _thicknessPanel->setLimits(thin, thick);
    _tab->viewport()->invalidateScene();
  }
  statusBar()->showMessage(tr("New measurements use %1, %n decimal(s).", nullptr, _measureOptions.decimals)
                               .arg(QString::fromUtf8(core::displayName(_measureOptions.lengthUnit).data())),
                           5000);
}

void MainWindow::setMeasureMode(int mode) {
  std::optional<core::MeasureMode> newMode =
      mode < 0 ? std::nullopt : std::optional<core::MeasureMode>(static_cast<core::MeasureMode>(mode));
  if (newMode && !_tab->scene()->model()) {
    statusBar()->showMessage(tr("Open a model to measure."), 4000);
    newMode.reset();
  } else if (newMode && isMeshModel()) {
    statusBar()->showMessage(meshNotice(), 8000);
    newMode.reset();
  }
  for (QAction* action : _measureGroup->actions()) {
    action->setChecked(newMode && action->data().toInt() == mode);
  }
  if (newMode) {
    collapseExplode();                 // measuring works on the assembled model
    _tab->sectionTool()->cancelPick(); // one tool owns clicks at a time
    _tab->markupScene()->cancelNotePick();
    setSketching(false);
    // Measuring picks faces, edges and vertices, which the thickness colors do not offer.
    if (_tab->thicknessScene()->isShown() || _tab->checks().thicknessJob) {
      stopThickness();
      statusBar()->showMessage(tr("Wall thickness view turned off to measure."), 4000);
    }
    if (_tab->comparisonScene()->isShown() || _tab->checks().comparisonJob) {
      stopComparison();
      statusBar()->showMessage(tr("Comparison ended to measure."), 4000);
    }
    // Measuring works on sub-shapes: drop the part selection first.
    _syncingSelection = true;
    _treeView->clearSelection();
    _syncingSelection = false;
    _measurementsDock->show();
  }
  _tab->measureTool()->setMode(newMode);
  if (!newMode) {
    _measurements->setHint(tr("Choose a measurement from the Measure menu."));
    statusBar()->clearMessage();
  }
  updateActions();
  updatePlacement(); // measuring takes the clicks in the view
}

void MainWindow::onPickProgress(int picked, int required) {
  const auto mode = _tab->measureTool()->mode();
  if (!mode) {
    return;
  }
  if (_tab->measureTool()->isCollecting()) { // Mate
    statusBar()->showMessage(picked == 0
                                 ? tr("Mate: click a face, edge or corner of the part to move. Esc stops.")
                                 : tr("Mate: now click where it goes, on another part. Click the first "
                                      "pick again to undo it; Esc stops."));
    return;
  }
  const QString name = QString::fromUtf8(core::toString(*mode));
  const QString hint = required == 1
                           ? tr("%1: click an entity. Esc stops measuring.").arg(name)
                           : tr("%1: pick %2 of %3. Click a pick again to undo it; Esc stops measuring.")
                                 .arg(name)
                                 .arg(picked + 1)
                                 .arg(required);
  _measurements->setHint(hint);
  statusBar()->showMessage(hint);
}

void MainWindow::onMeasured(const core::Measurement& measurement) {
  _measurementsDock->show(); // a closed panel hides witnesses: reopen it to show the new result
  _measurements->addMeasurement(measurement);
  if (!measurement.ok) {
    statusBar()->showMessage(QString::fromStdString(measurement.error), 6000);
  }
}

// Mass properties are not a pick mode: they describe whole parts. The scope is
//  - the parts below the current tree/3D selection (assemblies expand to their parts), or
//  - every part instance when nothing is selected.
// While a pick mode is active the selection holds sub-shape picks and the tree selection is
// cleared, so that case also measures all parts rather than guessing from the picks. Hidden
// parts are always skipped: what you see is what gets measured.
std::vector<core::NodeId> MainWindow::visiblePartsOf(const std::vector<core::NodeId>& selection) const {
  const std::shared_ptr<const core::AssemblyIndex>& index = _tab->scene()->model();
  std::vector<core::NodeId> parts;
  if (!index) {
    return parts;
  }
  if (selection.empty()) {
    parts = index->partInstances();
  } else {
    for (const core::NodeId node : selection) {
      const std::vector<core::NodeId> below = index->partsBelow(node);
      parts.insert(parts.end(), below.begin(), below.end());
    }
    std::sort(parts.begin(), parts.end());
    parts.erase(std::unique(parts.begin(), parts.end()), parts.end());
  }
  parts.erase(std::remove_if(parts.begin(), parts.end(),
                             [this](core::NodeId id) { return !_tab->scene()->isVisible(id); }),
              parts.end());
  return parts;
}

void MainWindow::checkGeometry() {
  const std::shared_ptr<const core::AssemblyIndex> index = _tab->scene()->model();
  if (!index) {
    statusBar()->showMessage(tr("Open a model to check its geometry."), 4000);
    return;
  }
  if (_tab->checks().geometryJob) {
    return;
  }
  const std::vector<core::NodeId> selection =
      _tab->measureTool()->isActive() ? std::vector<core::NodeId>{} : selectedNodes();
  std::vector<core::NodeId> parts = visiblePartsOf(selection);
  if (parts.empty()) {
    statusBar()->showMessage(selection.empty() ? tr("There are no visible parts to check.")
                                               : tr("The selection has no visible parts."),
                             5000);
    return;
  }
  clearHighlight(Highlight::GeometryIssue);
  ModelTab* tab = _tab;
  ModelTab::Checks& checks = tab->checks();
  checks.checkedIndex.reset();
  checks.geometryResult.reset();
  checks.geometryRow = -1;
  checks.geometryProgress = {};
  _geometryCheckDock->show();
  _geometryCheckDock->raise();
  _geometryCheck->setRunning(0, QString());
  // A child of the tab: closing the tab cancels it. It keeps running while another tab is shown.
  auto* job = new GeometryCheckJob(index, std::move(parts), tab);
  checks.geometryJob = job;
  const QPointer<ModelTab> guard(tab);
  connect(job, &GeometryCheckJob::progress, this, [this, guard](int percent, const QString& stage) {
    if (guard) {
      guard->checks().geometryProgress = {percent, stage};
      if (guard == _tab) {
        _geometryCheck->setRunning(percent, stage);
      }
    }
  });
  connect(job, &GeometryCheckJob::finished, this, [this, guard] {
    if (guard) {
      onGeometryCheckFinished(guard);
    }
  });
  statusBar()->showMessage(tr("Checking geometry..."));
  job->start();
  trackCrashActivity(job);
  updateActions();
  _tab->viewport()->invalidateScene();
}

// A message about a check: names the file when its tab is not the one shown.
QString MainWindow::aboutTab(const ModelTab* tab, const QString& message) const {
  if (tab == _tab) {
    return message;
  }
  return tr("%1: %2").arg(QFileInfo(tab->path()).fileName(), message);
}

bool MainWindow::isCheckingGeometry() const {
  return !_tab->checks().geometryJob.isNull();
}

void MainWindow::onGeometryCheckFinished(ModelTab* tab) {
  ModelTab::Checks& checks = tab->checks();
  GeometryCheckJob* job = checks.geometryJob;
  if (job == nullptr) {
    return;
  }
  const core::GeometryCheckResult& result = job->result();
  const bool shown = tab == _tab;
  if (job->index() == tab->model()) {
    checks.checkedIndex = job->index();
    checks.geometryResult = result;
    if (shown) {
      _geometryCheck->setResult(result, *checks.checkedIndex);
    }
    statusBar()->showMessage(aboutTab(tab, GeometryCheckPanel::summaryOf(result)), 10000);
  } else if (shown) {
    _geometryCheck->clear(); // the model changed while the check ran
  }
  job->deleteLater();
  checks.geometryJob = nullptr;
  updateActions();
}

void MainWindow::showGeometryIssue(int index, bool zoom) {
  const std::vector<core::GeometryIssue>& issues = _geometryCheck->issues();
  const bool panelOpen = _geometryCheckDock->toggleViewAction()->isChecked();
  if (!panelOpen || !_tab->checks().checkedIndex || _tab->checks().checkedIndex != _tab->scene()->model() ||
      index < 0 || index >= static_cast<int>(issues.size())) {
    clearHighlight(Highlight::GeometryIssue);
    _tab->viewport()->invalidateScene();
    return;
  }
  const core::GeometryIssue& issue = issues[static_cast<size_t>(index)];
  const TopoDS_Shape worldShape = issue.shape.Moved(_tab->checks().checkedIndex->node(issue.part).location);
  showHighlight(Highlight::GeometryIssue, worldShape);
  if (zoom) {
    Bnd_Box box;
    BRepBndLib::Add(worldShape, box);
    if (!box.IsVoid()) {
      // A tiny edge would fill the screen: show at least a little of the part around it.
      const Bnd_Box partBox = _tab->scene()->boundingBox({issue.part});
      if (!partBox.IsVoid()) {
        box.Enlarge(0.05 * std::sqrt(partBox.SquareExtent()));
      }
      _tab->viewport()->view()->FitAll(box, 0.05, false);
    }
  }
  _tab->viewport()->invalidateScene();
}

void MainWindow::stopGeometryCheck() {
  delete _tab->checks().geometryJob; // cancels and waits; its result is not wanted
  _tab->checks().checkedIndex.reset();
  _tab->checks().geometryResult.reset();
  _tab->checks().geometryRow = -1;
  _geometryCheck->clear();
  clearHighlight(Highlight::GeometryIssue);
}

void MainWindow::checkClashes() {
  if (!_tab->scene()->model() || _tab->checks().clashJob) {
    return;
  }
  ClashDialog dialog(this);
  if (dialog.exec() == QDialog::Accepted) {
    checkClashesWith(dialog.options());
  }
}

bool MainWindow::isCheckingClashes() const {
  return !_tab->checks().clashJob.isNull();
}

void MainWindow::checkClashesWith(const core::ClashOptions& options) {
  if (!_tab->scene()->model()) {
    statusBar()->showMessage(tr("Open a model to check it for clashes."), 4000);
    return;
  }
  if (_tab->checks().clashJob) {
    return;
  }
  const std::vector<core::NodeId> selection =
      _tab->measureTool()->isActive() ? std::vector<core::NodeId>{} : selectedNodes();
  std::vector<core::NodeId> parts = visiblePartsOf(selection);
  if (parts.size() < 2) {
    statusBar()->showMessage(selection.empty()
                                 ? tr("A clash check needs at least two visible parts.")
                                 : tr("Select at least two visible parts to check for clashes."),
                             5000);
    return;
  }
  startClashJob(std::move(parts), options);
}

void MainWindow::startClashJob(std::vector<core::NodeId> parts, const core::ClashOptions& options) {
  const std::shared_ptr<const core::AssemblyIndex> index = _tab->scene()->model();
  clearHighlight(Highlight::Clash);
  ModelTab* tab = _tab;
  ModelTab::Checks& checks = tab->checks();
  checks.clashIndex.reset();
  checks.clashResult.reset();
  checks.clashRow = -1;
  checks.clashProgress = {};
  checks.clashParts = parts;
  checks.clashOptions = options;
  _clashDock->show();
  _clashDock->raise();
  _clashPanel->setRunning(0, QString());
  auto* job = new ClashJob(index, std::move(parts), options, tab); // closing the tab cancels it
  checks.clashJob = job;
  const QPointer<ModelTab> guard(tab);
  connect(job, &ClashJob::progress, this, [this, guard](int percent, const QString& stage) {
    if (guard) {
      guard->checks().clashProgress = {percent, stage};
      if (guard == _tab) {
        _clashPanel->setRunning(percent, stage);
      }
    }
  });
  connect(job, &ClashJob::finished, this, [this, guard] {
    if (guard) {
      onClashCheckFinished(guard);
    }
  });
  statusBar()->showMessage(tr("Checking clashes..."));
  job->start();
  trackCrashActivity(job);
  updateActions();
  _tab->viewport()->invalidateScene();
}

void MainWindow::onClashCheckFinished(ModelTab* tab) {
  ModelTab::Checks& checks = tab->checks();
  ClashJob* job = checks.clashJob;
  if (job == nullptr) {
    return;
  }
  const core::ClashResult& result = job->result();
  const bool shown = tab == _tab;
  if (job->index() == tab->model()) {
    checks.clashIndex = job->index();
    checks.clashResult = result;
    if (shown) {
      _clashPanel->setResult(result, *checks.clashIndex, _measureOptions);
    }
    statusBar()->showMessage(aboutTab(tab, ClashPanel::summaryOf(result)), 10000);
  } else if (shown) {
    _clashPanel->clear(); // the model changed while the check ran
  }
  job->deleteLater();
  checks.clashJob = nullptr;
  updateActions();
}

void MainWindow::showClash(int index, bool zoom) {
  const std::vector<core::Clash>& clashes = _clashPanel->clashes();
  const bool panelOpen = _clashDock->toggleViewAction()->isChecked();
  if (!panelOpen || !_tab->checks().clashIndex || _tab->checks().clashIndex != _tab->scene()->model() ||
      index < 0 || index >= static_cast<int>(clashes.size())) {
    clearHighlight(Highlight::Clash);
    _tab->viewport()->invalidateScene();
    return;
  }
  const core::Clash& clash = clashes[static_cast<size_t>(index)];
  showHighlight(Highlight::Clash, clash.witness); // already in world coordinates
  if (!_tab->measureTool()->isActive() && !_tab->sectionTool()->isPicking()) {
    _tab->scene()->select({clash.a, clash.b});
    onViewportSelectionChanged(); // the tree and Properties follow
  }
  if (zoom) {
    Bnd_Box box = _tab->scene()->boundingBox({clash.a, clash.b});
    if (!box.IsVoid()) {
      _tab->viewport()->view()->FitAll(box, 0.05, false);
    }
  }
  _tab->viewport()->invalidateScene();
}

void MainWindow::showHighlight(Highlight owner, const TopoDS_Shape& worldShape) {
  if (!worldShape.IsNull()) {
    collapseExplode(); // the shape is where the assembled part is
  }
  _tab->setHighlight(owner, worldShape);
}

void MainWindow::clearHighlight(Highlight owner) {
  _tab->clearHighlight(owner);
}

void MainWindow::stopClashCheck() {
  delete _tab->checks().clashJob; // cancels and waits; its result is not wanted
  _tab->checks().clashIndex.reset();
  _tab->checks().clashResult.reset();
  _tab->checks().clashRow = -1;
  _tab->checks().clashParts.clear();
  _clashPanel->clear();
  clearHighlight(Highlight::Clash);
}

bool MainWindow::isMeasuringThickness() const {
  return !_tab->checks().thicknessJob.isNull();
}

bool MainWindow::isThicknessShown() const {
  return _tab->thicknessScene()->isShown();
}

void MainWindow::showWallThickness(bool on) {
  if (_thicknessAction->isChecked() != on) {
    _thicknessAction->setChecked(on); // comes back here through toggled
    return;
  }
  if (!on) {
    stopThickness();
    _tab->viewport()->invalidateScene();
    return;
  }
  const std::shared_ptr<const core::AssemblyIndex> index = _tab->scene()->model();
  const std::vector<core::NodeId> selection =
      _tab->measureTool()->isActive() ? std::vector<core::NodeId>{} : selectedNodes();
  std::vector<core::NodeId> parts = visiblePartsOf(selection);
  if (!index || parts.empty()) {
    statusBar()->showMessage(!index              ? tr("Open a model to measure its wall thickness.")
                             : selection.empty() ? tr("There are no visible parts to measure.")
                                                 : tr("The selection has no visible parts."),
                             5000);
    const QSignalBlocker blocker(_thicknessAction);
    _thicknessAction->setChecked(false);
    return;
  }
  setMeasureMode(-1); // the colored parts cannot be picked for measuring
  stopComparison();   // both views color the parts
  collapseExplode();  // the colors take the assembled placement
  _thicknessDock->show();
  _thicknessDock->raise();
  _thicknessPanel->setRunning(0, QString());
  ModelTab* tab = _tab;
  tab->checks().thicknessProgress = {};
  tab->checks().thicknessLimits.reset();
  auto* job = new ThicknessJob(index, std::move(parts), tab); // closing the tab cancels it
  tab->checks().thicknessJob = job;
  const QPointer<ModelTab> guard(tab);
  connect(job, &ThicknessJob::progress, this, [this, guard](int percent, const QString& stage) {
    if (guard) {
      guard->checks().thicknessProgress = {percent, stage};
      if (guard == _tab) {
        _thicknessPanel->setRunning(percent, stage);
      }
    }
  });
  connect(job, &ThicknessJob::finished, this, [this, guard] {
    if (guard) {
      onThicknessFinished(guard);
    }
  });
  statusBar()->showMessage(tr("Measuring wall thickness..."));
  job->start();
  trackCrashActivity(job);
}

void MainWindow::onThicknessFinished(ModelTab* tab) {
  ThicknessJob* job = tab->checks().thicknessJob;
  if (job == nullptr) {
    return;
  }
  const std::shared_ptr<const core::ThicknessResult> result = job->result();
  job->deleteLater();
  tab->checks().thicknessJob = nullptr;
  const bool shown = tab == _tab;
  if (!result || job->index() != tab->model()) {
    if (shown) {
      stopThickness();
    } else {
      tab->thicknessScene()->clear();
    }
    updateActions();
    return;
  }
  const QString summary = ThicknessPanel::summaryOf(*result, _measureOptions);
  if (shown) {
    _thicknessPanel->setResult(*result, _measureOptions);
  }
  if (result->cancelled) {
    if (shown) {
      const QSignalBlocker blocker(_thicknessAction);
      _thicknessAction->setChecked(false);
    }
    statusBar()->showMessage(aboutTab(tab, summary), 5000);
    updateActions();
    return;
  }
  tab->thicknessScene()->setUnit(_measureOptions.lengthUnit, _measureOptions.decimals);
  tab->thicknessScene()->show(result, *job->index());
  statusBar()->showMessage(aboutTab(tab, summary), 10000);
  tab->viewport()->invalidateScene();
  updateActions();
}

// While the thickness view is on, the overlay marker shows the thickness under the cursor.
void MainWindow::onThicknessHover() {
  if (!_tab->thicknessScene()->isShown() || _tab->measureTool()->isActive()) {
    return;
  }
  const OccHandle<AIS_InteractiveContext>& context = _tab->viewport()->context();
  std::optional<double> thickness;
  gp_Pnt point;
  if (context->HasDetected()) {
    point = context->MainSelector()->PickedPoint(1);
    thickness = _tab->thicknessScene()->thicknessAt(context->DetectedInteractive(), point,
                                                    _tab->viewport()->view()->Camera()->Direction());
  }
  if (thickness) {
    _tab->viewport()->setOverlayMarker(render::OcctViewport::OverlayMarker{
        point, QString::fromStdString(
                   core::formatLength(*thickness, _measureOptions.lengthUnit, _measureOptions.decimals))});
    _thicknessMarker = true;
  } else if (_thicknessMarker) {
    _tab->viewport()->setOverlayMarker(std::nullopt);
    _thicknessMarker = false;
  }
}

void MainWindow::stopThickness() {
  delete _tab->checks().thicknessJob; // cancels and waits; its result is not wanted
  _tab->checks().thicknessLimits.reset();
  _tab->thicknessScene()->clear();
  _thicknessPanel->clear();
  if (_thicknessMarker) {
    _tab->viewport()->setOverlayMarker(std::nullopt);
    _thicknessMarker = false;
  }
  const QSignalBlocker blocker(_thicknessAction);
  _thicknessAction->setChecked(false);
}

bool MainWindow::isComparing() const {
  return !_tab->checks().comparisonJob.isNull();
}

bool MainWindow::isComparisonShown() const {
  return _tab->comparisonScene()->isShown();
}

void MainWindow::compareWithDialog() {
  if (!_tab->scene()->model() || _tab->checks().comparisonJob) {
    return;
  }
  QSettings settings;
  const QString path = QFileDialog::getOpenFileName(
      this, tr("Compare With"), settings.value(QLatin1String(LastDirKey)).toString(), openFilters());
  if (!path.isEmpty()) {
    settings.setValue(QLatin1String(LastDirKey), QFileInfo(path).absolutePath());
    compareWith(path);
  }
}

void MainWindow::compareWith(const QString& path) {
  if (!_tab->scene()->model()) {
    statusBar()->showMessage(tr("Open a model to compare it."), 4000);
    return;
  }
  startComparison(path, nullptr, _comparisonPanel->tolerance());
}

void MainWindow::startComparison(const QString& path, std::shared_ptr<const core::AssemblyIndex> other,
                                 double tolerance) {
  if (_tab->checks().comparisonJob) {
    return;
  }
  setMeasureMode(-1); // the colored parts cannot be picked for measuring
  stopThickness();    // both views color the parts
  collapseExplode();  // changes are compared and drawn on the assembled model
  _tab->comparisonScene()->clear();
  ModelTab* tab = _tab;
  ModelTab::Checks& checks = tab->checks();
  checks.comparisonPath = path;
  checks.comparisonError.clear();
  checks.comparisonRow = -1;
  checks.comparisonProgress = {};
  _comparisonDock->show();
  _comparisonDock->raise();
  _comparisonPanel->setRunning(0, QString());
  core::ComparisonOptions options;
  options.tolerance = tolerance;
  // A child of the tab: closing the tab cancels it.
  auto* job = new ComparisonJob(tab->model(), path, std::move(other), options, tab);
  checks.comparisonJob = job;
  const QPointer<ModelTab> guard(tab);
  connect(job, &ComparisonJob::progress, this, [this, guard](int percent, const QString& stage) {
    if (guard) {
      guard->checks().comparisonProgress = {percent, stage};
      if (guard == _tab) {
        _comparisonPanel->setRunning(percent, stage);
      }
    }
  });
  connect(job, &ComparisonJob::finished, this, [this, guard] {
    if (guard) {
      onComparisonFinished(guard);
    }
  });
  statusBar()->showMessage(tr("Comparing with %1...").arg(QFileInfo(path).fileName()));
  job->start();
  trackCrashActivity(job);
  updateActions();
  _tab->viewport()->invalidateScene();
}

void MainWindow::onComparisonFinished(ModelTab* tab) {
  ComparisonJob* job = tab->checks().comparisonJob;
  if (job == nullptr) {
    return;
  }
  job->deleteLater();
  tab->checks().comparisonJob = nullptr;
  updateActions();
  const bool shown = tab == _tab;
  const QString name = QFileInfo(job->otherPath()).fileName();
  if (job->current() != tab->model()) {
    if (shown) {
      _comparisonPanel->clear(); // the model changed meanwhile
    }
    return;
  }
  if (!job->error().empty()) {
    const QString message = tr("Could not open %1: %2").arg(name, QString::fromStdString(job->error()));
    tab->checks().comparisonError = message;
    if (shown) {
      _comparisonPanel->setError(message);
    }
    statusBar()->showMessage(aboutTab(tab, message), 8000);
    return;
  }
  if (job->cancelled() || !job->result()) {
    if (shown) {
      _comparisonPanel->clear();
    }
    statusBar()->showMessage(aboutTab(tab, tr("Comparison cancelled.")), 4000);
    return;
  }
  tab->comparisonScene()->setUnit(_measureOptions.lengthUnit, _measureOptions.decimals);
  tab->comparisonScene()->show(job->result(), *job->current(), job->other(), job->options().tolerance);
  if (shown) {
    _comparisonPanel->setResult(job->result(), name, _measureOptions);
  }
  statusBar()->showMessage(aboutTab(tab, ComparisonPanel::summaryOf(*job->result(), name)), 10000);
  tab->viewport()->invalidateScene();
}

void MainWindow::showChange(int changeIndex, bool zoom) {
  const auto& result = _tab->comparisonScene()->result();
  if (!result || changeIndex < 0 || changeIndex >= static_cast<int>(result->changes.size())) {
    return;
  }
  const core::PartChange& change = result->changes[static_cast<size_t>(changeIndex)];
  Bnd_Box box;
  if (change.current != core::NoNode) {
    if (!_tab->measureTool()->isActive() && !_tab->sectionTool()->isPicking()) {
      _tab->scene()->select({change.current});
      onViewportSelectionChanged(); // the tree and Properties follow
    }
    box = _tab->scene()->boundingBox({change.current});
  } else {
    box = _tab->comparisonScene()->ghostBox(changeIndex); // a removed part: only its ghost is shown
  }
  if (zoom && !box.IsVoid()) {
    _tab->viewport()->view()->FitAll(box, 0.05, false);
  }
  _tab->viewport()->invalidateScene();
}

void MainWindow::stopComparison() {
  delete _tab->checks().comparisonJob; // cancels and waits; its result is not wanted
  _tab->checks().comparisonError.clear();
  _tab->comparisonScene()->clear();
  _comparisonPanel->clear();
  _tab->viewport()->invalidateScene();
}

void MainWindow::measureMassProperties() {
  const std::shared_ptr<const core::AssemblyIndex> index = _tab->scene()->model();
  if (!index) {
    statusBar()->showMessage(tr("Open a model to measure."), 4000);
    return;
  }
  const std::vector<core::NodeId> selection =
      _tab->measureTool()->isActive() ? std::vector<core::NodeId>{} : selectedNodes();

  const std::vector<core::NodeId> parts = visiblePartsOf(selection);
  if (parts.empty()) {
    statusBar()->showMessage(selection.empty() ? tr("There are no visible parts to measure.")
                                               : tr("The selection has no visible parts."),
                             5000);
    return;
  }

  QApplication::setOverrideCursor(Qt::WaitCursor);
  std::vector<core::MassItem> items;
  items.reserve(parts.size());
  for (const core::NodeId id : parts) {
    core::MassItem item;
    item.worldShape = index->worldShape(id);
    item.name = index->displayPath(id);
    item.declared = index->validationProperties(id);
    item.location = index->node(id).location;
    if (const std::optional<PropertiesPanel::PartMaterial> material = materialOf(id)) {
      item.density = material->material.density;
      item.material = material->material.name;
    }
    items.push_back(std::move(item));
  }
  const core::Measurement result = core::computeMassProperties(items, _measureOptions);
  QApplication::restoreOverrideCursor();

  _measurementsDock->show();
  // Adding emits MeasurementsPanel::displayChanged, so syncMeasurementWitnesses draws the witness.
  _measurements->addMeasurement(result);
  if (!result.ok) {
    statusBar()->showMessage(QString::fromStdString(result.error), 6000);
  }
}

bool MainWindow::isMeshModel() const {
  const std::shared_ptr<const core::AssemblyIndex>& index = _tab->scene()->model();
  return index && index->document() && core::isMeshFormat(index->document()->format());
}

QString MainWindow::meshNotice() const {
  const std::shared_ptr<const core::AssemblyIndex>& index = _tab->scene()->model();
  const QString format = index && index->document()
                             ? QString::fromLatin1(core::displayName(index->document()->format()))
                             : QString();
  return tr("Measuring exact geometry, Check Geometry and Check Clashes are off for mesh files (%1); Mass "
            "Properties and Wall Thickness use the triangles.")
      .arg(format);
}

void MainWindow::updateCrashActivity() {
  QStringList activity;
  const auto add = [&activity](bool on, const char* what) {
    if (on) {
      activity.append(QString::fromLatin1(what));
    }
  };
  add(_import != nullptr, "importing");
  add(_export != nullptr, "exporting geometry");
  // Checks run in the background of every tab, not only the one shown.
  const std::vector<ModelTab*> tabs = allTabs();
  const auto anyTab = [&tabs](auto&& running) { return std::any_of(tabs.begin(), tabs.end(), running); };
  add(anyTab([](const ModelTab* tab) { return tab->checks().geometryJob != nullptr; }), "checking geometry");
  add(anyTab([](const ModelTab* tab) { return tab->checks().clashJob != nullptr; }), "checking clashes");
  add(anyTab([](const ModelTab* tab) { return tab->checks().thicknessJob != nullptr; }),
      "measuring wall thickness");
  add(_tab->thicknessScene()->isShown(), "wall thickness view");
  add(anyTab([](const ModelTab* tab) { return tab->checks().comparisonJob != nullptr; }),
      "comparing revisions");
  add(_tab->comparisonScene()->isShown(), "comparison view");
  add(_tab->measureTool()->isActive(), "measuring");
  add(_tab->sectionTool()->isActive(), "section view");
  add(_tab->isExploded(), "exploded view");
  add(_tab->markupScene()->isSketching(), "sketching");
  add(_tab->markupScene()->isPickingNote() || _tab->sectionTool()->isPicking(), "picking a face");
  const QString text = activity.isEmpty() ? QStringLiteral("viewing") : activity.join(QStringLiteral(", "));
  if (text != _crashActivity) {
    _crashActivity = text;
    setCrashContext(CrashContext::Activity, text);
  }
}

void MainWindow::trackCrashActivity(QObject* job) {
  updateCrashActivity();
  // Once the job is gone, its pointer reads null; queued so the check runs after the deletion.
  connect(job, &QObject::destroyed, this, [this] { updateCrashActivity(); }, Qt::QueuedConnection);
}

void MainWindow::openCrashReports() {
  const CrashReports reports(CrashReports::defaultFolder());
  if (reports.reports().isEmpty()) {
    QMessageBox::information(this, tr("Crash Reports"),
                             tr("There are no crash reports. If %1 ever crashes, a report is saved on this "
                                "computer and shown the next time it starts.")
                                 .arg(QString::fromUtf8(core::AppName)));
    return;
  }
  QDesktopServices::openUrl(QUrl::fromLocalFile(reports.folder()));
}

void MainWindow::updateActions() {
  updateCrashActivity();
  const bool hasModel = _tab->scene()->model() != nullptr;
  const bool hasSelection = hasModel && !selectedNodes().empty();
  _closeAction->setEnabled(hasModel);
  if (_closeAllAction != nullptr) {
    _closeAllAction->setEnabled(openTabCount() > 0);
    _nextTabAction->setEnabled(_activePane->count() > 1);
    _previousTabAction->setEnabled(_activePane->count() > 1);
    // Ctrl+\ splits, and unsplits once split.
    const bool split = isSplit();
    const QKeySequence splitKey(Qt::CTRL | Qt::Key_Backslash);
    _splitRightAction->setEnabled(!split && openTabCount() > 0);
    _splitRightAction->setShortcut(split ? QKeySequence() : splitKey);
    _splitDownAction->setEnabled(!split && openTabCount() > 0);
    _unsplitAction->setEnabled(split);
    _unsplitAction->setShortcut(split ? splitKey : QKeySequence());
    _moveToOtherPaneAction->setEnabled(_tab != _emptyTab && (split || _activePane->count() > 1));
    _otherPaneAction->setEnabled(split);
    _linkCamerasAction->setEnabled(split);
  }
  if (_compareAction != nullptr) {
    // An assembly is compared with nothing (docs/designs/assembly-editor.md, decision 15).
    _compareAction->setEnabled(hasModel && !_tab->isAssembly() && !_tab->checks().comparisonJob);
  }
  if (_duplicateAction != nullptr) {
    const bool editable = _tab->isAssembly() && !_tab->isExploded();
    _duplicateAction->setEnabled(editable && hasSelection);
    _deleteAction->setEnabled(editable && hasSelection);
    _addToAssemblyMenu->setEnabled(hasSelection);
    _editAsAssemblyAction->setEnabled(hasModel && !_tab->isAssembly());
    _saveAction->setEnabled(_tab->isAssembly());
    _saveAsAction->setEnabled(_tab->isAssembly());
    _insertFileAction->setEnabled(editable && !_import);
    {
      const std::vector<core::NodeId> instances = selectedInstances();
      const std::vector<core::NodeId> nodes =
          _tab->isAssembly() ? selectedNodes() : std::vector<core::NodeId>();
      const auto& index = _tab->scene()->model();
      const bool oneAssembly =
          instances.size() == 1 && index->node(instances.front()).kind == core::NodeKind::Assembly;
      _groupAction->setEnabled(editable && !instances.empty());
      _ungroupAction->setEnabled(editable && oneAssembly);
      _renameAction->setEnabled(editable && nodes.size() == 1);
      _renameDefinitionAction->setEnabled(editable && instances.size() == 1);
      _patternAction->setEnabled(editable && !instances.empty());
      _makeUniqueAction->setEnabled(editable && oneAssembly && index->instanceCount(instances.front()) > 1);
    }
    _mateAction->setEnabled(editable && hasModel && _tab->scene()->model()->partInstances().size() >= 2 &&
                            !isMeshModel());
  }
  _exportGeometryAction->setEnabled(hasModel && !_export);
  _exportPartsListAction->setEnabled(hasModel);
  _hideAction->setEnabled(hasSelection);
  _isolateAction->setEnabled(hasSelection);
  _transparentAction->setEnabled(hasSelection);
  _partColorAction->setEnabled(hasSelection);
  _resetPartColorAction->setEnabled(hasSelection);
  _fitSelectionAction->setEnabled(hasSelection);
  if (_setMaterialAction != nullptr) {
    _setMaterialAction->setEnabled(hasSelection);
    _clearMaterialAction->setEnabled(hasSelection);
  }
  _showAllAction->setEnabled(hasModel);
  _showAllPmiAction->setEnabled(_tab->pmi() && !_tab->pmi()->isEmpty());
  _semanticLabelsAction->setEnabled(_tab->pmi() && !_tab->pmi()->isEmpty());
  _sectionAction->setEnabled(hasModel);
  // A cheap test here; whether the parts can move apart is computed when the user explodes.
  _explodeAction->setEnabled(hasModel && _tab->scene()->model()->partInstances().size() >= 2 &&
                             !_tab->cannotExplode());
  if (_cancelPickAction != nullptr) {
    _cancelPickAction->setEnabled(_tab->sectionTool()->isPicking() || _tab->markupScene()->isPickingNote() ||
                                  _tab->markupScene()->isSketching());
  }
  if (_addNoteAction != nullptr) {
    _addNoteAction->setEnabled(hasModel);
    _sketchAction->setEnabled(hasModel);
    _importMarkupAction->setEnabled(hasModel);
    _exportMarkupAction->setEnabled(hasModel && !_tab->markup().empty());
    _deleteAllMarkupAction->setEnabled(hasModel && !_tab->markup().empty());
  }
  if (_stopMeasureAction != nullptr) {
    _stopMeasureAction->setEnabled(_tab->measureTool()->isActive());
    // A mesh file (docs/designs/mesh-import.md) has no exact faces, edges or circles to pick.
    const bool exact = hasModel && !isMeshModel();
    _massPropertiesAction->setEnabled(hasModel);
    _checkGeometryAction->setEnabled(exact && !_tab->checks().geometryJob);
    _checkClashesAction->setEnabled(exact && !_tab->checks().clashJob);
    _thicknessAction->setEnabled(hasModel);
    for (QAction* action : _measureGroup->actions()) {
      action->setEnabled(exact);
    }
  }
}

void MainWindow::onGlInitialized(bool ok, const QString& message) {
  if (!ok) {
    _glStatus->setText(tr("3D view unavailable"));
    QString details = message;
#ifdef __linux__
    details += tr("\n\nTry starting with --software-gl to use software rendering.");
#endif
    setCrashContext(CrashContext::Graphics, QStringLiteral("unavailable: ") + message);
    QMessageBox::critical(this, tr("Graphics Error"), details);
    return;
  }
  _glStatus->setText(message);
  setCrashContext(CrashContext::Graphics, _emptyTab->viewport()->glSummary());
  _glReady = true;
  applyViewPreferences(ViewPreferences::load());
  openNextQueuedFile();
}

// ---------------------------------------------------------------------------------
// Files
// ---------------------------------------------------------------------------------

void MainWindow::openFileWhenReady(const QString& path) {
  if (_glReady) {
    openFile(path);
  } else {
    _openQueue.append(path);
  }
}

void MainWindow::openNextQueuedFile() {
  while (!_openQueue.isEmpty() && !_import && _glReady) {
    openFile(_openQueue.takeFirst());
  }
}

void MainWindow::openFileDialog() {
  QSettings settings;
  const QString dir = settings.value(QLatin1String(LastDirKey)).toString();
  const QString path = QFileDialog::getOpenFileName(this, tr("Open Model"), dir, openFilters());
  if (!path.isEmpty()) {
    settings.setValue(QLatin1String(LastDirKey), QFileInfo(path).absolutePath());
    openFile(path);
  }
}

void MainWindow::openFile(const QString& path) {
  if (!QFileInfo::exists(path)) {
    QMessageBox::warning(this, tr("Open File"), tr("The file does not exist:\n%1").arg(path));
    return;
  }
  // A file that is open already is not opened twice: its tab becomes current.
  if (ModelTab* open = tabForPath(path)) {
    activateTab(open);
    statusBar()->showMessage(tr("%1 is already open.").arg(QFileInfo(path).fileName()), 4000);
    return;
  }
  if (_import) {
    // One import at a time: the others wait their turn, each opening in its own tab.
    const QString canonical = QFileInfo(path).canonicalFilePath();
    const bool waiting = QFileInfo(_import->path()).canonicalFilePath() == canonical ||
                         std::any_of(_openQueue.begin(), _openQueue.end(), [&](const QString& queued) {
                           return QFileInfo(queued).canonicalFilePath() == canonical;
                         });
    if (!waiting) {
      _openQueue.append(path);
    }
    return;
  }

  _import = new ImportJob(QFileInfo(path).absoluteFilePath(), this);

  _progress =
      new QProgressDialog(tr("Opening %1...").arg(QFileInfo(path).fileName()), tr("Cancel"), 0, 100, this);
  _progress->setWindowModality(Qt::WindowModal);
  _progress->setMinimumDuration(400);
  _progress->setAutoClose(false);
  _progress->setAutoReset(false);
  _progress->setValue(0);
  connect(_progress, &QProgressDialog::canceled, _import, &ImportJob::cancel);
  connect(_import, &ImportJob::progress, _progress, [this, path](int percent, const QString& stage) {
    if (_progress) {
      _progress->setLabelText(tr("%1\n%2...").arg(QFileInfo(path).fileName(), stage));
      _progress->setValue(std::min(percent, 99));
    }
  });
  connect(_import, &ImportJob::finished, this, &MainWindow::onImportFinished);

  statusBar()->showMessage(tr("Loading %1...").arg(QFileInfo(path).fileName()));
  _import->start();
  trackCrashActivity(_import);
}

void MainWindow::onImportFinished() {
  ImportJob* job = _import;
  if (job == nullptr) {
    return;
  }
  // Edit > Insert File's assembly, whatever the import's outcome: the next open is a file's own.
  const QPointer<ModelTab> insertTarget = std::exchange(_insertInto, nullptr);
  if (_progress) {
    _progress->close();
    _progress->deleteLater();
  }
  const core::ImportResult& result = job->result();
  const QString fileName = QFileInfo(job->path()).fileName();

  if (result.cancelled) {
    statusBar()->showMessage(tr("Opening %1 was cancelled.").arg(fileName), 5000);
  } else if (!result.ok || !job->index()) {
    statusBar()->clearMessage();
    QMessageBox::warning(this, tr("Open File"),
                         tr("Could not open %1.\n\n%2").arg(fileName, QString::fromStdString(result.error)));
  } else if (insertTarget && insertTarget->isAssembly()) {
    // Edit > Insert File: into the assembly, no tab of its own.
    insertModel(insertTarget, *job->index(), fileName, job->pmi() && !job->pmi()->isEmpty());
  } else if (std::unique_ptr<core::AssemblyEditor> editor =
                 core::AssemblyEditor::isOwnFile(*job->index()->document())
                     ? core::AssemblyEditor::reopen(*job->index())
                     : nullptr) {
    // An assembly STEP Complete saved opens for editing again (decision 1).
    ModelTab* tab = createTab();
    tab->setEditor(std::move(editor), QString());
    _activePane->addTab(tab, fileName, QDir::toNativeSeparators(job->path()));
    showAssembly(tab);
    addRecentFile(job->path());
    loadModelData(job->path()); // the tab's path, so its title, and the views kept for it
    refreshTabTitle(tab);
    refreshWindowTitle();
    statusBar()->showMessage(tr("Opened the assembly %1 for editing.").arg(fileName), 8000);
  } else {
    // The model opens in a tab of its own, made only now that it loaded.
    std::shared_ptr<const core::AssemblyIndex> index = job->index();
    ModelTab* tab = createTab();
    _activePane->addTab(tab, QFileInfo(job->path()).fileName(), QDir::toNativeSeparators(job->path()));
    activateTab(tab); // the panels now show the new, still empty, tab
    _tab->scene()->setModel(index);
    _tab->sectionTool()->setBounds(_tab->scene()->boundingBox(index->roots()));
    _sectionPanel->refresh();
    _tab->setPmi(job->pmi());
    _tab->pmiScene()->setModel(_tab->pmi(), index, _tab->viewport()->devicePixelRatioF());
    _pmiPanel->setModel(_tab->pmi());
    {
      const QSignalBlocker blocker(_semanticLabelsAction);
      _semanticLabelsAction->setChecked(_tab->pmiScene()->semanticLabelsVisible()); // auto default per file
    }
    _tab->scheduleDeclutter();
    if (_tab->pmi() && !_tab->pmi()->isEmpty()) {
      _pmiDock->show();
      _pmiDock->raise();
    }
    render::SceneManager* scene = _tab->scene();
    _tab->treeModel()->setModel(index, [scene](core::NodeId id) { return scene->isVisible(id); });
    _treeView->expandToDepth(0);
    ModelTab::ImportSummary imported;
    imported.stats = result.stats;
    imported.elapsedSeconds = job->elapsedSeconds();
    int problems = 0;
    for (const core::ImportMessage& message : result.messages) {
      QString text =
          QStringLiteral("%1: %2").arg(severityLabel(message.severity), QString::fromStdString(message.text));
      if (message.count > 1) {
        text += tr(" (%1 times)").arg(message.count);
      }
      imported.messages.append(text);
      problems += message.severity != core::ImportMessage::Severity::Info ? message.count : 0;
    }
    const auto& document = index->document();
    imported.unit = QString::fromStdString(document->fileUnitName());
    if (document->fileUnit()) {
      imported.unit = QString::fromUtf8(core::symbol(*document->fileUnit()).data());
    }
    _tab->setImportSummary(std::move(imported));
    showImportSummaryOf(_tab);

    addRecentFile(job->path());
    loadModelData(job->path());
    refreshWindowTitle();
    setCrashContext(CrashContext::Model, crashModelContext(_tab));
    _tab->viewport()->fitAll();            // once the new tab's view has a size, if it has none yet
    _cameraLink->resync(_tab->viewport()); // opened beside a linked view: it takes that camera
    _tab->viewport()->invalidateScene();

    QString summary = tr("Loaded %1: %2 part instances, %3 unique parts in %4 s.")
                          .arg(fileName)
                          .arg(index->partInstances().size())
                          .arg(index->uniquePartCount())
                          .arg(job->elapsedSeconds(), 0, 'f', 1);
    if (problems > 0) {
      summary += tr(" %1 translator messages (View → Panels → Import Messages).").arg(problems);
    }
    if (isMeshModel()) {
      summary += QLatin1Char(' ') + meshNotice();
    }
    statusBar()->showMessage(summary, 15000);
  }

  job->deleteLater();
  _import = nullptr;
  updateActions();
  core::releaseFreedMemory(); // a cancelled or failed import's data

  openNextQueuedFile();
}

void MainWindow::closeModel() {
  closeTab(_tab); // nothing for the empty page
}

void MainWindow::addRecentFile(const QString& path) {
  QSettings settings;
  QStringList files = settings.value(QLatin1String(RecentFilesKey)).toStringList();
  files.removeAll(path);
  files.prepend(path);
  while (files.size() > MaxRecentFiles) {
    files.removeLast();
  }
  settings.setValue(QLatin1String(RecentFilesKey), files);
}

void MainWindow::rebuildRecentMenu() {
  _recentMenu->clear();
  const QStringList files = QSettings().value(QLatin1String(RecentFilesKey)).toStringList();
  for (const QString& path : files) {
    QAction* action =
        _recentMenu->addAction(QFileInfo(path).fileName(), this, [this, path] { openFile(path); });
    action->setToolTip(path);
    action->setStatusTip(path);
    action->setEnabled(QFileInfo::exists(path));
  }
  if (files.isEmpty()) {
    _recentMenu->addAction(tr("No recent files"))->setEnabled(false);
  } else {
    _recentMenu->addSeparator();
    _recentMenu->addAction(tr("Clear Recent Files"), this,
                           [] { QSettings().remove(QLatin1String(RecentFilesKey)); });
  }
}

ModelTab* MainWindow::tabAt(const QPoint& windowPos) const {
  for (QWidget* widget = childAt(windowPos); widget != nullptr; widget = widget->parentWidget()) {
    if (auto* tab = qobject_cast<ModelTab*>(widget)) {
      return tab;
    }
  }
  return nullptr;
}

ModelTab* MainWindow::dropTargetFor(const QMimeData* data, const QPoint& windowPos, ModelTab** source) const {
  const std::optional<AssemblyTreeModel::DraggedNodes> dragged = AssemblyTreeModel::draggedNodes(data);
  if (!dragged) {
    return nullptr;
  }
  ModelTab* from = nullptr;
  for (ModelTab* tab : allTabs()) {
    if (tab->treeModel() == dragged->source) {
      from = tab; // compared, never dereferenced: the drag may outlive its model
    }
  }
  ModelTab* target = tabAt(windowPos);
  if (from == nullptr || target == nullptr || target == from || !target->isAssembly()) {
    return nullptr;
  }
  if (source != nullptr) {
    *source = from;
  }
  return target;
}

void MainWindow::dragMoveEvent(QDragMoveEvent* event) {
  if (AssemblyTreeModel::draggedNodes(event->mimeData())) {
    if (dropTargetFor(event->mimeData(), event->position().toPoint(), nullptr) != nullptr) {
      event->acceptProposedAction();
    } else {
      event->ignore();
    }
    return;
  }
  QMainWindow::dragMoveEvent(event);
}

void MainWindow::dragEnterEvent(QDragEnterEvent* event) {
  if (AssemblyTreeModel::draggedNodes(event->mimeData())) {
    event->acceptProposedAction(); // where it may drop is decided as it moves
    return;
  }
  const QList<QUrl> urls = event->mimeData()->urls();
  if (std::any_of(urls.begin(), urls.end(),
                  [](const QUrl& url) { return url.isLocalFile() && isCadFile(url.toLocalFile()); })) {
    event->acceptProposedAction();
  }
}

void MainWindow::dropEvent(QDropEvent* event) {
  if (const auto dragged = AssemblyTreeModel::draggedNodes(event->mimeData())) {
    ModelTab* source = nullptr;
    if (ModelTab* target = dropTargetFor(event->mimeData(), event->position().toPoint(), &source)) {
      addNodesToAssembly(source, dragged->nodes, target);
      event->acceptProposedAction();
    } else {
      event->ignore();
    }
    return;
  }
  // Each model file opens in its own tab, in the order dropped, in the pane dropped on.
  for (QWidget* widget = childAt(event->position().toPoint()); widget != nullptr;
       widget = widget->parentWidget()) {
    if (auto* pane = qobject_cast<TabPane*>(widget)) {
      activatePane(pane);
      break;
    }
  }
  bool any = false;
  for (const QUrl& url : event->mimeData()->urls()) {
    if (url.isLocalFile() && isCadFile(url.toLocalFile())) {
      openFile(url.toLocalFile());
      any = true;
    }
  }
  if (any) {
    event->acceptProposedAction();
  }
}

// ---------------------------------------------------------------------------------
// Selection (tree <-> 3D)
// ---------------------------------------------------------------------------------

std::vector<core::NodeId> MainWindow::selectedNodes() const {
  std::vector<core::NodeId> nodes;
  for (const QModelIndex& index : _treeView->selectionModel()->selectedRows()) {
    const core::NodeId id = _tab->treeModel()->nodeId(_tab->treeProxy()->mapToSource(index));
    if (id != core::NoNode) {
      nodes.push_back(id);
    }
  }
  return nodes;
}

void MainWindow::onTreeSelectionChanged() {
  const std::vector<core::NodeId> nodes = selectedNodes();
  _properties->showSelection(nodes);
  updateActions();
  updatePlacement();
  if (_syncingSelection) {
    return;
  }
  if (_tab->measureTool()->isActive()) {
    return; // in measure mode the 3D selection holds picks, not parts
  }
  _syncingSelection = true;
  if (!_tab->pmiScene()->highlighted().empty()) {
    _tab->pmiScene()->highlight({});
    _pmiPanel->selectPmi({});
  }
  _tab->scene()->select(nodes);
  _tab->viewport()->invalidateScene();
  _syncingSelection = false;
}

void MainWindow::applyTreeFilter() {
  _tab->treeProxy()->setFilterText(_treeFilter->text());
  if (_tab->treeProxy()->filtering()) {
    expandToMatches({});
    return;
  }
  // Back to the unfiltered tree: the usual first level, plus the path to the selection.
  _treeView->collapseAll();
  _treeView->expandToDepth(0);
  const QModelIndexList selected = _treeView->selectionModel()->selectedRows();
  if (!selected.isEmpty()) {
    _treeView->scrollTo(selected.first());
  }
}

void MainWindow::focusTreeFilter() {
  _treeDock->show();
  _treeDock->raise();
  _treeFilter->setFocus(Qt::ShortcutFocusReason);
  _treeFilter->selectAll();
}

bool MainWindow::expandToMatches(const QModelIndex& parent) {
  bool found = false;
  for (int row = 0; row < _tab->treeProxy()->rowCount(parent); ++row) {
    const QModelIndex index = _tab->treeProxy()->index(row, 0, parent);
    const bool matchBelow = expandToMatches(index);
    _treeView->setExpanded(index, matchBelow);
    found = found || matchBelow || _tab->treeProxy()->matches(_tab->treeProxy()->mapToSource(index));
  }
  return found;
}

void MainWindow::onViewportSelectionChanged() {
  if (_syncingSelection || _tab->measureTool()->isActive() || _tab->sectionTool()->isPicking() ||
      _tab->markupScene()->isPickingNote()) {
    return;
  }
  _syncingSelection = true;
  QItemSelection selection;
  QModelIndex first;
  std::vector<core::NodeId> picked = _tab->scene()->selectedParts();
  if (_tab->isAssembly() && _tab->scene()->model()) {
    // In an assembly a click picks the instance the part belongs to, under the root: moving a
    // part inside a sub-assembly moves it in every copy of that sub-assembly
    // (docs/designs/assembly-editor.md, decision 6), so that is chosen in the tree on purpose.
    const core::AssemblyIndex& index = *_tab->scene()->model();
    std::vector<core::NodeId> instances;
    for (core::NodeId node : picked) {
      while (index.node(node).parent != core::NoNode &&
             index.node(index.node(node).parent).parent != core::NoNode) {
        node = index.node(node).parent;
      }
      if (std::find(instances.begin(), instances.end(), node) == instances.end()) {
        instances.push_back(node);
      }
    }
    picked = instances;
    _tab->scene()->select(picked); // the whole instance is highlighted
  }
  for (const core::NodeId part : picked) {
    // A part the filter hides stays selected in 3D but has no row to select.
    const QModelIndex index = _tab->treeProxy()->mapFromSource(_tab->treeModel()->indexOf(part));
    if (index.isValid()) {
      selection.select(index, index);
      if (!first.isValid()) {
        first = index;
      }
    }
  }
  _treeView->selectionModel()->select(selection,
                                      QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
  if (first.isValid()) {
    _treeView->scrollTo(first); // expands collapsed parents
    _treeView->selectionModel()->setCurrentIndex(first, QItemSelectionModel::NoUpdate);
  }
  _syncingSelection = false;

  // A picked annotation: select it in the PMI panel and show what it applies to.
  const std::vector<core::PmiId> pmi = _tab->pmiScene()->selectedPmi();
  if (!pmi.empty()) {
    _pmiPanel->selectPmi(pmi);
    _tab->pmiScene()->highlight(pmi);
    _properties->showPmi(_tab->pmi(), pmi);
    _tab->viewport()->invalidateScene();
  } else {
    if (!_tab->pmiScene()->highlighted().empty()) {
      _tab->pmiScene()->highlight({});
      _pmiPanel->selectPmi({});
      _tab->viewport()->invalidateScene();
    }
    _properties->showSelection(selectedNodes());
  }
  updateActions();
}

// ---------------------------------------------------------------------------------
// View commands
// ---------------------------------------------------------------------------------

void MainWindow::afterVisibilityChange() {
  _tab->treeModel()->refreshVisibility();
  _tab->markupScene()->updateVisibility(); // markup is hidden with its part
  _tab->viewport()->invalidateScene();
  updateActions();
}

void MainWindow::setNodeVisible(core::NodeId node, bool visible) {
  _tab->scene()->setVisible({node}, visible);
  afterVisibilityChange();
}

void MainWindow::hideSelected() {
  _tab->scene()->setVisible(selectedNodes(), false);
  afterVisibilityChange();
}

void MainWindow::isolateSelected() {
  _tab->scene()->isolate(selectedNodes());
  afterVisibilityChange();
}

void MainWindow::showAll() {
  _tab->scene()->showAll();
  afterVisibilityChange();
}

void MainWindow::toggleTransparencySelected() {
  const std::vector<core::NodeId> nodes = selectedNodes();
  if (nodes.empty() || !_tab->scene()->model()) {
    return;
  }
  // Toggle based on the first selected part: transparent -> opaque, otherwise -> transparent.
  const auto parts = _tab->scene()->model()->partsBelow(nodes.front());
  const bool makeTransparent =
      parts.empty() || std::find(_tab->transparentParts().begin(), _tab->transparentParts().end(),
                                 parts.front()) == _tab->transparentParts().end();
  _tab->scene()->setTransparency(nodes, makeTransparent ? Transparency : 0.0);
  for (const core::NodeId node : nodes) {
    for (const core::NodeId part : _tab->scene()->model()->partsBelow(node)) {
      _tab->transparentParts().erase(
          std::remove(_tab->transparentParts().begin(), _tab->transparentParts().end(), part),
          _tab->transparentParts().end());
      if (makeTransparent) {
        _tab->transparentParts().push_back(part);
      }
    }
  }
  _tab->viewport()->invalidateScene();
}

void MainWindow::fitSelection() {
  const Bnd_Box box = _tab->scene()->boundingBox(selectedNodes());
  if (box.IsVoid()) {
    return;
  }
  _tab->viewport()->view()->FitAll(box, 0.05, false);
  _tab->viewport()->invalidateScene();
}

void MainWindow::showContextMenu(QWidget* source, const QPoint& pos) {
  if (!_tab->scene()->model()) {
    return;
  }
  updateActions();
  QMenu menu(this);
  menu.addAction(_hideAction);
  menu.addAction(_isolateAction);
  menu.addAction(_showAllAction);
  menu.addSeparator();
  menu.addAction(_transparentAction);
  menu.addAction(_partColorAction);
  menu.addAction(_resetPartColorAction);
  menu.addAction(_fitSelectionAction);
  menu.addSeparator();
  QMenu* addTo = menu.addMenu(tr("&Add to Assembly"));
  fillAddToAssemblyMenu(addTo);
  addTo->setEnabled(!selectedNodes().empty());
  if (_tab->isAssembly()) {
    menu.addAction(_duplicateAction);
    menu.addAction(_deleteAction);
    menu.addSeparator();
    menu.addAction(_groupAction);
    menu.addAction(_ungroupAction);
    menu.addAction(_renameAction);
    menu.addAction(_renameDefinitionAction);
    menu.addAction(_makeUniqueAction);
    menu.addAction(_patternAction);
  }
  menu.exec(source->mapToGlobal(pos));
}

// ---------------------------------------------------------------------------------
// Help
// ---------------------------------------------------------------------------------

void MainWindow::setSectionView(bool on) {
  if (on && !_tab->scene()->model()) {
    statusBar()->showMessage(tr("Open a model to cut it."), 4000);
    on = false;
  }
  if (on) {
    collapseExplode(); // a plane cuts the assembled model
    if (!_tab->sectionTool()->isActive()) {
      render::SectionPlane first = _tab->sectionTool()->plane(0);
      first.enabled = true;
      _tab->sectionTool()->setPlane(0, first);
    }
    _sectionDock->show();
    _sectionDock->raise();
  } else {
    _tab->sectionTool()->reset();
  }
  {
    const QSignalBlocker blocker(_sectionAction);
    _sectionAction->setChecked(on);
  }
  _sectionPanel->refresh();
  _tab->viewport()->invalidateScene();
}

// ---------------------------------------------------------------------------------
// Exploded view (docs/designs/exploded-view.md)
// ---------------------------------------------------------------------------------

void MainWindow::setExploded(bool on) {
  if (on && (!_tab->scene()->model() || !_tab->explodeLayout().canExplode())) {
    statusBar()->showMessage(_tab->scene()->model() ? tr("This model has no parts to move apart.")
                                                    : tr("Open an assembly to explode it."),
                             4000);
    on = false;
    _explodePanel->setAvailable(!_tab->cannotExplode()); // the slider would only repeat this
    updateActions();
  }
  QStringList stopped;
  if (on && !_tab->isExploded()) {
    // One mode at a time: these work on, or draw on, the assembled model. Say which were on.
    const auto note = [&stopped](bool wasOn, const QString& what) {
      if (wasOn) {
        stopped.append(what);
      }
    };
    note(_tab->measureTool()->isActive(), tr("measuring"));
    note(_tab->sectionTool()->isPicking() || _tab->markupScene()->isPickingNote(), tr("the face pick"));
    note(_tab->markupScene()->isSketching(), tr("sketching"));
    note(_tab->sectionTool()->isActive(), tr("the section view"));
    note(_tab->thicknessScene()->isShown() || _tab->checks().thicknessJob, tr("wall thickness"));
    note(_tab->comparisonScene()->isShown() || _tab->checks().comparisonJob, tr("the comparison"));
    note(_tab->highlight() != Highlight::None, tr("the check highlight"));
    setMeasureMode(-1);
    _tab->sectionTool()->cancelPick();
    _tab->markupScene()->cancelNotePick();
    setSketching(false);
    if (_tab->sectionTool()->isActive()) {
      setSectionView(false);
    }
    if (_tab->thicknessScene()->isShown() || _tab->checks().thicknessJob) {
      stopThickness();
    }
    if (_tab->comparisonScene()->isShown() || _tab->checks().comparisonJob) {
      stopComparison();
    }
    clearHighlight(Highlight::GeometryIssue);
    clearHighlight(Highlight::Clash);
    if (_explodePanel->distance() == 0) {
      _explodePanel->setDistance(ExplodePanel::DefaultDistance); // 0 % would look assembled
    }
    _explodeDock->show();
    _explodeDock->raise();
  }
  const bool changed = on != _tab->isExploded();
  _tab->setExploded(on);
  {
    const QSignalBlocker blocker(_explodeAction);
    _explodeAction->setChecked(on);
  }
  _explodePanel->setExploded(on);
  if (changed) {
    applyExplode();
    syncMeasurementWitnesses();
    updateActions();
  }
  if (!stopped.isEmpty()) {
    statusBar()->showMessage(tr("Exploded view: turned off %1.").arg(stopped.join(tr(", "))), 6000);
  }
  updatePlacement(); // exploded parts are not placed
}

void MainWindow::setExplodeDistance(int percent) {
  _explodePanel->setDistance(std::clamp(percent, 0, 100));
  const bool apart = _explodePanel->distance() > 0;
  if (!_tab->isExploded() && _tab->cannotExplode()) {
    return; // said once when it was refused
  }
  if (_tab->isExploded() && apart) {
    applyExplode();
  } else if (apart != _tab->isExploded()) {
    setExploded(apart); // moving the slider explodes; at 0 % the parts are back, so it collapses
  }
}

int MainWindow::explodeDistance() const {
  return _explodePanel->distance();
}

void MainWindow::applyExplode() {
  _tab->applyExplode(_explodePanel->distance() / 100.0);
}

void MainWindow::collapseExplode() {
  if (_tab->isExploded()) {
    setExploded(false);
    statusBar()->showMessage(tr("Exploded view collapsed."), 4000);
  }
}

void MainWindow::resetExplode() {
  setExploded(false);
  _tab->resetExplodeLayout();
  _explodePanel->setAvailable(true);
}

// ---------------------------------------------------------------------------------
// PMI
// ---------------------------------------------------------------------------------

void MainWindow::onPmiSelected(const std::vector<core::PmiId>& ids) {
  if (_tab->measureTool()->isActive()) {
    setMeasureMode(-1); // PMI selection replaces measurement picks
  }
  _syncingSelection = true;
  _treeView->clearSelection();
  _syncingSelection = false;
  _tab->pmiScene()->highlight(ids);
  if (ids.empty()) {
    _properties->showSelection({});
  } else {
    _properties->showPmi(_tab->pmi(), ids);
  }
  _tab->viewport()->invalidateScene();
  updateActions();
}

void MainWindow::activateSavedView(int viewId) {
  if (!_tab->pmi() || viewId < 0 || viewId >= static_cast<int>(_tab->pmi()->views().size())) {
    return;
  }
  const core::PmiSavedView& view = _tab->pmi()->views()[static_cast<size_t>(viewId)];
  collapseExplode(); // its camera and clipping were made for the assembled model
  _tab->pmiScene()->applyView(view, _tab->viewport()->view());
  _tab->scheduleDeclutter();
  _pmiPanel->setVisible(_pmiPanel->visibleIds(), false);
  _pmiPanel->setVisible(view.pmi, true);
  _showAllPmiAction->setEnabled(true);
  _tab->viewport()->invalidateScene();
  QString message = tr("Saved view \"%1\": %n annotation(s)", nullptr, static_cast<int>(view.pmi.size()))
                        .arg(QString::fromStdString(view.name));
  if (!view.clippingPlanes.empty()) {
    message += tr(", %n clipping plane(s)", nullptr, static_cast<int>(view.clippingPlanes.size()));
  }
  statusBar()->showMessage(message + tr(". View → Show All PMI restores the full view."), 8000);
}

void MainWindow::showAllPmi() {
  _tab->pmiScene()->clearViewClipping(_tab->viewport()->view());
  if (_tab->pmi()) {
    std::vector<core::PmiId> all;
    for (const core::PmiItem& item : _tab->pmi()->items()) {
      all.push_back(item.id);
    }
    _tab->pmiScene()->setVisible(all, true);
    _pmiPanel->setVisible(all, true);
  }
  _tab->viewport()->invalidateScene();
}

// ---------------------------------------------------------------------------------
// Image export and view preferences
// ---------------------------------------------------------------------------------

void MainWindow::exportImage() {
  if (!_glReady) {
    return;
  }
  QSettings settings;
  const QString dirKey = QStringLiteral("export/directory");
  // The window title is "<file> — <app>" while a model is open.
  const QString suggested =
      _closeAction->isEnabled()
          ? QFileInfo(windowTitle().section(QChar(0x2014), 0, 0).trimmed()).completeBaseName()
          : QStringLiteral("view");
  QString selectedFilter;
  QString path =
      QFileDialog::getSaveFileName(this, tr("Export Image"),
                                   settings.value(dirKey, QDir::homePath()).toString() + QLatin1Char('/') +
                                       suggested + QStringLiteral(".png"),
                                   tr("PNG image (*.png);;JPEG image (*.jpg *.jpeg)"), &selectedFilter);
  if (path.isEmpty()) {
    return;
  }
  settings.setValue(dirKey, QFileInfo(path).absolutePath());
  const QString suffix = QFileInfo(path).suffix().toLower();
  const bool jpeg = suffix == QLatin1String("jpg") || suffix == QLatin1String("jpeg") ||
                    (suffix != QLatin1String("png") && selectedFilter.startsWith(QLatin1String("JPEG")));
  if (suffix.isEmpty() || (suffix != QLatin1String("png") && !jpeg)) {
    path += jpeg ? QStringLiteral(".jpg") : QStringLiteral(".png");
  }

  ExportImageDialog dialog(_tab->viewport()->framebufferSize(), render::OcctViewport::MaxExportSize, !jpeg,
                           this);
  if (dialog.exec() != QDialog::Accepted) {
    return;
  }
  QApplication::setOverrideCursor(Qt::WaitCursor);
  const QSize size = dialog.imageSize();
  const QImage image = _tab->viewport()->renderImage(size.width(), size.height(), dialog.background());
  QApplication::restoreOverrideCursor();

  const bool saved = !image.isNull() && (jpeg ? image.save(path, "JPEG", 92) : image.save(path, "PNG"));
  if (saved) {
    statusBar()->showMessage(tr("Saved %1 x %2 image to %3").arg(image.width()).arg(image.height()).arg(path),
                             8000);
  } else {
    QMessageBox::warning(this, tr("Export Image"),
                         image.isNull() ? tr("The 3D view could not be rendered at this size.")
                                        : tr("Could not write %1.").arg(path));
  }
}

// ---------------------------------------------------------------------------------
// Geometry export (docs/designs/geometry-export.md)
// ---------------------------------------------------------------------------------

namespace {

QString geometryFileFilter(core::GeometryFormat format) {
  switch (format) {
  case core::GeometryFormat::StlMerged:
  case core::GeometryFormat::StlPerPart:
    return MainWindow::tr("STL files (*.stl)");
  case core::GeometryFormat::Obj:
    return MainWindow::tr("OBJ files (*.obj)");
  case core::GeometryFormat::Gltf:
    return MainWindow::tr("glTF files (*.gltf)");
  case core::GeometryFormat::Glb:
    return MainWindow::tr("GLB files (*.glb)");
  }
  return {};
}

} // namespace

void MainWindow::exportGeometry() {
  const std::shared_ptr<const core::AssemblyIndex>& index = _tab->scene()->model();
  if (!index || _export) {
    return;
  }
  ExportGeometryDialog dialog(!_tab->scene()->selectedParts().empty(), this);
  if (dialog.exec() != QDialog::Accepted) {
    return;
  }
  const core::GeometryExportOptions options = dialog.options();

  QSettings settings;
  const QString dirKey = QStringLiteral("exportGeometry/directory");
  const QString dir =
      settings.value(dirKey, settings.value(QStringLiteral("export/directory"), QDir::homePath())).toString();
  QString path;
  if (core::writesFolder(options.format)) {
    path = QFileDialog::getExistingDirectory(this, tr("Export Geometry: Choose a Folder for the Parts"), dir);
    if (!path.isEmpty()) {
      settings.setValue(dirKey, path);
    }
  } else {
    const QString source = QString::fromStdString(index->document()->sourcePath());
    const QString baseName =
        source.isEmpty() ? QStringLiteral("model") : QFileInfo(source).completeBaseName();
    const QString extension = QString::fromStdString(core::fileExtension(options.format));
    path = QFileDialog::getSaveFileName(this, tr("Export Geometry"),
                                        dir + QLatin1Char('/') + baseName + extension,
                                        geometryFileFilter(options.format));
    if (!path.isEmpty()) {
      if (!path.endsWith(extension, Qt::CaseInsensitive)) {
        path += extension;
      }
      settings.setValue(dirKey, QFileInfo(path).absolutePath());
    }
  }
  if (!path.isEmpty()) {
    exportGeometryTo(path, options, dialog.selectedPartsOnly());
  }
}

void MainWindow::exportGeometryTo(const QString& path, const core::GeometryExportOptions& options,
                                  bool selectedOnly) {
  const std::shared_ptr<const core::AssemblyIndex> index = _tab->scene()->model();
  if (!index || _export) {
    return;
  }
  std::vector<core::NodeId> parts;
  if (selectedOnly) {
    parts = _tab->scene()->selectedParts();
  } else {
    for (const core::NodeId id : index->partInstances()) {
      if (_tab->scene()->isVisible(id)) {
        parts.push_back(id);
      }
    }
  }
  if (parts.empty()) {
    QMessageBox::information(this, tr("Export Geometry"),
                             selectedOnly ? tr("No parts are selected.") : tr("No parts are visible."));
    return;
  }

  // The job keeps the model alive, so closing or replacing it meanwhile is safe; the export
  // simply finishes with the parts it was given.
  // An assembly's glTF and OBJ writers read placements from its document: after a move, only the
  // exact snapshot has them (core::AssemblyEditor::exactSnapshot; the node ids are the same).
  _export = new ExportJob(_tab->isAssembly() ? _tab->editor()->exactSnapshot() : index, std::move(parts),
                          path, options, this);
  const QString name = QFileInfo(path).fileName();
  _exportProgress = new QProgressDialog(tr("Exporting %1...").arg(name), tr("Cancel"), 0, 100, this);
  _exportProgress->setWindowTitle(tr("Export Geometry"));
  _exportProgress->setWindowModality(Qt::WindowModal);
  _exportProgress->setMinimumDuration(400);
  _exportProgress->setAutoClose(false);
  _exportProgress->setAutoReset(false);
  _exportProgress->setValue(0);
  connect(_exportProgress, &QProgressDialog::canceled, _export, &ExportJob::cancel);
  connect(_export, &ExportJob::progress, _exportProgress, [this, name](int percent, const QString& stage) {
    if (_exportProgress) {
      _exportProgress->setLabelText(tr("%1\n%2...").arg(name, stage));
      _exportProgress->setValue(std::min(percent, 99));
    }
  });
  connect(_export, &ExportJob::finished, this, &MainWindow::onExportFinished);
  statusBar()->showMessage(tr("Exporting %1...").arg(name));
  _export->start();
  trackCrashActivity(_export);
  updateActions();
}

void MainWindow::onExportFinished() {
  ExportJob* job = _export;
  if (job == nullptr) {
    return;
  }
  if (_exportProgress) {
    _exportProgress->close();
    _exportProgress->deleteLater();
  }
  const core::GeometryExportResult& result = job->result();
  const QString name = QFileInfo(job->path()).fileName();
  if (result.cancelled) {
    statusBar()->showMessage(tr("Export of %1 was cancelled.").arg(name), 5000);
  } else if (!result.ok || result.files.empty()) {
    statusBar()->clearMessage();
    QMessageBox::warning(this, tr("Export Geometry"),
                         tr("Could not export %1.\n\n%2").arg(name, QString::fromStdString(result.error)));
  } else {
    QString message;
    if (core::writesFolder(job->options().format)) {
      message = tr("Exported %n part(s)", nullptr, job->partCount()) + QLatin1Char(' ') +
                tr("to %n file(s) in %1", nullptr, static_cast<int>(result.files.size())).arg(job->path());
    } else {
      const qint64 bytes = QFileInfo(QString::fromStdString(result.files.front())).size();
      message =
          tr("Exported %n part(s)", nullptr, job->partCount()) + QLatin1Char(' ') +
          tr("to %1 (%2)").arg(QDir::toNativeSeparators(job->path()), QLocale().formattedDataSize(bytes));
    }
    if (result.skippedFaces > 0) {
      message +=
          QLatin1String("; ") + tr("%n face(s) had no mesh and were left out", nullptr, result.skippedFaces);
    }
    statusBar()->showMessage(message, 10000);
  }
  job->deleteLater();
  _export = nullptr;
  updateActions();
}

// ---------------------------------------------------------------------------------
// Parts list (docs/designs/parts-list-export.md)
// ---------------------------------------------------------------------------------

void MainWindow::exportPartsList() {
  const std::shared_ptr<const core::AssemblyIndex>& index = _tab->scene()->model();
  if (!index) {
    return;
  }
  PartsListDialog dialog(this);
  if (dialog.exec() != QDialog::Accepted) {
    return;
  }
  QSettings settings;
  const QString dirKey = QStringLiteral("partsList/directory");
  const QString source = QString::fromStdString(index->document()->sourcePath());
  const QString baseName = source.isEmpty() ? QStringLiteral("model") : QFileInfo(source).completeBaseName();
  const QString dir =
      settings.value(dirKey, settings.value(QStringLiteral("export/directory"), QDir::homePath())).toString();
  QString path = QFileDialog::getSaveFileName(
      this, tr("Export Parts List"),
      dir + QLatin1Char('/') + baseName + tr(" parts") + QStringLiteral(".csv"), tr("CSV files (*.csv)"));
  if (path.isEmpty()) {
    return;
  }
  if (!path.endsWith(QStringLiteral(".csv"), Qt::CaseInsensitive)) {
    path += QStringLiteral(".csv");
  }
  settings.setValue(dirKey, QFileInfo(path).absolutePath());
  core::PartsListOptions options;
  options.volume = dialog.volume();
  options.mass = dialog.mass();
  options.boundingBox = dialog.boundingBox();
  exportPartsListTo(path, options, dialog.visibleOnly());
}

bool MainWindow::exportPartsListTo(const QString& path, const core::PartsListOptions& requested,
                                   bool visibleOnly) {
  const std::shared_ptr<const core::AssemblyIndex> index = _tab->scene()->model();
  if (!index) {
    return false;
  }
  core::PartsListOptions options = requested;
  options.lengthUnit = _measureOptions.lengthUnit;
  options.massUnit = _measureOptions.massUnit;
  options.decimals = _measureOptions.decimals;

  std::vector<core::NodeId> parts;
  for (const core::NodeId part : index->partInstances()) {
    if (!visibleOnly || _tab->scene()->isVisible(part)) {
      parts.push_back(part);
    }
  }
  if (parts.empty()) {
    QMessageBox::information(this, tr("Export Parts List"), tr("No parts are visible."));
    return false;
  }

  // Volumes and sizes can take a while on a big model: a progress dialog with Cancel, updated
  // from the computation (on this thread).
  QProgressDialog progressDialog(tr("Measuring parts..."), tr("Cancel"), 0, 100, this);
  progressDialog.setWindowTitle(tr("Export Parts List"));
  progressDialog.setWindowModality(Qt::WindowModal);
  progressDialog.setMinimumDuration(500);
  core::CancelToken cancel;
  const auto onProgress = [&](double fraction, std::string_view) {
    progressDialog.setValue(static_cast<int>(fraction * 100.0));
    QCoreApplication::processEvents();
    if (progressDialog.wasCanceled()) {
      cancel.cancel();
    }
  };
  const core::PartsList list = core::buildPartsList(
      *index, parts, options,
      [this](core::NodeId part) -> std::optional<core::Material> {
        const std::optional<PropertiesPanel::PartMaterial> material = materialOf(part);
        return material ? std::optional<core::Material>(material->material) : std::nullopt;
      },
      onProgress, &cancel);
  progressDialog.close();
  if (list.cancelled || !list.ok) {
    statusBar()->showMessage(tr("Export of the parts list was cancelled."), 5000);
    return false;
  }

  QSaveFile file(path);
  bool written = file.open(QIODevice::WriteOnly);
  if (written) {
    file.write("\xEF\xBB\xBF"); // UTF-8 with BOM, as the Measurements export: spreadsheets show mm³
    file.write(QByteArray::fromStdString(core::toCsv(list, options)));
    written = file.commit();
  }
  if (!written) {
    QMessageBox::warning(this, tr("Export Parts List"),
                         tr("Could not write %1.\n\n%2").arg(path, file.errorString()));
    return false;
  }
  statusBar()->showMessage(tr("Exported %n part(s)", nullptr, static_cast<int>(list.rows.size())) +
                               QLatin1Char(' ') +
                               tr("(%n instance(s))", nullptr, static_cast<int>(parts.size())) +
                               QLatin1Char(' ') + tr("to %1").arg(QDir::toNativeSeparators(path)),
                           8000);
  return true;
}

// ---------------------------------------------------------------------------------
// User saved views (docs/designs/user-saved-views.md)
// ---------------------------------------------------------------------------------

void MainWindow::rebuildSavedViewsMenu() {
  _savedViewsMenu->clear();
  const bool hasModel = _tab->scene()->model() != nullptr;
  QAction* save = _savedViewsMenu->addAction(tr("&Save Current View..."), this, &MainWindow::saveCurrentView);
  save->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_V));
  save->setEnabled(hasModel);
  if (!_tab->userViews().empty()) {
    _savedViewsMenu->addSeparator();
  }
  for (int i = 0; i < static_cast<int>(_tab->userViews().size()); ++i) {
    // "&1 Front flange": the first nine get a mnemonic number.
    const QString label =
        i < 9 ? QStringLiteral("&%1 %2").arg(i + 1).arg(_tab->userViews()[static_cast<size_t>(i)].name)
              : _tab->userViews()[static_cast<size_t>(i)].name;
    _savedViewsMenu->addAction(label, this, [this, i] { restoreUserView(i); });
  }
  _savedViewsMenu->addSeparator();
  QAction* manage =
      _savedViewsMenu->addAction(tr("&Manage Saved Views..."), this, &MainWindow::manageSavedViews);
  manage->setEnabled(hasModel && !_tab->userViews().empty());
}

void MainWindow::loadModelData(const QString& modelPath) {
  const ModelDataStore::Loaded loaded = _tab->loadStoredData(_modelStore, modelPath);
  refreshMarkup();
  applyPartColors();
  if (!loaded.ok) {
    statusBar()->showMessage(tr("The saved views of this model could not be read (%1).").arg(loaded.error),
                             8000);
  }
  rebuildSavedViewsMenu();
}

void MainWindow::saveModelData() {
  QString error;
  if (!_tab->saveStoredData(_modelStore, &error)) {
    QMessageBox::warning(this, tr("Model Data"),
                         tr("The data kept for this model could not be written.\n\n%1").arg(error));
  }
}

void MainWindow::writeUserViews() {
  _tab->storeUserViews();
  saveModelData();
  rebuildSavedViewsMenu();
}

// ---------------------------------------------------------------------------------
// Part colors (docs/designs/part-color-overrides.md)
// ---------------------------------------------------------------------------------

namespace {

Quantity_Color quantityColor(const QColor& color) {
  return Quantity_Color(color.redF(), color.greenF(), color.blueF(), Quantity_TOC_sRGB);
}

} // namespace

void MainWindow::choosePartColor() {
  const std::vector<core::NodeId> nodes = selectedNodes();
  const std::shared_ptr<const core::AssemblyIndex>& index = _tab->scene()->model();
  if (nodes.empty() || !index) {
    return;
  }
  // Start from the first selected part's own color, if it has one.
  QColor initial(Qt::white);
  const std::vector<core::NodeId> parts = index->partsBelow(nodes.front());
  if (!parts.empty()) {
    initial = partColorOf(parts.front()).value_or(initial);
  }
  const QColor color = QColorDialog::getColor(initial, this, tr("Part Color"));
  if (color.isValid()) {
    setPartColor(nodes, color);
  }
}

void MainWindow::setPartColor(const std::vector<core::NodeId>& nodes, const std::optional<QColor>& color) {
  const std::shared_ptr<const core::AssemblyIndex>& index = _tab->scene()->model();
  if (!index) {
    return;
  }
  std::vector<core::NodeId> parts;
  for (const core::NodeId node : nodes) {
    for (const core::NodeId part : index->partsBelow(node)) {
      parts.push_back(part);
      if (color) {
        _tab->partColors()[index->pathId(part)] = *color;
      } else {
        _tab->partColors().erase(index->pathId(part));
      }
    }
  }
  if (parts.empty()) {
    return;
  }
  _tab->scene()->setPartColor(parts,
                              color ? std::optional<Quantity_Color>(quantityColor(*color)) : std::nullopt);
  writePartColors();
  _tab->viewport()->invalidateScene();
  const int count = static_cast<int>(parts.size());
  statusBar()->showMessage(color ? tr("Color %1 set on %n part(s).", nullptr, count).arg(color->name())
                                 : tr("File colors back on %n part(s).", nullptr, count),
                           5000);
}

std::optional<QColor> MainWindow::partColorOf(core::NodeId part) const {
  const std::shared_ptr<const core::AssemblyIndex>& index = _tab->scene()->model();
  if (!index) {
    return std::nullopt;
  }
  const auto it = _tab->partColors().find(index->pathId(part));
  return it != _tab->partColors().end() ? std::optional<QColor>(it->second) : std::nullopt;
}

void MainWindow::writePartColors() {
  _tab->storePartColors();
  saveModelData();
}

void MainWindow::applyPartColors() {
  const std::shared_ptr<const core::AssemblyIndex>& index = _tab->scene()->model();
  if (!index) {
    return;
  }
  for (const auto& [path, color] : _tab->partColors()) {
    const core::NodeId node = index->nodeForPathId(path); // gone from a changed file: kept, unused
    if (node != core::NoNode) {
      _tab->scene()->setPartColor({node}, quantityColor(color));
    }
  }
}

void MainWindow::writeMaterials() {
  _tab->storeMaterials();
  saveModelData();
}

std::optional<PropertiesPanel::PartMaterial> MainWindow::materialOf(core::NodeId part) const {
  const std::shared_ptr<const core::AssemblyIndex>& index = _tab->scene()->model();
  if (!index) {
    return std::nullopt;
  }
  const auto it = _tab->materials().find(index->prototypeId(part));
  if (it != _tab->materials().end()) {
    return PropertiesPanel::PartMaterial{it->second, false};
  }
  if (std::optional<core::Material> fromFile = index->fileMaterial(part)) {
    return PropertiesPanel::PartMaterial{*fromFile, true};
  }
  return std::nullopt;
}

void MainWindow::setMaterialOfSelection() {
  const std::vector<core::NodeId> nodes = selectedNodes();
  const std::shared_ptr<const core::AssemblyIndex>& index = _tab->scene()->model();
  if (!index || nodes.empty()) {
    return;
  }
  // Start from the first part's material, so editing one is quick.
  std::optional<core::Material> current;
  const std::vector<core::NodeId> parts = index->partsBelow(nodes.front());
  if (!parts.empty()) {
    if (const std::optional<PropertiesPanel::PartMaterial> material = materialOf(parts.front())) {
      current = material->material;
    }
  }
  MaterialDialog dialog(current, this);
  if (dialog.exec() == QDialog::Accepted) {
    setMaterial(nodes, dialog.material());
  }
}

void MainWindow::setMaterial(const std::vector<core::NodeId>& nodes,
                             const std::optional<core::Material>& material) {
  const std::shared_ptr<const core::AssemblyIndex>& index = _tab->scene()->model();
  if (!index) {
    return;
  }
  std::set<std::string> definitions;
  int instances = 0;
  for (const core::NodeId node : nodes) {
    for (const core::NodeId part : index->partsBelow(node)) {
      definitions.insert(index->prototypeId(part));
    }
  }
  if (definitions.empty()) {
    return;
  }
  for (const std::string& definition : definitions) {
    if (material) {
      _tab->materials()[definition] = *material;
    } else {
      _tab->materials().erase(definition);
    }
  }
  for (const core::NodeId part : index->partInstances()) {
    instances += definitions.count(index->prototypeId(part)) != 0 ? 1 : 0;
  }
  writeMaterials();
  _properties->refresh();
  const int count = static_cast<int>(definitions.size());
  statusBar()->showMessage(material ? tr("%1 (%2 kg/m\u00B3) set on %n part(s)", nullptr, count)
                                              .arg(QString::fromStdString(material->name))
                                              .arg(material->density, 0, 'f', 1) +
                                          QLatin1Char(' ') + tr("(%n instance(s)).", nullptr, instances)
                                    : tr("Material cleared on %n part(s).", nullptr, count),
                           6000);
}

void MainWindow::saveCurrentView() {
  if (!_tab->scene()->model()) {
    return;
  }
  // The first free "View N".
  QString suggested;
  for (int n = 1;; ++n) {
    suggested = tr("View %1").arg(n);
    const bool taken =
        std::any_of(_tab->userViews().begin(), _tab->userViews().end(), [&](const UserView& view) {
          return view.name.compare(suggested, Qt::CaseInsensitive) == 0;
        });
    if (!taken) {
      break;
    }
  }
  bool ok = false;
  const QString name =
      QInputDialog::getText(this, tr("Save Current View"), tr("Name:"), QLineEdit::Normal, suggested, &ok)
          .trimmed();
  if (!ok) {
    return;
  }
  if (name.isEmpty()) {
    statusBar()->showMessage(tr("A saved view needs a name."), 5000);
    return;
  }
  const bool exists =
      std::any_of(_tab->userViews().begin(), _tab->userViews().end(),
                  [&](const UserView& view) { return view.name.compare(name, Qt::CaseInsensitive) == 0; });
  if (exists &&
      QMessageBox::question(this, tr("Save Current View"),
                            tr("A view named \"%1\" exists. Replace it?").arg(name)) != QMessageBox::Yes) {
    return;
  }
  saveCurrentViewAs(name);
}

bool MainWindow::saveCurrentViewAs(const QString& name) {
  const std::shared_ptr<const core::AssemblyIndex>& index = _tab->scene()->model();
  const QString trimmed = name.trimmed();
  if (!index || trimmed.isEmpty()) {
    return false;
  }
  UserView view;
  view.name = trimmed;
  view.camera = _tab->viewport()->cameraState();
  const std::vector<std::string> ids = index->pathIds();
  for (const core::NodeId part : index->partInstances()) {
    if (!_tab->scene()->isVisible(part)) {
      view.hiddenParts.append(QString::fromStdString(ids[static_cast<size_t>(part)]));
    }
  }
  for (int i = 0; i < render::SectionTool::MaxPlanes; ++i) {
    view.sections[static_cast<size_t>(i)] = _tab->sectionTool()->plane(i);
  }
  const auto existing =
      std::find_if(_tab->userViews().begin(), _tab->userViews().end(), [&](const UserView& other) {
        return other.name.compare(trimmed, Qt::CaseInsensitive) == 0;
      });
  if (existing != _tab->userViews().end()) {
    *existing = std::move(view);
  } else {
    _tab->userViews().push_back(std::move(view));
  }
  writeUserViews();
  statusBar()->showMessage(tr("Saved view \"%1\".").arg(trimmed), 5000);
  return true;
}

void MainWindow::restoreUserView(int index) {
  const std::shared_ptr<const core::AssemblyIndex>& model = _tab->scene()->model();
  if (!model || index < 0 || index >= static_cast<int>(_tab->userViews().size())) {
    return;
  }
  const UserView& view = _tab->userViews()[static_cast<size_t>(index)];

  // Parts: show all, then hide the stored ones that still exist.
  std::unordered_map<std::string, core::NodeId> byId;
  const std::vector<std::string> ids = model->pathIds();
  for (const core::NodeId part : model->partInstances()) {
    byId.emplace(ids[static_cast<size_t>(part)], part);
  }
  std::vector<core::NodeId> hidden;
  int missing = 0;
  for (const QString& id : view.hiddenParts) {
    const auto it = byId.find(id.toStdString());
    if (it == byId.end()) {
      ++missing;
    } else {
      hidden.push_back(it->second);
    }
  }
  _tab->scene()->showAll();
  _tab->scene()->setVisible(hidden, false);
  afterVisibilityChange();

  // Section planes, and the section view on or off to match. A view with a plane collapses the
  // exploded view, as turning on the section view does; one without keeps it.
  const bool cuts = std::any_of(view.sections.begin(), view.sections.end(),
                                [](const render::SectionPlane& plane) { return plane.enabled; });
  if (cuts) {
    collapseExplode();
  }
  for (int i = 0; i < render::SectionTool::MaxPlanes; ++i) {
    _tab->sectionTool()->setPlane(i, view.sections[static_cast<size_t>(i)]);
  }
  _sectionPanel->refresh();
  if (_sectionAction != nullptr) {
    const QSignalBlocker blocker(_sectionAction);
    _sectionAction->setChecked(_tab->sectionTool()->isActive());
  }

  // Camera last: AutoZFit sees the restored parts.
  _tab->viewport()->setCameraState(view.camera);
  {
    const QSignalBlocker blocker(_perspectiveAction);
    _perspectiveAction->setChecked(view.camera.perspective);
  }
  _tab->viewport()->invalidateScene();

  QString message = tr("Restored view \"%1\".").arg(view.name);
  if (missing > 0) {
    message += QLatin1Char(' ') + tr("%n hidden part(s) are no longer in the model.", nullptr, missing);
  }
  statusBar()->showMessage(message, 6000);
}

void MainWindow::manageSavedViews() {
  SavedViewsDialog dialog(_tab->userViews(), this);
  if (dialog.exec() == QDialog::Accepted) {
    _tab->userViews() = dialog.views();
    writeUserViews();
  }
}

void MainWindow::showPreferences() {
  PreferencesDialog dialog(ViewPreferences::load(), this);
  connect(&dialog, &PreferencesDialog::preferencesChanged, this,
          [this](const ViewPreferences& preferences) { applyViewPreferences(preferences); });
  if (dialog.exec() == QDialog::Accepted) {
    dialog.preferences().save();
  }
  applyViewPreferences(ViewPreferences::load()); // after Cancel: back to the saved values
}

void MainWindow::applyViewPreferences(const ViewPreferences& preferences) {
  for (ModelTab* tab : allTabs()) {
    tab->viewport()->setBackground(preferences.background);
    tab->viewport()->setLighting(preferences.lighting);
    tab->viewport()->setMsaaSamples(preferences.antialiasing ? 4 : 0);
  }
  if (_antialiasingAction != nullptr && _antialiasingAction->isChecked() != preferences.antialiasing) {
    const QSignalBlocker blocker(_antialiasingAction);
    _antialiasingAction->setChecked(preferences.antialiasing);
  }
}

void MainWindow::showGraphicsInfo() {
  QDialog dialog(this);
  dialog.setWindowTitle(tr("Graphics Information"));
  dialog.resize(560, 420);

  auto* text = new QPlainTextEdit(&dialog);
  text->setReadOnly(true);
  text->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
  const QString info = _emptyTab->viewport()->isGlReady()
                           ? _emptyTab->viewport()->glInfo()
                           : tr("OpenGL was not initialized; the 3D view is unavailable.");
  text->setPlainText(info);

  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
  QPushButton* copy = buttons->addButton(tr("Copy"), QDialogButtonBox::ActionRole);
  connect(copy, &QPushButton::clicked, &dialog, [info] { QGuiApplication::clipboard()->setText(info); });
  connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

  auto* layout = new QVBoxLayout(&dialog);
  layout->addWidget(text);
  layout->addWidget(buttons);
  dialog.exec();
}

void MainWindow::showAbout() {
  AboutDialog dialog(this);
  if (_tab->viewport() != nullptr) {
    dialog.setGraphicsInfo(_emptyTab->viewport()->glInfo());
  }
  dialog.exec();
}

// ---------------------------------------------------------------------------------
// Markup (docs/designs/markup.md)

void MainWindow::createMarkupMenu() {
  QMenu* menu = menuBar()->addMenu(tr("Mar&kup"));
  _addNoteAction = menu->addAction(tr("Add &Note"), this, &MainWindow::startAddNote);
  _addNoteAction->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_N));
  _addNoteAction->setStatusTip(tr("Click a face and pin a note to it"));
  _sketchAction = menu->addAction(tr("&Sketch"));
  _sketchAction->setCheckable(true);
  _sketchAction->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_K));
  _sketchAction->setStatusTip(tr("Draw on the model with the left mouse button"));
  connect(_sketchAction, &QAction::toggled, this, &MainWindow::setSketching);
  menu->addSeparator();
  _showMarkupAction = menu->addAction(tr("S&how Markup"));
  _showMarkupAction->setCheckable(true);
  _showMarkupAction->setChecked(true);
  connect(_showMarkupAction, &QAction::toggled, this, [this](bool shown) {
    _tab->markupScene()->setShown(shown);
    _tab->viewport()->invalidateScene();
  });
  menu->addAction(_markupDock->toggleViewAction());
  menu->addSeparator();
  _exportMarkupAction = menu->addAction(tr("&Export Markup..."), this, &MainWindow::exportMarkup);
  _importMarkupAction = menu->addAction(tr("&Import Markup..."), this, &MainWindow::importMarkup);
  menu->addSeparator();
  _deleteAllMarkupAction =
      menu->addAction(tr("&Delete All Markup..."), this, &MainWindow::confirmDeleteAllMarkup);
}

void MainWindow::writeMarkup() {
  _tab->storeMarkup();
  saveModelData();
  refreshMarkup();
}

void MainWindow::refreshMarkup() {
  _tab->markupScene()->setMarkup(_tab->markup());
  _markupPanel->setMarkup(_tab->markup(), [this](int id) { return _tab->markupScene()->isMissing(id); });
  _tab->viewport()->invalidateScene();
  updateActions();
}

void MainWindow::startAddNote() {
  if (_tab->scene()->model()) {
    collapseExplode(); // a note is placed on the assembled part
    _tab->markupScene()->startNotePick();
  }
}

void MainWindow::onNotePicked(const core::MarkupNote& note) {
  bool ok = false;
  const QString text =
      QInputDialog::getMultiLineText(this, tr("Add Note"), tr("Note:"), QString(), &ok).trimmed();
  if (!ok || text.isEmpty()) {
    statusBar()->clearMessage();
    return;
  }
  core::MarkupNote added = note;
  added.text = text.toStdString();
  if (addMarkupNote(added) != 0) {
    statusBar()->showMessage(tr("Note added."), 4000);
  }
}

int MainWindow::addMarkupNote(const core::MarkupNote& note) {
  if (!_tab->scene()->model() || QString::fromStdString(note.text).trimmed().isEmpty()) {
    return 0;
  }
  const int id = _tab->markup().addNote(note);
  writeMarkup();
  _markupDock->show();
  _markupDock->raise();
  _markupPanel->setCurrentId(id);
  return id;
}

int MainWindow::addMarkupStroke(const core::MarkupStroke& stroke) {
  if (!_tab->scene()->model() || stroke.points.size() < 2) {
    return 0;
  }
  const int id = _tab->markup().addStroke(stroke);
  writeMarkup();
  _markupDock->show();
  return id;
}

bool MainWindow::setMarkupNoteText(int id, const QString& text) {
  const QString trimmed = text.trimmed();
  if (trimmed.isEmpty() || !_tab->markup().setNoteText(id, trimmed.toStdString())) {
    return false;
  }
  writeMarkup();
  return true;
}

void MainWindow::editMarkupNote(int id) {
  const core::MarkupNote* note = _tab->markup().note(id);
  if (note == nullptr) {
    return;
  }
  bool ok = false;
  const QString text = QInputDialog::getMultiLineText(this, tr("Edit Note"), tr("Note:"),
                                                      QString::fromStdString(note->text), &ok);
  if (ok && !setMarkupNoteText(id, text) && text.trimmed().isEmpty()) {
    statusBar()->showMessage(tr("A note needs some text; use Delete to remove it."), 5000);
  }
}

void MainWindow::deleteMarkup(const std::vector<int>& ids) {
  bool removed = false;
  for (const int id : ids) {
    removed = _tab->markup().remove(id) || removed;
  }
  if (removed) {
    writeMarkup();
  }
}

void MainWindow::deleteAllMarkup() {
  if (!_tab->markup().empty()) {
    _tab->markup().clear();
    writeMarkup();
  }
}

void MainWindow::confirmDeleteAllMarkup() {
  if (_tab->markup().empty()) {
    return;
  }
  const QMessageBox::StandardButton answer =
      QMessageBox::question(this, tr("Delete All Markup"),
                            tr("Delete all %n note(s) and sketch(es) of this model? This cannot be undone.",
                               nullptr, _tab->markup().size()),
                            QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
  if (answer == QMessageBox::Yes) {
    deleteAllMarkup();
  }
}

void MainWindow::setSketching(bool on) {
  on = on && _tab->scene()->model() != nullptr;
  const bool was = _tab->markupScene()->isSketching();
  if (on && !was) {
    collapseExplode(); // strokes are drawn on the assembled model
    if (_tab->measureTool()->isActive()) {
      setMeasureMode(-1); // both want the left button
    }
    _tab->sectionTool()->cancelPick();
    _tab->markupScene()->cancelNotePick();
    _markupDock->show();
    statusBar()->showMessage(tr("Drag with the left button to sketch (Esc ends sketching)."));
  }
  _tab->markupScene()->setSketching(on);
  if (_sketchAction != nullptr) {
    const QSignalBlocker blocker(_sketchAction);
    _sketchAction->setChecked(on);
  }
  if (was && !on) {
    statusBar()->clearMessage();
  }
  updateActions();
}

void MainWindow::zoomToMarkup(int id) {
  Bnd_Box box = _tab->markupScene()->worldBox(id);
  if (box.IsVoid()) {
    return;
  }
  box.Enlarge(1.0); // a short stroke still leaves some room
  _tab->viewport()->view()->FitAll(box, 0.2, false);
  _tab->viewport()->invalidateScene();
}

namespace {

std::optional<MarkupFile> readMarkupFile(const QString& path, QString* error) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) {
    *error = file.errorString();
    return std::nullopt;
  }
  QJsonParseError parseError{};
  const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
  if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
    *error =
        QCoreApplication::translate("sc::app::MainWindow", "The file is not a STEP Complete markup file.");
    return std::nullopt;
  }
  return markupFromFileDocument(document.object(), error);
}

} // namespace

bool MainWindow::exportMarkupTo(const QString& path) {
  const QJsonObject document = markupFileDocument(_tab->markup(), QFileInfo(_tab->path()).fileName());
  QSaveFile file(path);
  if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(document).toJson()) < 0 ||
      !file.commit()) {
    QMessageBox::warning(this, tr("Export Markup"),
                         tr("The markup could not be written to %1.\n\n%2")
                             .arg(QDir::toNativeSeparators(path), file.errorString()));
    return false;
  }
  statusBar()->showMessage(tr("Markup exported to %1.").arg(QFileInfo(path).fileName()), 5000);
  return true;
}

void MainWindow::exportMarkup() {
  if (_tab->markup().empty()) {
    return;
  }
  const QFileInfo model(_tab->path());
  const QString suggested = model.dir().filePath(model.completeBaseName() + QStringLiteral(".scmarkup"));
  const QString path =
      QFileDialog::getSaveFileName(this, tr("Export Markup"), suggested, tr("Markup (*.scmarkup)"));
  if (!path.isEmpty()) {
    exportMarkupTo(path);
  }
}

int MainWindow::appendMarkup(const core::Markup& markup) {
  const auto missingCount = [this] {
    int count = 0;
    for (const core::MarkupNote& note : _tab->markup().notes()) {
      count += _tab->markupScene()->isMissing(note.id) ? 1 : 0;
    }
    for (const core::MarkupStroke& stroke : _tab->markup().strokes()) {
      count += _tab->markupScene()->isMissing(stroke.id) ? 1 : 0;
    }
    return count;
  };
  const int missingBefore = missingCount();
  _tab->markup().append(markup);
  writeMarkup();
  if (!markup.empty()) {
    _markupDock->show();
    _markupDock->raise();
  }
  const int missing = missingCount() - missingBefore;
  QString message = tr("Imported %n note(s) and sketch(es).", nullptr, markup.size());
  if (missing > 0) {
    message += QLatin1Char(' ') + tr("%n are on parts this model does not have.", nullptr, missing);
  }
  statusBar()->showMessage(message, 8000);
  return markup.size();
}

int MainWindow::importMarkupFrom(const QString& path, QString* error) {
  QString reason;
  if (!_tab->scene()->model()) {
    reason = tr("Open a model first.");
  } else if (const std::optional<MarkupFile> file = readMarkupFile(path, &reason)) {
    return appendMarkup(file->markup);
  }
  if (error != nullptr) {
    *error = reason;
  }
  return -1;
}

void MainWindow::importMarkup() {
  if (!_tab->scene()->model()) {
    return;
  }
  const QString path = QFileDialog::getOpenFileName(this, tr("Import Markup"), QFileInfo(_tab->path()).path(),
                                                    tr("Markup (*.scmarkup);;All files (*)"));
  if (path.isEmpty()) {
    return;
  }
  QString error;
  const std::optional<MarkupFile> file = readMarkupFile(path, &error);
  if (!file) {
    QMessageBox::warning(this, tr("Import Markup"),
                         tr("%1 could not be imported.\n\n%2").arg(QFileInfo(path).fileName(), error));
    return;
  }
  const QString modelName = QFileInfo(_tab->path()).fileName();
  if (!file->modelName.isEmpty() && file->modelName.compare(modelName, Qt::CaseInsensitive) != 0) {
    const QMessageBox::StandardButton answer = QMessageBox::question(
        this, tr("Import Markup"),
        tr("This markup was made for %1, not %2. Notes and sketches on parts this model does not have "
           "are listed but not shown.\n\nImport it anyway?")
            .arg(file->modelName, modelName),
        QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Yes);
    if (answer != QMessageBox::Yes) {
      return;
    }
  }
  appendMarkup(file->markup);
}

} // namespace sc::app

// ---------------------------------------------------------------------------------
// Assembly editing (docs/designs/assembly-editor.md)
// ---------------------------------------------------------------------------------

namespace sc::app {

std::vector<ModelTab*> MainWindow::assemblyTabs() const {
  std::vector<ModelTab*> out;
  for (ModelTab* tab : allTabs()) {
    if (tab->isAssembly()) {
      out.push_back(tab);
    }
  }
  return out;
}

QString MainWindow::nextAssemblyName() const {
  // The lowest "Assembly N" no open tab uses.
  for (int number = 1;; ++number) {
    const QString name = tr("Assembly %1").arg(number);
    const std::vector<ModelTab*> tabs = allTabs();
    if (std::none_of(tabs.begin(), tabs.end(), [&](const ModelTab* tab) { return tab->title() == name; })) {
      return name;
    }
  }
}

ModelTab* MainWindow::newAssembly() {
  const QString name = nextAssemblyName();
  ModelTab* tab = createTab();
  tab->setEditor(std::make_unique<core::AssemblyEditor>(name.toStdString()), name);
  _activePane->addTab(tab, name, tr("Not saved yet"));
  showAssembly(tab);
  statusBar()->showMessage(
      tr("Add parts with Add to Assembly in the Edit menu or the Assembly tree's right-click menu."), 8000);
  return tab;
}

void MainWindow::showAssembly(ModelTab* tab) {
  _undoGroup->addStack(tab->undoStack());
  connect(tab, &ModelTab::modelEdited, this, [this, tab] { applySnapshot(tab); });
  tab->treeModel()->setAcceptsDrops(true);
  connect(tab->treeModel(), &AssemblyTreeModel::nodesDropped, this,
          [this, tab](const AssemblyTreeModel* source, const QList<int>& nodes, int target) {
            if (tab == _tab && source == tab->treeModel()) {
              moveIntoSubAssembly(std::vector<core::NodeId>(nodes.begin(), nodes.end()), target);
            }
          });
  connect(tab->placementGizmo(), &render::PlacementGizmo::released, this, [this, tab](const gp_Trsf& world) {
    if (tab == _tab) {
      moveSelectedInstances(world);
    }
  });
  connect(tab->placementGizmo(), &render::PlacementGizmo::cancelled, this,
          [tab] { tab->viewport()->invalidateScene(); });
  connect(tab, &ModelTab::modifiedChanged, this, [this, tab] {
    refreshTabTitle(tab);
    if (tab == _tab) {
      refreshWindowTitle();
    }
  });
  activateTab(tab); // the panels now show the new, still empty, tab
  _placementDock->show();
  const std::shared_ptr<const core::AssemblyIndex>& snapshot = tab->editor()->snapshot();
  tab->scene()->setModel(snapshot);
  tab->sectionTool()->setBounds(tab->scene()->boundingBox(snapshot->roots()));
  _sectionPanel->refresh();
  render::SceneManager* scene = tab->scene();
  tab->treeModel()->setModel(snapshot, [scene](core::NodeId id) { return scene->isVisible(id); });
  _treeView->expandToDepth(0);
  showImportSummaryOf(tab);
  refreshTabTitle(tab);
  refreshWindowTitle();
  setCrashContext(CrashContext::Model, crashModelContext(tab));
  tab->viewport()->fitAll();
  _cameraLink->resync(tab->viewport());
  tab->viewport()->invalidateScene();
  updateActions();
}

void MainWindow::refreshTabTitle(ModelTab* tab) {
  if (TabPane* pane = paneOf(tab)) {
    const QString title = tab->title() + (tab->isModified() ? QStringLiteral("*") : QString());
    pane->setTabTitle(tab, title,
                      tab->path().isEmpty() ? tr("Not saved yet") : QDir::toNativeSeparators(tab->path()));
  }
}

void MainWindow::refreshWindowTitle() {
  const QString title = _tab->title();
  setWindowTitle(title.isEmpty() ? QString::fromUtf8(core::AppName)
                                 : QStringLiteral("%1[*] — %2").arg(title, QString::fromUtf8(core::AppName)));
  setWindowModified(_tab->isModified());
}

std::vector<std::string> MainWindow::pathIdsOf(const std::vector<core::NodeId>& nodes) const {
  std::vector<std::string> ids;
  if (const std::shared_ptr<const core::AssemblyIndex>& index = _tab->scene()->model()) {
    for (const core::NodeId node : nodes) {
      ids.push_back(index->pathId(node));
    }
  }
  return ids;
}

void MainWindow::selectPathIds(const std::vector<std::string>& ids) {
  const std::shared_ptr<const core::AssemblyIndex>& index = _tab->scene()->model();
  if (!index) {
    return;
  }
  // The tree's rows, not the 3D selection: that holds parts, and an edit acts on what was chosen
  // (a sub-assembly stays one instance, not its parts). The 3D view follows the tree.
  QItemSelection selection;
  QModelIndex first;
  for (const std::string& id : ids) {
    const QModelIndex row =
        _tab->treeProxy()->mapFromSource(_tab->treeModel()->indexOf(index->nodeForPathId(id)));
    if (row.isValid()) {
      selection.select(row, row);
      if (!first.isValid()) {
        first = row;
      }
    }
  }
  _treeView->selectionModel()->select(selection,
                                      QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
  if (first.isValid()) {
    _treeView->scrollTo(first);
    _treeView->selectionModel()->setCurrentIndex(first, QItemSelectionModel::NoUpdate);
  }
  _tab->viewport()->invalidateScene();
}

void MainWindow::applySnapshot(ModelTab* tab) {
  const std::shared_ptr<const core::AssemblyIndex> before = tab->scene()->model();
  const std::shared_ptr<const core::AssemblyIndex>& after = tab->editor()->snapshot();
  if (!after || before == after) {
    return;
  }
  const bool current = tab == _tab;
  // What the view showed, by id (decision 5): the node ids change with the structure.
  std::set<std::string> hidden;
  std::set<std::string> transparent;
  std::vector<std::string> selected;
  std::vector<std::string> expanded;
  if (before) {
    for (const core::NodeId part : before->partInstances()) {
      if (!tab->scene()->isVisible(part)) {
        hidden.insert(before->pathId(part));
      }
    }
    for (const core::NodeId part : tab->transparentParts()) {
      transparent.insert(before->pathId(part));
    }
    if (current) {
      selected = pathIdsOf(selectedNodes());
      expanded = pathIdsOf(expandedTreeNodes());
    }
  }
  // Editing and the exploded view exclude each other (decision 15); the check highlight drew a
  // shape of the old model.
  if (current && tab->isExploded()) {
    setExploded(false);
  }
  tab->clearHighlight(tab->highlight());
  if (render::PlacementGizmo* gizmo = tab->placementGizmo()) {
    gizmo->detach(); // its parts may be rebuilt; it comes back with the selection
  }

  // A move (the snapshot kept its document) only places the parts again.
  const bool moved =
      before && before->document() == after->document() && before->nodes().size() == after->nodes().size();
  if (moved) {
    tab->scene()->updatePlacements(after);
  } else {
    tab->scene()->updateModel(after);
  }
  tab->resetExplodeLayout();
  std::vector<core::NodeId> hide;
  std::vector<core::NodeId> seeThrough;
  for (const core::NodeId part : after->partInstances()) {
    const std::string id = after->pathId(part);
    if (hidden.count(id) != 0) {
      hide.push_back(part);
    }
    if (transparent.count(id) != 0) {
      seeThrough.push_back(part);
    }
  }
  tab->scene()->setVisible(hide, false);
  tab->scene()->setTransparency(seeThrough, Transparency);
  tab->transparentParts() = seeThrough;
  tab->sectionTool()->setBounds(tab->scene()->boundingBox(after->roots()));
  render::SceneManager* scene = tab->scene();
  tab->treeModel()->setModel(after, [scene](core::NodeId id) { return scene->isVisible(id); });
  tab->measureTool()->reset(); // pending picks were on the old presentations

  if (current) {
    applyPartColors();
    std::vector<core::NodeId> open;
    for (const std::string& id : expanded) {
      if (const core::NodeId node = after->nodeForPathId(id); node != core::NoNode) {
        open.push_back(node);
      }
    }
    restoreTreeExpansion(open);
    if (open.empty()) {
      _treeView->expandToDepth(0);
    }
    selectPathIds(selected);
    updatePlacement(); // the handles and panel, even when the selection itself did not change
    syncMeasurementWitnesses();
    _sectionPanel->refresh();
    showImportSummaryOf(tab);
    setCrashContext(CrashContext::Model, crashModelContext(tab));
    updateActions();
  }
  tab->viewport()->invalidateScene();
}

void MainWindow::fillAddToAssemblyMenu(QMenu* menu) {
  menu->clear();
  const bool hasSelection = _tab->scene()->model() && !selectedNodes().empty();
  for (ModelTab* target : assemblyTabs()) {
    if (target != _tab) {
      menu->addAction(target->title(), this, [this, target] { addSelectionToAssembly(target); })
          ->setEnabled(hasSelection);
    }
  }
  if (!menu->isEmpty()) {
    menu->addSeparator();
  }
  menu->addAction(tr("&New Assembly"), this, [this] { addSelectionToAssembly(nullptr); })
      ->setEnabled(hasSelection);
}

ModelTab* MainWindow::addSelectionToAssembly(ModelTab* target) {
  return addNodesToAssembly(_tab, selectedNodes(), target);
}

ModelTab* MainWindow::addNodesToAssembly(ModelTab* source, const std::vector<core::NodeId>& nodes,
                                         ModelTab* target) {
  const std::shared_ptr<const core::AssemblyIndex> model = source->scene()->model();
  if (!model || nodes.empty() || target == source || (target != nullptr && !target->isAssembly())) {
    return nullptr;
  }
  if (target == nullptr) {
    target = newAssembly(); // current now; the source keeps its model and selection
  }
  const std::vector<std::string> added =
      target->editor()->add(*model, nodes, target->editor()->rootPathId(), core::AddPlacement::AsInSource);
  if (added.empty()) {
    statusBar()->showMessage(tr("Nothing could be copied into %1.").arg(target->title()), 5000);
    return nullptr;
  }
  const QString what = nodes.size() == 1 ? QString::fromStdString(model->node(nodes.front()).name)
                                         : tr("%n items", nullptr, static_cast<int>(added.size()));
  target->recordEdit(tr("Add %1").arg(what));
  if (target == _tab) {
    selectPathIds(added);
    target->viewport()->fitAll();
  }
  QString message = tr("Added %1 to %2.").arg(what, target->title());
  if (source->pmi() && !source->pmi()->isEmpty()) {
    message += tr(" PMI is not copied.");
  }
  statusBar()->showMessage(message, 6000);
  return target;
}

ModelTab* MainWindow::editAsNewAssembly() {
  ModelTab* source = _tab;
  const std::shared_ptr<const core::AssemblyIndex> model = source->scene()->model();
  if (!model || source->isAssembly()) {
    return nullptr;
  }
  ModelTab* target = newAssembly();
  const std::vector<std::string> added = target->editor()->add(
      *model, model->roots(), target->editor()->rootPathId(), core::AddPlacement::AsInSource);
  if (added.empty()) {
    return target;
  }
  // The copy is where the assembly starts from: not an undo step, and nothing to save yet.
  target->editor()->clearHistory();
  Q_EMIT target->modelEdited();
  target->viewport()->fitAll();
  QString message = tr("Copied %1 into %2; the file is not changed.")
                        .arg(QFileInfo(source->path()).fileName(), target->title());
  if (source->pmi() && !source->pmi()->isEmpty()) {
    message += tr(" PMI is not copied.");
  }
  statusBar()->showMessage(message, 8000);
  return target;
}

void MainWindow::duplicateSelected() {
  if (!_tab->isAssembly()) {
    return;
  }
  const std::vector<core::NodeId> nodes = selectedNodes();
  const std::vector<std::string> copies = _tab->editor()->duplicate(pathIdsOf(nodes));
  if (copies.empty()) {
    return;
  }
  const std::shared_ptr<const core::AssemblyIndex> before = _tab->scene()->model();
  _tab->recordEdit(nodes.size() == 1
                       ? tr("Duplicate %1").arg(QString::fromStdString(before->node(nodes.front()).name))
                       : tr("Duplicate %n items", nullptr, static_cast<int>(copies.size())));
  selectPathIds(copies);
}

void MainWindow::deleteSelected() {
  if (!_tab->isAssembly()) {
    return;
  }
  const std::vector<core::NodeId> nodes = selectedNodes();
  const std::shared_ptr<const core::AssemblyIndex> before = _tab->scene()->model();
  if (nodes.empty() || !before || !_tab->editor()->remove(pathIdsOf(nodes))) {
    return;
  }
  _tab->recordEdit(nodes.size() == 1
                       ? tr("Delete %1").arg(QString::fromStdString(before->node(nodes.front()).name))
                       : tr("Delete %n items", nullptr, static_cast<int>(nodes.size())));
}

namespace {

const char* const AssemblyDirKey = "assemblyEditor/lastDir";
const char* const AssemblyUnitKey = "assemblyEditor/unit"; // "mm" or "in"

core::LengthUnit rememberedSaveUnit() {
  return QSettings().value(QLatin1String(AssemblyUnitKey)).toString() == QLatin1String("in")
             ? core::LengthUnit::Inch
             : core::LengthUnit::Millimeter;
}

} // namespace

bool MainWindow::saveCurrentAssembly() {
  if (!_tab->isAssembly()) {
    return false;
  }
  if (_tab->path().isEmpty()) {
    return saveAssemblyAs(_tab);
  }
  return saveAssembly(_tab, _tab->path(), _tab->saveUnit().value_or(rememberedSaveUnit()));
}

bool MainWindow::saveAssemblyAs(ModelTab* tab) {
  if (tab == nullptr || !tab->isAssembly()) {
    return false;
  }
  // The unit goes with the file type, so native file dialogs offer it too.
  const QString millimetres = tr("STEP, millimetres (*.step *.stp)");
  const QString inches = tr("STEP, inches (*.step *.stp)");
  QSettings settings;
  const core::LengthUnit unit = tab->saveUnit().value_or(rememberedSaveUnit());
  QString filter = unit == core::LengthUnit::Inch ? inches : millimetres;
  const QString start = tab->path().isEmpty()
                            ? settings.value(QLatin1String(AssemblyDirKey), QDir::homePath()).toString() +
                                  QLatin1Char('/') + tab->title() + QStringLiteral(".step")
                            : tab->path();
  QString path = QFileDialog::getSaveFileName(this, tr("Save Assembly As"), start,
                                              millimetres + QStringLiteral(";;") + inches, &filter);
  if (path.isEmpty()) {
    return false;
  }
  const QString suffix = QFileInfo(path).suffix().toLower();
  if (suffix != QLatin1String("step") && suffix != QLatin1String("stp")) {
    path += QStringLiteral(".step");
  }
  const core::LengthUnit chosen = filter == inches ? core::LengthUnit::Inch : core::LengthUnit::Millimeter;
  settings.setValue(QLatin1String(AssemblyUnitKey),
                    chosen == core::LengthUnit::Inch ? QStringLiteral("in") : QStringLiteral("mm"));
  settings.setValue(QLatin1String(AssemblyDirKey), QFileInfo(path).absolutePath());
  return saveAssembly(tab, path, chosen);
}

bool MainWindow::saveAssembly(ModelTab* tab, const QString& path, core::LengthUnit unit) {
  if (tab == nullptr || !tab->isAssembly()) {
    return false;
  }
  const QString fileName = QFileInfo(path).fileName();
  // Never over a file open in another tab: the editor does not write files it did not create
  // (decision 1), and that tab would show a file that changed under it.
  if (ModelTab* other = tabForPath(path); other != nullptr && other != tab) {
    QMessageBox::warning(
        this, tr("Save Assembly"),
        tr("%1 is open in another tab. Close it first, or choose another name.").arg(fileName));
    return false;
  }
  SaveJob job(tab->editor()->exactSnapshot(), path, unit); // made here: the editor is not thread-safe
  QProgressDialog progress(tr("Saving %1...").arg(fileName), QString(), 0, 100, this);
  progress.setWindowModality(Qt::WindowModal);
  progress.setMinimumDuration(400);
  progress.setCancelButton(nullptr); // OCCT's writer cannot be stopped midway
  progress.setValue(0);
  QEventLoop loop;
  connect(&job, &SaveJob::progress, &progress, [&progress](int percent, const QString& stage) {
    progress.setLabelText(stage);
    progress.setValue(std::min(percent, 99));
  });
  connect(&job, &SaveJob::finished, &loop, &QEventLoop::quit);
  statusBar()->showMessage(tr("Saving %1...").arg(fileName));
  job.start();
  trackCrashActivity(&job);
  loop.exec(QEventLoop::ExcludeUserInputEvents); // no edit may slip in before the dialog shows
  progress.close();
  const core::SaveResult& result = job.result();
  if (!result.ok) {
    statusBar()->clearMessage();
    QMessageBox::warning(this, tr("Save Assembly"),
                         tr("Could not save %1.\n\n%2").arg(fileName, QString::fromStdString(result.error)));
    return false;
  }
  // The tab is that file's now: its name, the data kept for it (keyed by the new content), and
  // Recent Files.
  _modelStore.forget(path);
  tab->setSavedPath(QFileInfo(path).absoluteFilePath());
  tab->saveUnit() = unit;
  QString error;
  if (!tab->saveStoredData(_modelStore, &error)) {
    QMessageBox::warning(this, tr("Model Data"),
                         tr("The data kept for this model could not be written.\n\n%1").arg(error));
  }
  addRecentFile(tab->path());
  refreshTabTitle(tab);
  if (tab == _tab) {
    refreshWindowTitle();
  }
  QString message = tr("Saved %1.").arg(fileName);
  if (result.tessellated) {
    message += tr(" It holds mesh parts, so it is AP242: older CAD software may not open it.");
  }
  statusBar()->showMessage(message, result.tessellated ? 15000 : 6000);
  return true;
}

bool MainWindow::confirmClose(const std::vector<ModelTab*>& tabs) {
  for (ModelTab* tab : tabs) {
    if (!tab->isModified()) {
      continue;
    }
    activateTab(tab); // the assembly asked about is the one shown
    QMessageBox box(QMessageBox::Warning, tr("Close Assembly"),
                    tr("Save the changes to %1 before closing?").arg(tab->title()),
                    QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, this);
    box.setObjectName(QStringLiteral("savePrompt"));
    box.setInformativeText(tr("Your changes are lost if you don't save them."));
    box.setDefaultButton(QMessageBox::Save);
    switch (box.exec()) {
    case QMessageBox::Save:
      if (!saveCurrentAssembly()) {
        return false;
      }
      break;
    case QMessageBox::Discard:
      break;
    default:
      return false;
    }
  }
  return true;
}

void MainWindow::closeEvent(QCloseEvent* event) {
  if (confirmClose(allTabs())) {
    event->accept();
  } else {
    event->ignore();
  }
}

void MainWindow::insertFileDialog() {
  if (!_tab->isAssembly()) {
    return;
  }
  QSettings settings;
  const QString path = QFileDialog::getOpenFileName(
      this, tr("Insert File"), settings.value(QLatin1String(LastDirKey)).toString(), openFilters());
  if (!path.isEmpty()) {
    settings.setValue(QLatin1String(LastDirKey), QFileInfo(path).absolutePath());
    insertFile(path);
  }
}

void MainWindow::insertFile(const QString& path) {
  if (!_tab->isAssembly() || _import) {
    return;
  }
  if (ModelTab* open = tabForPath(path); open != nullptr && open->model()) {
    insertModel(_tab, *open->model(), QFileInfo(path).fileName(), open->pmi() && !open->pmi()->isEmpty());
    return;
  }
  _insertInto = _tab; // onImportFinished copies the model in rather than opening a tab
  openFile(path);
}

void MainWindow::insertModel(ModelTab* target, const core::AssemblyIndex& model, const QString& fileName,
                             bool hasPmi) {
  const std::vector<std::string> added = target->editor()->add(
      model, model.roots(), target->editor()->rootPathId(), core::AddPlacement::AsInSource);
  if (added.empty()) {
    statusBar()->showMessage(tr("%1 has nothing to insert.").arg(fileName), 5000);
    return;
  }
  target->recordEdit(tr("Insert %1").arg(fileName));
  if (target == _tab) {
    selectPathIds(added);
    target->viewport()->fitAll();
  }
  statusBar()->showMessage(tr("Inserted %1 into %2.").arg(fileName, target->title()) +
                               (hasPmi ? tr(" PMI is not copied.") : QString()),
                           6000);
}

std::vector<core::NodeId> MainWindow::selectedInstances() const {
  std::vector<core::NodeId> nodes;
  const std::shared_ptr<const core::AssemblyIndex>& index = _tab->scene()->model();
  if (!_tab->isAssembly() || !index) {
    return nodes;
  }
  for (const core::NodeId node : selectedNodes()) {
    if (index->node(node).parent != core::NoNode) {
      nodes.push_back(node);
    }
  }
  return nodes;
}

void MainWindow::updatePlacement() {
  if (_placementPanel == nullptr || _tab == nullptr) {
    return; // still building the window, or tearing it down
  }
  const std::vector<core::NodeId> nodes = selectedInstances();
  const std::shared_ptr<const core::AssemblyIndex>& index = _tab->scene()->model();
  PlacementPanel::Target target;
  if (!nodes.empty() && !_tab->isExploded()) {
    target.count = static_cast<int>(nodes.size());
    const Bnd_Box box = _tab->scene()->boundingBox(nodes);
    if (!box.IsVoid()) {
      target.centre = gp_Pnt((box.CornerMin().XYZ() + box.CornerMax().XYZ()) / 2.0);
    }
    const core::AssemblyNode& first = index->node(nodes.front());
    const core::AssemblyNode& parent = index->node(first.parent);
    target.name = QString::fromStdString(first.name);
    target.parentWorld = parent.location.Transformation();
    target.local = target.parentWorld.Inverted() * first.location.Transformation();
    // An instance inside a sub-assembly that is used more than once moves in every copy.
    target.sharedBy = parent.parent == core::NoNode ? 1 : index->instanceCount(parent.id);
  }
  _placementPanel->setTarget(target);
  _placementPanel->setMate(canAdjustMate() ? std::optional<core::MateOptions>(_lastMate->options)
                                           : std::nullopt,
                           _lastMate ? _lastMate->kind : core::MateKind::PointToPoint);

  if (render::PlacementGizmo* gizmo = _tab->placementGizmo()) {
    // The handles take clicks in the view: not while another tool does.
    const bool free = !_tab->measureTool()->isActive() && !_tab->sectionTool()->isPicking() &&
                      !_tab->markupScene()->isPickingNote() && !_tab->markupScene()->isSketching();
    if (target.count > 0 && free) {
      gizmo->attach(_tab->scene()->presentationsOf(nodes), target.centre);
    } else {
      gizmo->detach();
    }
    _tab->viewport()->invalidateScene();
  }
}

void MainWindow::placeSelectedInstance(const gp_Trsf& local) {
  const std::vector<core::NodeId> nodes = selectedInstances();
  if (nodes.size() != 1 || _tab->isExploded()) {
    return;
  }
  const std::shared_ptr<const core::AssemblyIndex> index = _tab->scene()->model();
  if (_tab->editor()->setLocation(index->pathId(nodes.front()), local)) {
    _tab->recordEdit(tr("Place %1").arg(QString::fromStdString(index->node(nodes.front()).name)));
  }
}

void MainWindow::moveSelectedInstances(const gp_Trsf& world) {
  const std::vector<core::NodeId> nodes = selectedInstances();
  if (nodes.empty() || _tab->isExploded()) {
    updatePlacement(); // a drag that cannot apply: the parts go back where they are
    return;
  }
  const std::shared_ptr<const core::AssemblyIndex> index = _tab->scene()->model();
  if (!_tab->editor()->transform(pathIdsOf(nodes), world)) {
    updatePlacement();
    return;
  }
  gp_XYZ axis;
  double angle = 0.0;
  const bool turned = world.GetRotation(axis, angle) && std::abs(angle) > 1e-12;
  const QString what = nodes.size() == 1 ? QString::fromStdString(index->node(nodes.front()).name)
                                         : tr("%n items", nullptr, static_cast<int>(nodes.size()));
  _tab->recordEdit(turned ? tr("Turn %1").arg(what) : tr("Move %1").arg(what));
}

void MainWindow::startMate() {
  if (!_tab->isAssembly() || !_tab->scene()->model() || _tab->isExploded() || isMeshModel()) {
    return;
  }
  // One tool owns the clicks in the view: as for measuring (setMeasureMode), without the panel.
  setMeasureMode(-1);
  _tab->sectionTool()->cancelPick();
  _tab->markupScene()->cancelNotePick();
  setSketching(false);
  if (_tab->thicknessScene()->isShown() || _tab->checks().thicknessJob) {
    stopThickness();
  }
  _syncingSelection = true;
  _treeView->clearSelection();
  _syncingSelection = false;
  _tab->measureTool()->collectPicks(2);
  updateActions();
  updatePlacement();
}

void MainWindow::onMatePicked(const std::vector<core::Pick>& picks) {
  const std::shared_ptr<const core::AssemblyIndex> index = _tab->scene()->model();
  if (!_tab->isAssembly() || !index || picks.size() != 2) {
    return;
  }
  // The instances under the root that the two picks are on: the first one moves.
  const auto instanceOf = [&index](core::NodeId node) {
    if (node == core::NoNode) {
      return core::NoNode;
    }
    while (index->node(node).parent != core::NoNode &&
           index->node(index->node(node).parent).parent != core::NoNode) {
      node = index->node(node).parent;
    }
    return index->node(node).parent == core::NoNode ? core::NoNode : node;
  };
  const core::NodeId moving = instanceOf(picks[0].part);
  const core::NodeId target = instanceOf(picks[1].part);
  if (moving == core::NoNode || target == core::NoNode) {
    return;
  }
  if (moving == target) {
    statusBar()->showMessage(tr("Both picks are on %1: pick where it goes on another part.")
                                 .arg(QString::fromStdString(index->node(moving).name)),
                             6000);
    return; // picking goes on
  }
  const std::optional<core::MateFeature> from = core::mateFeatureOf(picks[0].shape);
  const std::optional<core::MateFeature> to = core::mateFeatureOf(picks[1].shape);
  if (!from || !to) {
    statusBar()->showMessage(tr("Pick flat faces, round or straight edges and faces, or corners."), 6000);
    return;
  }
  const core::MateResult result = core::mate(*from, *to);
  if (!result.ok) {
    statusBar()->showMessage(QString::fromStdString(result.error), 8000);
    return;
  }
  const std::string pathId = index->pathId(moving);
  if (!_tab->editor()->transform({pathId}, result.transform)) {
    return;
  }
  setMeasureMode(-1); // one mate per Mate
  const QString name = QString::fromStdString(index->node(moving).name);
  const QString text = tr("Mate %1").arg(name);
  _tab->recordEdit(text);
  _lastMate =
      LastMate{_tab, pathId, *from, *to, core::MateOptions(), result.kind, text, _tab->undoStack()->index()};
  selectPathIds({pathId}); // the Placement panel shows it, with the mate's offset and Flip
  updatePlacement();
  const QString how = result.kind == core::MateKind::FaceToFace   ? tr("face to face")
                      : result.kind == core::MateKind::AxisToAxis ? tr("on the same axis")
                                                                  : tr("point to point");
  statusBar()->showMessage(tr("Mated %1 %2. Offset and Flip are in the Placement panel.").arg(name, how),
                           8000);
}

bool MainWindow::canAdjustMate() const {
  return _lastMate && _lastMate->tab == _tab && _tab->undoStack() != nullptr &&
         _tab->undoStack()->index() == _lastMate->stackIndex &&
         _tab->undoStack()->text(_lastMate->stackIndex - 1) == _lastMate->text;
}

void MainWindow::adjustMate(const core::MateOptions& options) {
  if (!canAdjustMate()) {
    return;
  }
  // The mate again from where the part was: undo it, then mate with the new options, so the
  // adjusted mate is one undo step (decision 8).
  const core::MateResult result = core::mate(_lastMate->moving, _lastMate->target, options);
  if (!result.ok) {
    return;
  }
  _tab->undoStack()->undo();
  if (!_tab->editor()->transform({_lastMate->pathId}, result.transform)) {
    return;
  }
  _tab->recordEdit(_lastMate->text);
  _lastMate->options = options;
  _lastMate->stackIndex = _tab->undoStack()->index();
  selectPathIds({_lastMate->pathId});
  updatePlacement();
}

QString MainWindow::nextGroupName() const {
  const std::shared_ptr<const core::AssemblyIndex>& index = _tab->scene()->model();
  for (int number = 1;; ++number) {
    const std::string name = tr("Group %1").arg(number).toStdString();
    const bool used = index && std::any_of(index->nodes().begin(), index->nodes().end(),
                                           [&](const core::AssemblyNode& node) {
                                             return node.name == name || node.prototypeName == name;
                                           });
    if (!used) {
      return QString::fromStdString(name);
    }
  }
}

void MainWindow::groupSelected(const QString& name) {
  const std::vector<core::NodeId> nodes = selectedInstances();
  if (nodes.empty() || _tab->isExploded()) {
    return;
  }
  const std::string group = _tab->editor()->group(pathIdsOf(nodes), name.toStdString());
  if (group.empty()) {
    statusBar()->showMessage(
        tr("These cannot be grouped: the group would sit inside a sub-assembly it holds."), 8000);
    return;
  }
  _tab->recordEdit(tr("Group %n items", nullptr, static_cast<int>(nodes.size())));
  selectPathIds({group});
  statusBar()->showMessage(tr("Grouped as %1. Rename it with F2.").arg(name), 6000);
}

void MainWindow::ungroupSelected() {
  const std::vector<core::NodeId> nodes = selectedInstances();
  if (nodes.size() != 1 || _tab->isExploded()) {
    return;
  }
  const QString name = QString::fromStdString(_tab->scene()->model()->node(nodes.front()).name);
  const std::vector<std::string> lifted = _tab->editor()->ungroup(pathIdsOf(nodes).front());
  if (lifted.empty()) {
    return;
  }
  _tab->recordEdit(tr("Ungroup %1").arg(name));
  selectPathIds(lifted);
}

void MainWindow::renameSelectedDialog(bool definition) {
  const std::vector<core::NodeId> nodes = definition ? selectedInstances() : selectedNodes();
  if (!_tab->isAssembly() || nodes.size() != 1) {
    return;
  }
  const core::AssemblyNode& node = _tab->scene()->model()->node(nodes.front());
  bool ok = false;
  const QString name = QInputDialog::getText(
      this, definition ? tr("Rename Definition") : tr("Rename"),
      definition ? tr("Name of %1, for every instance of it:").arg(QString::fromStdString(node.prototypeName))
                 : tr("Name of this instance:"),
      QLineEdit::Normal, QString::fromStdString(definition ? node.prototypeName : node.name), &ok);
  if (ok) {
    renameSelected(name.trimmed(), definition);
  }
}

bool MainWindow::renameSelected(const QString& name, bool definition) {
  const std::vector<core::NodeId> nodes = definition ? selectedInstances() : selectedNodes();
  if (!_tab->isAssembly() || nodes.size() != 1 || name.isEmpty()) {
    return false;
  }
  const std::string pathId = _tab->scene()->model()->pathId(nodes.front());
  const auto target = definition ? core::AssemblyEditor::RenameTarget::Definition
                                 : core::AssemblyEditor::RenameTarget::Instance;
  if (!_tab->editor()->rename(pathId, name.toStdString(), target)) {
    return false;
  }
  _tab->recordEdit(tr("Rename %1").arg(name));
  return true;
}

void MainWindow::makeSelectedUnique() {
  const std::vector<core::NodeId> nodes = selectedInstances();
  if (nodes.size() != 1 || _tab->isExploded()) {
    return;
  }
  const QString name = QString::fromStdString(_tab->scene()->model()->node(nodes.front()).name);
  const std::string unique = _tab->editor()->makeUnique(pathIdsOf(nodes).front());
  if (unique.empty()) {
    return;
  }
  _tab->recordEdit(tr("Make %1 Unique").arg(name));
  selectPathIds({unique});
  statusBar()->showMessage(
      tr("%1 has a definition of its own now: editing inside it leaves its copies alone.").arg(name), 8000);
}

void MainWindow::moveIntoSubAssembly(const std::vector<core::NodeId>& nodes, core::NodeId target) {
  const std::shared_ptr<const core::AssemblyIndex> index = _tab->scene()->model();
  if (!_tab->isAssembly() || !index || _tab->isExploded() || target == core::NoNode) {
    return;
  }
  const std::vector<std::string> moved = _tab->editor()->reparent(pathIdsOf(nodes), index->pathId(target));
  if (moved.empty()) {
    statusBar()->showMessage(tr("Nothing moved: a sub-assembly cannot go inside itself."), 6000);
    return;
  }
  _tab->recordEdit(tr("Move into %1").arg(QString::fromStdString(index->node(target).name)));
  selectPathIds(moved);
}

void MainWindow::patternSelectedDialog() {
  const std::vector<core::NodeId> nodes = selectedInstances();
  if (nodes.empty() || _tab->isExploded()) {
    return;
  }
  ModelTab* tab = _tab;
  PatternDialog dialog(static_cast<int>(nodes.size()), _placementPanel->target().centre,
                       _measureOptions.lengthUnit, _measureOptions.decimals, this);
  const auto preview = [&dialog, tab, &nodes] {
    tab->scene()->showPreview(nodes, core::patternTransforms(dialog.spec()));
    tab->viewport()->invalidateScene();
  };
  connect(&dialog, &PatternDialog::specChanged, this, preview);
  preview();
  const bool accepted = dialog.exec() == QDialog::Accepted;
  tab->scene()->clearPreview();
  tab->viewport()->invalidateScene();
  if (accepted && tab == _tab) {
    patternSelected(dialog.spec());
  }
}

bool MainWindow::patternSelected(const core::PatternSpec& spec) {
  const std::vector<core::NodeId> nodes = selectedInstances();
  if (nodes.empty() || _tab->isExploded()) {
    return false;
  }
  const std::vector<std::string> copies = _tab->editor()->pattern(pathIdsOf(nodes), spec);
  if (copies.empty()) {
    return false;
  }
  _tab->recordEdit(tr("Pattern %n copies", nullptr, static_cast<int>(copies.size())));
  selectPathIds(copies);
  return true;
}

} // namespace sc::app
