/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "FileTransferController.h"

#include "gui/ipc/CoreIpcClient.h"

namespace deskflow::gui {

namespace payload = deskflow::ipc;

FileTransferController::FileTransferController(ipc::CoreIpcClient *client, QObject *parent)
    : QObject(parent),
      m_client{client}
{
  connect(m_client, &ipc::CoreIpcClient::commandReceived, this, &FileTransferController::onCommandReceived);
}

void FileTransferController::sendFile(const QString &target, const QString &path)
{
  m_client->sendFile(payload::FileSend{target, path});
}

void FileTransferController::cancelFile(quint32 id)
{
  m_client->sendFileCancel(id);
}

void FileTransferController::replyFileReceive(quint32 id, bool accept)
{
  m_client->sendFileReceiveReply(id, accept);
}

void FileTransferController::requestFileTargets()
{
  m_client->requestFileTargets();
}

void FileTransferController::setSwitchPause(int seconds)
{
  m_client->sendSwitchPause(seconds);
}

void FileTransferController::pauseSwitch()
{
  m_client->sendSwitchPause(payload::MaxPauseSeconds);
}

void FileTransferController::releaseSwitchPause()
{
  m_client->sendSwitchPause(0);
}

FileTransferStatus FileTransferController::transferStatus(quint32 id) const
{
  return m_statuses.value(id);
}

QList<quint32> FileTransferController::transferIds() const
{
  return m_statuses.keys();
}

QStringList FileTransferController::fileTargets() const
{
  return m_targets.targets;
}

int FileTransferController::targetEdges() const
{
  return m_targets.edges;
}

deskflow::ipc::FileReceiveRequest FileTransferController::receiveRequest() const
{
  return m_receiveRequest;
}

bool FileTransferController::isSwitchPaused() const
{
  return m_switchPauseState.paused;
}

int FileTransferController::switchPauseSecondsLeft() const
{
  return m_switchPauseState.secondsLeft;
}

void FileTransferController::onCommandReceived(const QString &command, const QString &args)
{
  if (command == payload::Commands::FileTransferState) {
    const auto state = payload::decodePayload<payload::FileTransferState>(args);
    if (!state) {
      qWarning().noquote() << QStringLiteral("invalid file transfer state: %1").arg(args);
      return;
    }
    const FileTransferStatus status{state->id, state->state, state->transferred, state->size, state->error};
    m_statuses.insert(state->id, status);
    Q_EMIT transferStatusUpdated(state->id, state->state, state->transferred, state->size, state->error);
  } else if (command == payload::Commands::FileTargets) {
    const auto targets = payload::decodePayload<payload::FileTargets>(args);
    if (!targets) {
      qWarning().noquote() << QStringLiteral("invalid file targets: %1").arg(args);
      return;
    }
    m_targets = *targets;
    Q_EMIT fileTargetsReceived(targets->targets, targets->edges);
  } else if (command == payload::Commands::FileReceiveRequest) {
    const auto request = payload::decodePayload<payload::FileReceiveRequest>(args);
    if (!request) {
      qWarning().noquote() << QStringLiteral("invalid file receive request: %1").arg(args);
      return;
    }
    m_receiveRequest = *request;
    Q_EMIT fileReceiveRequested(request->id, request->name, request->size);
  } else if (command == payload::Commands::SwitchPauseState) {
    const auto pause = payload::decodePayload<payload::SwitchPauseState>(args);
    if (!pause) {
      qWarning().noquote() << QStringLiteral("invalid switch pause state: %1").arg(args);
      return;
    }
    m_switchPauseState = *pause;
    Q_EMIT switchPauseUpdated(pause->paused, pause->secondsLeft);
  }
}

} // namespace deskflow::gui
