/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "deskflow/filetransfer/FileEncodedMessages.h"
#include "deskflow/filetransfer/FileMessageSink.h"
#include "deskflow/filetransfer/FileSessionTypes.h"
#include "deskflow/filetransfer/FileSettings.h"
#include "deskflow/filetransfer/FileTransferWorker.h"

#include <QString>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace deskflow::filetransfer {

/**
 * @brief SinkFactory makes the sink a transfer is written to. It is called
 * only after an offer was accepted, so a refused offer touches no file. The
 * openTemp of the sink reserves the temp file; false there is reported to the
 * peer as no space.
 */
using SinkFactory = std::function<ReceiverSink()>;

/**
 * @brief ReceiveReports is how FileReceiveEndpoint tells its owner what
 * happened. Every report is made on the thread of the endpoint, inside the
 * call that caused it.
 */
struct ReceiveReports
{
  /// progress: the bytes written and acknowledged so far.
  Report<uint32_t, uint64_t, uint64_t> progress;
  /// finished: a file landed under the final name.
  Report<uint32_t, const QString &> finished;
  /// cancelled: the transfer was cancelled on this computer.
  Report<uint32_t> cancelled;
  /// failed: the detail is the protocol code that came with the failure, 0
  /// when there is none.
  Report<uint32_t, FileFailure, uint32_t> failed;
  /// offerRefused: an offer was answered without accepting it; the last two
  /// are the FTAR result and the name the peer offered.
  Report<uint32_t, uint8_t, const QString &> offerRefused;
};

/**
 * @brief FileReceiveEndpoint runs the transfers the peer sends to this end of
 * a connection.
 *
 * Each message of the peer is handed in as it was parsed. An offer is
 * answered at once by the switch, the size limit and whether a transfer is
 * already running; an accepted offer drives a FileReceiver until the file
 * lands or the transfer fails. Ids grow with every answered offer of a
 * connection, so an offer that repeats an answered id, and any message of a
 * transfer that is not running, is ignored. Times come from the clock of the
 * endpoint; the owner calls tick() from a timer, and abort() when the
 * connection ends.
 */
class FileReceiveEndpoint
{
public:
  /**
   * @param out where the answers of this end go.
   * @param sinkFactory makes the sink of an accepted transfer.
   * @param clock tells the seconds of a monotonic clock.
   */
  FileReceiveEndpoint(FileMessageSink &out, SinkFactory sinkFactory, Clock clock = steadyNow);
  FileReceiveEndpoint(const FileReceiveEndpoint &) = delete;
  FileReceiveEndpoint &operator=(const FileReceiveEndpoint &) = delete;
  ~FileReceiveEndpoint();

  /// @name Settings
  //@{
  /// setEnabled turns file transfer on or off. Turning it off cancels the
  /// transfer that is being received.
  void setEnabled(bool enabled);
  bool isEnabled() const;
  /// setMaxSizeBytes sets the largest file an offer may declare.
  void setMaxSizeBytes(uint64_t bytes);
  uint64_t maxSizeBytes() const;
  void setSinkFactory(SinkFactory sinkFactory);
  void setReports(ReceiveReports reports);
  //@}

  /// @name Messages of the peer
  //@{
  /// onOffer answers an offer: the id counts as answered and the transfer
  /// runs here. While the feature is off the answer is AnswerDenied and no
  /// file is touched. An owner that asks first holds the offer back and
  /// calls this only once the user agreed.
  void onOffer(const FileOfferMsg &msg);
  void onChunk(const FileChunkMsg &msg);
  void onDataEnd(const FileDataEndMsg &msg);
  /// onCancel ends the transfer the peer cancelled.
  void onCancel(const FileCancelMsg &msg);
  /// onWindowUpdate applies a window update of the peer.
  void onWindowUpdate(const WindowUpdateMsg &msg);
  /// rejectOffer answers an offer without receiving it; the id counts as
  /// answered, so another offer with it is ignored. \p answer is an FTAR
  /// result other than accept; it becomes busy while a transfer runs.
  void rejectOffer(const FileOfferMsg &msg, uint8_t answer);
  /// setCredit changes the window credit of the running transfer.
  void setCredit(uint16_t credit);
  /// tick advances time: it fails a transfer without chunks, and checks the
  /// limit on a credit of zero.
  void tick();
  //@}

  /// @name Actions of this computer
  //@{
  /// cancel drops the transfer that is being received and tells the peer.
  void cancel();
  /// abort cleans up after the connection ended; nothing is sent.
  void abort();
  //@}

  /// @name State
  //@{
  bool isReceiving() const;
  /// transferId is the id of the running transfer, 0 when there is none.
  uint32_t transferId() const;
  uint64_t receivedBytes() const;
  /// totalBytes is the size the running offer declared.
  uint64_t totalBytes() const;
  /// isAnswered tells whether an offer with \p offerId counts as answered,
  /// so another with it is ignored: its own, or one of a later number.
  bool isAnswered(uint32_t offerId) const;
  /// lastOfferId is the number of the last offer answered here, 0 if none was.
  uint32_t lastOfferId() const
  {
    return m_lastOfferId.value_or(0);
  }
  //@}

private:
  /// onOutput sends what the receiver emits and reads its outcome.
  void onOutput(const std::string &bytes);
  /// onAccept reports an offer the receiver refused: its temp file could not
  /// be reserved.
  void onAccept(const FileAcceptMsg &msg);
  /// onResult reports the result the receiver sent to the peer.
  void onResult(const FileResultMsg &msg);
  /// onSentCancel reports the cancel the receiver sent for an overrun.
  void onSentCancel(const FileCancelMsg &msg);
  /// refuse answers an offer without a transfer and reports it.
  void refuse(const FileOfferMsg &msg, uint8_t answer);
  /// drop releases the receiver; the temp file is left to the caller.
  void drop();
  /// isCurrent tells whether a message belongs to the running transfer.
  bool isCurrent(uint32_t transferId) const;

  FileMessageSink &m_out;
  SinkFactory m_sinkFactory;
  const Clock m_clock;
  ReceiveReports m_reports;
  /// m_receiver runs the current transfer and stays until the next offer
  /// after it ended, so a late chunk is ignored by the receiver itself.
  std::unique_ptr<FileReceiver> m_receiver;
  /// m_file is the sink of m_receiver. It is kept so this computer can drop
  /// the temp file when it cancels, which FileReceiver has no entry for.
  ReceiverSink m_file;
  std::optional<uint32_t> m_lastOfferId;
  std::string m_offeredName;
  uint64_t m_maxSizeBytes = maxBytesOfMb(kMaxSizeMbDefault);
  uint64_t m_totalBytes = 0;
  /// m_peerCancelReason is the reason of the FTCL the peer sent, if it did.
  std::optional<uint8_t> m_peerCancelReason;
  bool m_enabled = false;
};

} // namespace deskflow::filetransfer
