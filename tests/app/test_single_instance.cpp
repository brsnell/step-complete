// SingleInstance (docs/designs/single-instance.md): one running copy, later launches forward.
// Each launch that forwards blocks until answered, so it runs on its own thread while the
// running copy's event loop runs here. No display needed.

#include "app/SingleInstance.h"

#include <QAtomicInt>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLockFile>
#include <QMutex>
#include <QMutexLocker>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTest>
#include <QThread>
#include <QUuid>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>

#include <future>
#include <memory>
#include <vector>

#ifndef Q_OS_WIN
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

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

  // A failed check returns early: stop the thread here, since destroying a running QThread
  // aborts the whole test run before its output is written.
  ~LaunchThread() override {
    do {
      quit();
    } while (!wait(50));
  }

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

  // Value: protects=body validation in readMessage; fails_when=a valid header with a non-array or unparsable
  // body is accepted, or a bad client stops the running copy serving; why_new=malformedMessageIsDropped only
  // covers a wrong header; seam=none; no_claim=does not cover oversize bodies
  void invalidBodyIsDroppedAndServingContinues() {
    const QString name = uniqueName();
    SingleInstance running(name);
    QCOMPARE(running.start({}), Role::Primary);
    QSignalSpy received(&running, &SingleInstance::filesReceived);

    for (const QByteArray& body :
         {QByteArray("{\"path\":\"/x.step\"}"), QByteArray("[\"/x.step\""), QByteArray("\"/x.step\"")}) {
      QLocalSocket socket;
      socket.connectToServer(name);
      QVERIFY(socket.waitForConnected(2000));
      socket.write(QByteArray(SingleInstance::HeaderLine) + '\n' + body + '\n');
      socket.flush();
      QTRY_COMPARE(socket.state(), QLocalSocket::UnconnectedState);
      QVERIFY(!socket.readAll().contains(SingleInstance::ReplyLine));
    }
    QCOMPARE(received.count(), 0);

    // The running copy still serves a proper launch afterwards.
    const QString path = QDir::temp().filePath(QStringLiteral("after.step"));
    std::future<Role> next = startOnThread(name, {path});
    QTRY_VERIFY(isReady(next));
    QCOMPARE(next.get(), Role::Forwarded);
    QCOMPARE(received.count(), 1);
    QCOMPARE(received.at(0).at(0).toStringList(), QStringList{path});
  }

  // Value: protects=MaxMessageBytes guard in readMessage; fails_when=the size check is removed or raised, so
  // a >1 MiB message holds the connection open and buffers without bound; why_new=no test sends an oversize
  // message; seam=none; no_claim=does not measure memory use
  void oversizeMessageIsDropped() {
    const QString name = uniqueName();
    SingleInstance running(name);
    QCOMPARE(running.start({}), Role::Primary);
    QSignalSpy received(&running, &SingleInstance::filesReceived);

    QLocalSocket socket;
    socket.connectToServer(name);
    QVERIFY(socket.waitForConnected(2000));
    const QByteArray huge(2 * 1024 * 1024, 'a');
    socket.write(QByteArray(SingleInstance::HeaderLine) + "\n[\"/" + huge + "\"]\n");
    socket.flush();
    QTRY_COMPARE_WITH_TIMEOUT(socket.state(), QLocalSocket::UnconnectedState, 20000);
    QCOMPARE(received.count(), 0);
  }

  // Value: protects=readMessage waiting for both lines across readyRead calls; fails_when=the message is
  // parsed as soon as the header line arrives, or a partial body is rejected; why_new=all other tests send
  // the message in one write; seam=none; no_claim=does not cover a header split mid-line
  void messageSplitAcrossWritesIsStillRead() {
    const QString name = uniqueName();
    SingleInstance running(name);
    QCOMPARE(running.start({}), Role::Primary);
    QSignalSpy received(&running, &SingleInstance::filesReceived);

    QLocalSocket socket;
    socket.connectToServer(name);
    QVERIFY(socket.waitForConnected(2000));
    socket.write(QByteArray(SingleInstance::HeaderLine) + "\n[\"/split/a");
    // Not waitForBytesWritten(): on Windows the write can finish at once and it then returns false.
    socket.flush();
    QTRY_COMPARE(socket.bytesToWrite(), qint64(0));
    QTest::qWait(200); // the running copy sees the first part on its own
    QCOMPARE(received.count(), 0);
    QCOMPARE(socket.state(), QLocalSocket::ConnectedState);

    socket.write(".step\"]\n");
    socket.flush();
    QTRY_COMPARE(received.count(), 1);
    QCOMPARE(received.at(0).at(0).toStringList(), QStringList{QStringLiteral("/split/a.step")});
    QTRY_VERIFY(socket.bytesAvailable() > 0);
    QCOMPARE(socket.readAll().trimmed(), QByteArray(SingleInstance::ReplyLine));
  }

  // Value: protects=entry filtering in readMessage; fails_when=non-string, null or empty entries reach
  // filesReceived (opening "" or "3"), or one bad entry drops the whole message; why_new=no test sends mixed
  // entries; seam=none; no_claim=does not check path existence
  void nonStringAndEmptyEntriesAreSkipped() {
    const QString name = uniqueName();
    SingleInstance running(name);
    QCOMPARE(running.start({}), Role::Primary);
    QSignalSpy received(&running, &SingleInstance::filesReceived);

    QLocalSocket socket;
    socket.connectToServer(name);
    QVERIFY(socket.waitForConnected(2000));
    socket.write(QByteArray(SingleInstance::HeaderLine) +
                 "\n[\"/a.step\",3,\"\",null,true,[\"/n.step\"],{},\"/b.step\"]\n");
    socket.flush();
    QTRY_COMPARE(received.count(), 1);
    QCOMPARE(received.at(0).at(0).toStringList(),
             (QStringList{QStringLiteral("/a.step"), QStringLiteral("/b.step")}));
    QTRY_VERIFY(socket.bytesAvailable() > 0);
    QCOMPARE(socket.readAll().trimmed(), QByteArray(SingleInstance::ReplyLine));
  }

  // Value: protects=the reply check in forward; fails_when=any reply (not just OK) counts as delivered, so
  // the launch exits and the files are lost; why_new=only a silent server is tested; seam=none; no_claim=does
  // not cover a reply without a newline
  void wrongReplyLeavesLaunchAlone() {
    const QString name = uniqueName();
    QLocalServer impostor;
    QVERIFY(impostor.listen(name));
    connect(&impostor, &QLocalServer::newConnection, &impostor, [&impostor] {
      while (QLocalSocket* socket = impostor.nextPendingConnection()) {
        socket->write("BUSY\n");
        socket->flush();
      }
    });

    std::future<Role> launch = startOnThread(name, {QStringLiteral("a.step")}, 2000);
    QTRY_VERIFY_WITH_TIMEOUT(isReady(launch), 20000);
    QCOMPARE(launch.get(), Role::Alone);
  }

