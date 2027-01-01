/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/filetransfer/FileSender.h"

#include "deskflow/filetransfer/FileSessionTypes.h"

#include <QByteArray>
#include <QByteArrayView>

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

FileSender::FileSender(ReadCallback source, OutputCallback output, std::shared_ptr<SendThrottle> throttle)
    : m_source(std::move(source)),
      m_output(std::move(output)),
      m_throttle(std::move(throttle))
{
}

template <typename Msg> void FileSender::emit(const Msg &msg)
{
  BufferStream buffer;
  encode(buffer, msg);
  m_output(buffer.bytes());
}

void FileSender::reset()
{
  m_sentChunks = 0;
  m_ackedChunks = 0;
  m_credit = 0;
  m_resultStatus = NoResult;
  m_cancelReason = CancelReason::Error;
  m_prefetched.clear();
  m_prefetchedLast = false;
  m_hash.reset();
}

bool FileSender::offer(const FileOfferMsg &msg, double now)
{
  if (m_state == SenderState::Offering || m_state == SenderState::Sending) {
    return false;
  }
  if (msg.transferId == 0) {
    return false;
  }

  reset();
  m_transferId = msg.transferId;
  m_state = SenderState::Offering;
  restartTimer(now);
  emit(msg);
  return true;
}

void FileSender::onAccept(const FileAcceptMsg &msg, double now)
{
  if (!isAwaitingAnswer(msg.transferId) || isStalled(now)) {
    return;
  }

  if (msg.result == AnswerAsked) {
    // the peer asks its user: the offer stands and the final answer comes
    // after; the peer is alive, so the stall clock starts again
    restartTimer(now);
    return;
  }
  if (msg.result != AcceptResultOk) {
    cancelWith(CancelReason::Declined);
    return;
  }

  m_credit = msg.credit;
  m_state = SenderState::Sending;
  restartTimer(now);
  fillWindow();
}

void FileSender::onWindowUpdate(const WindowUpdateMsg &msg, double now)
{
  if (!isSending(msg.transferId) || isStalled(now)) {
    return;
  }

  m_credit = msg.credit;
  restartTimer(now);
  fillWindow();
}

void FileSender::onAck(const FileAckMsg &msg, double now)
{
  if (!isSending(msg.transferId) || isStalled(now)) {
    return;
  }

  // A late or repeated ack shows that the peer is alive; it frees no window.
  restartTimer(now);
  if (msg.chunkIndex == m_ackedChunks) {
    ++m_ackedChunks;
  }

  fillWindow();
}

void FileSender::onResult(const FileResultMsg &msg)
{
  if (m_state == SenderState::Finished && msg.transferId == m_transferId) {
    m_resultStatus = msg.status;
  }
}

void FileSender::onCancel(const FileCancelMsg &msg)
{
  if (!isSending(msg.transferId) && !isAwaitingAnswer(msg.transferId)) {
    return;
  }

  // The peer started the cancel, so it is not told again.
  const auto reason = static_cast<CancelReason>(msg.reason);
  markCancelled(msg.reason <= static_cast<uint8_t>(CancelReason::PeerGone) ? reason : CancelReason::Error);
}

void FileSender::cancel(CancelReason reason, double)
{
  if (!isSending(m_transferId) && !isAwaitingAnswer(m_transferId)) {
    return;
  }

  cancelWith(reason);
}

void FileSender::markCancelled(CancelReason reason)
{
  m_state = SenderState::Cancelled;
  m_cancelReason = reason;
  m_credit = 0;
  m_prefetched.clear();
  m_prefetchedLast = false;
}

/**
 * @brief cancelWith ends the transfer and tells the peer, unless the peer
 * ended it itself by declining the offer.
 */
void FileSender::cancelWith(CancelReason reason)
{
  markCancelled(reason);
  if (reason != CancelReason::Declined) {
    emit(FileCancelMsg{m_transferId, static_cast<uint8_t>(reason)});
  }
}

