#pragma once

#include "app/ModelTab.h"
#include "app/PropertiesPanel.h"
#include "app/UserViews.h"
#include "core/AssemblyIndex.h"
#include "core/Clash.h"
#include "core/ExplodeLayout.h"
#include "core/GeometryExport.h"
#include "core/Markup.h"
#include "core/Mate.h"
#include "core/Measurement.h"
#include "core/PartsList.h"
#include "core/Pattern.h"
#include "core/PmiModel.h"

#include <QColor>
#include <gp_Trsf.hxx>

#include <QMainWindow>
#include <QPointer>
#include <QString>
#include <QStringList>

#include <map>
#include <memory>
#include <optional>
#include <vector>

class QAction;
class QActionGroup;
class QDockWidget;
class QLabel;
class QLineEdit;
class QModelIndex;
class QListWidget;
class QMenu;
class QProgressDialog;
class QSplitter;
class QStackedWidget;
class QTimer;
class QTreeView;
class QUndoGroup;

namespace sc::render {
class MeasureTool;
class SectionTool;
class PmiScene;
class ThicknessScene;
class ComparisonScene;
class MarkupScene;
class OcctViewport;
class SceneManager;
} // namespace sc::render

namespace sc::app {

class AssemblyFilterProxy;
class AssemblyTreeModel;
class CameraLink;
class ImportJob;
class MarkupPanel;
class MeasurementsPanel;
class ExportJob;
class ClashJob;
class ComparisonJob;
class ComparisonPanel;
class ClashPanel;
class GeometryCheckJob;
class GeometryCheckPanel;
class ThicknessJob;
class ThicknessPanel;
class ExplodePanel;
class PmiPanel;
class SectionPanel;
class PlacementPanel;
class TabPane;
struct ViewPreferences;
class PropertiesPanel;

class MainWindow : public QMainWindow {
  Q_OBJECT

public:
  explicit MainWindow(QWidget* parent = nullptr);
  ~MainWindow() override;

  // Opens the file as soon as the 3D view is ready (used for command-line arguments).
  void openFileWhenReady(const QString& path);

  // --- Open files (docs/designs/multiple-files.md) -------------------------------------
  // The tab whose model the window shows: one of the open files, or the empty page (a tab
  // without a model) when none is open. Never null.
  ModelTab* currentTab() const { return _tab; }
  int openTabCount() const;

  // --- Side-by-side views (docs/designs/side-by-side-views.md) --------------------------
  // View > Split Right / Split Down: a second pane, holding the current file when the pane has
  // others (else empty and active, for the next Open). Does nothing when split or nothing is open.
  void splitView(Qt::Orientation orientation);
  // View > Unsplit: one pane again, the active pane's tabs first.
  void unsplit();
  bool isSplit() const { return _paneB != nullptr; }
  // The pane whose current file the docks show.
  TabPane* activePane() const { return _activePane; }
  // Makes the pane active: its current file (or, while it is empty, no file) is what the docks show.
  void activatePane(TabPane* pane);
  // Move to Other Pane: splits first when needed; the moved file becomes current.
  void moveToOtherPane(ModelTab* tab);
  void showOtherPane(); // View > Other Pane (F6)
  // View > Link Cameras: while split, the two shown views turn, pan and zoom together.
  void setCamerasLinked(bool linked);
  bool areCamerasLinked() const;

  // Exports the visible (or selected) parts in the background, with a progress dialog: what
  // File > Export Geometry does once its dialogs are answered. 'path' is the file, or the folder
  // for one STL per part. Does nothing while another export runs.
  void exportGeometryTo(const QString& path, const core::GeometryExportOptions& options, bool selectedOnly);

  // What File > Export Parts List does once its dialogs are answered: write the CSV bill of
  // materials of all (or the visible) parts to 'path'. Returns false on cancel or failure (a
  // failure is shown in a message box).
  bool exportPartsListTo(const QString& path, const core::PartsListOptions& options, bool visibleOnly);

  // --- User saved views (docs/designs/user-saved-views.md) ---------------------------
  // What View > Saved Views does: save the current camera, hidden parts and section planes
  // under a name (replacing a view of that name), and restore a view by its position.
  bool saveCurrentViewAs(const QString& name);
  void restoreUserView(int index);
  const std::vector<UserView>& userViews() const { return _tab->userViews(); }