#ifndef Q_OS_WIN
  void staleSocketFileIsRecovered() {
    // A copy that crashed leaves its socket file behind; nothing answers on it. Make a real one
    // (bound, then closed without removing the file): connecting to a plain file instead fails
    // differently on some macOS versions, which no crashed copy would leave.
    const QString name = uniqueName();
    const QByteArray socketPath = QFile::encodeName(QDir(QDir::tempPath()).filePath(name));
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    QVERIFY(static_cast<size_t>(socketPath.size()) < sizeof(address.sun_path));
    std::memcpy(address.sun_path, socketPath.constData(), static_cast<size_t>(socketPath.size()));
    const int socketFd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    QVERIFY(socketFd >= 0);
    QCOMPARE(::bind(socketFd, reinterpret_cast<const sockaddr*>(&address), sizeof(address)), 0);
    ::close(socketFd);
    QVERIFY(QFileInfo::exists(QFile::decodeName(socketPath)));

    SingleInstance running(name);
    QCOMPARE(running.start({}), Role::Primary);
  }
#endif

  // Value: protects=a launch never listens without the claim lock; fails_when=the lock-timeout
  // branch claims anyway or waits forever; why_new=branch had no test; seam=setLockTimeoutMs;
  // no_claim=lock held by this process, not a crashed one
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
  // Value: protects=the socket and lock are not in the shared /tmp where another user could claim
  // them; fails_when=defaultServerName returns a bare name; why_new=security fix; seam=none;
  // no_claim=only the runtime folder this test sees (XDG_RUNTIME_DIR or Qt's fallback)
  void defaultNameIsInPrivateRuntimeFolder() {
    const QString name = SingleInstance::defaultServerName();
    const QString runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    QVERIFY(!runtime.isEmpty());
    QCOMPARE(QFileInfo(name).absolutePath(), QDir(runtime).absolutePath());
    const QFile::Permissions others = QFile::ReadGroup | QFile::WriteGroup | QFile::ExeGroup |
                                      QFile::ReadOther | QFile::WriteOther | QFile::ExeOther;
    QCOMPARE(QFileInfo(runtime).permissions() & others, QFile::Permissions());
  }
