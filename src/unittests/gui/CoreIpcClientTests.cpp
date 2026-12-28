/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "gui/ipc/CoreIpcClient.h"

#include "common/Constants.h"

#include <QLocalServer>
#include <QLocalSocket>
#include <QMap>
#include <QSignalSpy>
#include <QStringList>
#include <QTest>

namespace {

using deskflow::gui::ipc::CoreIpcClient;
using namespace deskflow::ipc;

constexpr int kTimeoutMs = 5000;

/**
 * @brief isCleanLine tells whether a message is one `command=argument` line that the server splits in two.
 */
bool isCleanLine(const QString &message)
{
  if (message.contains('\n') || message.contains('\r')) {
    return false;
  }
  const auto parts = message.split('=');
  if (parts.size() != 2 || parts.at(0).isEmpty()) {
    return false;
  }
  for (const auto character : parts.at(1)) {
    const auto code = character.unicode();
    const bool isLetter = (code >= 'a' && code <= 'z') || (code >= 'A' && code <= 'Z');
    const bool isDigit = code >= '0' && code <= '9';
    if (!isLetter && !isDigit && code != '-' && code != '_') {
      return false;
    }
  }
  return true;
}

/**
 * @brief RecordingClient captures messages instead of writing them to a pipe.
 */
class RecordingClient : public CoreIpcClient
{
public:
  RecordingClient() = default;

  QStringList m_messages;

protected:
  void sendCommand(const QString &command, const QString &argument) override
  {
    m_messages.append(command + QLatin1Char('=') + argument);
  }
};

/**
 * @brief HandshakeServer answers the client hello and records what the client sends.
 */
class HandshakeServer : public QLocalServer
{
public:
  explicit HandshakeServer(QObject *parent) : QLocalServer(parent)
  {
    connect(this, &QLocalServer::newConnection, this, [this]() {
      auto *socket = nextPendingConnection(); // a child of this server
      connect(socket, &QLocalSocket::readyRead, this, [this, socket]() { handleReadyRead(socket); });
      handleReadyRead(socket);
    });
  }

  QStringList m_lines;

private:
  void handleReadyRead(QLocalSocket *socket)
  {
    QByteArray data = m_partial.value(socket) + socket->readAll();
    while (data.contains('\n')) {
      const auto index = data.indexOf('\n');
      const auto line = QString::fromUtf8(data.left(index));
      data.remove(0, index + 1);
      m_lines.append(line);
      if (line.startsWith(QLatin1String("hello="))) {
        socket->write("hello=test\n");
      }
    }
    m_partial.insert(socket, data);
  }

  QMap<QLocalSocket *, QByteArray> m_partial;
};

} // namespace

class CoreIpcClientTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // Tests are run in order top to bottom
  void fileSettings_isEncodedWithCleanArgument();
  void file_isEncodedWithCleanArgument();
  void fileCancel_isEncodedWithTransferId();
  void receiveReply_isEncodedWithTransferIdAndAnswer();
  void switchPause_isEncodedWithSeconds();
  void targetsRequest_isSentWithEmptyArgument();
  void sends_travelOverThePipeAfterHandshake();
};

void CoreIpcClientTests::fileSettings_isEncodedWithCleanArgument()
{
  RecordingClient client;
  client.sendFileSettings(FileSettings{true, QStringLiteral("D:/下载 文件=x"), false, 2048});

  QCOMPARE(client.m_messages.size(), qsizetype(1));
  const auto &message = client.m_messages.constFirst();
  QVERIFY2(isCleanLine(message), qPrintable(message));
  QVERIFY(message.startsWith(Commands::FileSettings + QLatin1Char('=')));

  const auto settings = decodePayload<FileSettings>(message.section(QLatin1Char('='), 1));
  QVERIFY(settings.has_value());
  QCOMPARE(settings->enabled, true);
  QCOMPARE(settings->receiveDir, QStringLiteral("D:/下载 文件=x"));
  QCOMPARE(settings->askBeforeReceive, false);
  QCOMPARE(settings->maxSizeMb, qint64(2048));
}

void CoreIpcClientTests::file_isEncodedWithCleanArgument()
{
  RecordingClient client;
  client.sendFile(FileSend{QStringLiteral("书房=电脑"), QStringLiteral("C:/用户/报告 = 最终 版/a=b.txt")});

  QCOMPARE(client.m_messages.size(), qsizetype(1));
  const auto &message = client.m_messages.constFirst();
  QVERIFY2(isCleanLine(message), qPrintable(message));
  QVERIFY(message.startsWith(Commands::FileSend + QLatin1Char('=')));

  const auto file = decodePayload<FileSend>(message.section(QLatin1Char('='), 1));
  QVERIFY(file.has_value());
  QCOMPARE(file->target, QStringLiteral("书房=电脑"));
  QCOMPARE(file->path, QStringLiteral("C:/用户/报告 = 最终 版/a=b.txt"));
}

