/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2025-2026 Synergy App Ltd
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "IpcClient.h"

#include "common/IpcPayload.h"

#include <QObject>

namespace deskflow::gui::ipc {

namespace payload = ::deskflow::ipc;

class CoreIpcClient : public IpcClient
{
  Q_OBJECT

public:
  explicit CoreIpcClient(QObject *parent = nullptr);
  // Tests use a pipe name of their own so that a running core cannot answer them.
  explicit CoreIpcClient(QObject *parent, const QString &socketName);

  void sendStop();
  void sendFileSettings(const payload::FileSettings &settings);
  void sendFile(const payload::FileSend &file);
  void sendFileCancel(quint32 id);
  void requestFileTargets();
  void sendFileReceiveReply(quint32 id, bool accept);
  void sendSwitchPause(int seconds);

Q_SIGNALS:
  void commandReceived(const QString &command, const QString &args);

protected:
  void processCommand(const QString &command, const QStringList &parts) override;

  /**
   * @brief sendCommand sends a command with a base64url payload argument.
   */
  virtual void sendCommand(const QString &command, const QString &argument);
};

} // namespace deskflow::gui::ipc
