#include "app/TabPane.h"

#include "app/ModelTab.h"

#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QMouseEvent>
#include <QSignalBlocker>
#include <QTabBar>
#include <QTabWidget>
#include <QVBoxLayout>

namespace sc::app {

TabPane::TabPane(const QString& tabsObjectName, QWidget* parent) : QWidget(parent) {
  _tabs = new QTabWidget(this);
  _tabs->setObjectName(tabsObjectName);
  _tabs->setDocumentMode(true);
  _tabs->setTabsClosable(true);
  _tabs->setMovable(true);
  _tabs->setElideMode(Qt::ElideMiddle);
  _tabs->tabBar()->setUsesScrollButtons(true);
  _tabs->tabBar()->installEventFilter(this); // middle-click closes a tab
  _tabs->tabBar()->setContextMenuPolicy(Qt::CustomContextMenu);

  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);
  layout->addWidget(_tabs);

  connect(_tabs->tabBar(), &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
    if (ModelTab* tab = tabAt(_tabs->tabBar()->tabAt(pos))) {
      Q_EMIT menuRequested(tab, _tabs->tabBar()->mapToGlobal(pos));
    }
  });
  connect(_tabs, &QTabWidget::currentChanged, this,
          [this](int index) { Q_EMIT currentChanged(tabAt(index)); });
  connect(_tabs, &QTabWidget::tabCloseRequested, this, [this](int index) {
    if (ModelTab* tab = tabAt(index)) {
      Q_EMIT closeRequested(tab);
    }
  });
}

int TabPane::count() const {
  return _tabs->count();
}

ModelTab* TabPane::tabAt(int index) const {
  return qobject_cast<ModelTab*>(_tabs->widget(index));
}

int TabPane::indexOf(ModelTab* tab) const {
  return tab != nullptr ? _tabs->indexOf(tab) : -1;
}

ModelTab* TabPane::currentTab() const {
  return qobject_cast<ModelTab*>(_tabs->currentWidget());
}

std::vector<ModelTab*> TabPane::modelTabs() const {
  std::vector<ModelTab*> tabs;
  tabs.reserve(static_cast<size_t>(_tabs->count()));
  for (int i = 0; i < _tabs->count(); ++i) {
    tabs.push_back(tabAt(i));
  }
  return tabs;
}

void TabPane::addTab(ModelTab* tab, const QString& path) {
  const QSignalBlocker blocker(_tabs); // the first tab would become current
  const int index = _tabs->addTab(tab, QFileInfo(path).fileName());
  _tabs->setTabToolTip(index, QDir::toNativeSeparators(path));
}

void TabPane::setCurrentTab(ModelTab* tab) {
  if (contains(tab) && _tabs->currentWidget() != tab) {
    const QSignalBlocker blocker(_tabs);
    _tabs->setCurrentWidget(tab);
  }
}

void TabPane::removeTab(ModelTab* tab) {
  const int index = indexOf(tab);
  if (index >= 0) {
    const QSignalBlocker blocker(_tabs);
    _tabs->removeTab(index);
  }
}

ModelTab* TabPane::neighborOf(ModelTab* tab) const {
  const int index = indexOf(tab);
  if (index < 0) {
    return nullptr;
  }
  if (index + 1 < count()) {
    return tabAt(index + 1);
  }
  return index > 0 ? tabAt(index - 1) : nullptr;
}

ModelTab* TabPane::tabAfterCurrent(int step) const {
  const int tabCount = count();
  if (tabCount < 2) {
    return nullptr;
  }
  return tabAt(((_tabs->currentIndex() + step) % tabCount + tabCount) % tabCount);
}

bool TabPane::eventFilter(QObject* watched, QEvent* event) {
  // A middle click on a tab closes it, as in browsers.
  if (watched == _tabs->tabBar() && event->type() == QEvent::MouseButtonRelease) {
    const auto* mouse = static_cast<QMouseEvent*>(event);
    if (mouse->button() == Qt::MiddleButton) {
      if (ModelTab* tab = tabAt(_tabs->tabBar()->tabAt(mouse->position().toPoint()))) {
        Q_EMIT closeRequested(tab);
        return true;
      }
    }
  }
  return QWidget::eventFilter(watched, event);
}

} // namespace sc::app
