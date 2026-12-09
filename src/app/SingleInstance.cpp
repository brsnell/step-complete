#include "app/SingleInstance.h"

#include <QByteArray>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonValue>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLockFile>
#include <QThread>

#include <optional>
#include <utility>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace sc::app {

namespace {

// A message larger than this is not from STEP Complete: drop it.
constexpr qsizetype MaxMessageBytes = 1024 * 1024;
// How long a launch waits for another launch that is claiming the name at the same moment.
constexpr int LockTimeoutMs = 10000;
constexpr int LockPollMs = 20;

QByteArray encodeMessage(const QStringList& paths) {
  QJsonArray array;
  for (const QString& path : paths) {
    array.append(path);
  }
  QByteArray message(SingleInstance::HeaderLine);
  message += '\n';
  message += QJsonDocument(array).toJson(QJsonDocument::Compact);
  message += '\n';
  return message;
}

// What a forward attempt makes of this launch; nothing if no copy is running.
std::optional<SingleInstance::Role> toRole(SingleInstance::ForwardResult result) {
  switch (result) {
  case SingleInstance::ForwardResult::Delivered:
    return SingleInstance::Role::Forwarded;
  case SingleInstance::ForwardResult::NoAnswer:
    return SingleInstance::Role::Alone; // a frozen running copy: open the files here, without listening
  case SingleInstance::ForwardResult::NoServer:
    break;
  }
  return std::nullopt;
}

} // namespace

SingleInstance::SingleInstance(QString serverName, QObject* parent)
    : QObject(parent), _serverName(std::move(serverName)) {}

SingleInstance::~SingleInstance() = default;

QString SingleInstance::defaultServerName() {
  const QByteArray hash =
      QCryptographicHash::hash(QDir::homePath().toUtf8(), QCryptographicHash::Sha256).toHex().left(16);
  return QStringLiteral("StepComplete-") + QString::fromLatin1(hash);
}

SingleInstance::Role SingleInstance::start(const QStringList& paths, int timeoutMs) {
  QStringList absolute;
  absolute.reserve(paths.size());
  for (const QString& path : paths) {
    absolute.append(QFileInfo(path).absoluteFilePath());
  }

  // Usually a copy is running already: hand over without waiting for the lock.
  if (const std::optional<Role> handedOver = toRole(forward(absolute, timeoutMs))) {
    _role = *handedOver;
    return _role;
  }
  // None was. Serialise the claim: launches started together (an Explorer multi-selection)
  // otherwise all find no server and all listen. While another launch holds the lock, keep
  // trying to hand over: it is listening within milliseconds. (QLockFile's own waiting backs off
  // to seconds.)
  QLockFile lock(QDir(QDir::tempPath()).filePath(_serverName + QStringLiteral(".lock")));
  QElapsedTimer waited;
  waited.start();
  bool locked = false;
  while (!(locked = lock.tryLock(0)) && waited.elapsed() < LockTimeoutMs) {
    if (const std::optional<Role> handedOver = toRole(forward(absolute, timeoutMs))) {
      _role = *handedOver;
      return _role;
    }
    QThread::msleep(LockPollMs);
  }
  // Under the lock, look once more: another launch may have claimed the name and let go.
  if (const std::optional<Role> handedOver = toRole(forward(absolute, timeoutMs))) {
    _role = *handedOver;
    return _role;
  }
  // Without the lock another launch may be claiming right now: listening could take over a
  // socket it is about to use, so stay alone.
  _role = locked && listen() ? Role::Primary : Role::Alone;
  return _role;
}

SingleInstance::ForwardResult SingleInstance::forward(const QStringList& paths, int timeoutMs) const {
  QLocalSocket socket;
  socket.connectToServer(_serverName);
  if (!socket.waitForConnected(timeoutMs)) {
    return ForwardResult::NoServer;
  }
#ifdef Q_OS_WIN
  // Windows lets only the foreground process give the foreground away: let the running copy
  // bring its window forward.
  AllowSetForegroundWindow(ASFW_ANY);
#endif
  socket.write(encodeMessage(paths));
  if (!socket.waitForBytesWritten(timeoutMs)) {
    return ForwardResult::NoAnswer;
  }
  QByteArray reply;
  while (!reply.contains('\n')) {
    if (!socket.waitForReadyRead(timeoutMs)) {
      return ForwardResult::NoAnswer;
    }
    reply += socket.readAll();
  }
  return reply.trimmed() == ReplyLine ? ForwardResult::Delivered : ForwardResult::NoAnswer;
}

bool SingleInstance::listen() {
  auto* server = new QLocalServer(this);
  server->setSocketOptions(QLocalServer::UserAccessOption);
  bool ok = server->listen(_serverName);
  if (!ok && server->serverError() == QAbstractSocket::AddressInUseError) {
    // Under the lock, and no one answered: a socket file left by a copy that crashed.
    QLocalServer::removeServer(_serverName);
    ok = server->listen(_serverName);
  }
  if (!ok) {
    delete server;
    return false;
  }
  _server = server;
  connect(_server, &QLocalServer::newConnection, this, &SingleInstance::acceptConnection);
  return true;
}

void SingleInstance::acceptConnection() {
  while (QLocalSocket* socket = _server->nextPendingConnection()) {
    connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
    connect(socket, &QLocalSocket::readyRead, this, [this, socket] { readMessage(socket); });
    if (socket->bytesAvailable() > 0) {
      readMessage(socket);
    }
  }
}

void SingleInstance::readMessage(QLocalSocket* socket) {
  if (socket->bytesAvailable() > MaxMessageBytes) {
    socket->abort();
    return;
  }
  // Two lines: the header and the paths. Wait for both.
  const QByteArray pending = socket->peek(MaxMessageBytes);
  const qsizetype headerEnd = pending.indexOf('\n');
  if (headerEnd < 0 || pending.indexOf('\n', headerEnd + 1) < 0) {
    return;
  }
  const QByteArray header = socket->readLine().trimmed();
  const QByteArray body = socket->readLine().trimmed();
  if (header != HeaderLine) {
    socket->abort();
    return;
  }
  QJsonParseError error{};
  const QJsonDocument document = QJsonDocument::fromJson(body, &error);
  if (error.error != QJsonParseError::NoError || !document.isArray()) {
    socket->abort();
    return;
  }
  QStringList paths;
  for (const QJsonValue& value : document.array()) {
    if (value.isString() && !value.toString().isEmpty()) {
      paths.append(value.toString());
    }
  }
  socket->write(QByteArray(ReplyLine) + '\n');
  socket->flush();
  Q_EMIT filesReceived(paths);
}

} // namespace sc::app
