/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "ServerFileWords.h"

#include "common/IpcPayload.h"

#include "deskflow/filetransfer/FileMessages.h"

#include <QByteArray>
#include <QString>

namespace deskflow::server {

namespace proto = ::deskflow::filetransfer;
namespace payload = ::deskflow::ipc;

namespace fileWords {

QString sending()
{
  return payload::TransferStates::Sending;
}

QString receiving()
{
  return payload::TransferStates::Receiving;
}

QString finished()
{
  return payload::TransferStates::Finished;
}

QString received()
{
  return payload::TransferStates::Received;
}

QString failed()
{
  return payload::TransferStates::Failed;
}

QString cancelled()
{
  return payload::TransferStates::Cancelled;
}

QString withCode(const QString &word, uint32_t code)
{
  return QStringLiteral("%1 (%2)").arg(word).arg(code);
}

QString reason(proto::FileFailure failure, uint32_t detail)
{
  using proto::FileFailure;
  switch (failure) {
  case FileFailure::Disabled:
    return payload::TransferReasons::Disabled;
  case FileFailure::Busy:
    return payload::TransferReasons::Busy;
  case FileFailure::Rejected:
    // the code is what the peer answered, and is the reason itself
    return withCode(payload::TransferReasons::PeerRejected, detail);
  case FileFailure::Cancelled:
    return payload::TransferReasons::Cancelled;
  case FileFailure::PeerCancelled:
    // the code is the reason the peer gave; zero is the user's own
    return withCode(payload::TransferReasons::PeerCancelled, detail);
  case FileFailure::Stalled:
    return payload::TransferReasons::Stalled;
  case FileFailure::PeerGone:
    return payload::TransferReasons::PeerGone;
  case FileFailure::DigestMismatch:
    return payload::TransferReasons::Digest;
  case FileFailure::Disk:
    return payload::TransferReasons::Disk;
  case FileFailure::NoResult:
    return payload::TransferReasons::NoResult;
  case FileFailure::InvalidData:
    return payload::TransferReasons::InvalidData;
  case FileFailure::TooLarge:
    return payload::TransferReasons::TooLarge;
  }
  return payload::TransferReasons::Disk;
}

QString displayName(const QString &name)
{
  // one unit at a time; a character outside the basic plane is two units,
  // a surrogate pair, which is kept together: a half of it is not printable
  QString printable;
  for (qsizetype i = 0; i < name.size(); ++i) {
    const QChar unit = name.at(i);
    if (unit.isHighSurrogate() && i + 1 < name.size() && name.at(i + 1).isLowSurrogate()) {
      printable += unit;
      printable += name.at(i + 1);
      ++i;
      continue;
    }
    // a line or paragraph separator counts as printable, but breaks the line
    const auto category = unit.category();
    if (unit.isPrint() && category != QChar::Separator_Line && category != QChar::Separator_Paragraph) {
      printable += unit;
    }
  }
  const QByteArray bytes = printable.toUtf8();
  if (bytes.size() <= static_cast<qsizetype>(deskflow::filetransfer::MaxFileNameBytes)) {
    return printable;
  }
  // cut before the limit, not inside a multi-byte character
  qsizetype cut = static_cast<qsizetype>(deskflow::filetransfer::MaxFileNameBytes);
  while ((static_cast<unsigned char>(bytes.at(cut)) & 0xc0) == 0x80) {
    --cut;
  }
  return QString::fromUtf8(bytes.left(cut));
}

QString refusalReason(uint8_t answer, bool asked)
{
  if (asked) {
    return payload::TransferReasons::Ask;
  }
  switch (answer) {
  case proto::AnswerDenied:
    return payload::TransferReasons::Disabled;
  case proto::AnswerBusy:
    return payload::TransferReasons::Busy;
  case proto::AnswerTooLarge:
    return payload::TransferReasons::TooLarge;
  case proto::AnswerNoSpace:
    return payload::TransferReasons::Disk;
  case proto::AnswerAskTimedOut:
    // the peer never answered the offer, which is no refusal of it
    return payload::TransferReasons::Unanswered;
  case proto::AnswerNoTarget:
    return payload::TransferReasons::NoTarget;
  case proto::AnswerDeclined:
    return payload::TransferReasons::PeerRejected;
  case proto::AnswerAsked:
    // not an end: the sender waits while the peer asks its user
    return payload::TransferReasons::Asked;
  }
  return withCode(payload::TransferReasons::PeerRejected, answer);
}

} // namespace fileWords
} // namespace deskflow::server
