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
#include <QStandardPaths>
#include <QThread>

#include <optional>
#include <utility>
#include <vector>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace sc::app {

namespace {

// A message larger than this is not from STEP Complete: drop it.
constexpr qsizetype MaxMessageBytes = 1024 * 1024;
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

#ifdef Q_OS_WIN
// The user a process (or this one, with GetCurrentProcess()) runs as; empty if unknown.
std::vector<BYTE> processUserSid(HANDLE process) {
  HANDLE token = nullptr;
  if (!OpenProcessToken(process, TOKEN_QUERY, &token)) {
    return {};
  }
  DWORD size = 0;
  GetTokenInformation(token, TokenUser, nullptr, 0, &size);
  std::vector<BYTE> buffer(size);
  std::vector<BYTE> sid;
  if (size > 0 && GetTokenInformation(token, TokenUser, buffer.data(), size, &size)) {
    const PSID userSid = reinterpret_cast<TOKEN_USER*>(buffer.data())->User.Sid;
    const DWORD length = GetLengthSid(userSid);
    sid.assign(static_cast<BYTE*>(userSid), static_cast<BYTE*>(userSid) + length);
  }
  CloseHandle(token);
  return sid;
}

// Pipe names are machine-wide: another user could serve ours first. Hand files only to a
// process that runs as this user.
bool servedBySameUser(const QLocalSocket& socket) {
  const auto pipe = reinterpret_cast<HANDLE>(socket.socketDescriptor());
  ULONG serverPid = 0;
  if (!GetNamedPipeServerProcessId(pipe, &serverPid)) {
    return false;
  }
  HANDLE server = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, serverPid);
  if (server == nullptr) {
    return false;
  }
  const std::vector<BYTE> serverSid = processUserSid(server);
  CloseHandle(server);
  const std::vector<BYTE> ownSid = processUserSid(GetCurrentProcess());
  return !ownSid.empty() && serverSid == ownSid;
}

// Connects like QLocalSocket::connectToServer(), except that the pipe's server may only
// identify this process, never act as it. Qt's own connect keeps Windows' default, which lets
// whoever serves the pipe (possibly another user's squatter) impersonate the client before
// servedBySameUser() has run. Returns nothing once connected.
std::optional<SingleInstance::ForwardResult> connectIdentifyOnly(const QString& serverName, int timeoutMs,
                                                                 QLocalSocket& socket) {
  const QString pipePrefix = QStringLiteral(R"(\\.\pipe\)");
  const QString pipePath = serverName.startsWith(pipePrefix) ? serverName : pipePrefix + serverName;
  const auto* widePath = reinterpret_cast<const wchar_t*>(pipePath.utf16());
  QElapsedTimer elapsed;
  elapsed.start();
  for (;;) {
    HANDLE pipe =
        CreateFileW(widePath, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                    FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
    if (pipe != INVALID_HANDLE_VALUE) {
      if (socket.setSocketDescriptor(reinterpret_cast<qintptr>(pipe))) {
        return std::nullopt; // the socket owns the handle now
      }
      CloseHandle(pipe);
      return SingleInstance::ForwardResult::NoAnswer;
    }
    const DWORD error = GetLastError();
    if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) {
      return SingleInstance::ForwardResult::NoServer;
    }
    // A busy pipe means a copy is running: wait for a free instance, within the timeout.
    const qint64 remainingMs = timeoutMs - elapsed.elapsed();
    if (error != ERROR_PIPE_BUSY || remainingMs <= 0) {
      return SingleInstance::ForwardResult::NoAnswer;
    }
    WaitNamedPipeW(widePath, static_cast<DWORD>(remainingMs));
  }
}
#endif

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
  const QString name = QStringLiteral("StepComplete-") + QString::fromLatin1(hash);
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
  // A bare name would put the socket (and the lock beside it) in /tmp, where another user could
  // claim it first. The runtime folder is the user's own (mode 0700; Qt returns nothing when it
  // is not). Without one, give no name: the launch runs alone rather than fall back to /tmp.
  // macOS's temp folder already is the user's own, and Windows pipes are checked in forward().
  const QString runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
  if (runtime.isEmpty() || !QDir().mkpath(runtime)) {
    return {};
  }
  return QDir(runtime).filePath(name);
#else
  return name;
#endif
}

SingleInstance::Role SingleInstance::start(const QStringList& paths, int timeoutMs) {
  if (_serverName.isEmpty()) {
    _role = Role::Alone; // no safe place for the socket (defaultServerName())
    return _role;
  }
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
  while (!(locked = lock.tryLock(0)) && waited.elapsed() < _lockTimeoutMs) {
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
#ifdef Q_OS_WIN
  if (const std::optional<ForwardResult> failed = connectIdentifyOnly(_serverName, timeoutMs, socket)) {
    return *failed;
  }
#else
  socket.connectToServer(_serverName);
  if (!socket.waitForConnected(timeoutMs)) {
    // Only a missing server (or a socket file a crashed copy left) means none runs. A busy or
    // slow one is running: claiming the name then would make a second running copy.
    const QLocalSocket::LocalSocketError error = socket.error();
    return error == QLocalSocket::ServerNotFoundError || error == QLocalSocket::ConnectionRefusedError
               ? ForwardResult::NoServer
               : ForwardResult::NoAnswer;
  }
#endif
#ifdef Q_OS_WIN
  if (!servedBySameUser(socket)) {
    return ForwardResult::NoAnswer; // never send our paths to another user's process
  }
  // Windows lets only the foreground process give the foreground away: let the running copy
  // bring its window forward.
  AllowSetForegroundWindow(ASFW_ANY);
#endif
  const QByteArray message = encodeMessage(paths);
  if (socket.write(message) != message.size()) {
    return ForwardResult::NoAnswer;
  }
  // Wait only while bytes are pending: on Windows the write can finish at once, and
  // waitForBytesWritten() then returns false because nothing was left to write.
  while (socket.bytesToWrite() > 0) {
    if (!socket.waitForBytesWritten(timeoutMs)) {
      return ForwardResult::NoAnswer;
    }
  }
  // The reply may already be buffered; waitForReadyRead() only reports new data.
  QByteArray reply = socket.readAll();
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
