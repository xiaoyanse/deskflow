/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/filetransfer/FileSendEndpoint.h"

#include "deskflow/filetransfer/FileNames.h"

#include <QString>

#include <algorithm>

#include <cstdint>
#include <optional>
#include <string>
#include <utility>

namespace deskflow::filetransfer {

FileSendEndpoint::FileSendEndpoint(FileMessageSink &out, SendEngineFactory engineFactory, Clock clock)
    : m_out(out),
      m_engineFactory(std::move(engineFactory)),
      m_clock(std::move(clock))
{
}

FileSendEndpoint::~FileSendEndpoint() = default;

void FileSendEndpoint::setEnabled(bool enabled)
{
  if (m_enabled == enabled) {
    return;
  }
  m_enabled = enabled;
  if (!m_enabled) {
    cancel();
  }
}

bool FileSendEndpoint::isEnabled() const
{
  return m_enabled;
}

void FileSendEndpoint::setReports(SendReports reports)
{
  m_reports = std::move(reports);
}

void FileSendEndpoint::setMaxSizeBytes(uint64_t bytes)
{
  m_maxSizeBytes = bytes;
}

uint64_t FileSendEndpoint::maxSizeBytes() const
{
  return m_maxSizeBytes;
}

void FileSendEndpoint::setOfferTarget(const QString &targetName)
{
  m_offerTarget = targetName.toStdString();
}

void FileSendEndpoint::setEngineFactory(SendEngineFactory engineFactory)
{
  m_engineFactory = std::move(engineFactory);
}

std::optional<FileFailure> FileSendEndpoint::refusalFor(uint64_t size) const
{
  if (!m_enabled) {
    return FileFailure::Disabled;
  }
  if (m_state != State::Idle || m_nextTransferId == 0) {
    return FileFailure::Busy;
  }
  if (size > m_maxSizeBytes) {
    return FileFailure::TooLarge;
  }
  if (!m_engineFactory) {
    return FileFailure::Disk;
  }
  return std::nullopt;
}

bool FileSendEndpoint::startTransfer(
    uint32_t transferId, const QString &fileName, uint64_t size, ReadCallback source,
    std::optional<FileFailure> &refusal
)
{
  refusal.reset();
  FileOfferMsg offer;
  offer.transferId = transferId;
  m_lastWireId = offer.transferId;
  // whatever number the caller used, nothing of this end is offered under it
  // again; a number below one that went out before moves nothing
  m_nextTransferId = (std::max)(m_nextTransferId, transferId + 1);
  const auto words = splitFileSize(size);
  offer.sizeHigh = words.first;
  offer.sizeLow = words.second;
  offer.fileName = baseName(fileName).toStdString();

  m_transferId = offer.transferId;
  m_totalBytes = size;
  m_state = State::Active;
  m_engine = m_engineFactory(std::move(source), engineEvents(m_transferId));
  if (!m_engine) {
    const auto id = m_transferId;
    settle();
    refusal = FileFailure::Disk;
    return false;
  }
  m_engine->offer(offer);
  return true;
}

bool FileSendEndpoint::sendFile(const QString &fileName, uint64_t size, ReadCallback source)
{
  // A request that cannot start has no id; its report tells why with the id 0.
  const auto refusal = refusalFor(size);
  if (refusal.has_value()) {
    makeReport(m_reports.failed, 0, *refusal, 0);
    return false;
  }
  std::optional<FileFailure> why;
  if (!startTransfer(m_nextTransferId, fileName, size, std::move(source), why)) {
    // the only refusal left is an engine that could not be made
    makeReport(m_reports.failed, m_lastWireId, *why, 0);
    return false;
  }
  return true;
}

bool FileSendEndpoint::sendFileAs(
    uint32_t transferId, const QString &fileName, uint64_t size, ReadCallback source,
    std::optional<FileFailure> &refusal
)
{
  refusal.reset();
  // zero is no number on the wire
  if (transferId == 0) {
    refusal = FileFailure::Busy;
    return false;
  }
  const auto why = refusalFor(size);
  if (why.has_value()) {
    refusal = *why;
    return false;
  }
  return startTransfer(transferId, fileName, size, std::move(source), refusal);
}

void FileSendEndpoint::cancel()
{
  if (m_state == State::Active) {
    // The engine tells the peer and reports the end, which settles here.
    m_engine->cancel(CancelReason::User);
  }
}

void FileSendEndpoint::abort()
{
  if (m_state == State::Idle) {
    return;
  }
  const auto id = m_transferId;
  settle();
  makeReport(m_reports.failed, id, FileFailure::PeerGone, 0);
}

void FileSendEndpoint::onAccept(const FileAcceptMsg &msg)
{
  if (!isCurrent(msg.transferId) || m_state != State::Active) {
    return;
  }
  if (msg.result == AnswerAsked) {
    // not an end: the engine is left waiting, and the owner is told
    makeReport(m_reports.asked, msg.transferId);
    return;
  }
  if (msg.result != AcceptResultOk) {
    m_rejectAnswer = msg.result;
  }
  m_engine->onAccept(msg);
}

void FileSendEndpoint::onWindowUpdate(const WindowUpdateMsg &msg)
{
  if (isCurrent(msg.transferId) && m_state == State::Active) {
    m_engine->onWindowUpdate(msg);
  }
}

void FileSendEndpoint::onAck(const FileAckMsg &msg)
{
  if (!isCurrent(msg.transferId)) {
    return;
  }
  // The count is taken before the engine is told: a report of the engine
  // may release it inside the call. An acknowledgement that comes after the
  // end of the data still counts, so the progress reaches the whole file.
  const bool counted = msg.chunkIndex == m_ackedChunks && msg.chunkIndex < m_chunkSizes.size();
  if (counted) {
    ++m_ackedChunks;
  }
  if (m_state == State::Active) {
    m_engine->onAck(msg);
  }
  if (counted) {
    makeReport(m_reports.progress, msg.transferId, bytesAcked(), m_totalBytes);
  }
}

void FileSendEndpoint::onResult(const FileResultMsg &msg)
{
  if (isCurrent(msg.transferId)) {
    m_finalName = msg.fileName;
    m_engine->onResult(msg);
  }
}

void FileSendEndpoint::onCancel(const FileCancelMsg &msg)
{
  if (!isCurrent(msg.transferId) || m_state != State::Active) {
    return;
  }
  // The mark tells a cancel of the peer apart from a failed source, which
  // the engine reports the same way.
  m_peerCancelReason = msg.reason;
  m_engine->onCancel(msg);
}

void FileSendEndpoint::tick()
{
  // The sender no longer watches the time once the data is sent; the peer
  // reports right after the end of the data, so one that stays silent is gone.
  if (m_state != State::AwaitingResult || m_clock() - m_waitingSince < StallTimeoutSeconds) {
    return;
  }
  const auto id = m_transferId;
  settle();
  makeReport(m_reports.failed, id, FileFailure::NoResult, 0);
}

bool FileSendEndpoint::isActive() const
{
  return m_state != State::Idle;
}

bool FileSendEndpoint::isAwaitingResult() const
{
  return m_state == State::AwaitingResult;
}

uint32_t FileSendEndpoint::transferId() const
{
  return m_transferId;
}

uint32_t FileSendEndpoint::lastWireId() const
{
  return m_lastWireId;
}

void FileSendEndpoint::noteWireId(uint32_t id)
{
  // the owner numbers offers of its own only while this end is idle
  if (m_state != State::Idle || id == 0) {
    return;
  }
  m_lastWireId = (std::max)(m_lastWireId, id);
  m_nextTransferId = m_lastWireId == UINT32_MAX ? 0 : m_lastWireId + 1;
}

uint64_t FileSendEndpoint::bytesAcked() const
{
  uint64_t bytes = 0;
  for (uint32_t i = 0; i < m_ackedChunks; ++i) {
    bytes += m_chunkSizes.at(i);
  }
  return bytes;
}

void FileSendEndpoint::onMessage(const std::string &bytes)
{
  if (!m_offerTarget.empty() && isMessage(kMsgFFileOffer, bytes)) {
    // the engine knows no target: it is put on the offer here, for the proxy
    // of 1.11, which carries it on the wire
    auto offer = *decodeMessage<FileOfferMsg>(kMsgFFileOffer, bytes);
    offer.targetName = m_offerTarget;
    m_out.sendFileOffer(offer);
    return;
  }
  if (const auto chunk = decodeMessage<FileChunkMsg>(kMsgFFileChunk, bytes)) {
    // The length of a chunk is kept in the order sent, so that an
    // acknowledgement can be turned into bytes.
    if (chunk->chunkIndex == m_chunkSizes.size()) {
      m_chunkSizes.push_back(static_cast<uint16_t>(chunk->data.size()));
    }
    m_out.sendFileChunk(*chunk);
    return;
  }
  sendEncoded(bytes, m_out);
}

void FileSendEndpoint::onEnded(uint8_t state, uint8_t cancelReason, uint8_t resultStatus)
{
  const auto ended = static_cast<SenderState>(state);
  if (ended == SenderState::Cancelled) {
    // The outcome is read before the endpoint is settled and the report is
    // made after, so the report may start the next transfer.
    const auto id = m_transferId;
    const auto outcome = cancelledOutcome(static_cast<CancelReason>(cancelReason));
    settle();
    if (outcome.first.has_value()) {
      makeReport(m_reports.failed, id, *outcome.first, outcome.second);
    } else {
      makeReport(m_reports.cancelled, id);
    }
    return;
  }
  if (ended == SenderState::Finished) {
    if (resultStatus != NoResult) {
      onResultStatus(resultStatus);
    } else {
      // The sender no longer watches the time once the data is sent. The
      // peer reports right after the end of the data, so one that stays
      // silent is gone; tick() gives up on it.
      m_state = State::AwaitingResult;
      m_waitingSince = m_clock();
    }
  }
}

void FileSendEndpoint::onResultStatus(uint8_t status)
{
  FileFailure failure = FileFailure::Disk;
  switch (status) {
  case TransferResultDigest:
    failure = FileFailure::DigestMismatch;
    break;
  case TransferResultCancelled:
    failure = FileFailure::PeerCancelled;
    break;
  case TransferResultStalled:
    failure = FileFailure::Stalled;
    break;
  case TransferResultPeerGone:
    failure = FileFailure::PeerGone;
    break;
  case TransferResultOk:
  case TransferResultDisk:
  default:
    break;
  }

  // The id and the name are taken first: settling clears them, and the
  // report may start the next transfer.
  const auto id = m_transferId;
  const auto finalName = QString::fromStdString(m_finalName);
  settle();
  if (status == TransferResultOk) {
    makeReport(m_reports.finished, id, finalName);
  } else {
    makeReport(m_reports.failed, id, failure, status);
  }
}

std::pair<std::optional<FileFailure>, uint32_t> FileSendEndpoint::cancelledOutcome(CancelReason reason) const
{
  switch (reason) {
  case CancelReason::User:
    return {std::nullopt, 0};
  case CancelReason::Declined:
    return {FileFailure::Rejected, m_rejectAnswer};
  case CancelReason::Stalled:
    return {FileFailure::Stalled, 0};
  case CancelReason::PeerGone:
    return {FileFailure::PeerGone, 0};
  case CancelReason::Error:
  default:
    break;
  }
  // The sender ends with Error when the source failed. A cancel of the peer
  // with that reason was handed in first and left its mark, which tells the
  // two apart.
  const bool byPeer = m_peerCancelReason.has_value();
  return {byPeer ? FileFailure::PeerCancelled : FileFailure::Disk, m_peerCancelReason.value_or(0)};
}

void FileSendEndpoint::settle()
{
  m_engine.reset();
  m_state = State::Idle;
  m_transferId = 0;
  m_chunkSizes.clear();
  m_ackedChunks = 0;
  m_totalBytes = 0;
  m_rejectAnswer = 0;
  m_peerCancelReason.reset();
  m_finalName.clear();
}

SendEngineEvents FileSendEndpoint::engineEvents(uint32_t transferId)
{
  // Every callback is bound to its transfer: one that arrives late, after
  // the transfer ended, finds another id or none and is dropped.
  SendEngineEvents events;
  events.messageReady = [this, transferId](const std::string &bytes) {
    if (isCurrent(transferId)) {
      onMessage(bytes);
    }
  };
  events.transferEnded = [this, transferId](uint8_t state, uint8_t cancelReason, uint8_t resultStatus) {
    if (isCurrent(transferId)) {
      onEnded(state, cancelReason, resultStatus);
    }
  };
  events.resultReceived = [this, transferId](uint8_t status) {
    if (isCurrent(transferId)) {
      onResultStatus(status);
    }
  };
  return events;
}

bool FileSendEndpoint::isCurrent(uint32_t id) const
{
  return m_state != State::Idle && m_transferId == id;
}

} // namespace deskflow::filetransfer