  // --- Materials (docs/designs/material-density.md) ------------------------------------
  // What Measure > Set Material and Clear Material do: give the part definitions below 'nodes'
  // a material (nullopt clears it, back to the file's). Stored per model file.
  void setMaterial(const std::vector<core::NodeId>& nodes, const std::optional<core::Material>& material);
  // A part's material: the user's, else the one the file declares.
  std::optional<PropertiesPanel::PartMaterial> materialOf(core::NodeId part) const;

  // --- Geometry check (docs/designs/geometry-check.md) --------------------------------
  // What Measure > Check Geometry does: check the selected parts (every visible part when
  // nothing is selected) in the background and list the problems in the Geometry Check panel.
  // Does nothing while a check runs.
  void checkGeometry();
  bool isCheckingGeometry() const;

  // --- Clash detection (docs/designs/clash-detection.md) -------------------------------
  // What Measure > Check Clashes does once its dialog is answered: check the selected parts (every
  // visible part when nothing is selected) against each other in the background and list the
  // pairs in the Clashes panel. Does nothing while a clash check runs.
  void checkClashesWith(const core::ClashOptions& options);
  bool isCheckingClashes() const;

  // --- Wall thickness (docs/designs/wall-thickness.md) -----------------------------------
  // What Measure > Wall Thickness does: on, measure the selected parts (every visible part when
  // nothing is selected) in the background and color them by thickness; off, back to normal.
  void showWallThickness(bool on);
  bool isMeasuringThickness() const;
  bool isThicknessShown() const;

  // --- Model comparison (docs/designs/model-comparison.md) ----------------------------
  // What File > Compare With does once a file is chosen: import it as the other revision and
  // compare the open model with it in the background, then color the changes.
  void compareWith(const QString& path);
  bool isComparing() const;       // the comparison job runs
  bool isComparisonShown() const; // the comparison view is on

  // --- Part colors (docs/designs/part-color-overrides.md) -------------------------------
  // What View > Part Color does once a color is chosen (nullopt: Reset Part Color): give the part
  // instances below 'nodes' that color, or the file's colors back. Stored per model file.
  void setPartColor(const std::vector<core::NodeId>& nodes, const std::optional<QColor>& color);
  std::optional<QColor> partColorOf(core::NodeId part) const;

  // --- Exploded view (docs/designs/exploded-view.md) ------------------------------------
  // What View > Exploded View does: on, move the parts apart by the panel's distance (ends the
  // tools that work on the assembled model); off, put them back. Does nothing without a model
  // that can explode.
  void setExploded(bool on);
  bool isExploded() const { return _tab->isExploded(); }
  // 0 to 100 %, as the panel's slider; moves the parts at once when exploded.
  void setExplodeDistance(int percent);
  int explodeDistance() const;

  // --- Markup (docs/designs/markup.md) -------------------------------------------------
  // The open model's notes and strokes, kept in the per-model store. Each change is written at
  // once and shown in the view and the Markup panel.
  const core::Markup& markup() const { return _tab->markup(); }
  render::MarkupScene* markupScene() const { return _tab->markupScene(); }
  // Returns the new item's id, or 0 (no model, or a note without text).
  int addMarkupNote(const core::MarkupNote& note);
  int addMarkupStroke(const core::MarkupStroke& stroke);
  bool setMarkupNoteText(int id, const QString& text); // empty text is refused
  void deleteMarkup(const std::vector<int>& ids);
  void deleteAllMarkup(); // what Delete All Markup does once confirmed
  // What Export Markup and Import Markup do once a file is chosen. Export shows a message box
  // on failure; import adds the file's items to the model's and returns how many, or -1 with
  // the reason in 'error'.
  bool exportMarkupTo(const QString& path);
  int importMarkupFrom(const QString& path, QString* error = nullptr);

