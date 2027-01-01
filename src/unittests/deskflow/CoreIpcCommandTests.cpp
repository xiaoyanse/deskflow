/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/ipc/CoreIpcServer.h"
#include "gui/ipc/CoreIpcClient.h"

#include "base/Log.h"
#include "common/IpcPayload.h"
#include "common/VersionInfo.h"
#include "deskflow/filetransfer/FileSettings.h"

#include <QDir>
#include <QJsonDocument>
#include <QLocalServer>
#include <QLocalSocket>
#include <QObject>
#include <QString>
#include <QTest>

#include <memory>
#include <optional>

#include "../shared/IpcTestName.h"

namespace {

using deskflow::core::ipc::CoreIpcServer;
using deskflow::unittest::uniqueIpcName;
using deskflow::gui::ipc::CoreIpcClient;
namespace payload = ::deskflow::ipc;

constexpr int kTimeoutMs = 5000;
constexpr int kWriteGapMs = 100;

// QDir::isAbsolutePath treats drive-letter paths as relative on macOS and Linux,
// so the pushed sample folder must be built from a path that is absolute everywhere.
QString sampleReceiveDir()
{
  return QDir::homePath() + QStringLiteral("/deskflow-recv");
}

void writeAndFlush(QLocalSocket &socket, const QString &message)
{
  const auto data = message.toUtf8() + '\n';
  QCOMPARE(socket.write(data), qint64(data.size()));
  socket.flush();
  QTest::qWait(kWriteGapMs);
}

} // namespace

class CoreIpcCommandTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // Tests are run in order top to bottom
  void initTestCase();
  void cleanupTestCase();
  void init();
  void cleanup();

  void fileSettings_beforePush_areAllOffDefaults();
  void fileSettings_beforeHandshake_isRejected();
  void fileSend_beforeHandshake_isRejected();
  void fileCancel_beforeHandshake_isRejected();
  void fileTargetsRequest_beforeHandshake_isRejected();
  void fileReceiveReply_beforeHandshake_isRejected();
  void switchPause_beforeHandshake_isRejected();

  void fileSettings_afterHandshake_decodesFields();
  void fileSettings_pasteEnabled_carriesToTheCore();
  void fileSettings_withoutPasteKey_readsAsOff();
  void fileSend_afterHandshake_decodesFields();
  void fileCancel_afterHandshake_decodesFields();
  void fileTargetsRequest_afterHandshake_isDecoded();
  void fileReceiveReply_afterHandshake_decodesFields();
  void switchPause_afterHandshake_decodesFields();

  void fileSettings_maxSizeMbOutOfRange_isRejected();
  void fileSettings_nonAbsoluteReceiveDir_isRejected();
  void fileTransferState_withName_crossesThePipe();

  void fileCancel_withZeroId_isRejected();
  void switchPause_aboveLimit_isRejected();
  void switchPause_negative_isRejected();
  void fileSend_withEmptyPath_isRejected();
  void malformedPayload_isRejected();
  void payloadWithStrayEquals_isRejected();

private:
  std::unique_ptr<QLocalSocket> connectRawClient() const;
  void completeHandshake(QLocalSocket &socket) const;
  void connectGuiClient();
  int totalReceived() const;
  void sendAllCommandsBeforeHandshake(QLocalSocket &socket) const;

  Log m_log;
  QString m_serverName;
  std::unique_ptr<CoreIpcServer> m_server;
  std::unique_ptr<CoreIpcClient> m_client;

  // Recorder state, reset in init().
  int m_settingsCount = 0;
  int m_sendCount = 0;
  int m_cancelCount = 0;
  int m_targetsCount = 0;
  int m_receiveReplyCount = 0;
  int m_pauseCount = 0;
  std::optional<payload::FileSettings> m_lastPayload;
  std::optional<deskflow::filetransfer::FileSettings> m_lastSettings;
  std::optional<payload::FileSend> m_lastFile;
  quint32 m_lastCancelId = 0;
  std::pair<quint32, bool> m_lastReply{0, false};
  int m_lastPauseSeconds = -1;
};

