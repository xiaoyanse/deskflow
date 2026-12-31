/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "FileTransferController.h"

#include "gui/ipc/CoreIpcClient.h"

namespace deskflow::gui {

namespace payload = deskflow::ipc;

namespace {

/**
 * @brief MaxKeptResults caps the ended entries (finished, failed, cancelled, received) of the
 * status table. The table only shows recent results, so a peer that starts transfers without end
 * must not make the GUI grow without bound.
 */
constexpr int MaxKeptResults = 200;

/**
 * @brief isResult tells whether a state ends the transfer.
 */
bool isResult(const QString &state)
{
  using namespace payload;
  return state == TransferStates::Finished || state == TransferStates::Failed || state == TransferStates::Cancelled ||
         state == TransferStates::Received;
}

} // namespace

FileTransferController::FileTransferController(ipc::CoreIpcClient *client, QObject *parent)
    : QObject(parent),
      m_client{client}
{
  // the client is null until the core runs; the main window replaces the controller when it starts
  if (m_client) {
    connect(m_client, &ipc::CoreIpcClient::commandReceived, this, &FileTransferController::onCommandReceived);
  }
}

void FileTransferController::sendFile(const QString &target, const QString &path)
{
  if (!m_client) {
    return;
  }
  m_client->sendFile(payload::FileSend{target, path});
}

void FileTransferController::cancelFile(quint32 id)
{
  if (!m_client) {
    return;
  }
  m_client->sendFileCancel(id);
}

void FileTransferController::replyFileReceive(quint32 id, bool accept)
{
  if (!m_client) {
    return;
  }
  m_client->sendFileReceiveReply(id, accept);
}

void FileTransferController::requestFileTargets()
{
  if (!m_client) {
    return;
  }
  m_client->requestFileTargets();
}

void FileTransferController::setSwitchPause(int seconds)
{
  if (!m_client) {
    return;
  }
  m_client->sendSwitchPause(seconds);
}

void FileTransferController::pauseSwitch()
{
  if (!m_client) {
    return;
  }
  m_client->sendSwitchPause(payload::MaxPauseSeconds);
}

void FileTransferController::releaseSwitchPause()
{
  if (!m_client) {
    return;
  }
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
    onTransferState(args);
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

void FileTransferController::onTransferState(const QString &args)
{
  const auto state = payload::decodePayload<payload::FileTransferState>(args);
  if (!state) {
    qWarning().noquote() << QStringLiteral("invalid file transfer state: %1").arg(args);
    return;
  }
  storeTransferState(*state);
  Q_EMIT transferStatusUpdated(state->id, state->state, state->transferred, state->size, state->error, state->name);
}

/**
 * @brief storeTransferState keeps the newest results only; a transfer that reports a running
 * state again leaves the result order so that it is never evicted while it runs.
 */
void FileTransferController::storeTransferState(const payload::FileTransferState &state)
{
  const FileTransferStatus status{state.id, state.state, state.transferred, state.size, state.error, state.name};
  m_statuses.insert(state.id, status);

  const int position = m_resultOrder.indexOf(state.id);
  if (!isResult(state.state)) {
    if (position >= 0) {
      m_resultOrder.removeAt(position);
    }
    return;
  }
  if (position < 0) {
    m_resultOrder.append(state.id);
  }
  while (m_resultOrder.size() > MaxKeptResults) {
    m_statuses.remove(m_resultOrder.takeFirst());
  }
}

} // namespace deskflow::gui
