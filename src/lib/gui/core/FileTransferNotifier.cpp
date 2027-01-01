/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "FileTransferNotifier.h"

#include "common/IpcPayload.h"
#include "common/Settings.h"
#include "gui/core/FileTransferController.h"
#include "deskflow/filetransfer/FileSessionTypes.h"

#include <utility>

#include <QDebug>

#include <QCoreApplication>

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
  using PasteReasons = deskflow::filetransfer::PasteReasons;

  // a reason can carry a protocol result code, e.g. "peer-rejected (5)"; the word is what maps
  const auto word = error.section(QLatin1Char(' '), 0, 0);

  // the only place that turns a reason word into text; every display reads it here
  // QT_TR_NOOP keeps every text a literal, so the translation tools can find it
  const std::pair<QString, const char *> table[] = {
      {TransferReasons::Disabled, QT_TR_NOOP("File transfer is turned off on this computer")},
      {TransferReasons::Busy, QT_TR_NOOP("The other computer is busy")},
      {TransferReasons::TooLarge, QT_TR_NOOP("The file exceeds the size limit")},
      {TransferReasons::NoTarget, QT_TR_NOOP("The target computer was not found")},
      {TransferReasons::OldVersion, QT_TR_NOOP("The other computer runs a version without file transfer")},
      {TransferReasons::PeerRejected, QT_TR_NOOP("The other computer declined the transfer")},
      {TransferReasons::PeerCancelled, QT_TR_NOOP("The other computer cancelled the transfer")},
      {TransferReasons::Cancelled, QT_TR_NOOP("The transfer was cancelled")},
      {TransferReasons::Stalled, QT_TR_NOOP("The transfer stalled")},
      {TransferReasons::PeerGone, QT_TR_NOOP("The other computer disconnected")},
      {TransferReasons::Digest, QT_TR_NOOP("The received file failed the integrity check")},
      {TransferReasons::Disk, QT_TR_NOOP("Not enough disk space for the received file")},
      {TransferReasons::NoResult, QT_TR_NOOP("The transfer ended without a result")},
      {TransferReasons::InvalidData, QT_TR_NOOP("The received file contained invalid data")},
      {TransferReasons::Ask, QT_TR_NOOP("The other computer wants to be asked first")},
      {PasteReasons::NoAnswer, QT_TR_NOOP("The other computer did not answer")},
      {PasteReasons::Expired, QT_TR_NOOP("The copied content expired; copy it again on the other computer")},
      {PasteReasons::Used, QT_TR_NOOP("The copied content was already used; copy it again on the other computer")},
      {PasteReasons::Changed, QT_TR_NOOP("The file changed on the other computer")},
      {PasteReasons::SourceOff, QT_TR_NOOP("The other computer has paste file transfer turned off")},
      {PasteReasons::Unreadable, QT_TR_NOOP("The file could not be read on the other computer")},
      {PasteReasons::Aborted, QT_TR_NOOP("The paste was cancelled")},
  };
  for (const auto &[reason, text] : table) {
    if (word == reason) {
      return tr(text);
    }
  }

  // a word this version does not know never shows as a code
  return tr("Transfer failed");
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
