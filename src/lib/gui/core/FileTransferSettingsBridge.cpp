/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "FileTransferSettingsBridge.h"

#include "common/Settings.h"
#include "gui/ipc/CoreIpcClient.h"

#include <QStandardPaths>

namespace deskflow::gui {

namespace {
const auto kFileTransferKeyPrefix = QStringLiteral("fileTransfer/");
}

FileTransferSettingsBridge::FileTransferSettingsBridge(QObject *parent) : QObject(parent)
{
  connect(Settings::instance(), &Settings::settingsChanged, this, [this](const QString &key) {
    if (!key.startsWith(kFileTransferKeyPrefix)) {
      return;
    }
    pushSettings();
  });
}

deskflow::ipc::FileSettings FileTransferSettingsBridge::fileTransferSettings()
{
  deskflow::ipc::FileSettings settings;
  settings.enabled = Settings::value(Settings::FileTransfer::Enabled).toBool();
  settings.receiveDir = fileTransferReceiveDir();
  settings.askBeforeReceive = Settings::value(Settings::FileTransfer::AskBeforeReceive).toBool();
  settings.maxSizeMb = Settings::value(Settings::FileTransfer::MaxSizeMb).toLongLong();
  settings.pasteEnabled = Settings::value(Settings::FileTransfer::PasteEnabled).toBool();
  return settings;
}

QString FileTransferSettingsBridge::fileTransferReceiveDir()
{
  // the core only accepts an absolute path, so the empty setting is resolved here
  const auto dir = Settings::value(Settings::FileTransfer::ReceiveDir).toString();
  if (!dir.isEmpty()) {
    return dir;
  }

  const auto download = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
  return download.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::HomeLocation) : download;
}

void FileTransferSettingsBridge::watchClient(ipc::CoreIpcClient *client)
{
  if (m_client == client) {
    return;
  }

  m_client = client;
  connect(client, &ipc::CoreIpcClient::connected, this, [this, client] {
    // a replaced client can still deliver a late signal; only the watched one pushes
    if (m_client == client) {
      pushSettingsIfEnabled();
    }
  });
}

void FileTransferSettingsBridge::pushSettings()
{
  if (!m_client) {
    qDebug("not sending file transfer settings, no core ipc client");
    return;
  }

  // the base client refuses to send while it is not connected
  m_client->sendFileSettings(fileTransferSettings());
}

void FileTransferSettingsBridge::pushSettingsIfEnabled()
{
  // the core starts with the feature off, so an off switch needs no message on (re)connect
  if (!Settings::value(Settings::FileTransfer::Enabled).toBool()) {
    qDebug("not sending file transfer settings, feature is off");
    return;
  }

  pushSettings();
}

} // namespace deskflow::gui
