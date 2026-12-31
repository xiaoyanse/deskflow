/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "FileTransferNotifier.h"

#include "common/IpcPayload.h"
#include "common/Settings.h"
#include "gui/core/FileTransferController.h"

#include <QDebug>

namespace deskflow::gui {

namespace payload = deskflow::ipc;

namespace {

/**
 * @brief FailureMergeWindowMs merges repeated failures of the same file inside
 *        this window into one message.
 */
constexpr qint64 FailureMergeWindowMs = 10 * 1000;

} // namespace

FileTransferNotifier::FileTransferNotifier(FileTransferController *controller, QObject *parent)
    : QObject(parent),
      m_controller{controller}
{
  m_clock.start();
  connect(
      m_controller, &FileTransferController::transferStatusUpdated, this, &FileTransferNotifier::onTransferStatusUpdated
  );
  connect(
      m_controller, &FileTransferController::fileReceiveRequested, this, &FileTransferNotifier::onFileReceiveRequested
  );
}

void FileTransferNotifier::setShowMessage(const ShowMessage &showMessage)
{
  m_showMessage = showMessage;
}

QString FileTransferNotifier::failureText(const QString &error)
{
  using namespace payload;

  // a reason can carry a protocol result code, e.g. "peer-rejected (5)"; the word is what maps
  const auto word = error.section(QLatin1Char(' '), 0, 0);

  if (word == TransferReasons::Disabled) {
    return tr("File transfer is turned off on this computer");
  }
  if (word == TransferReasons::Busy) {
    return tr("The other computer is busy");
  }
  if (word == TransferReasons::TooLarge) {
    return tr("The file exceeds the size limit");
  }
  if (word == TransferReasons::NoTarget) {
    return tr("The target computer was not found");
  }
  if (word == TransferReasons::OldVersion) {
    return tr("The other computer runs a version without file transfer");
  }
  if (word == TransferReasons::PeerRejected) {
    return tr("The other computer declined the transfer");
  }
  if (word == TransferReasons::PeerCancelled) {
    return tr("The other computer cancelled the transfer");
  }
  if (word == TransferReasons::Cancelled) {
    return tr("The transfer was cancelled");
  }
  if (word == TransferReasons::Stalled) {
    return tr("The transfer stalled");
  }
  if (word == TransferReasons::PeerGone) {
    return tr("The other computer disconnected");
  }
  if (word == TransferReasons::Digest) {
    return tr("The received file failed the integrity check");
  }
  if (word == TransferReasons::Disk) {
    return tr("Not enough disk space for the received file");
  }
  if (word == TransferReasons::NoResult) {
    return tr("The transfer ended without a result");
  }
  if (word == TransferReasons::InvalidData) {
    return tr("The received file contained invalid data");
  }
  if (word == TransferReasons::Ask) {
    return tr("The other computer wants to be asked first");
  }

  // an unknown word shows as it is
  return error;
}

void FileTransferNotifier::onTransferStatusUpdated(
    quint32 id, const QString &state, qint64 transferred, qint64 size, const QString &error, const QString &name
)
{
  Q_UNUSED(transferred);
  Q_UNUSED(size);

  // running states only tell the direction; they never notify
  if (state == payload::TransferStates::Sending || state == payload::TransferStates::Receiving) {
    m_directions.insert(id, state);
    return;
  }

  if (state == payload::TransferStates::Received) {
    m_directions.remove(id);
    showReceived(id, name);
    return;
  }

  if (state == payload::TransferStates::Failed) {
    // a transfer that never ran here is treated as incoming, so its user is not left guessing
    const bool outgoing = m_directions.value(id) == payload::TransferStates::Sending;
    m_directions.remove(id);
    if (!outgoing) {
      showFailure(id, name, error);
    }
    return;
  }

  // finished and cancelled end silently
  m_directions.remove(id);
}

void FileTransferNotifier::onFileReceiveRequested(quint32 id, const QString &name, qint64 size)
{
  Q_UNUSED(name);
  Q_UNUSED(size);

  // the user was asked about this transfer, so a success needs no second message
  m_askedIds.insert(id);
}

void FileTransferNotifier::showReceived(quint32 id, const QString &name)
{
  if (!notifyOnReceive() || m_notifiedIds.contains(id) || m_askedIds.contains(id)) {
    return;
  }

  if (!m_showMessage) {
    qDebug("not showing receive notification, no message callback");
    return;
  }

  m_notifiedIds.insert(id);
  const auto file = name.isEmpty() ? tr("an unnamed file") : name;
  m_showMessage(tr("File received"), tr("Received file: %1").arg(file));
}

void FileTransferNotifier::showFailure(quint32 id, const QString &name, const QString &error)
{
  if (!notifyOnReceive() || m_notifiedIds.contains(id)) {
    return;
  }

  if (!m_showMessage) {
    qDebug("not showing failure notification, no message callback");
    return;
  }

  // repeated failures of the same file merge into the first message inside the window
  if (!name.isEmpty()) {
    const qint64 now = m_clock.elapsed();
    const qint64 last = m_lastFailureMs.value(name, -1);
    if (last >= 0 && now - last < FailureMergeWindowMs) {
      return;
    }
    m_lastFailureMs.insert(name, now);
  }

  m_notifiedIds.insert(id);
  m_showMessage(tr("File transfer failed"), failureText(error));
}

bool FileTransferNotifier::notifyOnReceive() const
{
  return Settings::value(Settings::FileTransfer::NotifyOnReceive).toBool();
}

} // namespace deskflow::gui
