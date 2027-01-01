/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/ipc/IpcServer.h"
#include "deskflow/ipc/SwitchNoticeIpc.h"

#include "base/Event.h"
#include "base/EventTypes.h"
#include "base/Log.h"
#include "common/SwitchNoticePayload.h"
#include "common/VersionInfo.h"
#include "server/Server.h"

#include <QDebug>
#include <QLocalServer>
#include <QLocalSocket>
#include <QStringList>
#include <QTest>

#include <memory>

#include "../shared/IpcTestName.h"

namespace {

using deskflow::core::ipc::IpcServer;
namespace payload = ::deskflow::ipc;
using deskflow::unittest::uniqueIpcName;

constexpr int kTimeoutMs = 5000;
constexpr int kWriteGapMs = 100;

class RecordingIpcServer : public IpcServer
{
public:
  using IpcServer::IpcServer;

private:
  void processCommand(QLocalSocket *, const QString &, const QStringList &) override
  {
    // the server side of this test only broadcasts
  }
};

/**
 * @brief scopedInfo wraps an event and its data so both are freed together.
 */
struct ScopedSwitchEvent
{
  explicit ScopedSwitchEvent(const std::string &computer)
      : info{new ::Server::SwitchToComputerInfo(computer)},
        event{EventTypes::ServerComputerSwitched, static_cast<EventData *>(info), info}
  {
    // do nothing
  }

  ~ScopedSwitchEvent()
  {
    delete info;
  }

  ::Server::SwitchToComputerInfo *info;
  Event event;
};

void writeAndFlush(QLocalSocket &socket, const QByteArray &data)
{
  QCOMPARE(socket.write(data), qint64(data.size()));
  socket.flush();
  QTest::qWait(kWriteGapMs);
}

// Reads the lines that reached the client, waiting up to the timeout for them.
QStringList waitForClientLines(QLocalSocket &socket, int expectedCount)
{
  QByteArray data;
  int waited = 0;
  while (data.count('\n') < expectedCount && waited < kTimeoutMs) {
    data += socket.readAll();
    if (data.count('\n') < expectedCount) {
      QTest::qWait(kWriteGapMs);
      waited += kWriteGapMs;
    }
  }
  data += socket.readAll();

  QStringList lines;
  while (data.contains('\n')) {
    const auto index = data.indexOf('\n');
    lines.append(QString::fromUtf8(data.left(index)));
    data.remove(0, index + 1);
  }
  return lines;
}

} // namespace

class SwitchNoticeIpcTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // Tests are run in order top to bottom
  void init();
  void cleanup();

  void switchEvent_isEncodedAsNotice();
  void switchEvent_keepsTheComputerName();
  void eventWithoutComputer_makesNoNotice();
  void notice_isDroppedWhileNoClientIsConnected();
  void notice_isNotReplayedToALaterClient();
  void notice_reachesAConnectedClient();

private:
  std::unique_ptr<QLocalSocket> connectClient() const;

  Log m_log;
  QString m_serverName;
  std::unique_ptr<RecordingIpcServer> m_server;
};

void SwitchNoticeIpcTests::init()
{
  m_serverName = uniqueIpcName(QStringLiteral("deskflow-switch-notice-test"));
  m_server = std::make_unique<RecordingIpcServer>(nullptr, m_serverName, QStringLiteral("test"));
  m_server->listen();
}

void SwitchNoticeIpcTests::cleanup()
{
  m_server.reset();
  QLocalServer::removeServer(m_serverName);
}

void SwitchNoticeIpcTests::switchEvent_isEncodedAsNotice()
{
  ScopedSwitchEvent switched("laptop");
  const auto argument = deskflow::core::ipc::switchNoticeArgument(switched.event);

  const auto notice = payload::decodePayload<payload::SwitchNotice>(argument);

  QVERIFY(notice.has_value());
  QCOMPARE(notice->computer, QString("laptop"));
  QVERIFY(notice->source.isEmpty());
}

