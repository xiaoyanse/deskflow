/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "common/IpcPayload.h"

#include <QObject>
#include <QPointer>

namespace deskflow::gui {

namespace ipc {
class CoreIpcClient;
}

/**
 * @brief FileTransferSettingsBridge pushes the file transfer settings to the core:
 *        after the handshake, again whenever a file transfer settings key changes,
 *        and after every reconnect (the fresh core ipc client is watched then).
 */
class FileTransferSettingsBridge : public QObject
{
  Q_OBJECT

public:
  explicit FileTransferSettingsBridge(QObject *parent = nullptr);

  /**
   * @brief fileTransferSettings reads the current file transfer settings as the
   *        payload pushed to the core after the handshake.
   */
  static deskflow::ipc::FileSettings fileTransferSettings();

  /**
   * @brief watchClient starts pushing to this client; the settings go out when its
   *        handshake completes. Call it again with the fresh client after a reconnect.
   */
  void watchClient(ipc::CoreIpcClient *client);

private:
  void pushSettings();
  void pushSettingsIfEnabled();
  static QString fileTransferReceiveDir();

  QPointer<ipc::CoreIpcClient> m_client;
};

} // namespace deskflow::gui
