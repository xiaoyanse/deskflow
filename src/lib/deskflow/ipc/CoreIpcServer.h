/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2025-2026 Synergy App Ltd
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "IpcServer.h"
#include "common/IpcPayload.h"
#include "deskflow/filetransfer/FileSettings.h"

#include <QObject>
#include <QSet>

class QLocalSocket;

namespace deskflow::core::ipc {

namespace payload = ::deskflow::ipc;

class CoreIpcServer : public IpcServer
{
  Q_OBJECT

public:
  explicit CoreIpcServer(QObject *parent);
  // Tests use a pipe name of their own so that a running core cannot interfere.
  explicit CoreIpcServer(QObject *parent, const QString &socketName);

  static CoreIpcServer &instance();

  // The settings in force: all off until a handshaken client sends fileSettings.
  const filetransfer::FileSettings &fileSettings() const
  {
    return m_fileSettings;
  }

  // Whether a handshaken client ever sent fileSettings. Until then the stored
  // settings are the defaults, not what anyone chose: the startup seed stands.
  bool hasFileSettings() const
  {
    return m_hasFileSettings;
  }

Q_SIGNALS:
  void fileSettingsReceived(const filetransfer::FileSettings &settings);
  void fileSendRequested(const payload::FileSend &file);
  void fileCancelRequested(quint32 id);
  void fileTargetsRequested();
  void fileReceiveReplyRequested(quint32 id, bool accept);
  void switchPauseRequested(int seconds);

private:
  void processCommand(QLocalSocket *clientSocket, const QString &command, const QStringList &parts) override;
  bool rejectBeforeHandshake(QLocalSocket *clientSocket, const QString &command);

  filetransfer::FileSettings m_fileSettings;
  bool m_hasFileSettings{false};
};

} // namespace deskflow::core::ipc
