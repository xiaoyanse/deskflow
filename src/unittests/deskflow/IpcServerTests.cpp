/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/ipc/IpcServer.h"

#include "base/Log.h"
#include "common/IpcPayload.h"
#include "common/VersionInfo.h"

#include <QDebug>
#include <QLocalServer>
#include <QLocalSocket>
#include <QString>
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
constexpr qsizetype kMaxPartialMessageSize = 1024 * 1024;

class RecordingIpcServer : public IpcServer
{
public:
  using IpcServer::IpcServer;

  QStringList m_commands;

private:
  void processCommand(QLocalSocket *, const QString &, const QStringList &parts) override
  {
    m_commands << parts.join('=');
  }
};

void writeAndFlush(QLocalSocket &socket, const QByteArray &data)
{
  QCOMPARE(socket.write(data), qint64(data.size()));
  socket.flush();
  QTest::qWait(kWriteGapMs);
}

void writeWithoutWaiting(QLocalSocket &socket, const QByteArray &data)
{
  const char *cursor = data.constData();
  qint64 remaining = data.size();
  while (remaining > 0) {
    const qint64 written = socket.write(cursor, remaining);
    if (written <= 0) {
      return;
    }
    cursor += written;
    remaining -= written;
    while (socket.bytesToWrite() > 0) {
      if (!socket.waitForBytesWritten(kTimeoutMs)) {
        return;
      }
    }
  }
}

void writeHello(QLocalSocket &socket)
{
  const auto versionId = QStringLiteral("%1+%2").arg(kVersion, kVersionGitSha);
  writeAndFlush(socket, "hello=" + versionId.toUtf8() + "\n");
}

// Reads from the client socket until the expected number of complete lines arrived.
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

class IpcServerTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // Tests are run in order top to bottom
  void init();
  void cleanup();

  void listen_onAFreeName_succeeds();
  void listen_onANameInUse_fails();
  void splitMessage_isAssembled();
  void completeMessagesInOneRead_areProcessedInOrder();
  void splitMessagesFromTwoClients_areKeptSeparate();
  void oversizedMessage_disconnectsClient();
  void messageAtSizeLimit_isProcessed();
  void sizeLimit_appliesPerMessage();
  void oversizedCompleteMessage_disconnectsClient();

  void fileAndPauseMessages_areNotQueued();
  void otherMessages_areQueuedAndReplayed();
  void pendingQueue_keepsNewestPerCommand();
  void pendingQueue_isCapped();
  void fileMessages_areBroadcastWhenClientConnected();

private:
  std::unique_ptr<QLocalSocket> connectClient() const;

  Log m_log;
  QString m_serverName;
  std::unique_ptr<RecordingIpcServer> m_server;
};

void IpcServerTests::init()
{
  m_serverName = uniqueIpcName(QStringLiteral("deskflow-ipc-server-test"));
  m_server = std::make_unique<RecordingIpcServer>(nullptr, m_serverName, QStringLiteral("test"));
  // Checked by listen_onAFreeName_succeeds(); init() only sets the fixture up.
  m_server->listen();
}

void IpcServerTests::listen_onAFreeName_succeeds()
{
  QCOMPARE(m_server->errorString(), QString());
  QVERIFY(m_server->isListening());

  // A client is served by it.
  auto socket = connectClient();
  QVERIFY(socket->state() == QLocalSocket::ConnectedState);
  writeAndFlush(*socket, "test=free\n");
  QTRY_COMPARE(m_server->m_commands, QStringList{"test=free"});
}

void IpcServerTests::listen_onANameInUse_fails()
{
  // A second server on a name that is already being served must report the conflict.
  RecordingIpcServer second(nullptr, m_serverName, QStringLiteral("second"));
  QVERIFY2(!second.listen(), "a second ipc server must not listen on a name that is in use");
  QVERIFY(!second.isListening());

  // The first server keeps the name and keeps serving its clients.
  QVERIFY(m_server->isListening());
  auto socket = connectClient();
  QVERIFY(socket->state() == QLocalSocket::ConnectedState);
  writeAndFlush(*socket, "test=first\n");
  QTRY_COMPARE(m_server->m_commands, QStringList{"test=first"});
}

void IpcServerTests::cleanup()
{
  m_server.reset();
  QLocalServer::removeServer(m_serverName);
}

std::unique_ptr<QLocalSocket> IpcServerTests::connectClient() const
{
  auto socket = std::make_unique<QLocalSocket>();
  socket->connectToServer(m_serverName);
  if (!socket->waitForConnected(kTimeoutMs)) {
    qWarning().noquote() << QStringLiteral("connect failed: %1").arg(socket->errorString());
  }
  return socket;
}