#endif

  // Value: protects=no fallback to the shared /tmp; fails_when=an empty name listens or forwards;
  // why_new=review pass 2 fix; seam=none; no_claim=the RuntimeLocation-empty case itself
  void emptyNameRunsAlone() {
    SingleInstance launch{QString()};
    QCOMPARE(launch.start({QStringLiteral("a.step")}), Role::Alone);
  }

  void heldLockLeavesLaunchAloneAfterTimeout() {
    const QString name = uniqueName();
    QLockFile held(QDir(QDir::tempPath()).filePath(name + QStringLiteral(".lock")));
    QVERIFY(held.tryLock(0));

    SingleInstance launch(name);
    launch.setLockTimeoutMs(200);
    QElapsedTimer elapsed;
    elapsed.start();
    QCOMPARE(launch.start({QStringLiteral("a.step")}, 300), Role::Alone);
    QVERIFY(elapsed.elapsed() < 5000);
    // It did not listen: the name is still free for whoever holds the lock.
    QLocalSocket probe;
    probe.connectToServer(name);
    QVERIFY(!probe.waitForConnected(200));
  }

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
  // Unbuffered, so a run that ends abnormally still shows how far it got (piped output is
  // otherwise held in a buffer that an abort throws away).
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  std::setvbuf(stderr, nullptr, _IONBF, 0);
  // Windows CI ends this run with a failure and no output at all: mark where it gets to.
  std::fputs("sc_single_instance_tests: main started\n", stderr);
  std::set_terminate([] {
    std::fputs("sc_single_instance_tests: std::terminate called\n", stderr);
    std::abort();
  });
  QCoreApplication app(argc, argv);
  SingleInstanceTest test;
  // Qt Test's report on stdout never reaches the Windows CI log; stderr does. Write the report
  // to a file as well and copy it to stderr.
  const QString reportPath = QDir::temp().filePath(
      QStringLiteral("sc_single_instance_tests-%1.txt").arg(QCoreApplication::applicationPid()));
  QStringList arguments = QCoreApplication::arguments();
  arguments << QStringLiteral("-o") << QStringLiteral("-,txt") << QStringLiteral("-o")
            << reportPath + QStringLiteral(",txt");
  const int failures = QTest::qExec(&test, arguments);
  QFile report(reportPath);
  if (report.open(QIODevice::ReadOnly)) {
    std::fputs(report.readAll().constData(), stderr);
    report.close();
    report.remove();
  }
  std::fprintf(stderr, "sc_single_instance_tests: finished, %d failed\n", failures);
  return failures;
}

#include "test_single_instance.moc"
