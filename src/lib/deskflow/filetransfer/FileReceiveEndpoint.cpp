/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/filetransfer/FileReceiveEndpoint.h"

#include <QString>

#include <cstdint>
#include <optional>
#include <string>
#include <utility>

namespace deskflow::filetransfer {

FileReceiveEndpoint::FileReceiveEndpoint(FileMessageSink &out, SinkFactory sinkFactory, Clock clock)
    : m_out(out),
      m_sinkFactory(std::move(sinkFactory)),
      m_clock(std::move(clock))
{
}

FileReceiveEndpoint::~FileReceiveEndpoint()
{
  // A transfer that is still running leaves a temp file behind otherwise.
  if (isReceiving()) {
    m_file.discardTemp();
  }
}

void FileReceiveEndpoint::setEnabled(bool enabled)
{
  if (m_enabled == enabled) {
    return;
  }
  m_enabled = enabled;
  if (!m_enabled) {
    cancel();
  }
}

bool FileReceiveEndpoint::isEnabled() const
{
  return m_enabled;
}

void FileReceiveEndpoint::setMaxSizeBytes(uint64_t bytes)
{
  m_maxSizeBytes = bytes;
}

uint64_t FileReceiveEndpoint::maxSizeBytes() const
{
  return m_maxSizeBytes;
}

void FileReceiveEndpoint::setSinkFactory(SinkFactory sinkFactory)
{
  m_sinkFactory = std::move(sinkFactory);
}

void FileReceiveEndpoint::setReports(ReceiveReports reports)
{
  m_reports = std::move(reports);
}

void FileReceiveEndpoint::onOffer(const FileOfferMsg &msg)
{
  if (msg.transferId == 0 || isAnswered(msg.transferId)) {
    // Ids are not reused: an offer that repeats an answered id is late or
    // stale and gets no answer.
    return;
  }
  m_lastOfferId = msg.transferId;
  m_offeredName = msg.fileName;

  uint8_t answer = AnswerAccept;
  if (!m_enabled) {
    answer = AnswerDenied;
  } else if (isReceiving()) {
    answer = AnswerBusy;
  } else if (joinFileSize(msg.sizeHigh, msg.sizeLow) > m_maxSizeBytes) {
    answer = AnswerTooLarge;
  } else if (!m_sinkFactory) {
    answer = AnswerNoSpace;
  }
  if (answer != AnswerAccept) {
    refuse(msg, answer);
    return;
  }

  m_totalBytes = joinFileSize(msg.sizeHigh, msg.sizeLow);
  m_peerCancelReason.reset();
  m_file = m_sinkFactory();
  m_receiver = std::make_unique<FileReceiver>(m_file, [this](const std::string &bytes) { onOutput(bytes); });
  m_receiver->onOffer(msg, m_clock());
}

void FileReceiveEndpoint::onChunk(const FileChunkMsg &msg)
{
  if (!isCurrent(msg.transferId)) {
    return;
  }
  const auto received = m_receiver->receivedChunks();
  m_receiver->onChunk(msg, m_clock());
  // A chunk beyond the window, or out of order, is dropped by the receiver
  // and is no progress; so is one that ended the transfer.
  if (isCurrent(msg.transferId) && m_receiver->receivedChunks() != received) {
    makeReport(m_reports.progress, msg.transferId, m_receiver->receivedBytes(), m_totalBytes);
  }
}

void FileReceiveEndpoint::onDataEnd(const FileDataEndMsg &msg)
{
  if (isCurrent(msg.transferId)) {
    m_receiver->onDataEnd(msg);
  }
}

void FileReceiveEndpoint::onCancel(const FileCancelMsg &msg)
{
  if (!isCurrent(msg.transferId)) {
    return;
  }
  m_peerCancelReason = msg.reason;
  m_receiver->onCancel(msg);
}

void FileReceiveEndpoint::onWindowUpdate(const WindowUpdateMsg &msg)
{
  if (isCurrent(msg.transferId)) {
    m_receiver->onWindowUpdate(msg, m_clock());
  }
}

void FileReceiveEndpoint::rejectOffer(const FileOfferMsg &msg, uint8_t answer)
{
  if (msg.transferId == 0 || isAnswered(msg.transferId)) {
    return;
  }
  refuse(msg, isReceiving() ? static_cast<uint8_t>(AnswerBusy) : answer);
}

void FileReceiveEndpoint::setCredit(uint16_t credit)
{
  if (isReceiving()) {
    m_receiver->setCredit(credit, m_clock());
  }
}

void FileReceiveEndpoint::tick()
{
  if (isReceiving()) {
    m_receiver->tick(m_clock());
  }
}

void FileReceiveEndpoint::cancel()
{
  if (!isReceiving()) {
    return;
  }
  const auto id = transferId();
  m_file.discardTemp();
  // The receiver goes first, so nothing more leaves for this transfer.
  drop();
  m_out.sendFileCancel(FileCancelMsg{id, static_cast<uint8_t>(CancelReason::User)});
  makeReport(m_reports.cancelled, id);
}

void FileReceiveEndpoint::abort()
{
  const bool wasReceiving = isReceiving();
  const auto id = transferId();
  if (wasReceiving) {
    m_file.discardTemp();
  }
  drop();
  if (wasReceiving) {
    makeReport(m_reports.failed, id, FileFailure::PeerGone, 0);
  }
}

bool FileReceiveEndpoint::isReceiving() const
{
  return m_receiver != nullptr && m_receiver->state() == ReceiverState::Receiving;
}

uint32_t FileReceiveEndpoint::transferId() const
{
  return isReceiving() ? m_receiver->transferId() : 0;
}

uint64_t FileReceiveEndpoint::receivedBytes() const
{
  return isReceiving() ? m_receiver->receivedBytes() : 0;
}

uint64_t FileReceiveEndpoint::totalBytes() const
{
  return isReceiving() ? m_totalBytes : 0;
}

void FileReceiveEndpoint::onOutput(const std::string &bytes)
{
  sendEncoded(bytes, m_out);

  // The receiver tells the peer how the transfer went; the same message is
  // what this end reports.
  if (const auto result = decodeMessage<FileResultMsg>(kMsgFFileResult, bytes)) {
    onResult(*result);
  } else if (const auto cancel = decodeMessage<FileCancelMsg>(kMsgFFileCancel, bytes)) {
    onSentCancel(*cancel);
  } else if (const auto accept = decodeMessage<FileAcceptMsg>(kMsgFFileAccept, bytes)) {
    onAccept(*accept);
  }
}

void FileReceiveEndpoint::onAccept(const FileAcceptMsg &msg)
{
  if (msg.result == AnswerAccept) {
    return;
  }
  makeReport(m_reports.offerRefused, msg.transferId, msg.result, QString::fromStdString(m_offeredName));
}

void FileReceiveEndpoint::onResult(const FileResultMsg &msg)
{
  FileFailure failure = FileFailure::Disk;
  uint32_t detail = msg.status;
  switch (msg.status) {
  case TransferResultOk:
    makeReport(m_reports.finished, msg.transferId, QString::fromStdString(msg.fileName));
    return;
  case TransferResultCancelled:
    failure = FileFailure::PeerCancelled;
    detail = m_peerCancelReason.value_or(0);
    break;
  case TransferResultPeerGone:
    failure = FileFailure::PeerGone;
    detail = 0;
    break;
  case TransferResultStalled:
    failure = FileFailure::Stalled;
    detail = 0;
    break;
  case TransferResultDigest:
    failure = FileFailure::DigestMismatch;
    break;
  case TransferResultDisk:
  default:
    break;
  }
  makeReport(m_reports.failed, msg.transferId, failure, detail);
}

void FileReceiveEndpoint::onSentCancel(const FileCancelMsg &msg)
{
  // The receiver cancels only a stream that carried more than the offer
  // declared; the temp file is gone and the peer was told.
  makeReport(m_reports.failed, msg.transferId, FileFailure::InvalidData, msg.reason);
}

void FileReceiveEndpoint::refuse(const FileOfferMsg &msg, uint8_t answer)
{
  m_lastOfferId = msg.transferId;
  m_out.sendFileAccept(FileAcceptMsg{msg.transferId, answer, 0});
  makeReport(m_reports.offerRefused, msg.transferId, answer, QString::fromStdString(msg.fileName));
}

void FileReceiveEndpoint::drop()
{
  m_receiver.reset();
  m_file = ReceiverSink();
  m_peerCancelReason.reset();
  m_totalBytes = 0;
}

bool FileReceiveEndpoint::isAnswered(uint32_t offerId) const
{
  return m_lastOfferId.has_value() && offerId <= *m_lastOfferId;
}

bool FileReceiveEndpoint::isCurrent(uint32_t id) const
{
  return isReceiving() && m_receiver->transferId() == id;
}

} // namespace deskflow::filetransfer