void IpcServerTests::splitMessage_isAssembled()
{
  auto socket = connectClient();
  QVERIFY(socket->state() == QLocalSocket::ConnectedState);

  writeAndFlush(*socket, "test=hel");
  QCOMPARE(m_server->m_commands, QStringList{});

  writeAndFlush(*socket, "lo world\n");
  QTRY_COMPARE(m_server->m_commands, QStringList{"test=hello world"});

  // The tail of the second message must survive the read that completed the first.
  writeAndFlush(*socket, "test=sec");
  writeAndFlush(*socket, "ond\ntest=thi");
  QCOMPARE(m_server->m_commands, QStringList({"test=hello world", "test=second"}));

  writeAndFlush(*socket, "rd\n");
  QTRY_COMPARE(m_server->m_commands, QStringList({"test=hello world", "test=second", "test=third"}));

  QTest::qWait(kWriteGapMs);
  QCOMPARE(m_server->m_commands.size(), 3);
}

void IpcServerTests::completeMessagesInOneRead_areProcessedInOrder()
{
  auto socket = connectClient();
  QVERIFY(socket->state() == QLocalSocket::ConnectedState);

  writeAndFlush(*socket, "test=one\ntest=two\n");
  QTRY_COMPARE(m_server->m_commands, QStringList({"test=one", "test=two"}));

  QTest::qWait(kWriteGapMs);
  QCOMPARE(m_server->m_commands.size(), 2);
}

void IpcServerTests::splitMessagesFromTwoClients_areKeptSeparate()
{
  auto first = connectClient();
  auto second = connectClient();
  QVERIFY(first->state() == QLocalSocket::ConnectedState);
  QVERIFY(second->state() == QLocalSocket::ConnectedState);

  writeAndFlush(*first, "test=fir");
  writeAndFlush(*second, "test=sec");
  writeAndFlush(*second, "ond\n");
  writeAndFlush(*first, "st\n");
  QTRY_COMPARE(m_server->m_commands, QStringList({"test=second", "test=first"}));

  QTest::qWait(kWriteGapMs);
  QCOMPARE(m_server->m_commands, QStringList({"test=second", "test=first"}));
}

void IpcServerTests::oversizedMessage_disconnectsClient()
{
  auto socket = connectClient();
  QVERIFY(socket->state() == QLocalSocket::ConnectedState);

  const QByteArray oversized(kMaxPartialMessageSize + 4096, 'a');
  writeWithoutWaiting(*socket, oversized);
  QTRY_VERIFY_WITH_TIMEOUT(socket->state() == QLocalSocket::UnconnectedState, kTimeoutMs);

  QCOMPARE(m_server->m_commands, QStringList{});

  // The server keeps serving other clients after dropping the oversized one.
  auto next = connectClient();
  QVERIFY(next->state() == QLocalSocket::ConnectedState);
  writeAndFlush(*next, "test=after\n");
  QTRY_COMPARE(m_server->m_commands, QStringList{"test=after"});
}

void IpcServerTests::messageAtSizeLimit_isProcessed()
{
  auto socket = connectClient();
  QVERIFY(socket->state() == QLocalSocket::ConnectedState);

  const QByteArray message = "test=" + QByteArray(kMaxPartialMessageSize - 5, 'b');
  writeWithoutWaiting(*socket, message + '\n');
  QTRY_COMPARE(m_server->m_commands, QStringList{QString::fromUtf8(message)});

  QCOMPARE(socket->state(), QLocalSocket::ConnectedState);
}

void IpcServerTests::sizeLimit_appliesPerMessage()
{
  auto socket = connectClient();
  QVERIFY(socket->state() == QLocalSocket::ConnectedState);

  // Together they exceed the limit, but each message is within it.
  const QByteArray message = "test=" + QByteArray(kMaxPartialMessageSize - 5, 'c');
  writeWithoutWaiting(*socket, "test=first\n" + message + '\n');
  QTRY_COMPARE(m_server->m_commands, QStringList({"test=first", QString::fromUtf8(message)}));

  QCOMPARE(socket->state(), QLocalSocket::ConnectedState);
}

void IpcServerTests::oversizedCompleteMessage_disconnectsClient()
{
  auto socket = connectClient();
  QVERIFY(socket->state() == QLocalSocket::ConnectedState);

  const QByteArray oversized(kMaxPartialMessageSize + 1, 'd');
  writeWithoutWaiting(*socket, oversized + '\n');
  QTRY_VERIFY_WITH_TIMEOUT(socket->state() == QLocalSocket::UnconnectedState, kTimeoutMs);

  QCOMPARE(m_server->m_commands, QStringList{});
}

