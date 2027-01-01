/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "gui/core/FileTransferSettingsBridge.h"

#include "common/IpcPayload.h"
#include "common/Settings.h"
#include "gui/ipc/CoreIpcClient.h"

#include <QDir>
#include <QPair>
#include <QTest>

namespace {

using namespace deskflow::ipc;
using deskflow::gui::FileTransferSettingsBridge;
using deskflow::gui::ipc::CoreIpcClient;

/**
 * @brief RecordingClient captures the commands instead of writing them to a pipe.
 */
class RecordingClient : public CoreIpcClient
{
public:
  RecordingClient() = default;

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

} // namespace

class FileTransferSettingsBridgeTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void init();
  // Tests are run in order top to bottom
  void settings_arePushedAfterConnected();
  void settings_areNotPushedAtConnectWhenDisabled();
  void settings_arePushedOnSettingsChangeWhileConnected();
  void settings_arePushedThroughTheFreshClientAfterReconnect();
  void settings_changeWithoutAClientIsHarmless();
  void settings_resolveEmptyReceiveDirToAnAbsoluteFolder();

private:
  inline static const QString m_settingsPathTemp = QStringLiteral("tmp/test");
  inline static const QString m_settingsFile = QStringLiteral("%1/Deskflow.conf").arg(m_settingsPathTemp);
  inline static const QString m_stateFile = QStringLiteral("%1/Deskflow.state").arg(m_settingsPathTemp);
};

void FileTransferSettingsBridgeTests::init()
{
  Settings::setSettingsFile(m_settingsFile);
  Settings::setStateFile(m_stateFile);
  Settings::restoreDefaultSettings();
}

void FileTransferSettingsBridgeTests::settings_arePushedAfterConnected()
{
  Settings::setValue(Settings::FileTransfer::Enabled, true);
  Settings::setValue(Settings::FileTransfer::ReceiveDir, QStringLiteral("D:/ft receive"));
  Settings::setValue(Settings::FileTransfer::AskBeforeReceive, true);
  Settings::setValue(Settings::FileTransfer::MaxSizeMb, 123);
  Settings::setValue(Settings::FileTransfer::PasteEnabled, true);

  RecordingClient client;
  FileTransferSettingsBridge bridge;
  bridge.watchClient(&client);
  client.emitConnected();

  QCOMPARE(client.m_commands.size(), 1);
  QCOMPARE(client.m_commands.constFirst().first, Commands::FileSettings);

  const auto settings = decodePayload<FileSettings>(client.m_commands.constFirst().second);
  QVERIFY(settings.has_value());
  QCOMPARE(settings->enabled, true);
  QCOMPARE(settings->receiveDir, QStringLiteral("D:/ft receive"));
  QCOMPARE(settings->askBeforeReceive, true);
  QCOMPARE(settings->maxSizeMb, qint64(123));
  QCOMPARE(settings->pasteEnabled, true);
}

void FileTransferSettingsBridgeTests::settings_areNotPushedAtConnectWhenDisabled()
{
  // the master switch is off by default and init() restored the defaults
  RecordingClient client;
  FileTransferSettingsBridge bridge;
  bridge.watchClient(&client);
  client.emitConnected();

  QCOMPARE(client.m_commands.size(), 0);
}

void FileTransferSettingsBridgeTests::settings_arePushedOnSettingsChangeWhileConnected()
{
  Settings::setValue(Settings::FileTransfer::Enabled, true);

  RecordingClient client;
  FileTransferSettingsBridge bridge;
  bridge.watchClient(&client);
  client.emitConnected();
  client.m_commands.clear();

  // a change while connected pushes again, also when it turns the feature off
  Settings::setValue(Settings::FileTransfer::MaxSizeMb, 512);
  QCOMPARE(client.m_commands.size(), 1);
  const auto raise = decodePayload<FileSettings>(client.m_commands.constFirst().second);
  QVERIFY(raise.has_value());
  QCOMPARE(raise->maxSizeMb, qint64(512));

  client.m_commands.clear();
  Settings::setValue(Settings::FileTransfer::Enabled, false);
  QCOMPARE(client.m_commands.size(), 1);
  const auto lower = decodePayload<FileSettings>(client.m_commands.constFirst().second);
  QVERIFY(lower.has_value());
  QCOMPARE(lower->enabled, false);
}

void FileTransferSettingsBridgeTests::settings_arePushedThroughTheFreshClientAfterReconnect()
{
  Settings::setValue(Settings::FileTransfer::Enabled, true);

  RecordingClient oldClient;
  RecordingClient newClient;
  FileTransferSettingsBridge bridge;
  bridge.watchClient(&oldClient);
  oldClient.emitConnected();

  bridge.watchClient(&newClient);
  oldClient.emitConnected(); // a late signal from the replaced client must not push through it
  QCOMPARE(newClient.m_commands.size(), 0);

  newClient.emitConnected();
  QCOMPARE(newClient.m_commands.size(), 1);
  const auto settings = decodePayload<FileSettings>(newClient.m_commands.constFirst().second);
  QVERIFY(settings.has_value());
  QCOMPARE(settings->enabled, true);
}

void FileTransferSettingsBridgeTests::settings_changeWithoutAClientIsHarmless()
{
  FileTransferSettingsBridge bridge;
  Settings::setValue(Settings::FileTransfer::MaxSizeMb, 512);
}

void FileTransferSettingsBridgeTests::settings_resolveEmptyReceiveDirToAnAbsoluteFolder()
{
  const auto settings = FileTransferSettingsBridge::fileTransferSettings();
  QVERIFY(!settings.receiveDir.isEmpty());
  QCOMPARE(QDir(settings.receiveDir).isAbsolute(), true);

  Settings::setValue(Settings::FileTransfer::ReceiveDir, QStringLiteral("D:/ft receive"));
  QCOMPARE(FileTransferSettingsBridge::fileTransferSettings().receiveDir, QStringLiteral("D:/ft receive"));
}

QTEST_GUILESS_MAIN(FileTransferSettingsBridgeTests)

#include "FileTransferSettingsBridgeTests.moc"
