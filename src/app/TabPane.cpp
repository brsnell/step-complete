#include "app/TabPane.h"

#include "app/ModelTab.h"

#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QFrame>
#include <QKeySequence>
#include <QLabel>
#include <QMouseEvent>
#include <QSignalBlocker>
#include <QStackedWidget>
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

  // An empty pane (just after splitting with one file open) says how to fill it.
  _emptyHint = new QLabel(tr("Open a STEP file (%1) or drop one here")
                              .arg(QKeySequence(QKeySequence::Open).toString(QKeySequence::NativeText)),
                          this);
  _emptyHint->setObjectName(QStringLiteral("emptyPaneHint"));
  _emptyHint->setAlignment(Qt::AlignCenter);
  _emptyHint->setStyleSheet(QStringLiteral("color: #3c4450; font-size: 15px;"));
  _emptyHint->installEventFilter(this); // a press makes the pane active

  _pages = new QStackedWidget(this);
  _pages->addWidget(_tabs);
  _pages->addWidget(_emptyHint);

  _accent = new QFrame(this);
  _accent->setObjectName(QStringLiteral("activePaneAccent"));
  _accent->setFixedHeight(2);
  _accent->setAutoFillBackground(true);
  _accent->setBackgroundRole(QPalette::Highlight);
  _accent->hide();

  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);
  layout->addWidget(_accent);
  layout->addWidget(_pages);
  updatePage();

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

void TabPane::addTab(ModelTab* tab, const QString& title, const QString& toolTip) {
  const QSignalBlocker blocker(_tabs); // the first tab would become current
  const int index = _tabs->addTab(tab, title);
  _tabs->setTabToolTip(index, toolTip);
  updatePage();
}

void TabPane::setTabTitle(ModelTab* tab, const QString& title, const QString& toolTip) {
  const int index = indexOf(tab);
  if (index >= 0) {
    _tabs->setTabText(index, title);
    _tabs->setTabToolTip(index, toolTip);
  }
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
    // The tab widget leaves the widget a child of its page stack; the caller re-parents or
    // deletes it.
  }
  updatePage();
}

void TabPane::setActive(bool active) {
  _active = active;
  _accent->setVisible(active);
}

void TabPane::updatePage() {
  _pages->setCurrentWidget(_tabs->count() > 0 ? static_cast<QWidget*>(_tabs) : _emptyHint);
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
  if ((watched == _tabs->tabBar() || watched == _emptyHint) && event->type() == QEvent::MouseButtonPress) {
    Q_EMIT activated(this); // before the tab bar changes the current tab
  }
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
