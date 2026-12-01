#pragma once

#include <QString>
#include <QWidget>

#include <vector>

class QFrame;
class QLabel;
class QPoint;
class QStackedWidget;
class QTabWidget;

namespace sc::app {

class ModelTab;

// One pane of the 3D area: a tab bar with one open file per tab
// (docs/designs/side-by-side-views.md). The window splits the area into at most two panes; the
// docks follow the active one. The pane reports what happens on its tab bar and leaves acting
// on it to the window.
class TabPane : public QWidget {
  Q_OBJECT

public:
  // 'tabsObjectName' names the tab widget (tests look it up: "modelTabs").
  explicit TabPane(const QString& tabsObjectName, QWidget* parent = nullptr);

  QTabWidget* tabs() const { return _tabs; }
  int count() const;
  ModelTab* tabAt(int index) const; // null outside [0, count)
  int indexOf(ModelTab* tab) const; // -1 if the tab is not in this pane
  bool contains(ModelTab* tab) const { return indexOf(tab) >= 0; }
  ModelTab* currentTab() const; // null while the pane is empty
  std::vector<ModelTab*> modelTabs() const;

  // Adds the file's tab at the end, titled with the file name, the full path as tooltip. Does not
  // make it current.
  void addTab(ModelTab* tab, const QString& title, const QString& toolTip);
  void setTabTitle(ModelTab* tab, const QString& title, const QString& toolTip);
  // Makes 'tab' current without emitting currentChanged.
  void setCurrentTab(ModelTab* tab);
  // Takes the tab out of the pane without emitting currentChanged; the caller owns it then.
  void removeTab(ModelTab* tab);
  // The tab that takes over when 'tab' closes: the one to its right, else the one to its left.
  ModelTab* neighborOf(ModelTab* tab) const;
  // The tab 'step' places from the current one, wrapping around; null with fewer than two tabs.
  ModelTab* tabAfterCurrent(int step) const;

  // The accent line along the top that marks the active pane while the area is split.
  void setActive(bool active);
  bool isActive() const { return _active; }

Q_SIGNALS:
  void activated(sc::app::TabPane* pane);      // a press on its tab bar or its empty page
  void currentChanged(sc::app::ModelTab* tab); // the user chose another tab (null: empty)
  void closeRequested(sc::app::ModelTab* tab); // the tab's × or a middle click
  void menuRequested(sc::app::ModelTab* tab, const QPoint& globalPos); // a right click on a tab

protected:
  bool eventFilter(QObject* watched, QEvent* event) override;

private:
  void updatePage(); // the tabs, or the hint while the pane is empty

  QFrame* _accent = nullptr;
  QStackedWidget* _pages = nullptr;
  QTabWidget* _tabs = nullptr;
  QLabel* _emptyHint = nullptr;
  bool _active = false;
};

} // namespace sc::app
