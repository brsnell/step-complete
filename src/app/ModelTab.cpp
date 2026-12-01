#include "app/ModelTab.h"

#include "app/AssemblyFilterProxy.h"
#include "app/AssemblyTreeModel.h"
#include "app/ClashJob.h"
#include "app/ComparisonJob.h"
#include "app/GeometryCheckJob.h"
#include "app/MarkupJson.h"
#include "app/ThicknessJob.h"
#include "core/AssemblyEditor.h"
#include "render/ComparisonScene.h"
#include "render/MarkupScene.h"
#include "render/MeasureTool.h"
#include "render/OcctViewport.h"
#include "render/PlacementGizmo.h"
#include "render/PmiScene.h"
#include "render/SceneManager.h"
#include "render/SectionTool.h"
#include "render/ThicknessScene.h"

#include <QEvent>
#include <QFileInfo>
#include <QTimer>
#include <QUndoCommand>
#include <QUndoStack>
#include <QVBoxLayout>

#include <cmath>
#include <utility>

namespace sc::app {

namespace {

// One edit of an assembly: the editor's own undo history holds it (one OCAF transaction), so
// the command only steps that history. It is pushed after the edit was made.
class EditCommand : public QUndoCommand {
public:
  EditCommand(ModelTab* tab, const QString& text) : QUndoCommand(text), _tab(tab) {}

  void undo() override {
    if (_tab->editor()->undo()) {
      Q_EMIT _tab->modelEdited();
    }
  }