void FileSender::pump(double now)
{
  if (m_state == SenderState::Sending && !isStalled(now)) {
    fillWindow();
  }
}

void FileSender::checkTimeout(double now)
{
  isStalled(now);
}

bool FileSender::isStalled(double now)
{
  const bool active = m_state == SenderState::Offering || m_state == SenderState::Sending;
  if (!active || now - m_lastActivity < StallTimeoutSeconds) {
    return false;
  }

  cancelWith(CancelReason::Stalled);
  return true;
}

void FileSender::restartTimer(double now)
{
  if (now > m_lastActivity) {
    m_lastActivity = now;
  }
}

bool FileSender::isSending(uint32_t transferId) const
{
  return m_state == SenderState::Sending && transferId == m_transferId;
}

bool FileSender::isAwaitingAnswer(uint32_t transferId) const
{
  return m_state == SenderState::Offering && transferId == m_transferId;
}

void FileSender::fillWindow()
{
  // One chunk is read ahead of the window, so the end of the file is noticed
  // while the window is shut. Lowering the credit never retracts a chunk; the
  // window opens again once enough of them are acknowledged.
  while (m_state == SenderState::Sending) {
    if (!readAhead()) {
      return;
    }
    if (m_prefetched.empty()) {
      sendEnd();
      return;
    }

    const uint64_t windowEnd = static_cast<uint64_t>(m_ackedChunks) + m_credit;
    if (m_sentChunks >= windowEnd) {
      return;
    }
    // the shared bucket caps how fast chunks leave; a denial waits for the
    // wall clock, and the next window update or worker tick pumps again
    if (m_throttle && !m_throttle->acquire(static_cast<uint32_t>(m_prefetched.size()))) {
      return;
    }

    const bool last = m_prefetchedLast;
    sendChunk(std::move(m_prefetched));
    m_prefetched.clear();
    m_prefetchedLast = false;
    if (last) {
      sendEnd();
      return;
    }
  }
}

/**
 * @brief readAhead fills m_prefetched from the source. It returns false when
 * nothing can be sent now: the source has nothing yet, or it failed.
 */
bool FileSender::readAhead()
{
  if (!m_prefetched.empty() || m_prefetchedLast) {
    return true;
  }

  SourceResult part = m_source(MaxChunkBytes);
  if (part.failed || part.data.size() > MaxChunkBytes) {
    cancelWith(CancelReason::Error);
    return false;
  }

  m_prefetched = std::move(part.data);
  m_prefetchedLast = part.endOfData;
  return !m_prefetched.empty() || m_prefetchedLast;
}

void FileSender::sendChunk(std::string data)
{
  m_hash.addData(QByteArrayView(data.data(), static_cast<qsizetype>(data.size())));

  FileChunkMsg chunk;
  chunk.transferId = m_transferId;
  chunk.chunkIndex = m_sentChunks;
  chunk.data = std::move(data);
  ++m_sentChunks;
  emit(chunk);
}

void FileSender::sendEnd()
{
  const QByteArray digest = m_hash.result();

  FileDataEndMsg end;
  end.transferId = m_transferId;
  end.chunkCount = m_sentChunks;
  end.digest.assign(digest.begin(), digest.end());
  m_state = SenderState::Finished;
  m_credit = 0;
  m_prefetched.clear();
  m_prefetchedLast = false;
  emit(end);
}

uint32_t FileSender::transferId() const
{
  return m_transferId;
}

uint32_t FileSender::sentChunks() const
{
  return m_sentChunks;
}

uint32_t FileSender::ackedChunks() const
{
  return m_ackedChunks;
}

uint32_t FileSender::inFlightChunks() const
{
  return m_sentChunks - m_ackedChunks;
}

uint16_t FileSender::credit() const
{
  return m_credit;
}

SenderState FileSender::state() const
{
  return m_state;
}

CancelReason FileSender::cancelReason() const
{
  return m_cancelReason;
}

uint8_t FileSender::resultStatus() const
{
  return m_resultStatus;
}

} // namespace deskflow::filetransfer
