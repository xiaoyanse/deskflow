/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "gui/core/CoreProcess.h"

#include "common/IpcPayload.h"
#include "common/Settings.h"
#include "gui/core/FileTransferSettingsBridge.h"
#include "gui/ipc/CoreIpcClient.h"

#include <QDir>
#include <QPair>
#include <QTest>

namespace {

using namespace deskflow::ipc;
using deskflow::gui::CoreProcess;
using deskflow::gui::FileTransferSettingsBridge;
using deskflow::gui::ipc::CoreIpcClient;

/**
 * @brief RecordingClient captures the commands instead of writing them to a pipe.
 */
class RecordingClient : public CoreIpcClient
{
public:
  RecordingClient() = default;
  explicit RecordingClient(QObject *parent) : CoreIpcClient(parent)
  {
    // do nothing
  }

  QList<QPair<QString, QString>> m_commands;

  void emitConnected()
  {
    Q_EMIT connected();
  }

protected:
  void sendCommand(const QString &command, const QString &argument) override
  {
    m_commands.append({command, argument});
  }
};

/**
 * @brief TestCoreProcess injects the recording client and exposes the connect
 *        wiring so a test can simulate a finished handshake.
 */
class TestCoreProcess : public CoreProcess
{
public:
  explicit TestCoreProcess(const ServerConfig &serverConfig) : CoreProcess(serverConfig)
  {
    // do nothing
  }

  RecordingClient *recordingClient() const
  {
    return m_recordingClient;
  }

  void simulateCoreIpcClientStart()
  {
    connectCoreIpcClient();
  }

protected:
  CoreIpcClient *makeCoreIpcClient() override
  {
    m_recordingClient = new RecordingClient(this);
    return m_recordingClient;
  }

private:
  RecordingClient *m_recordingClient = nullptr;
};

} // namespace

class CoreProcessTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void init();
  // Tests are run in order top to bottom
  void fileSettings_arePushedAfterConnected();
  void fileSettings_areNotPushedAtConnectWhenDisabled();
  void fileSettings_arePushedOnSettingsChangeWhileConnected();
  void fileSettings_arePushedAgainOnReconnect();
  void fileSettings_resolveEmptyReceiveDirToAnAbsoluteFolder();

private:
  inline static const QString m_settingsPathTemp = QStringLiteral("tmp/test");
  inline static const QString m_settingsFile = QStringLiteral("%1/Deskflow.conf").arg(m_settingsPathTemp);
  inline static const QString m_stateFile = QStringLiteral("%1/Deskflow.state").arg(m_settingsPathTemp);
};

void CoreProcessTests::init()
{
  Settings::setSettingsFile(m_settingsFile);
  Settings::setStateFile(m_stateFile);
  Settings::restoreDefaultSettings();
}

void CoreProcessTests::fileSettings_arePushedAfterConnected()
{
  Settings::setValue(Settings::FileTransfer::Enabled, true);
  Settings::setValue(Settings::FileTransfer::ReceiveDir, QStringLiteral("D:/ft receive"));
  Settings::setValue(Settings::FileTransfer::AskBeforeReceive, true);
  Settings::setValue(Settings::FileTransfer::MaxSizeMb, 123);

  ServerConfig serverConfig;
  TestCoreProcess process(serverConfig);
  process.simulateCoreIpcClientStart();
  QVERIFY(process.recordingClient());
  process.recordingClient()->emitConnected();

  const auto &commands = process.recordingClient()->m_commands;
  QCOMPARE(commands.size(), 1);
  QCOMPARE(commands.constFirst().first, Commands::FileSettings);
  QVERIFY(!commands.constFirst().second.isEmpty());

  const auto settings = decodePayload<FileSettings>(commands.constFirst().second);
  QVERIFY(settings.has_value());
  QCOMPARE(settings->enabled, true);
  QCOMPARE(settings->receiveDir, QStringLiteral("D:/ft receive"));
  QCOMPARE(settings->askBeforeReceive, true);
  QCOMPARE(settings->maxSizeMb, qint64(123));
}

void CoreProcessTests::fileSettings_areNotPushedAtConnectWhenDisabled()
{
  // the master switch is off by default and init() restored the defaults
  ServerConfig serverConfig;
  TestCoreProcess process(serverConfig);
  process.simulateCoreIpcClientStart();
  process.recordingClient()->emitConnected();

  QCOMPARE(process.recordingClient()->m_commands.size(), 0);
}

void CoreProcessTests::fileSettings_arePushedOnSettingsChangeWhileConnected()
{
  Settings::setValue(Settings::FileTransfer::Enabled, true);

  ServerConfig serverConfig;
  TestCoreProcess process(serverConfig);
  process.simulateCoreIpcClientStart();
  process.recordingClient()->emitConnected();
  process.recordingClient()->m_commands.clear();

  // a change while connected pushes again, also when it turns the feature off
  Settings::setValue(Settings::FileTransfer::MaxSizeMb, 512);
  QCOMPARE(process.recordingClient()->m_commands.size(), 1);
  const auto raise = decodePayload<FileSettings>(process.recordingClient()->m_commands.constFirst().second);
  QVERIFY(raise.has_value());
  QCOMPARE(raise->enabled, true);
  QCOMPARE(raise->maxSizeMb, qint64(512));

  process.recordingClient()->m_commands.clear();
  Settings::setValue(Settings::FileTransfer::Enabled, false);
  QCOMPARE(process.recordingClient()->m_commands.size(), 1);
  const auto lower = decodePayload<FileSettings>(process.recordingClient()->m_commands.constFirst().second);
  QVERIFY(lower.has_value());
  QCOMPARE(lower->enabled, false);
}

void CoreProcessTests::fileSettings_arePushedAgainOnReconnect()
{
  Settings::setValue(Settings::FileTransfer::Enabled, true);

  ServerConfig serverConfig;
  TestCoreProcess process(serverConfig);
  process.simulateCoreIpcClientStart();
  process.recordingClient()->emitConnected();
  QCOMPARE(process.recordingClient()->m_commands.size(), 1);

  // a restart of the core creates a fresh client; after its handshake the settings go out again
  process.simulateCoreIpcClientStart();
  process.recordingClient()->m_commands.clear();
  process.recordingClient()->emitConnected();
  QCOMPARE(process.recordingClient()->m_commands.size(), 1);

  const auto settings = decodePayload<FileSettings>(process.recordingClient()->m_commands.constFirst().second);
  QVERIFY(settings.has_value());
  QCOMPARE(settings->enabled, true);
}

void CoreProcessTests::fileSettings_resolveEmptyReceiveDirToAnAbsoluteFolder()
{
  // ReceiveDir is empty by default; the core only accepts an absolute path
  const auto settings = FileTransferSettingsBridge::fileTransferSettings();
  QVERIFY(!settings.receiveDir.isEmpty());
  QCOMPARE(QDir(settings.receiveDir).isAbsolute(), true);

  Settings::setValue(Settings::FileTransfer::ReceiveDir, QStringLiteral("D:/ft receive"));
  QCOMPARE(FileTransferSettingsBridge::fileTransferSettings().receiveDir, QStringLiteral("D:/ft receive"));
}

QTEST_GUILESS_MAIN(CoreProcessTests)

#include "CoreProcessTests.moc"