void CoreIpcCommandTests::initTestCase()
{
  // The server and every test client use the same run-unique pipe name.
  m_serverName = uniqueIpcName(QStringLiteral("deskflow-core-ipc-command-test"));
  m_server = std::make_unique<CoreIpcServer>(nullptr, m_serverName);
  QVERIFY2(m_server->listen(), qPrintable(QStringLiteral("test ipc server could not listen on: %1").arg(m_serverName)));

  connect(
      m_server.get(), &CoreIpcServer::fileSettingsReceived,
      [this](const deskflow::filetransfer::FileSettings &settings) {
        ++m_settingsCount;
        m_lastSettings = settings;
      }
  );
  connect(m_server.get(), &CoreIpcServer::fileSendRequested, [this](const payload::FileSend &file) {
    ++m_sendCount;
    m_lastFile = file;
  });
  connect(m_server.get(), &CoreIpcServer::fileCancelRequested, [this](quint32 id) {
    ++m_cancelCount;
    m_lastCancelId = id;
  });
  connect(m_server.get(), &CoreIpcServer::fileTargetsRequested, [this]() { ++m_targetsCount; });
  connect(m_server.get(), &CoreIpcServer::fileReceiveReplyRequested, [this](quint32 id, bool accept) {
    ++m_receiveReplyCount;
    m_lastReply = {id, accept};
  });
  connect(m_server.get(), &CoreIpcServer::switchPauseRequested, [this](int seconds) {
    ++m_pauseCount;
    m_lastPauseSeconds = seconds;
  });
}

void CoreIpcCommandTests::cleanupTestCase()
{
  m_server.reset();
  QLocalServer::removeServer(m_serverName);
}

void CoreIpcCommandTests::init()
{
  m_settingsCount = 0;
  m_sendCount = 0;
  m_cancelCount = 0;
  m_targetsCount = 0;
  m_receiveReplyCount = 0;
  m_pauseCount = 0;
  m_lastSettings.reset();
  m_lastPayload.reset();
  m_lastFile.reset();
  m_lastCancelId = 0;
  m_lastReply = {0, false};
  m_lastPauseSeconds = -1;

  QVERIFY2(m_server, "the test ipc server is not listening");

  connectGuiClient();
}

void CoreIpcCommandTests::cleanup()
{
  if (m_client) {
    m_client->disconnectFromServer();
    QTest::qWait(kWriteGapMs);
    m_client.reset();
  }
}

void CoreIpcCommandTests::fileSettings_beforePush_areAllOffDefaults()
{
  const auto &settings = m_server->fileSettings();
  QCOMPARE(settings.enabled, false);
  QCOMPARE(settings.askBeforeReceive, false);
  QVERIFY(settings.receiveDir.isEmpty());
  QCOMPARE(settings.maxSizeMb, deskflow::filetransfer::kMaxSizeMbDefault);
  QCOMPARE(settings.windowAutoHideSeconds, deskflow::filetransfer::kWindowAutoHideSecondsDefault);
}

void CoreIpcCommandTests::connectGuiClient()
{
  m_client = std::make_unique<CoreIpcClient>(nullptr, m_serverName);
  m_client->connectToServer();
  QTRY_VERIFY_WITH_TIMEOUT(m_client->isConnected(), kTimeoutMs);
}

std::unique_ptr<QLocalSocket> CoreIpcCommandTests::connectRawClient() const
{
  auto socket = std::make_unique<QLocalSocket>();
  socket->connectToServer(m_serverName);
  if (!socket->waitForConnected(kTimeoutMs)) {
    qWarning().noquote() << QStringLiteral("connect failed: %1").arg(socket->errorString());
  }
  return socket;
}

