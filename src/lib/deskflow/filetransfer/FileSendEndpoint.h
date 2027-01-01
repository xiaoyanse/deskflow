/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "deskflow/filetransfer/FileEncodedMessages.h"
#include "deskflow/filetransfer/FileMessageSink.h"
#include "deskflow/filetransfer/FileSendEngine.h"
#include "deskflow/filetransfer/FileSessionTypes.h"
#include "deskflow/filetransfer/FileSettings.h"
#include "deskflow/filetransfer/FileTransferWorker.h"

#include <QString>

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace deskflow::filetransfer {

/**
 * @brief SendReports is how FileSendEndpoint tells its owner what happened.
 * Every report is made on the thread of the endpoint, inside the call or the
 * engine report that caused it. A request that could not start reports the id
 * 0.
 */
struct SendReports
{
  /// progress: the bytes the peer acknowledged so far, and the size offered.
  Report<uint32_t, uint64_t, uint64_t> progress;
  /// finished: the peer landed the file under the final name it reports.
  Report<uint32_t, const QString &> finished;
  /// cancelled: the transfer was cancelled on this computer.
  Report<uint32_t> cancelled;
  /// failed: the detail is the protocol code that came with the failure, 0
  /// when there is none.
  Report<uint32_t, FileFailure, uint32_t> failed;
  /// asked: the peer is asking its user about the transfer, which goes on
  /// until its final answer.
  Report<uint32_t> asked;
};

/**
 * @brief FileSendEndpoint runs the transfers this end of a connection sends
 * to the peer, one at a time.
 *
 * sendFile() offers a file and hands its source to a send engine, which
 * reads the file and emits the messages of the sender; this end passes them
 * to the sink and feeds the answers of the peer back to the engine. The id
 * of every transfer is the next number of this connection and direction. A
 * request that cannot start is refused at once and reported the same way as
 * a transfer that fails. The owner calls tick() from a timer and abort()
 * when the connection ends.
 *
 * The object is used on one thread. The engine reports on that thread; the
 * worker engine gets them there through its queued signals. When a transfer
 * ends the engine is released inside the report it raised, so an engine that
 * reports from inside one of its inputs must be through with its work when
 * the event is raised.
 */
class FileSendEndpoint
{
public:
  /**
   * @param out where the messages of this end go.
   * @param engineFactory makes the engine of each transfer.
   * @param clock tells the seconds of a monotonic clock.
   */
  FileSendEndpoint(FileMessageSink &out, SendEngineFactory engineFactory, Clock clock = steadyNow);
  FileSendEndpoint(const FileSendEndpoint &) = delete;
  FileSendEndpoint &operator=(const FileSendEndpoint &) = delete;
  ~FileSendEndpoint();

  /// @name Settings
  //@{
  /// setEnabled turns file transfer on or off. Turning it off cancels the
  /// transfer that is being sent.
  void setEnabled(bool enabled);
  bool isEnabled() const;
  /// setMaxSizeBytes sets the largest file this end offers.
  void setMaxSizeBytes(uint64_t bytes);
  uint64_t maxSizeBytes() const;
  void setEngineFactory(SendEngineFactory engineFactory);
  void setReports(SendReports reports);
  //@}

  /// @name Actions of this computer
  //@{
  /**
   * @brief sendFile offers a file of \p size bytes and streams it from \p
   * source once the peer accepts. \p fileName is the last element of the
   * path that reaches the peer. A request that is refused here is reported
   * through the failed report with the id 0 and leaves nothing on the wire.
   * @return false when the request was refused.
   */
  bool sendFile(const QString &fileName, uint64_t size, ReadCallback source);
  /**
   * @brief sendFileAs offers a file of \p size bytes under \p transferId, the
   * number the caller made, and streams it from \p source once the peer
   * accepts. It is for an offer that answers a request of the peer, which
   * knows that number already. What sendFile refuses is refused here too, the
   * largest file included; but a refusal is reported to nobody, as the caller
   * answers the request itself: \p refusal tells why, and is empty once the
   * offer went out. The number 0 is refused. Later offers of this end start
   * after the highest number that went out, so none of them repeats it.
   * @return false when the request was refused.
   */
  bool sendFileAs(
      uint32_t transferId, const QString &fileName, uint64_t size, ReadCallback source,
      std::optional<FileFailure> &refusal);
  /// setOfferTarget names the computer every offer of this end is made for
  /// after: empty, the default, is the peer itself. The name is put on the
  /// offer when it leaves this end, as the engine knows nothing of it; only
  /// the proxies of 1.11 carry it on the wire.
  void setOfferTarget(const QString &targetName);
  /// cancel stops the transfer that is being sent and tells the peer.
  void cancel();
  /// abort cleans up after the connection ended; nothing is sent.
  void abort();
  //@}

  /// @name Messages of the peer
  //@{
  void onAccept(const FileAcceptMsg &msg);
  void onWindowUpdate(const WindowUpdateMsg &msg);
  void onAck(const FileAckMsg &msg);
  /// onResult takes the answer of the peer to the data that was sent.
  void onResult(const FileResultMsg &msg);
  /// onCancel ends the transfer the peer cancelled.
  void onCancel(const FileCancelMsg &msg);
  /// tick advances time: it gives up on a peer that never reports the
  /// outcome of the data it received.
  void tick();
  //@}

  /// @name State
  //@{
  /// isActive tells whether a transfer is offered or being sent.
  bool isActive() const;
  /// isAwaitingResult tells whether the data was sent and the peer has not
  /// reported yet.
  bool isAwaitingResult() const;
  /// transferId is the id of the running transfer, 0 when there is none.
  uint32_t transferId() const;
  /// lastWireId is the id the last offer on this connection used, 0 when
  /// none was sent yet; it survives the end of a transfer, so an owner that
  /// numbers offers of its own never repeats one of these.
  uint32_t lastWireId() const;
  /**
   * @brief noteWireId notes that the offer \p id went to the peer under the
   * numbering of this end although this end did not make it, so that none of
   * its own offers repeats it. Only while this end is idle.
   */
  void noteWireId(uint32_t id);
  uint64_t bytesAcked() const;
  //@}

private:
  enum class State
  {
    Idle,
    Active,
    AwaitingResult
  };

  /// onMessage sends what the engine emitted and notes the size of a chunk.
  void onMessage(const std::string &bytes);
  /// onEnded reports what the engine ended with.
  void onEnded(uint8_t state, uint8_t cancelReason, uint8_t resultStatus);
  /// onResultStatus reports the status the peer sent after the data.
  void onResultStatus(uint8_t status);
  /// cancelledOutcome tells how a cancelled transfer is reported: no failure
  /// for a cancel of this computer, otherwise the failure and its detail.
  std::pair<std::optional<FileFailure>, uint32_t> cancelledOutcome(CancelReason reason) const;
  /// settle releases the engine and makes the endpoint free for the next
  /// transfer. It runs inside the report of the engine, so an input that
  /// raised a report must not touch the engine after it.
  void settle();
  /// engineEvents makes the callbacks of a transfer, bound to its id.
  SendEngineEvents engineEvents(uint32_t transferId);
  /// isCurrent tells whether an id is that of the running transfer.
  bool isCurrent(uint32_t transferId) const;
  /// refusalFor tells why a request of \p size bytes cannot start, or nothing.
  std::optional<FileFailure> refusalFor(uint64_t size) const;
  /// startTransfer offers \p size bytes of \p fileName under \p transferId and
  /// hands \p source to the engine; the checks are made before it. Nothing is
  /// reported here: \p refusal is Disk when no engine could be made, and empty
  /// once the offer went out.
  /// @return false when nothing was offered.
  bool startTransfer(
      uint32_t transferId, const QString &fileName, uint64_t size, ReadCallback source,
      std::optional<FileFailure> &refusal);

  FileMessageSink &m_out;
  std::string m_offerTarget;
  SendEngineFactory m_engineFactory;
  const Clock m_clock;
  SendReports m_reports;
  State m_state = State::Idle;
  uint32_t m_nextTransferId = 1;
  uint32_t m_transferId = 0;
  /// m_lastWireId is the id the last offer carried; settle does not clear it.
  uint32_t m_lastWireId = 0;
  std::unique_ptr<FileSendEngine> m_engine;
  /// m_chunkSizes holds the length of every chunk that was sent, so an
  /// acknowledgement can be turned into bytes.
  std::vector<uint16_t> m_chunkSizes;
  uint32_t m_ackedChunks = 0;
  uint64_t m_totalBytes = 0;
  uint64_t m_maxSizeBytes = maxBytesOfMb(kMaxSizeMbDefault);
  /// m_rejectAnswer is the FTAR result the peer refused the offer with.
  uint8_t m_rejectAnswer = 0;
  /// m_peerCancelReason is the reason of the FTCL the peer sent, if it did.
  std::optional<uint8_t> m_peerCancelReason;
  std::string m_finalName;
  /// m_waitingSince is when the data was sent, in seconds of the clock.
  double m_waitingSince = 0.0;
  bool m_enabled = false;
};

} // namespace deskflow::filetransfer
