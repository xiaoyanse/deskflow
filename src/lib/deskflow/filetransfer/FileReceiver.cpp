/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/filetransfer/FileReceiver.h"

#include "deskflow/filetransfer/FileNames.h"
// DefaultCredit and CancelReason are protocol-wide and live with the sender,
// the only home the shared constants have today.
#include "deskflow/filetransfer/FileSender.h"

#include <QByteArray>
#include <QByteArrayView>

#include <algorithm>
#include <utility>

namespace deskflow::filetransfer {

namespace {

/**
 * @brief BufferStream is a write-only stream that keeps what is written, so a
 * message is encoded with the same code as on a socket.
 */
class BufferStream : public deskflow::IStream
{
public:
  const std::string &bytes() const
  {
    return m_bytes;
  }

  void close() override
  {
  }

  uint32_t read(void *, uint32_t) override
  {
    return 0;
  }

  void write(const void *buffer, uint32_t n) override
  {
    m_bytes.append(static_cast<const char *>(buffer), n);
  }

  void flush() override
  {
  }

  void shutdownInput() override
  {
  }

  void shutdownOutput() override
  {
  }

  void *getEventTarget() const override
  {
    return const_cast<BufferStream *>(this);
  }

  bool isReady() const override
  {
    return false;
  }

  uint32_t getSize() const override
  {
    return 0;
  }

private:
  std::string m_bytes;
};

} // namespace

FileReceiver::FileReceiver(ReceiverSink sink, OutputCallback output)
    : m_sink(std::move(sink)),
      m_output(std::move(output))
{
}

template <typename Msg> void FileReceiver::emit(const Msg &msg)
{
  BufferStream buffer;
  encode(buffer, msg);
  m_output(buffer.bytes());
}

void FileReceiver::fail(uint8_t status)
{
  m_state = ReceiverState::Failed;
  m_sink.discardTemp();
  emit(FileResultMsg{m_transferId, status, std::string()});
}

void FileReceiver::onOffer(const FileOfferMsg &msg, double now)
{
  if (msg.transferId == 0) {
    return;
  }
  if (m_state == ReceiverState::Receiving) {
    // One active transfer per connection; a different offer is refused busy
    // and a repeated one is ignored.
    if (msg.transferId != m_transferId) {
      emit(FileAcceptMsg{msg.transferId, AnswerBusy, 0});
    }
    return;
  }

  m_transferId = msg.transferId;
  m_offeredName = msg.fileName;
  m_declaredBytes = joinFileSize(msg.sizeHigh, msg.sizeLow);
  m_receivedBytes = 0;
  m_receivedChunks = 0;
  m_credit = DefaultCredit;
  m_ceiling = DefaultCredit;
  m_lastNow = now;
  m_lastChunkTime = now;
  m_lastWindowSent = now;
  m_zeroCreditTotal = 0.0;
  m_finalName.clear();
  m_hash.reset();
  m_state = ReceiverState::Idle;

  if (!m_sink.openTemp()) {
    emit(FileAcceptMsg{msg.transferId, AnswerNoSpace, 0});
    return;
  }

  m_state = ReceiverState::Receiving;
  emit(FileAcceptMsg{msg.transferId, AnswerAccept, DefaultCredit});
}

void FileReceiver::onChunk(const FileChunkMsg &msg, double now)
{
  if (m_state != ReceiverState::Receiving || msg.transferId != m_transferId) {
    return;
  }

  if (msg.chunkIndex != m_receivedChunks || msg.chunkIndex >= m_ceiling) {
    // A chunk beyond the window that was in force when it was sent is
    // discarded without an answer (design 4); so is one out of order.
    return;
  }

  if (m_receivedBytes + msg.data.size() > m_declaredBytes) {
    // One byte more than the declared size ends the transfer (design 5).
    m_state = ReceiverState::Failed;
    m_sink.discardTemp();
    emit(FileCancelMsg{m_transferId, static_cast<uint8_t>(CancelReason::Error)});
    return;
  }

  if (!m_sink.write(msg.data.data(), static_cast<uint32_t>(msg.data.size()))) {
    fail(TransferResultDisk);
    return;
  }

  m_hash.addData(QByteArrayView(msg.data.data(), static_cast<qsizetype>(msg.data.size())));
  m_receivedBytes += msg.data.size();
  emit(FileAckMsg{m_transferId, msg.chunkIndex});
  ++m_receivedChunks;
  if (m_credit > 0) {
    // The ceiling slides with every acknowledged chunk, so the stream moves
    // past the first window; it never shrinks, so the chunks already in
    // flight stay writable after a lowering of the credit (design 4).
    m_ceiling = (std::max)(m_ceiling, m_receivedChunks + m_credit);
  }
  if (now >= 0.0) {
    m_lastChunkTime = now;
  }
}

void FileReceiver::onDataEnd(const FileDataEndMsg &msg)
{
  if (m_state != ReceiverState::Receiving || msg.transferId != m_transferId) {
    return;
  }

  const QByteArray digest = m_hash.result();
  // The digest bytes are compared as the unsigned values they are; a plain
  // comparison would promote the signed char of the byte array and never
  // match a byte above 127.
  const bool matches = msg.chunkCount == m_receivedChunks && m_receivedBytes == m_declaredBytes &&
                       msg.digest.size() == static_cast<size_t>(digest.size()) &&
                       std::equal(msg.digest.begin(), msg.digest.end(), digest.begin(), [](uint8_t sent, char stored) {
                         return sent == static_cast<uint8_t>(stored);
                       });
  if (!matches) {
    fail(TransferResultDigest);
    return;
  }

  // The final name is chosen here, after the check, so a collision created
  // while the transfer ran is still handled (design 6).
  const auto available = sanitizeAvailableName(baseName(QString::fromStdString(m_offeredName)), m_sink.nameExists);
  if (!available) {
    fail(TransferResultDisk);
    return;
  }

  m_finalName = *available;
  if (!m_sink.renameTemp(m_finalName)) {
    m_finalName.clear();
    fail(TransferResultDisk);
    return;
  }

  m_state = ReceiverState::Finished;
  emit(FileResultMsg{m_transferId, TransferResultOk, m_finalName.toStdString()});
}

void FileReceiver::onCancel(const FileCancelMsg &msg)
{
  if (m_state != ReceiverState::Receiving || msg.transferId != m_transferId) {
    return;
  }

  // The peer started the cancel, so it is not told again; the result status
  // mirrors the cancel reason, so a departure is reported as peer gone and
  // the GUIs settle on the same outcome.
  m_state = ReceiverState::Cancelled;
  m_sink.discardTemp();
  const uint8_t status =
      msg.reason == static_cast<uint8_t>(CancelReason::PeerGone) ? TransferResultPeerGone : TransferResultCancelled;
  emit(FileResultMsg{m_transferId, status, std::string()});
}

void FileReceiver::onWindowUpdate(const WindowUpdateMsg &msg, double now)
{
  if (m_state != ReceiverState::Receiving || msg.transferId != m_transferId) {
    return;
  }
  applyCredit(msg.credit, now);
}

void FileReceiver::setCredit(uint16_t credit, double now)
{
  if (m_state != ReceiverState::Receiving || credit == m_credit) {
    return;
  }
  emit(WindowUpdateMsg{m_transferId, credit});
  if (credit == 0) {
    // The heartbeat of the zero-credit state is anchored here (design 5).
    m_lastWindowSent = now;
  }
  applyCredit(credit, now);
}

void FileReceiver::tick(double now)
{
  if (m_state != ReceiverState::Receiving) {
    return;
  }

  accountTime(now);

  if (m_credit == 0) {
    // The idle timer is suspended while the receiver itself holds the
    // credit; the seconds count toward the disk-stuck limit instead, and the
    // zero-credit update is repeated so the sender's timer stays quiet
    // (design 5).
    if (m_zeroCreditTotal >= ZeroCreditStuckSeconds) {
      fail(TransferResultDisk);
      return;
    }
    if (now - m_lastWindowSent >= ZeroCreditHeartbeatSeconds) {
      emit(WindowUpdateMsg{m_transferId, 0});
      m_lastWindowSent = now;
    }
    return;
  }

  if (now - m_lastChunkTime >= ChunkIdleTimeoutSeconds) {
    fail(TransferResultStalled);
  }
}

void FileReceiver::applyCredit(uint16_t credit, double now)
{
  accountTime(now);
  if (credit > m_credit) {
    // Raising reopens the window from what has arrived; lowering keeps the
    // ceiling, so the chunks already in flight stay writable (design 4).
    m_ceiling = m_receivedChunks + credit;
    // The idle timer restarts when the credit is raised again (design 5).
    m_lastChunkTime = now;
  }
  m_credit = credit;
}

void FileReceiver::accountTime(double now)
{
  if (now > m_lastNow) {
    if (m_credit == 0) {
      // The zero-credit seconds count in total, across every lowering.
      m_zeroCreditTotal += now - m_lastNow;
    }
    m_lastNow = now;
  }
}

uint32_t FileReceiver::transferId() const
{
  return m_transferId;
}

uint64_t FileReceiver::receivedBytes() const
{
  return m_receivedBytes;
}

uint32_t FileReceiver::receivedChunks() const
{
  return m_receivedChunks;
}

uint16_t FileReceiver::credit() const
{
  return m_credit;
}

ReceiverState FileReceiver::state() const
{
  return m_state;
}

const QString &FileReceiver::finalName() const
{
  return m_finalName;
}

} // namespace deskflow::filetransfer
