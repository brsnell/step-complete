// SingleInstance (docs/designs/single-instance.md): one running copy, later launches forward.
// Each launch that forwards blocks until answered, so it runs on its own thread while the
// running copy's event loop runs here. No display needed.

#include "app/SingleInstance.h"

#include <QAtomicInt>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMutex>
#include <QMutexLocker>
#include <QSignalSpy>
#include <QTest>
#include <QThread>
#include <QUuid>
#include <algorithm>

#include <future>
#include <memory>
#include <vector>

using sc::app::SingleInstance;
using Role = SingleInstance::Role;

namespace {

QString uniqueName() {
  return QStringLiteral("StepCompleteTest-") + QUuid::createUuid().toString(QUuid::Id128).left(12);
}

// Runs a forwarding launch on another thread; the caller keeps the event loop running.
std::future<Role> startOnThread(const QString& serverName, const QStringList& paths, int timeoutMs = 5000) {
  return std::async(std::launch::async, [serverName, paths, timeoutMs] {
    SingleInstance launch(serverName);
    return launch.start(paths, timeoutMs);
  });
}

bool isReady(const std::future<Role>& future) {
  return future.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}

// A launch on its own thread that, if it becomes the running copy, serves until quit().
class LaunchThread : public QThread {
public:
  LaunchThread(QString serverName, QStringList paths, QAtomicInt* received, QMutex* mutex,
               QStringList* receivedPaths)
      : _serverName(std::move(serverName)), _paths(std::move(paths)), _received(received), _mutex(mutex),
        _receivedPaths(receivedPaths) {}

  Role launchRole() const { return static_cast<Role>(_role.loadAcquire()); }
  bool hasStarted() const { return _started.loadAcquire() != 0; }

protected:
  void run() override {
    SingleInstance launch(_serverName);
    QObject::connect(&launch, &SingleInstance::filesReceived, [this](const QStringList& paths) {
      const QMutexLocker locker(_mutex);
      *_receivedPaths += paths;
      _received->fetchAndAddOrdered(1);
    });
    const Role role = launch.start(_paths, 5000);
    _role.storeRelease(static_cast<int>(role));
    _started.storeRelease(1);
    if (role == Role::Primary) {
      exec();
    }
  }

private:
  QString _serverName;
  QStringList _paths;
  QAtomicInt* _received;
  QMutex* _mutex;
  QStringList* _receivedPaths;
  QAtomicInt _role{static_cast<int>(Role::Alone)};
  QAtomicInt _started{0};
};

} // namespace

class SingleInstanceTest : public QObject {
  Q_OBJECT

private Q_SLOTS:
  void firstListensSecondForwards() {
    const QString name = uniqueName();
    SingleInstance running(name);
    QCOMPARE(running.start({}), Role::Primary);
    QSignalSpy received(&running, &SingleInstance::filesReceived);

    const QString path = QDir::temp().filePath(QStringLiteral("part.step"));
    std::future<Role> second = startOnThread(name, {path});
    QTRY_VERIFY(isReady(second));
    QCOMPARE(second.get(), Role::Forwarded);
    QCOMPARE(received.count(), 1);
    QCOMPARE(received.at(0).at(0).toStringList(), QStringList{path});
  }

  void pathsArriveIntactAndAbsolute() {
    const QString name = uniqueName();
    SingleInstance running(name);
    QCOMPARE(running.start({}), Role::Primary);
    QSignalSpy received(&running, &SingleInstance::filesReceived);

    const QString spaced = QDir::temp().filePath(QStringLiteral("Bau teil ü 中.stp"));
    std::future<Role> second = startOnThread(name, {spaced, QStringLiteral("relative.step")});
    QTRY_VERIFY(isReady(second));
    QCOMPARE(second.get(), Role::Forwarded);
    QCOMPARE(received.count(), 1);
    const QStringList paths = received.at(0).at(0).toStringList();
    QCOMPARE(paths.size(), 2);
    QCOMPARE(paths.at(0), spaced);
    // Resolved against the forwarding launch's working directory, which here is ours.
    QCOMPARE(paths.at(1), QDir::current().absoluteFilePath(QStringLiteral("relative.step")));
  }