void CoreIpcClientTests::fileCancel_isEncodedWithTransferId()
{
  RecordingClient client;
  client.sendFileCancel(42);

  QCOMPARE(client.m_messages.size(), qsizetype(1));
  const auto &message = client.m_messages.constFirst();
  QVERIFY2(isCleanLine(message), qPrintable(message));
  QVERIFY(message.startsWith(Commands::FileCancel + QLatin1Char('=')));

  const auto cancel = decodePayload<FileCancel>(message.section(QLatin1Char('='), 1));
  QVERIFY(cancel.has_value());
  QCOMPARE(cancel->id, 42u);
}

void CoreIpcClientTests::receiveReply_isEncodedWithTransferIdAndAnswer()
{
  RecordingClient client;
  client.sendFileReceiveReply(42, true);

  QCOMPARE(client.m_messages.size(), qsizetype(1));
  const auto &message = client.m_messages.constFirst();
  QVERIFY2(isCleanLine(message), qPrintable(message));
  QVERIFY(message.startsWith(Commands::FileReceiveReply + QLatin1Char('=')));

  const auto reply = decodePayload<FileReceiveReply>(message.section(QLatin1Char('='), 1));
  QVERIFY(reply.has_value());
  QCOMPARE(reply->id, 42u);
  QCOMPARE(reply->accept, true);
}

void CoreIpcClientTests::switchPause_isEncodedWithSeconds()
{
  RecordingClient client;
  client.sendSwitchPause(30);
  client.sendSwitchPause(0);

  QCOMPARE(client.m_messages.size(), qsizetype(2));
  for (const auto &message : client.m_messages) {
    QVERIFY2(isCleanLine(message), qPrintable(message));
    QVERIFY(message.startsWith(Commands::SwitchPause + QLatin1Char('=')));
  }

  const auto pause = decodePayload<SwitchPause>(client.m_messages.at(0).section(QLatin1Char('='), 1));
  QVERIFY(pause.has_value());
  QCOMPARE(pause->seconds, 30);

  const auto release = decodePayload<SwitchPause>(client.m_messages.at(1).section(QLatin1Char('='), 1));
  QVERIFY(release.has_value());
  QCOMPARE(release->seconds, 0);
}

void CoreIpcClientTests::targetsRequest_isSentWithEmptyArgument()
{
  RecordingClient client;
  client.requestFileTargets();

  QCOMPARE(client.m_messages, QStringList{QStringLiteral("fileTargetsRequest=")});
}

void CoreIpcClientTests::sends_travelOverThePipeAfterHandshake()
{
  HandshakeServer server(nullptr);
  if (!server.listen(kCoreIpcName)) {
    QSKIP("The core pipe name is already in use on this machine.");
  }

  CoreIpcClient client;
  client.sendFileCancel(42); // not connected yet, so the base class refuses it
  client.requestFileTargets();

  QSignalSpy connected(&client, &CoreIpcClient::connected);
  client.connectToServer();
  QTRY_VERIFY_WITH_TIMEOUT(connected.size() == 1, kTimeoutMs);
  QVERIFY(client.isConnected());

  client.sendFileSettings(FileSettings{true, QStringLiteral("/tmp/in"), false, 10});
  client.sendFile(FileSend{QStringLiteral("laptop"), QStringLiteral("/tmp/a=b.txt")});
  client.sendFileCancel(42);
  client.requestFileTargets();
  client.sendFileReceiveReply(42, false);
  client.sendSwitchPause(10);
  // The hello line and the six commands; nothing sent before the handshake arrived.
  QTRY_COMPARE_WITH_TIMEOUT(server.m_lines.size(), 7, kTimeoutMs);

  QCOMPARE(server.m_lines.at(0).section(QLatin1Char('='), 0, 0), QStringLiteral("hello"));
  for (qsizetype index = 1; index < server.m_lines.size(); index++) {
    const auto &line = server.m_lines.at(index);
    QVERIFY2(isCleanLine(line), qPrintable(line));
  }

  const auto argument = [&server](qsizetype index) { return server.m_lines.at(index).section(QLatin1Char('='), 1); };
  const auto command = [&server](qsizetype index) { return server.m_lines.at(index).section(QLatin1Char('='), 0, 0); };
  QCOMPARE(command(1), Commands::FileSettings);
  QCOMPARE(command(2), Commands::FileSend);
  QCOMPARE(command(3), Commands::FileCancel);
  QCOMPARE(command(4), Commands::FileTargetsRequest);
  QCOMPARE(command(5), Commands::FileReceiveReply);
  QCOMPARE(command(6), Commands::SwitchPause);
  QCOMPARE(server.m_lines.at(4), Commands::FileTargetsRequest + QLatin1Char('='));

  const auto settings = decodePayload<FileSettings>(argument(1));
  QVERIFY(settings.has_value());
  QCOMPARE(settings->receiveDir, QStringLiteral("/tmp/in"));
  QCOMPARE(settings->maxSizeMb, qint64(10));

  const auto cancel = decodePayload<FileCancel>(argument(3));
  QVERIFY(cancel.has_value());
  QCOMPARE(cancel->id, 42u);

  const auto pause = decodePayload<SwitchPause>(argument(6));
  QVERIFY(pause.has_value());
  QCOMPARE(pause->seconds, 10);

  client.disconnectFromServer();
  server.close();
  QLocalServer::removeServer(kCoreIpcName);
}

QTEST_GUILESS_MAIN(CoreIpcClientTests)

#include "CoreIpcClientTests.moc"