  // --- Assembly editing (docs/designs/assembly-editor.md) -----------------------------
  // File > New Assembly: an untitled assembly in a new tab of the active pane, made current.
  ModelTab* newAssembly();
  // Add to Assembly: copies the current tab's selected nodes into 'target' (an assembly tab);
  // null makes a new assembly first. Returns the assembly they went into, or null.
  ModelTab* addSelectionToAssembly(ModelTab* target);
  // The same for 'nodes' of 'source' (a drag from its Assembly tree, dropped on 'target').
  ModelTab* addNodesToAssembly(ModelTab* source, const std::vector<core::NodeId>& nodes, ModelTab* target);
  // File > Edit as New Assembly: copies the whole current model into a new assembly.
  ModelTab* editAsNewAssembly();
  void duplicateSelected();
  void deleteSelected();
  // Edit > Mate: picks a feature on the part to move, then where it goes on another part.
  void startMate();
  // Edit > Group, Ungroup, Rename, Rename Definition, Make Unique (decision 13; decision 6) on the
  // current assembly's selection. Public for tests; the menu asks for names first.
  void groupSelected(const QString& name);
  void ungroupSelected();
  bool renameSelected(const QString& name, bool definition);
  void makeSelectedUnique();
  // Edit > Pattern (decision 14): copies of the selected instances; selects the copies. Public for
  // tests; the menu opens the dialog (with a preview in the view) first.
  bool patternSelected(const core::PatternSpec& spec);
  void patternSelectedDialog();
  // Rows dropped on an assembly row in the current assembly's tree: moved into it.
  void moveIntoSubAssembly(const std::vector<core::NodeId>& nodes, core::NodeId target);
  // Mate's two picks, as the measure tool collected them (public for tests).
  void onMatePicked(const std::vector<core::Pick>& picks);
  std::vector<ModelTab*> assemblyTabs() const;
  // Writes the assembly in 'tab' to 'path' as STEP and makes the tab that file's (decision 11).
  // Waits for the save; false (with a message) if it failed.
  bool saveAssembly(ModelTab* tab, const QString& path, core::LengthUnit unit);
  // Edit > Insert File: copies a file's whole model into the current assembly, reading it first
  // unless it is open.
  void insertFile(const QString& path);

protected:
  void closeEvent(QCloseEvent* event) override;
  void dragEnterEvent(QDragEnterEvent* event) override;
  void dragMoveEvent(QDragMoveEvent* event) override;
  void dropEvent(QDropEvent* event) override;

private:
  void createActions();
  void createDocks();
  void connectTab(ModelTab* tab);

  // --- Tabs ---------------------------------------------------------------------
  std::vector<ModelTab*> allTabs() const; // the empty page first
  // The panes of the 3D area (docs/designs/side-by-side-views.md), and the one holding 'tab'
  // (null for the empty page).
  std::vector<TabPane*> panes() const;
  TabPane* paneOf(ModelTab* tab) const;
  TabPane* otherPane(TabPane* pane) const; // null while not split
  TabPane* createPane(const QString& tabsObjectName);
  void createSecondPane(Qt::Orientation orientation);
  void setActivePane(TabPane* pane); // and its accent
  void moveTab(ModelTab* tab, TabPane* to);
  void updateCentralPage(); // the empty page, or the panes
  // Links the two shown views while Link Cameras is on; a view newly shown takes the camera of
  // the view it is linked to.
  void updateCameraLink();
  ModelTab* tabForPath(const QString& path) const;
  // A tab for a new model: connected, with the window's preferences, units and style.
  ModelTab* createTab();
  void onTabGlInitialized(ModelTab* tab, bool ok, const QString& message);
  QString aboutTab(const ModelTab* tab, const QString& message) const;
  // Shows the tab's checks in the Geometry Check, Clashes, Wall Thickness and Comparison panels.
  void showChecksOf(ModelTab* tab);
  // Makes 'tab' (null: the empty page) current: the panels save the previous tab's state into
  // it and show the new one's.
  void activateTab(ModelTab* tab);
  void leaveTab();
  void enterTab();
  void syncActionsToTab(); // check marks that follow the current tab
  std::vector<core::NodeId> expandedTreeNodes() const;
  void restoreTreeExpansion(const std::vector<core::NodeId>& nodes);
  QString crashModelContext(const ModelTab* tab) const;
  void closeTab(ModelTab* tab); // a current tab hands over to its neighbor first
  void closeAllTabs();
  void closeOtherTabs(ModelTab* keep);
  void closeTabsToTheRightOf(ModelTab* tab);
  // On a tab: close, copy the path, show in folder.
  void showTabMenu(ModelTab* tab, const QPoint& globalPos);
  void deleteTab(ModelTab* tab);  // disconnects, removes and deletes; never the current tab
  void showNeighborTab(int step); // +1 next, -1 previous, wrapping around
  void openNextQueuedFile();
  // Shows the tab's assembly tree in the Assembly dock (a no-op if it already does).
  void showTreeOf(ModelTab* tab);
  // Fills Properties, Import Messages and the unit in the status bar from the tab's import.
  void showImportSummaryOf(ModelTab* tab);
  void onGlInitialized(bool ok, const QString& message);

