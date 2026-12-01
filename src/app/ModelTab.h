#pragma once

#include "app/ExplodePanel.h"
#include "app/MeasurementsPanel.h"
#include "app/PmiPanel.h"
#include "app/UserViews.h"
#include "core/AssemblyIndex.h"
#include "core/Clash.h"
#include "core/ExplodeLayout.h"
#include "core/GeometryCheck.h"
#include "core/Markup.h"
#include "core/Measurement.h"
#include "core/OccHandle.h"
#include "core/PmiModel.h"
#include "core/StepImporter.h"
#include "core/Units.h"

#include <TopoDS_Shape.hxx>

#include <QColor>
#include <QJsonObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

class QTimer;
class QUndoStack;

namespace sc::core {
class AssemblyEditor;
} // namespace sc::core

namespace sc::render {
class ComparisonScene;
class MarkupScene;
class MeasureTool;
class OcctViewport;
class PmiScene;
class SceneManager;
class PlacementGizmo;
class SectionTool;
class ThicknessScene;
} // namespace sc::render

namespace sc::app {

class AssemblyFilterProxy;
class AssemblyTreeModel;
class ClashJob;
class ComparisonJob;
class GeometryCheckJob;
class ThicknessJob;

// Which panel draws the red check highlight: the Geometry Check and Clashes panels share it,
// and each clears only its own.
enum class Highlight { None, GeometryIssue, Clash };

// One open model and everything that belongs to it (docs/designs/multiple-files.md): its 3D
// view, the render-layer tools working in that view, the data the store keeps for the model,
// and the view state that goes with it. MainWindow keeps the window: menus, docks and panels.
//
// Signals from the tools go to MainWindow; the tab only wires up what stays inside it.
class ModelTab : public QWidget {
  Q_OBJECT

public:
  // Each tab's viewport has an OpenGL driver of its own: sharing one makes OCCT call
  // wglShareLists on Qt's context, which Intel's Windows driver refuses (docs/designs/multiple-files.md).
  explicit ModelTab(QWidget* parent = nullptr);
  ~ModelTab() override;

  ModelTab(const ModelTab&) = delete;
  ModelTab& operator=(const ModelTab&) = delete;

  // --- The view and its tools -------------------------------------------------------
  render::OcctViewport* viewport() const { return _viewport; }
  render::SceneManager* scene() const { return _scene.get(); }
  render::PmiScene* pmiScene() const { return _pmiScene.get(); }
  render::ThicknessScene* thicknessScene() const { return _thicknessScene.get(); }
  render::ComparisonScene* comparisonScene() const { return _comparisonScene.get(); }
  render::SectionTool* sectionTool() const { return _sectionTool; }
  render::MeasureTool* measureTool() const { return _measureTool; }
  // Created by createMarkupScene, after the window connected to viewportSelectionChanged.
  render::MarkupScene* markupScene() const { return _markupScene; }
  void createMarkupScene();

  // The shown model, or null.
  const std::shared_ptr<const core::AssemblyIndex>& model() const;

  // --- What the docks show for this model ---------------------------------------------
  // The Assembly tree's model and filter proxy (the tree view is the window's).
  AssemblyTreeModel* treeModel() const { return _treeModel; }
  AssemblyFilterProxy* treeProxy() const { return _treeProxy; }

  // What the import said, for the Properties panel, Import Messages and the status bar.
  struct ImportSummary {
    core::ImportStats stats;
    double elapsedSeconds = 0.0;
    QStringList messages; // one line each, as Import Messages lists them
    QString unit;         // the file's length unit, for the status bar; empty if unknown
  };
  const ImportSummary& importSummary() const { return _importSummary; }
  void setImportSummary(ImportSummary summary) { _importSummary = std::move(summary); }

