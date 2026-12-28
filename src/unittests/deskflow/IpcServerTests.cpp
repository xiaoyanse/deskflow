/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/ipc/IpcServer.h"

#include "base/Log.h"

#include <QCoreApplication>
#include <QDebug>
#include <QLocalServer>
#include <QLocalSocket>
#include <QRandomGenerator>
#include <QString>
#include <QStringList>
#include <QTest>

#include <memory>

namespace {

using deskflow::core::ipc::IpcServer;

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

QString uniqueServerName()
{
  const auto random = QRandomGenerator::system()->bounded(1000000);
  return QStringLiteral("deskflow-ipc-server-test-%1-%2").arg(QCoreApplication::applicationPid()).arg(random);
}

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

} // namespace

class IpcServerTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // Tests are run in order top to bottom
  void init();
  void cleanup();

  void splitMessage_isAssembled();
  void completeMessagesInOneRead_areProcessedInOrder();
  void splitMessagesFromTwoClients_areKeptSeparate();
  void oversizedMessage_disconnectsClient();
  void messageAtSizeLimit_isProcessed();
  void sizeLimit_appliesPerMessage();
  void oversizedCompleteMessage_disconnectsClient();

private:
  std::unique_ptr<QLocalSocket> connectClient() const;

  Log m_log;
  QString m_serverName;
  std::unique_ptr<RecordingIpcServer> m_server;
};

void IpcServerTests::init()
{
  m_serverName = uniqueServerName();
  m_server = std::make_unique<RecordingIpcServer>(nullptr, m_serverName, QStringLiteral("test"));
  m_server->listen();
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

QTEST_GUILESS_MAIN(IpcServerTests)

#include "IpcServerTests.moc"
