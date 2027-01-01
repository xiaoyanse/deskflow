/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2025-2026 Synergy App Ltd
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "CoreIpcServer.h"

#include "base/Log.h"
#include "common/Constants.h"
#include "common/Instance.h"

#include <QLocalSocket>

#include <optional>

namespace deskflow::core::ipc {

static CoreIpcServer *s_instance = nullptr;

CoreIpcServer::CoreIpcServer(QObject *parent) : IpcServer(parent, common::coreIpcName(), QStringLiteral("core"))
{
  assert(s_instance == nullptr);
  s_instance = this;
}

CoreIpcServer::CoreIpcServer(QObject *parent, const QString &socketName)
    : IpcServer(parent, socketName, QStringLiteral("core"))
{
  assert(s_instance == nullptr);
  s_instance = this;
}

CoreIpcServer &CoreIpcServer::instance()
{
  assert(s_instance != nullptr);
  return *s_instance;
}

bool CoreIpcServer::rejectBeforeHandshake(QLocalSocket *clientSocket, const QString &command)
{
  if (isClientHandshaken(clientSocket)) {
    return false;
  }
  // A command from a client that has not completed the hello exchange is ignored,
  // matching the file transfer design for the local channel.
  LOG_WARN("core ipc server rejected command before handshake: %s", command.toUtf8().constData());
  return true;
}

/**
 * @brief decodeArgs extracts and decodes the base64url payload of a command.
 *
 * A payload never contains '='; more than one '=' therefore means a malformed message.
 */
template <typename T> std::optional<T> decodeArgs(const QStringList &parts)
{
  if (parts.size() > 2) {
    return std::nullopt;
  }
  const auto args = parts.size() >= 2 ? parts.at(1) : QString();
  return payload::decodePayload<T>(args);
}

void CoreIpcServer::processCommand(QLocalSocket *clientSocket, const QString &command, const QStringList &parts)
{
  if (command == QStringLiteral("stop")) {
    LOG_DEBUG("core ipc server got stop message");
    writeToClientSocket(clientSocket, QStringLiteral("ok"));
    broadcastCommand(QStringLiteral("bye"));
    Q_EMIT stopProcessRequested();
    return;
  }

  if (command == payload::Commands::FileSettings) {
    if (rejectBeforeHandshake(clientSocket, command)) {
      return;
    }
    const auto settings = decodeArgs<payload::FileSettings>(parts);
    if (!settings) {
      LOG_WARN("core ipc server got invalid fileSettings payload");
      return;
    }
    // The pushed payload fills the value type; fields it does not carry
    // (windowAutoHideSeconds) keep their single-source defaults.
    filetransfer::FileSettings next;
    next.enabled = settings->enabled;
    next.receiveDir = settings->receiveDir;
    next.askBeforeReceive = settings->askBeforeReceive;
    next.maxSizeMb = static_cast<int>(settings->maxSizeMb);
    next.pasteEnabled = settings->pasteEnabled;
    if (!filetransfer::isValidMaxSizeMb(settings->maxSizeMb) || !next.isValid()) {
      LOG_WARN("core ipc server got out-of-range fileSettings payload");
      return;
    }
    LOG_DEBUG("core ipc server got fileSettings (enabled: %d, maxSizeMb: %d)", next.enabled ? 1 : 0, next.maxSizeMb);
    m_fileSettings = next;
    m_hasFileSettings = true;
    Q_EMIT fileSettingsReceived(m_fileSettings);
    return;
  }

  if (command == payload::Commands::FileSend) {
    if (rejectBeforeHandshake(clientSocket, command)) {
      return;
    }
    const auto file = decodeArgs<payload::FileSend>(parts);
    if (!file) {
      LOG_WARN("core ipc server got invalid fileSend payload");
      return;
    }
    LOG_DEBUG("core ipc server got fileSend (target: %s)", file->target.toUtf8().constData());
    Q_EMIT fileSendRequested(*file);
    return;
  }

  if (command == payload::Commands::FileCancel) {
    if (rejectBeforeHandshake(clientSocket, command)) {
      return;
    }
    const auto cancel = decodeArgs<payload::FileCancel>(parts);
    if (!cancel) {
      LOG_WARN("core ipc server got invalid fileCancel payload");
      return;
    }
    LOG_DEBUG("core ipc server got fileCancel (id: %u)", cancel->id);
    Q_EMIT fileCancelRequested(cancel->id);
    return;
  }

  if (command == payload::Commands::FileTargetsRequest) {
    if (rejectBeforeHandshake(clientSocket, command)) {
      return;
    }
    if (parts.size() > 2 || (parts.size() == 2 && !parts.at(1).isEmpty())) {
      LOG_WARN("core ipc server got invalid fileTargetsRequest payload");
      return;
    }
    LOG_DEBUG("core ipc server got fileTargetsRequest");
    Q_EMIT fileTargetsRequested();
    return;
  }

  if (command == payload::Commands::FileReceiveReply) {
    if (rejectBeforeHandshake(clientSocket, command)) {
      return;
    }
    const auto reply = decodeArgs<payload::FileReceiveReply>(parts);
    if (!reply) {
      LOG_WARN("core ipc server got invalid fileReceiveReply payload");
      return;
    }
    LOG_DEBUG("core ipc server got fileReceiveReply (id: %u, accept: %d)", reply->id, reply->accept ? 1 : 0);
    Q_EMIT fileReceiveReplyRequested(reply->id, reply->accept);
    return;
  }

  if (command == payload::Commands::SwitchPause) {
    if (rejectBeforeHandshake(clientSocket, command)) {
      return;
    }
    const auto pause = decodeArgs<payload::SwitchPause>(parts);
    if (!pause) {
      LOG_WARN("core ipc server got invalid switchPause payload");
      return;
    }
    LOG_DEBUG("core ipc server got switchPause (seconds: %d)", pause->seconds);
    Q_EMIT switchPauseRequested(pause->seconds);
    return;
  }

  LOG_WARN("core ipc server got unknown command: %s", command.toUtf8().constData());
}

} // namespace deskflow::core::ipc
