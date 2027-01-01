/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "deskflow/filetransfer/FileReceiver.h"
#include "deskflow/filetransfer/FileSender.h"

#include <QString>

#include <cstdint>
#include <functional>
#include <utility>

namespace deskflow::filetransfer {

/**
 * @brief Answer values of the FTAR message that a session layer sends when it
 * refuses an offer itself, before a FileReceiver is involved. AnswerAccept,
 * AnswerBusy and AnswerNoSpace live in FileReceiver.h.
 */
constexpr uint8_t AnswerDenied = 2;
constexpr uint8_t AnswerTooLarge = 3;
constexpr uint8_t AnswerAskTimedOut = 5;
/// AnswerNoTarget says the relay found no computer of the offered name.
constexpr uint8_t AnswerNoTarget = 6;
/// AnswerDeclined says the peer declined the offer of its own will.
constexpr uint8_t AnswerDeclined = 7;
/// AnswerAsked says the peer is asking its user; it is not an end, and a
/// final answer follows it.
constexpr uint8_t AnswerAsked = 8;

/**
 * @brief FileFailure classifies why a transfer ended without landing. The
 * first five are refusals and endings the session layer decides itself; the
 * rest repeat what the peer or the file system reported.
 */
enum class FileFailure : uint8_t
{
  /// The feature is off on this computer.
  Disabled = 1,
  /// A transfer is already running on this connection and direction.
  Busy = 2,
  /// The peer refused the offer; the detail is the FTAR result.
  Rejected = 3,
  /// The user of this computer cancelled the transfer.
  Cancelled = 4,
  /// The peer cancelled the transfer; the detail is the FTCL reason.
  PeerCancelled = 5,
  /// Nothing arrived from the peer for too long.
  Stalled = 6,
  /// The connection went down, or the relay lost the other end.
  PeerGone = 7,
  /// The digest or the chunk count did not match what was sent.
  DigestMismatch = 8,
  /// The temp file, the rename or the source of the sender failed.
  Disk = 9,
  /// The data was sent and the peer never reported the outcome.
  NoResult = 10,
  /// The stream carried more bytes than the offer declared.
  InvalidData = 11,
  /// The file is larger than the limit of this computer.
  TooLarge = 12
};

/**
 * @brief PasteReasons are the reason words of a paste transfer that failed on
 *        the computer the content was copied on; they travel in the error of a
 *        failed transfer state, like the words of TransferReasons.
 */
struct PasteReasons
{
  inline static const QString NoAnswer = QStringLiteral("paste-no-answer");
  inline static const QString Expired = QStringLiteral("paste-expired");
  inline static const QString Used = QStringLiteral("paste-used");
  inline static const QString Changed = QStringLiteral("paste-changed");
  inline static const QString SourceOff = QStringLiteral("paste-source-off");
  inline static const QString Unreadable = QStringLiteral("paste-unreadable");
  inline static const QString Aborted = QStringLiteral("paste-aborted");
};

/**
 * @brief maxBytesOfMb converts a limit in whole megabytes to bytes.
 */
constexpr uint64_t maxBytesOfMb(int megaBytes)
{
  return static_cast<uint64_t>(megaBytes) * 1024 * 1024;
}

/**
 * @brief Report is one way an endpoint tells its owner what happened. A
 * report that is not set is not made.
 */
template <typename... Args> using Report = std::function<void(Args...)>;

/**
 * @brief makeReport calls \p report when it is set. The callback is copied
 * first, so a report that replaces itself while it runs is safe.
 */
template <typename... Args, typename... CallArgs> void makeReport(const Report<Args...> &report, CallArgs &&...args)
{
  if (report) {
    const Report<Args...> running = report;
    running(std::forward<CallArgs>(args)...);
  }
}

} // namespace deskflow::filetransfer