void CoreIpcCommandTests::completeHandshake(QLocalSocket &socket) const
{
  const auto versionId = QStringLiteral("%1+%2").arg(kVersion, kVersionGitSha);
  writeAndFlush(socket, QStringLiteral("hello=%1").arg(versionId));
}

int CoreIpcCommandTests::totalReceived() const
{
  return m_settingsCount + m_sendCount + m_cancelCount + m_targetsCount + m_receiveReplyCount + m_pauseCount;
}

void CoreIpcCommandTests::sendAllCommandsBeforeHandshake(QLocalSocket &socket) const
{
  writeAndFlush(
      socket, payload::Commands::FileSettings + QLatin1Char('=') +
                  payload::encodePayload(payload::FileSettings{true, sampleReceiveDir(), true, 512})
  );
  writeAndFlush(
      socket, payload::Commands::FileSend + QLatin1Char('=') +
                  payload::encodePayload(payload::FileSend{QStringLiteral("pc-b"), QStringLiteral("C:/tmp/a.txt")})
  );
  writeAndFlush(
      socket, payload::Commands::FileCancel + QLatin1Char('=') + payload::encodePayload(payload::FileCancel{42})
  );
  writeAndFlush(socket, payload::Commands::FileTargetsRequest);
  writeAndFlush(
      socket, payload::Commands::FileReceiveReply + QLatin1Char('=') +
                  payload::encodePayload(payload::FileReceiveReply{7, true})
  );
  writeAndFlush(
      socket, payload::Commands::SwitchPause + QLatin1Char('=') + payload::encodePayload(payload::SwitchPause{10})
  );
}

void CoreIpcCommandTests::fileSettings_beforeHandshake_isRejected()
{
  auto socket = connectRawClient();
  QVERIFY(socket->state() == QLocalSocket::ConnectedState);
  QVERIFY(totalReceived() == 0);

  sendAllCommandsBeforeHandshake(*socket);
  QTest::qWait(kWriteGapMs);
  QCOMPARE(totalReceived(), 0);

  // The same commands are accepted once the handshake has completed.
  completeHandshake(*socket);
  sendAllCommandsBeforeHandshake(*socket);
  QTRY_VERIFY_WITH_TIMEOUT(totalReceived() == 6, kTimeoutMs);
}

void CoreIpcCommandTests::fileSend_beforeHandshake_isRejected()
{
  auto socket = connectRawClient();
  QVERIFY(socket->state() == QLocalSocket::ConnectedState);

  writeAndFlush(
      *socket, payload::Commands::FileSend + QLatin1Char('=') +
                   payload::encodePayload(payload::FileSend{QStringLiteral("pc-b"), QStringLiteral("C:/tmp/a.txt")})
  );
  QCOMPARE(m_sendCount, 0);

  completeHandshake(*socket);
  writeAndFlush(
      *socket, payload::Commands::FileSend + QLatin1Char('=') +
                   payload::encodePayload(payload::FileSend{QStringLiteral("pc-b"), QStringLiteral("C:/tmp/a.txt")})
  );
  QTRY_COMPARE(m_sendCount, 1);
}

void CoreIpcCommandTests::fileCancel_beforeHandshake_isRejected()
{
  auto socket = connectRawClient();
  QVERIFY(socket->state() == QLocalSocket::ConnectedState);

  writeAndFlush(
      *socket, payload::Commands::FileCancel + QLatin1Char('=') + payload::encodePayload(payload::FileCancel{42})
  );
  QCOMPARE(m_cancelCount, 0);

  completeHandshake(*socket);
  writeAndFlush(
      *socket, payload::Commands::FileCancel + QLatin1Char('=') + payload::encodePayload(payload::FileCancel{42})
  );
  QTRY_COMPARE(m_cancelCount, 1);
}

