#pragma once

#include <QWidget>

#include <array>

#include <gp_Dir.hxx>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QGridLayout;
class QPushButton;
class QSlider;

namespace sc::render {
class SectionTool;
}

namespace sc::app {

class SectionModel;

// Controls for the section view: three plane rows (enable, Pick Face, axis or a custom normal,
// offset, flip, cap, hatch), "Show handles" and "Reset". Talks to a render::SectionTool and
// follows it when the tool changes (e.g. dragging a plane handle in 3D).
class SectionPanel : public QWidget {
  Q_OBJECT

public:
  static constexpr int SliderSteps = 1000;

  // The model is not owned and must outlive the panel.
  explicit SectionPanel(SectionModel* model, QWidget* parent = nullptr);
  // Convenience: wraps the tool in a SectionToolModel owned by the panel.
  explicit SectionPanel(render::SectionTool* tool, QWidget* parent = nullptr);

  // Re-reads every plane from the tool (call after loading a model: offset ranges change).
  void refresh();

  // Follows another model's section planes (docs/designs/multiple-files.md): the panel now
  // shows and edits 'model' (not owned, must outlive the panel or the next setModel), or the
  // tool, wrapped in a SectionToolModel the panel owns. Re-reads everything; emits nothing.
  void setModel(SectionModel* model);
  void setTool(render::SectionTool* tool);
  SectionModel* model() const { return _model; }

Q_SIGNALS:
  // The user changed something; the view needs a redraw. Not emitted for tool-driven updates.
  void sectionChanged();

private:
  struct Row {
    QCheckBox* enable = nullptr;
    QPushButton* pick = nullptr; // beside the enable box: usable while the plane is off
    QComboBox* axis = nullptr;
    QWidget* custom = nullptr; // the X, Y, Z fields of a custom normal
    std::array<QDoubleSpinBox*, 3> normal{};
    bool customChosen = false; // "Custom" chosen for an axis-aligned normal: keep the fields shown
    QSlider* slider = nullptr;
    QDoubleSpinBox* offset = nullptr;
    QPushButton* flip = nullptr;
    QCheckBox* cap = nullptr;
    QCheckBox* hatch = nullptr;
    QWidget* controls = nullptr; // everything except the enable box
  };

  void buildRow(int index, QGridLayout* layout);
  void refreshRow(int index);
  void onToolChanged(int index);
  void setOffset(int index, double offset);
  void onAxisChosen(int index);
  void onNormalEdited(int index);
  void onPickClicked(int index);
  void refreshPickButtons();
  // Sets a new direction and pulls the offset into the range along it.
  void setNormal(int index, const gp_Dir& normal);
  void onFlip(int index);
  void onReset();
  // Writes a modified copy of the plane to the tool, updates the row and announces the change.
  template <typename Fn>
  void edit(int index, Fn&& change);

  void connectModel();

  SectionModel* _model;
  SectionModel* _ownedModel = nullptr; // the adapter setTool made, if any
  std::array<Row, 3> _rows;
  QCheckBox* _handles = nullptr;
  bool _busy = false; // our own writes / widget updates: ignore echoes
};

} // namespace sc::app