void SwitchNoticeIpcTests::switchEvent_keepsTheComputerName()
{
  // the event names the computer of the layout as the server knows it
  ScopedSwitchEvent switched("\xe4\xb9\xa6\xe6\x88\xbf"); // UTF-8

  const auto argument = deskflow::core::ipc::switchNoticeArgument(switched.event);

  const auto notice = payload::decodePayload<payload::SwitchNotice>(argument);
  QVERIFY(notice.has_value());
  QCOMPARE(notice->computer, QString::fromUtf8("\xe4\xb9\xa6\xe6\x88\xbf"));
}

void SwitchNoticeIpcTests::eventWithoutComputer_makesNoNotice()
{
  // an event of another type, or one whose data is not a computer name, is not a notice
  const Event other(EventTypes::ServerAppReloadConfig, nullptr, static_cast<void *>(nullptr));
  QVERIFY(deskflow::core::ipc::switchNoticeArgument(other).isEmpty());

  ScopedSwitchEvent switched("");
  QVERIFY(deskflow::core::ipc::switchNoticeArgument(switched.event).isEmpty());
}

void SwitchNoticeIpcTests::notice_isDroppedWhileNoClientIsConnected()
{
  // a switch is a moment in time: a GUI that connects later must not be told about it
  m_server->broadcastCommand(payload::SwitchNoticeCommand, payload::encodePayload(payload::SwitchNotice{"laptop"}));

  QCOMPARE(m_server->pendingMessageCount(), 0);
  QCOMPARE(m_server->droppedTransientCount(), 1);
}

void SwitchNoticeIpcTests::notice_isNotReplayedToALaterClient()
{
  m_server->broadcastCommand(payload::SwitchNoticeCommand, payload::encodePayload(payload::SwitchNotice{"laptop"}));

  auto socket = connectClient();
  QVERIFY(socket->state() == QLocalSocket::ConnectedState);
  const auto versionId = QStringLiteral("%1+%2").arg(kVersion, kVersionGitSha);
  writeAndFlush(*socket, "hello=" + versionId.toUtf8() + '\n');

  const auto lines = waitForClientLines(*socket, 1);
  QCOMPARE(lines, QStringList{"hello=" + versionId});
  QVERIFY(!lines.join(QLatin1Char('\n')).contains(payload::SwitchNoticeCommand));
}

void SwitchNoticeIpcTests::notice_reachesAConnectedClient()
{
  auto socket = connectClient();
  QVERIFY(socket->state() == QLocalSocket::ConnectedState);
  // the handshake waits until the server serves this socket
  const auto versionId = QStringLiteral("%1+%2").arg(kVersion, kVersionGitSha);
  writeAndFlush(*socket, "hello=" + versionId.toUtf8() + '\n');
  QCOMPARE(waitForClientLines(*socket, 1).size(), 1);

  // the message on the pipe is what the core writes after a switch
  ScopedSwitchEvent switched("laptop");
  m_server->broadcastCommand(payload::SwitchNoticeCommand, deskflow::core::ipc::switchNoticeArgument(switched.event));

  const auto lines = waitForClientLines(*socket, 1);
  QCOMPARE(lines.size(), 1);
  QCOMPARE(lines.constFirst().section(QLatin1Char('='), 0, 0), payload::SwitchNoticeCommand);

  const auto notice = payload::decodePayload<payload::SwitchNotice>(lines.constFirst().section(QLatin1Char('='), 1));
  QVERIFY(notice.has_value());
  QCOMPARE(notice->computer, QString("laptop"));
  QCOMPARE(m_server->pendingMessageCount(), 0);
}

std::unique_ptr<QLocalSocket> SwitchNoticeIpcTests::connectClient() const
{
  auto socket = std::make_unique<QLocalSocket>();
  socket->connectToServer(m_serverName);
  if (!socket->waitForConnected(kTimeoutMs)) {
    qWarning().noquote() << QStringLiteral("connect failed: %1").arg(socket->errorString());
  }
  return socket;
}

QTEST_GUILESS_MAIN(SwitchNoticeIpcTests)

#include "SwitchNoticeIpcTests.moc"
