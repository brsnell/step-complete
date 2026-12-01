#pragma once

#include <QMetaObject>
#include <QObject>
#include <QPointer>

namespace sc::render {
class OcctViewport;
} // namespace sc::render

namespace sc::app {

// Keeps the cameras of two views the same: orientation, position and zoom
// (docs/designs/side-by-side-views.md, decision 6). A camera change in either view is applied to
// the other; the other's view then skips small parts until it stops moving, as its own orbiting
// does.
class CameraLink : public QObject {
  Q_OBJECT

public:
  explicit CameraLink(QObject* parent = nullptr);

  // Links the two views; 'follower' takes the leader's camera now. A view closed while linked
  // drops out of the link.
  void link(render::OcctViewport* leader, render::OcctViewport* follower);
  void unlink();
  bool isLinked() const { return _first != nullptr && _second != nullptr; }
  bool contains(const render::OcctViewport* view) const {
    return view != nullptr && (view == _first || view == _second);
  }
  // Puts the other view's camera on 'view' again, after something moved it that must not lead
  // (a newly opened file's first fit).
  void resync(render::OcctViewport* view);

private:
  void follow(render::OcctViewport* source); // the other view takes the source's camera
  render::OcctViewport* otherThan(const render::OcctViewport* view) const;

  QPointer<render::OcctViewport> _first;
  QPointer<render::OcctViewport> _second;
  QMetaObject::Connection _firstMoved;
  QMetaObject::Connection _secondMoved;
};

} // namespace sc::app
