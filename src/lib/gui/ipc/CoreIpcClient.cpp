/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2025-2026 Synergy App Ltd
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "CoreIpcClient.h"

#include "common/Constants.h"
#include "common/Instance.h"

#include <QString>

namespace deskflow::gui::ipc {

CoreIpcClient::CoreIpcClient(QObject *parent) : IpcClient(parent, common::coreIpcName(), QStringLiteral("core"))
{
  // do nothing
}

CoreIpcClient::CoreIpcClient(QObject *parent, const QString &socketName)
    : IpcClient(parent, socketName, QStringLiteral("core"))
{
  // do nothing
}

void CoreIpcClient::sendStop()
{
  // Also sent while a handshake is rejected for a version mismatch, to ask that server to stop.
  sendControlMessage(QStringLiteral("stop"));
}

void CoreIpcClient::sendFileSettings(const payload::FileSettings &settings)
{
  sendCommand(payload::Commands::FileSettings, payload::encodePayload(settings));
}

void CoreIpcClient::sendFile(const payload::FileSend &file)
{
  sendCommand(payload::Commands::FileSend, payload::encodePayload(file));
}

void CoreIpcClient::sendFileCancel(quint32 id)
{
  sendCommand(payload::Commands::FileCancel, payload::encodePayload(payload::FileCancel{id}));
}

void CoreIpcClient::requestFileTargets()
{
  sendCommand(payload::Commands::FileTargetsRequest, QString());
}

void CoreIpcClient::sendFileReceiveReply(quint32 id, bool accept)
{
  sendCommand(payload::Commands::FileReceiveReply, payload::encodePayload(payload::FileReceiveReply{id, accept}));
}

void CoreIpcClient::sendSwitchPause(int seconds)
{
  sendCommand(payload::Commands::SwitchPause, payload::encodePayload(payload::SwitchPause{seconds}));
}

void CoreIpcClient::sendCommand(const QString &command, const QString &argument)
{
  sendMessage(command + QLatin1Char('=') + argument);
}

void CoreIpcClient::processCommand(const QString &command, const QStringList &parts)
{
  const auto args = parts.size() >= 2 ? parts.at(1) : QString();
  Q_EMIT commandReceived(command, args);
}

} // namespace deskflow::gui::ipc