void IpcServerTests::fileAndPauseMessages_areNotQueued()
{
  // With no client connected, file and pause messages describe a moment in time
  // and must not be replayed to a client that connects later.
  m_server->broadcastCommand(payload::Commands::FileTransferState, QStringLiteral("1"));
  m_server->broadcastCommand(payload::Commands::FileTargets, QStringLiteral("a"));
  m_server->broadcastCommand(payload::Commands::FileReceiveRequest, QStringLiteral("2"));
  m_server->broadcastCommand(payload::Commands::SwitchPauseState, QStringLiteral("1"));

  QCOMPARE(m_server->pendingMessageCount(), 0);
  QCOMPARE(m_server->droppedTransientCount(), 4);

  auto socket = connectClient();
  QVERIFY(socket->state() == QLocalSocket::ConnectedState);
  writeHello(*socket);
  const auto lines = waitForClientLines(*socket, 1);
  QCOMPARE(lines.size(), 1);
  QCOMPARE(lines.at(0).indexOf(QStringLiteral("hello=")), 0);
}

void IpcServerTests::otherMessages_areQueuedAndReplayed()
{
  m_server->broadcastCommand(QStringLiteral("logLevel"), QStringLiteral("info"));
  m_server->broadcastCommand(QStringLiteral("configFile"), QStringLiteral("a.conf"));
  QCOMPARE(m_server->pendingMessageCount(), 2);
  QCOMPARE(m_server->droppedTransientCount(), 0);

  auto socket = connectClient();
  QVERIFY(socket->state() == QLocalSocket::ConnectedState);
  writeHello(*socket);

  const auto lines = waitForClientLines(*socket, 3);
  QCOMPARE(lines.size(), 3);
  QCOMPARE(lines.at(0).indexOf(QStringLiteral("hello=")), 0);
  QCOMPARE(lines.at(1), QStringLiteral("logLevel=info"));
  QCOMPARE(lines.at(2), QStringLiteral("configFile=a.conf"));
  QCOMPARE(m_server->pendingMessageCount(), 0);
}

void IpcServerTests::pendingQueue_keepsNewestPerCommand()
{
  m_server->broadcastCommand(QStringLiteral("logLevel"), QStringLiteral("1"));
  m_server->broadcastCommand(QStringLiteral("configFile"), QStringLiteral("a"));
  m_server->broadcastCommand(QStringLiteral("logLevel"), QStringLiteral("2"));

  // The stale logLevel entry is replaced by the newest one, at its new position.
  QCOMPARE(m_server->pendingMessages(), QStringList({"configFile=a", "logLevel=2"}));
}

void IpcServerTests::pendingQueue_isCapped()
{
  for (int i = 0; i < 16; ++i) {
    m_server->broadcastCommand(QStringLiteral("cmd%1").arg(i), QStringLiteral("x"));
  }
  QCOMPARE(m_server->pendingMessageCount(), 16);
  QCOMPARE(m_server->droppedOverflowCount(), 0);

  // A new command beyond the cap is dropped.
  m_server->broadcastCommand(QStringLiteral("cmd16"), QStringLiteral("x"));
  QCOMPARE(m_server->pendingMessageCount(), 16);
  QCOMPARE(m_server->droppedOverflowCount(), 1);

  // Updating an already queued command replaces it and stays within the cap.
  m_server->broadcastCommand(QStringLiteral("cmd0"), QStringLiteral("y"));
  QCOMPARE(m_server->pendingMessageCount(), 16);
  QCOMPARE(m_server->droppedOverflowCount(), 1);
  QVERIFY(m_server->pendingMessages().contains(QStringLiteral("cmd0=y")));
  QVERIFY(!m_server->pendingMessages().contains(QStringLiteral("cmd0=x")));
}

void IpcServerTests::fileMessages_areBroadcastWhenClientConnected()
{
  auto socket = connectClient();
  QVERIFY(socket->state() == QLocalSocket::ConnectedState);
  writeHello(*socket);
  QCOMPARE(waitForClientLines(*socket, 1).size(), 1);

  m_server->broadcastCommand(payload::Commands::FileTransferState, QStringLiteral("9"));
  const auto lines = waitForClientLines(*socket, 1);
  QCOMPARE(lines.size(), 1);
  QCOMPARE(lines.at(0), QStringLiteral("fileTransferState=9"));
  QCOMPARE(m_server->pendingMessageCount(), 0);
}

QTEST_GUILESS_MAIN(IpcServerTests)

#include "IpcServerTests.moc"
