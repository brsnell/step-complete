#include "app/CameraLink.h"

#include "render/OcctViewport.h"

namespace sc::app {

CameraLink::CameraLink(QObject* parent) : QObject(parent) {}

void CameraLink::link(render::OcctViewport* leader, render::OcctViewport* follower) {
  unlink();
  if (leader == nullptr || follower == nullptr || leader == follower) {
    return;
  }
  _first = leader;
  _second = follower;
  _firstMoved = connect(leader, &render::OcctViewport::cameraChanged, this, [this] { follow(_first); });
  _secondMoved = connect(follower, &render::OcctViewport::cameraChanged, this, [this] { follow(_second); });
  follow(leader);
}

void CameraLink::unlink() {
  disconnect(_firstMoved);
  disconnect(_secondMoved);
  _first = nullptr;
  _second = nullptr;
}

void CameraLink::resync(render::OcctViewport* view) {
  if (render::OcctViewport* other = otherThan(view)) {
    view->followCamera(other->cameraState());
  }
}

void CameraLink::follow(render::OcctViewport* source) {
  if (render::OcctViewport* other = otherThan(source)) {
    other->followCamera(source->cameraState());
  }
}

render::OcctViewport* CameraLink::otherThan(const render::OcctViewport* view) const {
  if (!isLinked() || view == nullptr) {
    return nullptr;
  }
  if (view == _first) {
    return _second;
  }
  return view == _second ? _first.data() : nullptr;
}

} // namespace sc::app