  void launchWithoutFilesForwardsEmptyList() {
    const QString name = uniqueName();
    SingleInstance running(name);
    QCOMPARE(running.start({}), Role::Primary);
    QSignalSpy received(&running, &SingleInstance::filesReceived);

    std::future<Role> second = startOnThread(name, {});
    QTRY_VERIFY(isReady(second));
    QCOMPARE(second.get(), Role::Forwarded);
    QCOMPARE(received.count(), 1);
    QVERIFY(received.at(0).at(0).toStringList().isEmpty());
  }

  void runningCopyThatDoesNotAnswerLeavesLaunchAlone() {
    const QString name = uniqueName();
    QLocalServer silent;
    QVERIFY(silent.listen(name));
    // This thread never returns to the event loop while start() waits: no answer comes.
    SingleInstance launch(name);
    QCOMPARE(launch.start({QStringLiteral("a.step")}, 300), Role::Alone);
  }

  void malformedMessageIsDropped() {
    const QString name = uniqueName();
    SingleInstance running(name);
    QCOMPARE(running.start({}), Role::Primary);
    QSignalSpy received(&running, &SingleInstance::filesReceived);

    QLocalSocket socket;
    socket.connectToServer(name);
    QVERIFY(socket.waitForConnected(2000));
    socket.write("SOMETHING ELSE\n[\"/x.step\"]\n");
    socket.flush();
    QTRY_COMPARE(socket.state(), QLocalSocket::UnconnectedState);
    QCOMPARE(received.count(), 0);
  }

#ifndef Q_OS_WIN
  void staleSocketFileIsRecovered() {
    // A copy that crashed leaves its socket file behind; nothing answers on it.
    const QString name = uniqueName();
    const QString socketPath = QDir(QDir::tempPath()).filePath(name);
    QFile stale(socketPath);
    QVERIFY(stale.open(QIODevice::WriteOnly));
    stale.close();

    SingleInstance running(name);
    QCOMPARE(running.start({}), Role::Primary);
  }
#endif

  void simultaneousLaunchesEndWithOneRunningCopy() {
    const QString name = uniqueName();
    constexpr int Launches = 8;
    QAtomicInt received{0};
    QMutex mutex;
    QStringList receivedPaths;
    std::vector<std::unique_ptr<LaunchThread>> threads;
    for (int i = 0; i < Launches; ++i) {
      const QString path = QDir::temp().filePath(QStringLiteral("model-%1.step").arg(i));
      threads.push_back(
          std::make_unique<LaunchThread>(name, QStringList{path}, &received, &mutex, &receivedPaths));
    }
    for (auto& thread : threads) {
      thread->start();
    }
    QTRY_VERIFY_WITH_TIMEOUT(
        std::all_of(threads.begin(), threads.end(), [](const auto& thread) { return thread->hasStarted(); }),
        20000);
    int primaries = 0;
    int forwarded = 0;
    for (const auto& thread : threads) {
      primaries += thread->launchRole() == Role::Primary ? 1 : 0;
      forwarded += thread->launchRole() == Role::Forwarded ? 1 : 0;
    }
    QCOMPARE(primaries, 1);
    QCOMPARE(forwarded, Launches - 1);
    QTRY_COMPARE(received.loadAcquire(), Launches - 1);
    {
      const QMutexLocker locker(&mutex);
      QCOMPARE(receivedPaths.size(), Launches - 1);
    }
    for (auto& thread : threads) {
      thread->quit();
      QVERIFY(thread->wait(5000));
    }
  }
};

int main(int argc, char** argv) {
  QCoreApplication app(argc, argv);
  SingleInstanceTest test;
  return QTest::qExec(&test, argc, argv);
}

#include "test_single_instance.moc"