void CoreIpcCommandTests::fileTargetsRequest_beforeHandshake_isRejected()
{
  auto socket = connectRawClient();
  QVERIFY(socket->state() == QLocalSocket::ConnectedState);

  writeAndFlush(*socket, payload::Commands::FileTargetsRequest);
  QCOMPARE(m_targetsCount, 0);

  completeHandshake(*socket);
  writeAndFlush(*socket, payload::Commands::FileTargetsRequest);
  QTRY_COMPARE(m_targetsCount, 1);
}

void CoreIpcCommandTests::fileReceiveReply_beforeHandshake_isRejected()
{
  auto socket = connectRawClient();
  QVERIFY(socket->state() == QLocalSocket::ConnectedState);

  writeAndFlush(
      *socket, payload::Commands::FileReceiveReply + QLatin1Char('=') +
                   payload::encodePayload(payload::FileReceiveReply{7, true})
  );
  QCOMPARE(m_receiveReplyCount, 0);

  completeHandshake(*socket);
  writeAndFlush(
      *socket, payload::Commands::FileReceiveReply + QLatin1Char('=') +
                   payload::encodePayload(payload::FileReceiveReply{7, true})
  );
  QTRY_COMPARE(m_receiveReplyCount, 1);
}

void CoreIpcCommandTests::switchPause_beforeHandshake_isRejected()
{
  auto socket = connectRawClient();
  QVERIFY(socket->state() == QLocalSocket::ConnectedState);

  writeAndFlush(
      *socket, payload::Commands::SwitchPause + QLatin1Char('=') + payload::encodePayload(payload::SwitchPause{10})
  );
  QCOMPARE(m_pauseCount, 0);

  completeHandshake(*socket);
  writeAndFlush(
      *socket, payload::Commands::SwitchPause + QLatin1Char('=') + payload::encodePayload(payload::SwitchPause{10})
  );
  QTRY_COMPARE(m_pauseCount, 1);
}

void CoreIpcCommandTests::fileSettings_afterHandshake_decodesFields()
{
  const payload::FileSettings settings{true, sampleReceiveDir(), true, 512};
  m_client->sendFileSettings(settings);

  QTRY_COMPARE(m_settingsCount, 1);
  QVERIFY(m_lastSettings.has_value());
  QCOMPARE(m_lastSettings->enabled, true);
  QCOMPARE(m_lastSettings->receiveDir, sampleReceiveDir());
  QCOMPARE(m_lastSettings->askBeforeReceive, true);
  QCOMPARE(m_lastSettings->maxSizeMb, 512);

  QCOMPARE(m_server->fileSettings().enabled, true);
  QCOMPARE(m_server->fileSettings().receiveDir, sampleReceiveDir());
  QCOMPARE(m_server->fileSettings().askBeforeReceive, true);
  QCOMPARE(m_server->fileSettings().maxSizeMb, 512);
  // The payload does not carry windowAutoHideSeconds; the default stays.
  QCOMPARE(m_server->fileSettings().windowAutoHideSeconds, deskflow::filetransfer::kWindowAutoHideSecondsDefault);
}

void CoreIpcCommandTests::fileSettings_pasteEnabled_carriesToTheCore()
{
  const payload::FileSettings settings{true, sampleReceiveDir(), false, 512, 0, true};
  m_client->sendFileSettings(settings);
  QTRY_COMPARE(m_settingsCount, 1);
  QVERIFY(m_lastSettings.has_value());
  QCOMPARE(m_lastSettings->pasteEnabled, true);
  QCOMPARE(m_server->fileSettings().pasteEnabled, true);
}

void CoreIpcCommandTests::fileSettings_withoutPasteKey_readsAsOff()
{
  // a payload of a GUI before the paste switch carries none of it, which reads as off
  auto object = payload::toJson(payload::FileSettings{true, sampleReceiveDir(), false, 512, 0, true});
  object.remove(QStringLiteral("pasteEnabled"));
  const auto argument = payload::encodeBase64Url(QJsonDocument(object).toJson(QJsonDocument::Compact));
  auto socket = connectRawClient();
  completeHandshake(*socket);
  writeAndFlush(*socket, payload::Commands::FileSettings + QLatin1Char('=') + argument);
  QTRY_COMPARE(m_settingsCount, 1);
  QVERIFY(m_lastSettings.has_value());
  QCOMPARE(m_lastSettings->enabled, true);
  QCOMPARE(m_lastSettings->pasteEnabled, false);
}

