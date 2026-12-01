#include "app/SaveJob.h"

#include "app/CrashHandler.h"

#include <QThread>

#include <cmath>
#include <string_view>

namespace sc::app {

SaveJob::SaveJob(std::shared_ptr<const core::AssemblyIndex> snapshot, QString path, core::LengthUnit unit,
                 QObject* parent)
    : QObject(parent), _snapshot(std::move(snapshot)), _path(std::move(path)), _unit(unit) {}

SaveJob::~SaveJob() {
  if (_thread != nullptr) {
    _thread->wait();
  }
}

void SaveJob::start() {
  const std::string utf8Path = _path.toStdString();
  _thread = QThread::create([this, utf8Path] {
    prepareCrashHandlerThread(); // docs/designs/crash-reporting.md
    const auto onProgress = [this](double fraction, std::string_view stage) {
      const int percent = static_cast<int>(std::lround(fraction * 100.0));
      const QString text = QString::fromUtf8(stage.data(), static_cast<qsizetype>(stage.size()));
      QMetaObject::invokeMethod(
          this, [this, percent, text] { Q_EMIT progress(percent, text); }, Qt::QueuedConnection);
    };
    auto result =
        std::make_shared<core::SaveResult>(core::saveAssembly(*_snapshot, utf8Path, _unit, onProgress));
    QMetaObject::invokeMethod(
        this,
        [this, result] {
          _result = std::move(*result);
          Q_EMIT finished();
        },
        Qt::QueuedConnection);
  });
  _thread->setObjectName(QStringLiteral("Assembly save"));
  connect(_thread, &QThread::finished, _thread, &QObject::deleteLater);
  connect(_thread, &QObject::destroyed, this, [this] { _thread = nullptr; });
  _thread->start();
}

} // namespace sc::app
