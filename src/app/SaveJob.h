#pragma once

#include "core/AssemblyEditor.h"
#include "core/AssemblyIndex.h"
#include "core/Units.h"

#include <QObject>
#include <QString>

#include <memory>

class QThread;

namespace sc::app {

// Writes an assembly's snapshot as STEP on a worker thread (File > Save,
// docs/designs/assembly-editor.md, decision 11). The snapshot never changes, so the assembly can be
// edited meanwhile; the job holds it until the save ends. Signals are delivered on the thread that
// owns the job (the UI thread).
class SaveJob : public QObject {
  Q_OBJECT

public:
  SaveJob(std::shared_ptr<const core::AssemblyIndex> snapshot, QString path, core::LengthUnit unit,
          QObject* parent = nullptr);
  ~SaveJob() override; // waits for the worker: OCCT's writer cannot be stopped midway

  void start();

  const QString& path() const { return _path; }
  core::LengthUnit unit() const { return _unit; }
  const std::shared_ptr<const core::AssemblyIndex>& snapshot() const { return _snapshot; }
  const core::SaveResult& result() const { return _result; }

Q_SIGNALS:
  void progress(int percent, const QString& stage);
  void finished();

private:
  std::shared_ptr<const core::AssemblyIndex> _snapshot;
  QString _path;
  core::LengthUnit _unit;
  QThread* _thread = nullptr;
  core::SaveResult _result;
};

} // namespace sc::app