  // What the window's panels showed for this model while another tab was current: put back
  // when this tab is current again. The rest lives in the tab's own objects (the tools, PMI
  // visibility, the AIS selection).
  struct PanelState {
    MeasurementsPanel::State measurements;
    PmiPanel::Filter pmiFilter;
    QString treeFilter;
    std::vector<core::NodeId> treeExpanded;
    int explodeDistance = ExplodePanel::DefaultDistance; // percent
    bool showUnchanged = false;                          // the Comparison panel's option
  };
  PanelState& panelState() { return _panelState; }

  // The background checks of this model and what they found. A check keeps running while
  // another tab is shown; its progress and result reach the panels when this tab is current.
  // The jobs are children of the tab: closing it cancels them. The wall thickness and the
  // comparison keep their results in the tab's ThicknessScene and ComparisonScene.
  struct Progress {
    int percent = 0;
    QString stage;
  };
  struct Checks {
    QPointer<GeometryCheckJob> geometryJob;
    Progress geometryProgress;
    std::shared_ptr<const core::AssemblyIndex> checkedIndex; // the model the listed problems are in
    std::optional<core::GeometryCheckResult> geometryResult;
    int geometryRow = -1;

    QPointer<ClashJob> clashJob;
    Progress clashProgress;
    std::shared_ptr<const core::AssemblyIndex> clashIndex; // the model the listed clashes are in
    std::optional<core::ClashResult> clashResult;
    std::vector<core::NodeId> clashParts; // what the last check covered, for Check Again
    core::ClashOptions clashOptions;
    int clashRow = -1;

    QPointer<ThicknessJob> thicknessJob;
    Progress thicknessProgress;
    std::optional<std::pair<double, double>> thicknessLimits; // thin, thick, as the panel had them

    QPointer<ComparisonJob> comparisonJob;
    Progress comparisonProgress;
    QString comparisonPath;  // the other revision's file
    QString comparisonError; // the other file did not open
    int comparisonRow = -1;
  };
  Checks& checks() { return _checks; }
  const Checks& checks() const { return _checks; }
  // A check of this model runs (for the crash report's activity line and the tab's label).
  bool isChecking() const;

  // --- Assembly editing (docs/designs/assembly-editor.md) --------------------------------
  // Makes this an assembly tab holding 'editor', titled 'untitledName' until it is saved. The
  // caller shows the editor's snapshot.
  void setEditor(std::unique_ptr<core::AssemblyEditor> editor, const QString& untitledName);
  bool isAssembly() const { return _editor != nullptr; }
  core::AssemblyEditor* editor() const { return _editor.get(); }
  QUndoStack* undoStack() const { return _undoStack; }              // null unless an assembly
  render::PlacementGizmo* placementGizmo() const { return _gizmo; } // null unless an assembly
  // An assembly with changes not saved yet (the undo stack is not at its clean state).
  bool isModified() const;
  // Records the edit the editor just made as one undo step named 'text', then reports it.
  void recordEdit(const QString& text);
  // The tab's name: the file's, or an unsaved assembly's ("Assembly 2").
  QString title() const;
  // Marks the stored data's path after an assembly was saved to it ('modelPath').
  void setSavedPath(const QString& modelPath);
  // The unit the assembly was last saved in (Save writes in it again).
  std::optional<core::LengthUnit>& saveUnit() { return _saveUnit; }

  // --- PMI ----------------------------------------------------------------------------
  const std::shared_ptr<const core::PmiModel>& pmi() const { return _pmi; }
  void setPmi(std::shared_ptr<const core::PmiModel> pmi) { _pmi = std::move(pmi); }
  // Re-separates the PMI labels once the camera settles (they are screen-space boxes).
  void scheduleDeclutter();
  void declutterPmi();

  // --- Data kept in the per-model store (UserViews.h, ModelDataStore) --------------------
  // The model's file; empty while none is open.
  const QString& path() const { return _path; }
  // Reads what the store keeps for 'modelPath': saved views, materials, part colors, markup.
  ModelDataStore::Loaded loadStoredData(ModelDataStore& store, const QString& modelPath);
  // Writes the stored data back, after one of the store* calls below. True without a path.
  bool saveStoredData(ModelDataStore& store, QString* error) const;
  // Put the current value into the stored document (saveStoredData writes it).
  void storeUserViews();
  void storeMaterials();
  void storePartColors();
  void storeMarkup();
  // Forgets the model's data (its model was closed).
  void clearStoredData();