void CoreIpcCommandTests::fileSend_afterHandshake_decodesFields()
{
  m_client->sendFile(payload::FileSend{QStringLiteral("pc-b"), QStringLiteral("C:/tmp/a file.txt")});

  QTRY_COMPARE(m_sendCount, 1);
  QVERIFY(m_lastFile.has_value());
  QCOMPARE(m_lastFile->target, QStringLiteral("pc-b"));
  QCOMPARE(m_lastFile->path, QStringLiteral("C:/tmp/a file.txt"));
}

void CoreIpcCommandTests::fileCancel_afterHandshake_decodesFields()
{
  m_client->sendFileCancel(42);
  QTRY_COMPARE(m_cancelCount, 1);
  QCOMPARE(m_lastCancelId, quint32(42));
}

void CoreIpcCommandTests::fileTargetsRequest_afterHandshake_isDecoded()
{
  m_client->requestFileTargets();
  QTRY_COMPARE(m_targetsCount, 1);
}

void CoreIpcCommandTests::fileReceiveReply_afterHandshake_decodesFields()
{
  m_client->sendFileReceiveReply(7, true);
  QTRY_COMPARE(m_receiveReplyCount, 1);
  QCOMPARE(m_lastReply.first, quint32(7));
  QCOMPARE(m_lastReply.second, true);

  m_client->sendFileReceiveReply(8, false);
  QTRY_COMPARE(m_receiveReplyCount, 2);
  QCOMPARE(m_lastReply.first, quint32(8));
  QCOMPARE(m_lastReply.second, false);
}

void CoreIpcCommandTests::switchPause_afterHandshake_decodesFields()
{
  m_client->sendSwitchPause(10);
  QTRY_COMPARE(m_pauseCount, 1);
  QCOMPARE(m_lastPauseSeconds, 10);

  m_client->sendSwitchPause(0);
  QTRY_COMPARE(m_pauseCount, 2);
  QCOMPARE(m_lastPauseSeconds, 0);
}

void CoreIpcCommandTests::fileSettings_maxSizeMbOutOfRange_isRejected()
{
  // Establish a valid baseline for this test.
  m_client->sendFileSettings(payload::FileSettings{true, sampleReceiveDir(), true, 512});
  QTRY_COMPARE(m_settingsCount, 1);
  const auto before = *m_lastSettings;

  m_client->sendFileSettings(payload::FileSettings{true, sampleReceiveDir(), true, 0});
  QTest::qWait(kWriteGapMs);
  QCOMPARE(m_settingsCount, 1);
  QCOMPARE(m_server->fileSettings().maxSizeMb, before.maxSizeMb);

  m_client->sendFileSettings(
      payload::FileSettings{true, sampleReceiveDir(), true, deskflow::filetransfer::kMaxSizeMbMax + 1}
  );
  QTest::qWait(kWriteGapMs);
  QCOMPARE(m_settingsCount, 1);
  QCOMPARE(m_server->fileSettings().maxSizeMb, before.maxSizeMb);

  // A value inside the bounds is accepted and stored as the value type.
  m_client->sendFileSettings(
      payload::FileSettings{true, sampleReceiveDir(), true, deskflow::filetransfer::kMaxSizeMbMax}
  );
  QTRY_COMPARE(m_settingsCount, 2);
  QCOMPARE(m_server->fileSettings().maxSizeMb, deskflow::filetransfer::kMaxSizeMbMax);
}