  // --- Files ------------------------------------------------------------------
  void openFileDialog();
  void openFile(const QString& path);
  void onImportFinished();
  void closeModel();
  void addRecentFile(const QString& path);
  void rebuildRecentMenu();

  // --- Selection --------------------------------------------------------------
  std::vector<core::NodeId> selectedNodes() const;
  void onTreeSelectionChanged();
  void onViewportSelectionChanged();
  // Filters the Assembly tree by the filter box's text and expands to the matches.
  void applyTreeFilter();
  // Expands the rows that have a match below them; returns whether the subtree has one.
  bool expandToMatches(const QModelIndex& parent);
  void focusTreeFilter();

  // --- View commands ------------------------------------------------------------
  void hideSelected();
  void isolateSelected();
  void showAll();
  void toggleTransparencySelected();
  void fitSelection();
  void setNodeVisible(core::NodeId node, bool visible);
  void afterVisibilityChange();
  void showContextMenu(QWidget* source, const QPoint& pos);
  void fillAddToAssemblyMenu(QMenu* menu);
  // The tab whose view is at 'windowPos' (in this window's coordinates), or null.
  ModelTab* tabAt(const QPoint& windowPos) const;
  // Where dragged Assembly tree rows may go: an assembly other than the one they came from.
  ModelTab* dropTargetFor(const QMimeData* data, const QPoint& windowPos, ModelTab** source) const;
  // Shows a new assembly tab's first snapshot (the docks follow it: it is current).
  void showAssembly(ModelTab* tab);
  // Shows the assembly's new snapshot after an edit, an undo or a redo, keeping what the view
  // showed (hidden, transparent and selected parts, the tree's open rows) by id.
  void applySnapshot(ModelTab* tab);
  std::vector<std::string> pathIdsOf(const std::vector<core::NodeId>& nodes) const;
  void selectPathIds(const std::vector<std::string>& ids);
  QString nextAssemblyName() const;
  bool saveCurrentAssembly(); // File > Save: Save As until the assembly has a file
  bool saveAssemblyAs(ModelTab* tab);
  void insertFileDialog();
  void insertModel(ModelTab* target, const core::AssemblyIndex& model, const QString& fileName, bool hasPmi);
  // Asks to save each modified assembly among 'tabs' before they close. False: the user
  // cancelled, or a save failed; nothing may close.
  bool confirmClose(const std::vector<ModelTab*>& tabs);
  void refreshTabTitle(ModelTab* tab);
  void refreshWindowTitle();
  // The Placement dock's target and the gizmo, from the current assembly's selection (hidden
  // while another tool uses clicks in the view, or the parts are exploded).
  void updatePlacement();
  void placeSelectedInstance(const gp_Trsf& local);
  void moveSelectedInstances(const gp_Trsf& world);
  void adjustMate(const core::MateOptions& options); // the last mate again, with these options
  bool canAdjustMate() const;
  // The selected instances an edit may act on: not the root.
  std::vector<core::NodeId> selectedInstances() const;
  void updateActions();
  // The open model came from a mesh file (STL, OBJ, glTF): no exact geometry to measure.
  bool isMeshModel() const;
  QString meshNotice() const;

  // --- Measurement ------------------------------------------------------------
  void createMeasureMenu();
  void setMeasureMode(int mode); // -1 = off, else core::MeasureMode
  void measureMassProperties();
  void onMeasured(const core::Measurement& measurement);
  void syncMeasurementWitnesses();
  void onDevicePixelRatioChanged(ModelTab* tab);
  void onPickProgress(int picked, int required);
  void applyMeasureOptions();

  // The visible parts below the selection, or every visible part when the selection is empty.
  std::vector<core::NodeId> visiblePartsOf(const std::vector<core::NodeId>& selection) const;
  void onGeometryCheckFinished(ModelTab* tab);
  void showGeometryIssue(int index, bool zoom);
  void stopGeometryCheck(); // cancels a running check and clears the panel and highlight
  void checkClashes();      // asks for the options, then checkClashesWith
  void startClashJob(std::vector<core::NodeId> parts, const core::ClashOptions& options);
  void onClashCheckFinished(ModelTab* tab);
  void showClash(int index, bool zoom);
  void stopClashCheck();
  void onThicknessFinished(ModelTab* tab);
  void onThicknessHover();
  void stopThickness(); // cancels, clears the view and the panel, unchecks the menu item
  void compareWithDialog();
  void startComparison(const QString& path, std::shared_ptr<const core::AssemblyIndex> other,
                       double tolerance);
  void onComparisonFinished(ModelTab* tab);
  void showChange(int changeIndex, bool zoom);
  void stopComparison(); // cancels, clears the view and the panel
  // The red highlight is shared by the Geometry Check and Clashes panels; each clears only its own.
  void showHighlight(Highlight owner, const TopoDS_Shape& worldShape);
  void clearHighlight(Highlight owner);

