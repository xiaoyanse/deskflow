/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "deskflow/filetransfer/FileMessages.h"

#include <QCryptographicHash>
#include <QString>

#include <cstdint>
#include <functional>
#include <string>

namespace deskflow::filetransfer {

/**
 * @brief OutputCallback receives one encoded message, code included.
 */
using OutputCallback = std::function<void(const std::string &bytes)>;

/**
 * @brief Answer values of the FTAR message that the receiver sends.
 */
constexpr uint8_t AnswerAccept = 0;
constexpr uint8_t AnswerBusy = 1;
constexpr uint8_t AnswerNoSpace = 4;

/**
 * @brief TransferResult values of the FTDN status byte.
 */
constexpr uint8_t TransferResultOk = 0;
constexpr uint8_t TransferResultDigest = 1;
constexpr uint8_t TransferResultDisk = 2;
constexpr uint8_t TransferResultCancelled = 3;
constexpr uint8_t TransferResultStalled = 4;
constexpr uint8_t TransferResultPeerGone = 5;

/**
 * @brief ChunkIdleTimeoutSeconds is how long an active transfer may go
 * without a chunk while the credit is above zero.
 */
constexpr double ChunkIdleTimeoutSeconds = 30.0;

/**
 * @brief ZeroCreditHeartbeatSeconds is the interval at which the receiver
 * repeats the zero-credit window update while it holds the credit at zero.
 */
constexpr double ZeroCreditHeartbeatSeconds = 10.0;

/**
 * @brief ZeroCreditStuckSeconds is the total time the credit may stay at zero
 * before the transfer fails as disk stuck.
 */
constexpr double ZeroCreditStuckSeconds = 300.0;

/**
 * @brief ReceiverState is the state of a transfer on the receiving side.
 */
enum class ReceiverState : uint8_t
{
  Idle,
  Receiving,
  Finished,
  Cancelled,
  Failed
};

/**
 * @brief ReceiverSink is the pluggable file the receiver writes to. The temp
 * file exists from openTemp until renameTemp or discardTemp; the final name is
 * chosen only at renameTemp, which must not overwrite an existing file.
 */
struct ReceiverSink
{
  /// openTemp reserves the temp file; false means it could not be created.
  std::function<bool()> openTemp;
  /// write appends bytes to the temp file; false means the write failed.
  std::function<bool(const char *data, uint32_t size)> write;
  /// nameExists tells whether a final name is already taken.
  std::function<bool(const QString &)> nameExists;
  /// renameTemp closes the temp file and renames it; false means it failed.
  std::function<bool(const QString &)> renameTemp;
  /// discardTemp closes and removes the temp file, whatever its state.
  std::function<void()> discardTemp;
};

/**
 * @brief FileReceiver runs one transfer for the receiving side: answer the
 * offer, write and acknowledge chunks, check the digest, then land the file
 * under a name that does not overwrite.
 *
 * The receiver opens no file and tells no time itself; the sink and the output
 * come from the caller. The caller parses the stream and feeds the messages
 * in, and sends what the receiver emits. Messages of another transfer, and
 * messages that arrive late or out of order, are ignored. The digest is taken
 * while the chunks are written. The declared size is counted on the stream;
 * one byte more than the declared size cancels the transfer with reason 1.
 */
class FileReceiver
{
public:
  FileReceiver(ReceiverSink sink, OutputCallback output);
  FileReceiver(const FileReceiver &) = delete;
  FileReceiver &operator=(const FileReceiver &) = delete;

  /// @name Inputs
  /// Each one carries the current time in seconds; the clock comes from the
  /// caller, so tests feed a fake one.
  //@{
  /// onOffer answers an offer; a second offer while one is active is busy.
  void onOffer(const FileOfferMsg &msg, double now = 0.0);
  /// onChunk writes a chunk of the active transfer and acknowledges it. A
  /// negative now means the arrival time is unknown and leaves the idle
  /// clock untouched.
  void onChunk(const FileChunkMsg &msg, double now = -1.0);
  /// onDataEnd checks digest and chunk count, then lands the file.
  void onDataEnd(const FileDataEndMsg &msg);
  /// onCancel cleans up a transfer the peer cancelled and reports it.
  void onCancel(const FileCancelMsg &msg);
  /// onWindowUpdate applies a window update from the peer; one of another
  /// transfer is discarded. It does not answer.
  void onWindowUpdate(const WindowUpdateMsg &msg, double now);
  /// setCredit changes the advertised window credit and tells the peer with a
  /// window update. It is ignored when nothing is being received or the
  /// credit is unchanged.
  void setCredit(uint16_t credit, double now);
  /// tick advances time from the caller's timer. While the credit is 0 it
  /// counts the seconds toward the zero-credit limit and repeats the
  /// zero-credit update every 10 seconds; otherwise it fails a transfer that
  /// has seen no chunk for 30 seconds.
  void tick(double now);
  //@}

  /// @name Accessors
  //@{
  uint32_t transferId() const;
  uint64_t receivedBytes() const;
  uint32_t receivedChunks() const;
  /// credit is the window credit currently in force for the sender.
  uint16_t credit() const;
  ReceiverState state() const;
  /// finalName is meaningful only in the Finished state.
  const QString &finalName() const;
  //@}

private:
  template <typename Msg> void emit(const Msg &msg);
  /// fail drops the temp file and reports the status of a broken transfer.
  void fail(uint8_t status);
  /// applyCredit puts a new credit in force; raising reopens the window from
  /// what has arrived, lowering keeps it, so chunks already in flight stay
  /// writable.
  void applyCredit(uint16_t credit, double now);
  /// accountTime adds the seconds since the last accounting to the total
  /// zero-credit time when the credit is at zero.
  void accountTime(double now);

  ReceiverSink m_sink;
  OutputCallback m_output;
  QCryptographicHash m_hash{QCryptographicHash::Sha256};
  uint32_t m_transferId = 0;
  std::string m_offeredName;
  uint64_t m_declaredBytes = 0;
  uint64_t m_receivedBytes = 0;
  uint32_t m_receivedChunks = 0;
  /// m_ceiling is the number of chunks the transfer may still receive.
  uint32_t m_ceiling = 0;
  uint16_t m_credit = 0;
  double m_lastNow = 0.0;
  double m_lastChunkTime = 0.0;
  double m_lastWindowSent = 0.0;
  double m_zeroCreditTotal = 0.0;
  QString m_finalName;
  ReceiverState m_state = ReceiverState::Idle;
};

} // namespace deskflow::filetransfer