  std::vector<UserView>& userViews() { return _userViews; }
  const std::vector<UserView>& userViews() const { return _userViews; }
  std::map<std::string, core::Material>& materials() { return _materials; } // by prototypeId
  const std::map<std::string, core::Material>& materials() const { return _materials; }
  std::map<std::string, QColor>& partColors() { return _partColors; } // by pathId of part instances
  const std::map<std::string, QColor>& partColors() const { return _partColors; }
  core::Markup& markup() { return _markup; }
  const core::Markup& markup() const { return _markup; }

  // --- View state -----------------------------------------------------------------------
  std::vector<core::NodeId>& transparentParts() { return _transparentParts; }

  // The red check highlight: shows a world-space shape for 'owner' (a null shape clears it),
  // or clears it if 'owner' drew it.
  void setHighlight(Highlight owner, const TopoDS_Shape& worldShape);
  void clearHighlight(Highlight owner);
  Highlight highlight() const { return _highlight; }

  // Exploded view (docs/designs/exploded-view.md). The layout is the shown model's, computed
  // when first needed.
  const core::ExplodeLayout& explodeLayout();
  bool cannotExplode() const; // the shown model's layout is known and moves no part
  void resetExplodeLayout();
  bool isExploded() const { return _exploded; }
  void setExploded(bool exploded) { _exploded = exploded; }
  // Moves the parts, their PMI and markup apart by 'factor' (0: assembled) when exploded.
  void applyExplode(double factor);

Q_SIGNALS:
  // The viewport's selectionChanged, after the section and measure tools and before the markup
  // scene saw it: the window ignores a note pick's face selection first.
  void viewportSelectionChanged();
  // A mouse press in the view, before the view or a tool handles it: the window makes this tab
  // current first, so the press acts with the docks showing this file
  // (docs/designs/side-by-side-views.md, decision 3).
  void viewPressed();
  // The assembly changed (an edit, an undo or a redo): the editor has a new snapshot to show.
  void modelEdited();
  // An assembly's modified state changed (its undo stack reached or left the saved state).
  void modifiedChanged(bool modified);

protected:
  bool eventFilter(QObject* watched, QEvent* event) override;

private:
  render::OcctViewport* _viewport = nullptr;
  std::unique_ptr<render::SceneManager> _scene;
  std::unique_ptr<render::PmiScene> _pmiScene;
  std::unique_ptr<render::ThicknessScene> _thicknessScene;
  std::unique_ptr<render::ComparisonScene> _comparisonScene;
  render::SectionTool* _sectionTool = nullptr;
  render::MeasureTool* _measureTool = nullptr;
  render::MarkupScene* _markupScene = nullptr;
  QTimer* _declutterTimer = nullptr;

  AssemblyTreeModel* _treeModel = nullptr;
  AssemblyFilterProxy* _treeProxy = nullptr;
  ImportSummary _importSummary;
  PanelState _panelState;
  Checks _checks;

  std::shared_ptr<const core::PmiModel> _pmi;

  QString _path;
  QJsonObject _storedData; // everything the store keeps for the model
  std::vector<UserView> _userViews;
  std::map<std::string, core::Material> _materials;
  std::map<std::string, QColor> _partColors;
  core::Markup _markup;

  std::unique_ptr<core::AssemblyEditor> _editor;
  QUndoStack* _undoStack = nullptr;
  render::PlacementGizmo* _gizmo = nullptr;
  QString _untitledName;
  std::optional<core::LengthUnit> _saveUnit;

  std::vector<core::NodeId> _transparentParts;
  Highlight _highlight = Highlight::None;
  std::optional<core::ExplodeLayout> _explodeLayout;            // computed when first exploded
  std::weak_ptr<const core::AssemblyIndex> _explodeLayoutModel; // the model it was computed for
  bool _exploded = false;
};

} // namespace sc::app