  void setSectionView(bool on);

  // --- Markup -----------------------------------------------------------------
  void createMarkupMenu();
  void writeMarkup();   // to the store, then refreshMarkup
  void refreshMarkup(); // the view and the panel
  void startAddNote();
  void onNotePicked(const core::MarkupNote& note);
  void editMarkupNote(int id);
  void setSketching(bool on);
  void zoomToMarkup(int id);
  void exportMarkup();
  void importMarkup();
  void confirmDeleteAllMarkup();
  // Adds markup read from a file; returns how many items were added.
  int appendMarkup(const core::Markup& markup);

  // --- PMI --------------------------------------------------------------------
  void onPmiSelected(const std::vector<core::PmiId>& ids);
  void activateSavedView(int viewId);
  void showAllPmi();

  void showGraphicsInfo();
  void openCrashReports(); // Help > Crash Reports
  // Keeps the crash report's "Activity" line current (docs/designs/crash-reporting.md).
  void updateCrashActivity();
  // A background job started: say so now and again when it is gone (updateActions is not
  // called at either moment for every job).
  void trackCrashActivity(QObject* job);

  // --- Export and view preferences ---------------------------------------------
  void exportImage();
  void exportGeometry();
  void onExportFinished();
  void exportPartsList();

  void saveCurrentView();
  void manageSavedViews();
  void rebuildSavedViewsMenu();
  void loadModelData(const QString& modelPath);
  void saveModelData();
  void writeUserViews();
  void writeMaterials();
  void setMaterialOfSelection();
  void showPreferences();
  void applyViewPreferences(const ViewPreferences& preferences);
  void showAbout();

  QLineEdit* _treeFilter = nullptr;
  QTreeView* _treeView = nullptr;
  QDockWidget* _treeDock = nullptr;
  PropertiesPanel* _properties = nullptr;
  QListWidget* _messages = nullptr;
  PmiPanel* _pmiPanel = nullptr;
  QDockWidget* _pmiDock = nullptr;
  QAction* _showAllPmiAction = nullptr;
  QAction* _semanticLabelsAction = nullptr;
  SectionPanel* _sectionPanel = nullptr;
  QDockWidget* _sectionDock = nullptr;
  QAction* _sectionAction = nullptr;
  QAction* _cancelPickAction = nullptr; // Esc while a section plane waits for a face
  QAction* _antialiasingAction = nullptr;
  QAction* _exportImageAction = nullptr;
  QAction* _exportGeometryAction = nullptr;
  QAction* _exportPartsListAction = nullptr;
  QAction* _perspectiveAction = nullptr;
  QMenu* _savedViewsMenu = nullptr;
  ModelDataStore _modelStore{ModelDataStore::defaultDirectory()};
  QAction* _setMaterialAction = nullptr;
  QAction* _clearMaterialAction = nullptr;
  MeasurementsPanel* _measurements = nullptr;
  QDockWidget* _measurementsDock = nullptr;
  QActionGroup* _measureGroup = nullptr;
  QAction* _stopMeasureAction = nullptr;
  QAction* _massPropertiesAction = nullptr;
  QAction* _checkGeometryAction = nullptr;
  GeometryCheckPanel* _geometryCheck = nullptr;
  QDockWidget* _geometryCheckDock = nullptr;
  QAction* _checkClashesAction = nullptr;
  ClashPanel* _clashPanel = nullptr;
  QDockWidget* _clashDock = nullptr;
  QAction* _explodeAction = nullptr;
  ExplodePanel* _explodePanel = nullptr;
  QDockWidget* _explodeDock = nullptr;
  void applyExplode(); // by the panel's distance
  // Puts the parts back before a tool that works on the assembled model starts.
  void collapseExplode();
  void resetExplode(); // a new model or none: collapsed, layout dropped
  QAction* _thicknessAction = nullptr;
  ThicknessPanel* _thicknessPanel = nullptr;
  QDockWidget* _thicknessDock = nullptr;
  bool _thicknessMarker = false; // the overlay marker shows the thickness readout
  QAction* _compareAction = nullptr;
  ComparisonPanel* _comparisonPanel = nullptr;
  QDockWidget* _comparisonDock = nullptr;
  MarkupPanel* _markupPanel = nullptr;
  QDockWidget* _markupDock = nullptr;
  QAction* _addNoteAction = nullptr;
  QAction* _sketchAction = nullptr;
  QAction* _showMarkupAction = nullptr;
  QAction* _exportMarkupAction = nullptr;
  QAction* _importMarkupAction = nullptr;
  QAction* _deleteAllMarkupAction = nullptr;
  core::MeasureDisplayOptions _measureOptions;
  QDockWidget* _messagesDock = nullptr;
  QLabel* _emptyHint = nullptr;
  QLabel* _glStatus = nullptr;
  QLabel* _unitStatus = nullptr;
  QMenu* _recentMenu = nullptr;
  QActionGroup* _styleGroup = nullptr;

