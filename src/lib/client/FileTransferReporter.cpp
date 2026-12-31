/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "client/FileTransferReporter.h"

#include "common/IpcPayload.h"

namespace deskflow::client {

namespace {

using reasons = ::deskflow::ipc::TransferReasons;

/**
 * @brief withCode makes the reason \p word, followed by " (code)" when \p code
 * is not zero.
 */
QString withCode(const QString &word, uint32_t code)
{
  return code == 0 ? word : QStringLiteral("%1 (%2)").arg(word).arg(QString::number(code));
}

} // namespace

QString failureReason(filetransfer::FileFailure failure, uint32_t detail)
{
  using filetransfer::FileFailure;
  switch (failure) {
  case FileFailure::Disabled:
    return reasons::Disabled;
  case FileFailure::Busy:
    return reasons::Busy;
  case FileFailure::Rejected:
    return withCode(reasons::PeerRejected, detail);
  case FileFailure::Cancelled:
    return reasons::Cancelled;
  case FileFailure::PeerCancelled:
    return withCode(reasons::PeerCancelled, detail);
  case FileFailure::Stalled:
    return reasons::Stalled;
  case FileFailure::PeerGone:
    return reasons::PeerGone;
  case FileFailure::DigestMismatch:
    return reasons::Digest;
  case FileFailure::Disk:
    return reasons::Disk;
  case FileFailure::NoResult:
    return reasons::NoResult;
  case FileFailure::InvalidData:
    return withCode(reasons::InvalidData, detail);
  case FileFailure::TooLarge:
    return reasons::TooLarge;
  }
  return reasons::Disk;
}

QString refusalReason(uint8_t answer)
{
  switch (answer) {
  case filetransfer::AnswerBusy:
    return reasons::Busy;
  case filetransfer::AnswerDenied:
    // An offer is denied unasked only while this computer asks first; an
    // endpoint that is off is told apart by the manager.
    return reasons::Ask;
  case filetransfer::AnswerTooLarge:
    return reasons::TooLarge;
  case filetransfer::AnswerNoSpace:
    return reasons::Disk;
  case filetransfer::AnswerAskTimedOut:
    // the peer never answered the offer, which is no refusal of it
    return reasons::Unanswered;
  case filetransfer::AnswerNoTarget:
    return reasons::NoTarget;
  case filetransfer::AnswerDeclined:
    return reasons::PeerRejected;
  case filetransfer::AnswerAsked:
    // not an end: the sender waits while the peer asks its user
    return reasons::Asked;
  case filetransfer::AnswerAccept:
    break;
  }
  return reasons::Disk;
}

} // namespace deskflow::client
