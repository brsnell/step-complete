#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

class QLocalServer;
class QLocalSocket;

namespace sc::app {

// One running STEP Complete per user (docs/designs/single-instance.md). The first launch
// listens on a local socket; later launches hand their files to it and exit.
class SingleInstance : public QObject {
  Q_OBJECT

public:
  enum class Role {
    Primary,   // listening: this process is the running copy
    Forwarded, // the files went to the running copy: exit
    Alone,     // neither (a running copy that does not answer): run without listening
  };

  // How long a launch waits for the running copy to answer before it opens the files itself.
  static constexpr int DefaultTimeoutMs = 3000;
  // The wire format's header line; the running copy answers with ReplyLine.
  static constexpr const char* HeaderLine = "STEPCOMPLETE 1";
  static constexpr const char* ReplyLine = "OK";

  explicit SingleInstance(QString serverName, QObject* parent = nullptr);
  ~SingleInstance() override;

  // "StepComplete-<hash of the home folder>": one name per user.
  static QString defaultServerName();

  // Becomes the running copy, or hands 'paths' (made absolute here) to the one already running.
  Role start(const QStringList& paths, int timeoutMs = DefaultTimeoutMs);
  Role role() const { return _role; }

  // The outcome of handing files to the running copy.
  enum class ForwardResult { NoServer, Delivered, NoAnswer };
  const QString& serverName() const { return _serverName; }

Q_SIGNALS:
  // Files from another launch, absolute. Empty: that launch had no file; bring the window forward.
  void filesReceived(const QStringList& paths);

private:
  ForwardResult forward(const QStringList& paths, int timeoutMs) const;
  bool listen();
  void acceptConnection();
  void readMessage(QLocalSocket* socket);

  QString _serverName;
  QLocalServer* _server = nullptr;
  Role _role = Role::Alone;
};

} // namespace sc::app