void CoreIpcCommandTests::fileSettings_nonAbsoluteReceiveDir_isRejected()
{
  // Establish a valid baseline for this test.
  m_client->sendFileSettings(payload::FileSettings{true, sampleReceiveDir(), true, 512});
  QTRY_COMPARE(m_settingsCount, 1);

  m_client->sendFileSettings(payload::FileSettings{true, QStringLiteral("relative/dir"), true, 512});
  QTest::qWait(kWriteGapMs);
  QCOMPARE(m_settingsCount, 1);
  QCOMPARE(m_server->fileSettings().receiveDir, sampleReceiveDir());
}

void CoreIpcCommandTests::fileTransferState_withName_crossesThePipe()
{
  std::optional<payload::FileTransferState> received;
  const auto connection = connect(
      m_client.get(), &CoreIpcClient::commandReceived, [&received](const QString &command, const QString &args) {
        if (command == payload::Commands::FileTransferState) {
          received = payload::decodePayload<payload::FileTransferState>(args);
        }
      }
  );

  const payload::FileTransferState state{11,        payload::TransferStates::Received, 4096, 4096,
                                         QString(), QStringLiteral("报告 (2).txt")};
  m_server->broadcastCommand(payload::Commands::FileTransferState, payload::encodePayload(state));

  QTRY_VERIFY_WITH_TIMEOUT(received.has_value(), kTimeoutMs);
  QCOMPARE(received->id, state.id);
  QCOMPARE(received->state, payload::TransferStates::Received);
  QCOMPARE(received->transferred, state.transferred);
  QCOMPARE(received->size, state.size);
  QCOMPARE(received->name, state.name);

  QObject::disconnect(connection);
}

void CoreIpcCommandTests::fileCancel_withZeroId_isRejected()
{
  m_client->sendFileCancel(0);
  QTest::qWait(kWriteGapMs);
  QCOMPARE(m_cancelCount, 0);
}

void CoreIpcCommandTests::switchPause_aboveLimit_isRejected()
{
  m_client->sendSwitchPause(payload::MaxPauseSeconds + 1);
  QTest::qWait(kWriteGapMs);
  QCOMPARE(m_pauseCount, 0);
}

void CoreIpcCommandTests::switchPause_negative_isRejected()
{
  m_client->sendSwitchPause(-1);
  QTest::qWait(kWriteGapMs);
  QCOMPARE(m_pauseCount, 0);
}

void CoreIpcCommandTests::fileSend_withEmptyPath_isRejected()
{
  m_client->sendFile(payload::FileSend{QStringLiteral("pc-b"), QString()});
  QTest::qWait(kWriteGapMs);
  QCOMPARE(m_sendCount, 0);
}

void CoreIpcCommandTests::malformedPayload_isRejected()
{
  auto socket = connectRawClient();
  QVERIFY(socket->state() == QLocalSocket::ConnectedState);
  completeHandshake(*socket);

  writeAndFlush(*socket, QStringLiteral("fileCancel=not-base64!!"));
  QTest::qWait(kWriteGapMs);
  QCOMPARE(m_cancelCount, 0);

  // The server still serves the client after discarding the bad message.
  m_client->sendFileCancel(42);
  QTRY_COMPARE(m_cancelCount, 1);
}

void CoreIpcCommandTests::payloadWithStrayEquals_isRejected()
{
  auto socket = connectRawClient();
  QVERIFY(socket->state() == QLocalSocket::ConnectedState);
  completeHandshake(*socket);

  const auto payload = payload::encodePayload(payload::FileCancel{5});
  writeAndFlush(*socket, payload::Commands::FileCancel + QLatin1Char('=') + payload + QLatin1String("=extra"));
  QTest::qWait(kWriteGapMs);
  QCOMPARE(m_cancelCount, 0);

  m_client->sendFileCancel(42);
  QTRY_COMPARE(m_cancelCount, 1);
}

QTEST_GUILESS_MAIN(CoreIpcCommandTests)

#include "CoreIpcCommandTests.moc"
