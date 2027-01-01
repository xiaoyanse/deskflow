/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "deskflow/filetransfer/FileMessages.h"

#include <QCryptographicHash>

#include "deskflow/filetransfer/SendThrottle.h"

#include <cstdint>
#include <functional>
#include <string>

namespace deskflow::filetransfer {

/**
 * @brief DefaultCredit is the window credit a receiver grants by default.
 */
constexpr uint16_t DefaultCredit = 16;

/**
 * @brief AcceptResultOk is the FTAR result that accepts an offer.
 */
constexpr uint8_t AcceptResultOk = 0;

/**
 * @brief StallTimeoutSeconds is how long an offered or running transfer may go
 * without an acknowledgement or a window update before it is cancelled.
 */
constexpr double StallTimeoutSeconds = 30.0;

/**
 * @brief SenderState is the state of a transfer on the sending side.
 */
enum class SenderState : uint8_t
{
  Idle,
  Offering,
  Sending,
  Finished,
  Cancelled
};

/**
 * @brief CancelReason tells why a transfer ended early. The first four values
 * are the FTCL reasons on the wire; Declined means the peer refused the offer
 * and is never sent.
 */
enum class CancelReason : uint8_t
{
  User = 0,
  Error = 1,
  Stalled = 2,
  PeerGone = 3,
  Declined = 4
};

/**
 * @brief NoResult is reported by resultStatus while the peer has not answered
 * a finished transfer.
 */
constexpr uint8_t NoResult = 255;

/**
 * @brief SourceResult is what the source returned from one read.
 *
 * A read returns at most the requested number of bytes. endOfData means the
 * file has no bytes left after data. No data and no endOfData means that
 * nothing is available right now and the caller pumps again later. failed
 * means the file could not be read.
 */
struct SourceResult
{
  std::string data;
  bool endOfData = false;
  bool failed = false;
};

/**
 * @brief ReadCallback reads the next bytes of the file into data.
 */
using ReadCallback = std::function<SourceResult(uint32_t maxBytes)>;

/**
 * @brief OutputCallback receives one encoded message, code included.
 */
using OutputCallback = std::function<void(const std::string &bytes)>;

/**
 * @brief FileSender runs one transfer for the sending side: offer, then
 * chunks inside the window credit, then the end of the data with its digest.
 *
 * The sender reads nothing, writes nothing and tells no time itself; the
 * source, the output and the clock come from the caller. All times are in
 * seconds. The digest is taken while the chunks are sent.
 *
 * Sender rule: no more than credit chunks beyond the highest acknowledged
 * index. A lower credit stops the sending at once and leaves the chunks
 * already sent in flight; a higher one resumes it. One chunk is read ahead of
 * the window and waits there, so at most credit plus one chunks are held. The
 * caller pumps after it was told that the source has data again, and checks
 * the timeout on its timer. Messages of another transfer are ignored.
 */
class FileSender
{
public:
  FileSender(ReadCallback source, OutputCallback output, std::shared_ptr<SendThrottle> throttle = nullptr);
  FileSender(const FileSender &) = delete;
  FileSender &operator=(const FileSender &) = delete;

  /**
   * @brief offer sends the offer and waits for the answer. It fails when a
   * transfer is being offered or sent.
   */
  bool offer(const FileOfferMsg &msg, double now);

  /// @name Inputs
  /// Each one restarts the idle timer when it belongs to this transfer.
  //@{
  void onAccept(const FileAcceptMsg &msg, double now);
  void onWindowUpdate(const WindowUpdateMsg &msg, double now);
  void onAck(const FileAckMsg &msg, double now);
  /// onResult records the answer of the peer to a finished transfer.
  void onResult(const FileResultMsg &msg);
  /// onCancel ends the transfer the way the peer asked; nothing is sent.
  void onCancel(const FileCancelMsg &msg);
  /// cancel ends the transfer and tells the peer unless it is over already.
  void cancel(CancelReason reason, double now);
  /// pump sends what the window allows; call it when the source has data.
  void pump(double now);
  /// checkTimeout cancels the transfer that went idle for too long.
  void checkTimeout(double now);
  //@}

  /// @name Accessors
  //@{
  uint32_t transferId() const;
  uint32_t sentChunks() const;
  uint32_t ackedChunks() const;
  uint32_t inFlightChunks() const;
  uint16_t credit() const;
  SenderState state() const;
  /// cancelReason is meaningful only in the Cancelled state.
  CancelReason cancelReason() const;
  /// resultStatus is the FTDN status of a finished transfer, or NoResult.
  uint8_t resultStatus() const;
  //@}

private:
  void sendChunk(std::string data);
  void sendEnd();
  void fillWindow();
  bool readAhead();
  void markCancelled(CancelReason reason);
  void cancelWith(CancelReason reason);
  void restartTimer(double now);
  /// isStalled cancels an offered or running transfer that went idle too long.
  bool isStalled(double now);
  bool isSending(uint32_t transferId) const;
  bool isAwaitingAnswer(uint32_t transferId) const;
  void reset();

  template <typename Msg> void emit(const Msg &msg);

  ReadCallback m_source;
  OutputCallback m_output;
  QCryptographicHash m_hash{QCryptographicHash::Sha256};
  std::string m_prefetched;
  bool m_prefetchedLast = false;
  uint32_t m_transferId = 0;
  uint32_t m_sentChunks = 0;
  uint32_t m_ackedChunks = 0;
  uint16_t m_credit = 0;
  /// m_throttle is the shared bucket that caps how fast chunks leave; null,
  /// which is what tests get by default, sends without a cap.
  std::shared_ptr<SendThrottle> m_throttle;
  double m_lastActivity = 0.0;
  uint8_t m_resultStatus = NoResult;
  SenderState m_state = SenderState::Idle;
  CancelReason m_cancelReason = CancelReason::Error;
};

} // namespace deskflow::filetransfer