  QAction* _closeAction = nullptr;
  QUndoGroup* _undoGroup = nullptr; // the current assembly tab's undo stack is the active one
  QAction* _newAssemblyAction = nullptr;
  QAction* _saveAction = nullptr;
  QAction* _saveAsAction = nullptr;
  QAction* _insertFileAction = nullptr;
  QPointer<ModelTab> _insertInto; // the assembly the running import goes into, if any
  QAction* _editAsAssemblyAction = nullptr;
  QAction* _undoAction = nullptr;
  QAction* _redoAction = nullptr;
  QAction* _duplicateAction = nullptr;
  QAction* _deleteAction = nullptr;
  QMenu* _addToAssemblyMenu = nullptr;
  QAction* _mateAction = nullptr;
  QAction* _groupAction = nullptr;
  QAction* _ungroupAction = nullptr;
  QAction* _renameAction = nullptr;
  QAction* _renameDefinitionAction = nullptr;
  QAction* _makeUniqueAction = nullptr;
  QAction* _patternAction = nullptr;
  QString nextGroupName() const;
  void renameSelectedDialog(bool definition);
  // The last mate, while it is the last edit: the Placement panel offers its offset and Flip.
  struct LastMate {
    QPointer<ModelTab> tab;
    std::string pathId; // the instance moved
    core::MateFeature moving;
    core::MateFeature target;
    core::MateOptions options;
    core::MateKind kind = core::MateKind::PointToPoint;
    QString text;        // its undo text
    int stackIndex = -1; // the tab's undo stack index right after it
  };
  std::optional<LastMate> _lastMate;
  PlacementPanel* _placementPanel = nullptr;
  QDockWidget* _placementDock = nullptr;
  QAction* _hideAction = nullptr;
  QAction* _isolateAction = nullptr;
  QAction* _showAllAction = nullptr;
  QAction* _transparentAction = nullptr;
  QAction* _partColorAction = nullptr;
  QAction* _resetPartColorAction = nullptr;
  void choosePartColor(); // View > Part Color: the dialog, then setPartColor
  void writePartColors();
  void applyPartColors(); // the stored colors onto the model just loaded
  QAction* _fitSelectionAction = nullptr;

  // The current tab (docs/designs/multiple-files.md): its model, view and data. The empty page
  // while no file is open, so never null.
  ModelTab* _tab = nullptr;
  ModelTab* _emptyTab = nullptr;
  QSplitter* _panes = nullptr;    // the panes of the 3D area, one tab per open file
  TabPane* _paneA = nullptr;      // the first pane, always there
  TabPane* _paneB = nullptr;      // the second pane, while split
  TabPane* _activePane = nullptr; // the pane whose current file the docks show
  QAction* _splitRightAction = nullptr;
  QAction* _splitDownAction = nullptr;
  QAction* _unsplitAction = nullptr;
  QAction* _moveToOtherPaneAction = nullptr;
  QAction* _otherPaneAction = nullptr;
  QAction* _linkCamerasAction = nullptr;
  CameraLink* _cameraLink = nullptr;
  QStackedWidget* _pages = nullptr; // the empty page or the panes
  QStringList _openQueue;           // files waiting for the import in progress
  QAction* _closeAllAction = nullptr;
  QAction* _nextTabAction = nullptr;
  QAction* _previousTabAction = nullptr;
  QAction* _frameRateAction = nullptr;

  QPointer<ImportJob> _import;
  QPointer<QProgressDialog> _progress;
  QPointer<ExportJob> _export;
  QPointer<QProgressDialog> _exportProgress;
  QString _crashActivity;
  bool _glReady = false;
  bool _syncingSelection = false;
};

} // namespace sc::app