  void redo() override {
    if (_pushed) {
      _pushed = false; // QUndoStack::push redoes; the edit is already made
      return;
    }
    if (_tab->editor()->redo()) {
      Q_EMIT _tab->modelEdited();
    }
  }

private:
  ModelTab* _tab;
  bool _pushed = true;
};

} // namespace

ModelTab::ModelTab(QWidget* parent) : QWidget(parent) {
  _viewport = new render::OcctViewport(this);
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->addWidget(_viewport);

  _scene = std::make_unique<render::SceneManager>(_viewport->context());
  _pmiScene = std::make_unique<render::PmiScene>(_viewport->context());
  _thicknessScene = std::make_unique<render::ThicknessScene>(_viewport->context(), *_scene);
  _comparisonScene = std::make_unique<render::ComparisonScene>(_viewport->context(), *_scene);
  _sectionTool = new render::SectionTool(_viewport, _scene.get(), this);
  // PMI labels are screen-space boxes: re-separate them once the camera stops moving.
  _declutterTimer = new QTimer(this);
  _declutterTimer->setSingleShot(true);
  _declutterTimer->setInterval(150);
  connect(_declutterTimer, &QTimer::timeout, this, &ModelTab::declutterPmi);
  _viewport->installEventFilter(this);
  _measureTool = new render::MeasureTool(_viewport, _scene.get(), this);
  connect(_sectionTool, &render::SectionTool::planeChanged, _measureTool,
          &render::MeasureTool::dropSectionFacePicks);
  connect(_viewport, &render::OcctViewport::selectionChanged, this, &ModelTab::viewportSelectionChanged);

  _treeModel = new AssemblyTreeModel(this);
  _treeProxy = new AssemblyFilterProxy(this);
  _treeProxy->setSourceModel(_treeModel);
}

ModelTab::~ModelTab() {
  delete _gizmo; // its handles are in the viewer, which goes with the viewport
  // Each job cancels and waits for its thread; they read the model, not the presentations.
  delete _checks.geometryJob;
  delete _checks.clashJob;
  delete _checks.thicknessJob;
  delete _checks.comparisonJob;
  // Presentations must be removed while the viewer still exists (the viewport is deleted
  // after this, as a child widget).
  delete _markupScene; // removes the notes and strokes
  delete _measureTool; // removes its witnesses
  delete _sectionTool; // removes its handles and the parts' clip planes
  _pmiScene.reset();
  _thicknessScene.reset(); // gives the parts their own presentations back
  _comparisonScene.reset();
  _scene.reset();
}

void ModelTab::createMarkupScene() {
  if (_markupScene == nullptr) {
    _markupScene = new render::MarkupScene(_viewport, _scene.get(), this);
  }
}

bool ModelTab::isChecking() const {
  return _checks.geometryJob || _checks.clashJob || _checks.thicknessJob || _checks.comparisonJob;
}

void ModelTab::setEditor(std::unique_ptr<core::AssemblyEditor> editor, const QString& untitledName) {
  _editor = std::move(editor);
  _untitledName = untitledName;
  if (_gizmo == nullptr) {
    _gizmo = new render::PlacementGizmo(_viewport, this);
  }
  if (_undoStack == nullptr) {
    _undoStack = new QUndoStack(this);
    _undoStack->setUndoLimit(core::AssemblyEditor::UndoLimit); // the editor keeps as many steps
    connect(_undoStack, &QUndoStack::cleanChanged, this,
            [this](bool clean) { Q_EMIT modifiedChanged(!clean); });
  }
}

bool ModelTab::isModified() const {
  return _undoStack != nullptr && !_undoStack->isClean();
}

void ModelTab::recordEdit(const QString& text) {
  if (_undoStack != nullptr) {
    _undoStack->push(new EditCommand(this, text));
    Q_EMIT modelEdited();
  }
}

QString ModelTab::title() const {
  if (_path.isEmpty()) {
    return _untitledName;
  }
  return QFileInfo(_path).fileName();
}

void ModelTab::setSavedPath(const QString& modelPath) {
  _path = modelPath;
  if (_undoStack != nullptr) {
    _undoStack->setClean();
  }
}

const std::shared_ptr<const core::AssemblyIndex>& ModelTab::model() const {
  return _scene->model();
}

// ---------------------------------------------------------------------------------
// PMI
// ---------------------------------------------------------------------------------

void ModelTab::scheduleDeclutter() {
  _declutterTimer->start();
}

void ModelTab::declutterPmi() {
  if (_pmi && !_pmi->isEmpty() && _pmiScene->semanticLabelsVisible()) {
    _pmiScene->declutter(_viewport->view());
    _viewport->invalidateScene();
  }
}

bool ModelTab::eventFilter(QObject* watched, QEvent* event) {
  if (watched == _viewport) {
    switch (event->type()) {
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick:
      Q_EMIT viewPressed();
      break;
    case QEvent::MouseButtonRelease:
    case QEvent::Wheel:
    case QEvent::Resize:
    case QEvent::KeyRelease: // standard views, fit
      _declutterTimer->start();
      break;
    default:
      break;
    }
  }
  return QWidget::eventFilter(watched, event);
}

// ---------------------------------------------------------------------------------
// Stored data
// ---------------------------------------------------------------------------------

ModelDataStore::Loaded ModelTab::loadStoredData(ModelDataStore& store, const QString& modelPath) {
  _path = modelPath;
  ModelDataStore::Loaded loaded = store.load(modelPath);
  _storedData = loaded.data;
  _userViews = userViewsFromJson(_storedData.value(QStringLiteral("views")).toArray());
  _materials.clear();
  const QJsonObject materials = _storedData.value(QStringLiteral("materials")).toObject();
  for (auto it = materials.begin(); it != materials.end(); ++it) {
    const QJsonObject stored = it.value().toObject();
    const double density = stored.value(QStringLiteral("density")).toDouble();
    if (density > 0.0 && std::isfinite(density)) {
      _materials[it.key().toStdString()] =
          core::Material{stored.value(QStringLiteral("name")).toString().toStdString(), density};
    }
  }
  _markup = markupFromJson(_storedData.value(QStringLiteral("markup")).toObject());
  _partColors.clear();
  const QJsonObject colors = _storedData.value(QStringLiteral("partColors")).toObject();
  for (auto it = colors.begin(); it != colors.end(); ++it) {
    const QColor color(it.value().toString());
    if (color.isValid()) {
      _partColors[it.key().toStdString()] = color;
    }
  }
  return loaded;
}

bool ModelTab::saveStoredData(ModelDataStore& store, QString* error) const {
  return _path.isEmpty() || store.save(_path, _storedData, error);
}

void ModelTab::storeUserViews() {
  _storedData.insert(QStringLiteral("views"), toJson(_userViews));
}

void ModelTab::storeMaterials() {
  QJsonObject materials;
  for (const auto& [prototype, material] : _materials) {
    materials.insert(QString::fromStdString(prototype),
                     QJsonObject{{QStringLiteral("name"), QString::fromStdString(material.name)},
                                 {QStringLiteral("density"), material.density}});
  }
  _storedData.insert(QStringLiteral("materials"), materials);
}

void ModelTab::storePartColors() {
  QJsonObject colors;
  for (const auto& [path, color] : _partColors) {
    colors.insert(QString::fromStdString(path), color.name());
  }
  _storedData.insert(QStringLiteral("partColors"), colors);
}

void ModelTab::storeMarkup() {
  if (_markup.empty()) {
    _storedData.remove(QStringLiteral("markup"));
  } else {
    _storedData.insert(QStringLiteral("markup"), toJson(_markup));
  }
}

void ModelTab::clearStoredData() {
  _path.clear();
  _storedData = QJsonObject();
  _userViews.clear();
  _materials.clear();
  _partColors.clear();
  _markup.clear();
}

// ---------------------------------------------------------------------------------
// View state
// ---------------------------------------------------------------------------------

void ModelTab::setHighlight(Highlight owner, const TopoDS_Shape& worldShape) {
  _scene->showIssue(worldShape);
  _highlight = worldShape.IsNull() ? Highlight::None : owner;
}

void ModelTab::clearHighlight(Highlight owner) {
  if (_highlight == owner) {
    _scene->clearIssue();
    _highlight = Highlight::None;
  }
}

const core::ExplodeLayout& ModelTab::explodeLayout() {
  // Always the shown model's: a layout computed for another model (or none) is computed again.
  const std::shared_ptr<const core::AssemblyIndex>& index = _scene->model();
  if (!_explodeLayout || _explodeLayoutModel.lock() != index) {
    _explodeLayout = index ? core::ExplodeLayout(*index) : core::ExplodeLayout();
    _explodeLayoutModel = index;
  }
  return *_explodeLayout;
}

bool ModelTab::cannotExplode() const {
  // Known once the layout was computed for the shown model: no part moves.
  return _explodeLayout && _scene->model() && _explodeLayoutModel.lock() == _scene->model() &&
         !_explodeLayout->canExplode();
}

void ModelTab::resetExplodeLayout() {
  _explodeLayout.reset();
  _explodeLayoutModel.reset();
}

void ModelTab::applyExplode(double factor) {
  std::vector<gp_Vec> offsets;
  if (_exploded) {
    offsets = explodeLayout().offsets(factor);
  }
  _scene->setPartOffsets(offsets);
  _pmiScene->setPartOffsets(offsets);
  _markupScene->setPartOffsets(std::move(offsets));
  _declutterTimer->start(); // the labels moved
  _viewport->invalidateScene();
}

} // namespace sc::app
