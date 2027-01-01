/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "deskflow/clipboardpaste/PasteWaiter.h"

#include <utility>

namespace deskflow::clipboardpaste {

namespace {

//! Whether \p outcome holds for the whole reference, so for every entry queued
bool endsBatch(PasteOutcome outcome)
{
  switch (outcome) {
  case PasteOutcome::NoAnswer:
  case PasteOutcome::Expired:
  case PasteOutcome::Used:
  case PasteOutcome::SourceOff:
  case PasteOutcome::Busy:
  case PasteOutcome::TooLarge:
  case PasteOutcome::Unreadable:
    return true;
  case PasteOutcome::Completed:
  case PasteOutcome::TransferFailed:
  case PasteOutcome::TransferCancelled:
  case PasteOutcome::Changed:
  case PasteOutcome::PolicyRejected:
  case PasteOutcome::Aborted:
    return false;
  }
  return false;
}

//! Whether every byte of \p token is zero: no source ever issues such a one.
bool isAllZero(const std::array<uint8_t, kTokenBytes> &token)
{
  for (const auto byte : token) {
    if (byte != 0) {
      return false;
    }
  }
  return true;
}

} // namespace

PasteWaiter::PasteWaiter(IdAllocator allocateId, RequestSink sendRequest)
    : m_allocateId(std::move(allocateId)), m_sendRequest(std::move(sendRequest))
{
}

void PasteWaiter::setItemDoneReport(ItemDoneReport report)
{
  m_itemDone = std::move(report);
}

void PasteWaiter::setBatchDoneReport(BatchDoneReport report)
{
  m_batchDone = std::move(report);
}

bool PasteWaiter::begin(const FileRef &ref, const std::string &connection)
{
  if (m_inCallback || isWaiting() || connection.empty() || ref.entries.empty() || isAllZero(ref.token)) {
    return false;
  }
  m_token = deskflow::clipboardpaste::tokenWords(ref.token);
  m_connection = connection;
  m_results.clear();
  m_queue.clear();
  m_files = ref.entries;
  for (uint32_t index = 0; index < ref.entries.size(); ++index) {
    m_queue.push_back(Item{index, 0});
  }
  startNext();
  return true;
}

OfferVerdict PasteWaiter::onOffer(
    const std::string &connection, uint32_t transferId, const std::string &name, uint64_t size
)
{
  if (!m_active || m_phase != Phase::WaitingReply || transferId == 0 || connection != m_connection ||
      transferId != m_current.transferId || m_current.index >= m_files.size()) {
    return OfferVerdict::Ask;
  }
  // taken without a question only when it is the file that was asked for
  const FileRefEntry &expected = m_files[m_current.index];
  if (name != expected.name || size != expected.size) {
    return OfferVerdict::Ask;
  }
  m_phase = Phase::Transferring;
  m_deadlineMs = 0;
  return OfferVerdict::AutoAccept;
}

bool PasteWaiter::onInvalid(const std::string &connection, const PasteInvalidMsg &invalid)
{
  if (!m_active || m_phase != Phase::WaitingReply || invalid.transferId == 0 ||
      invalid.transferId != m_current.transferId || connection != m_connection) {
    return false;
  }
  switch (invalid.reason) {
  case PasteRefusal::Expired:
    finishItem(PasteOutcome::Expired);
    return true;
  case PasteRefusal::Used:
    finishItem(PasteOutcome::Used);
    return true;
  case PasteRefusal::Changed:
    finishItem(PasteOutcome::Changed);
    return true;
  case PasteRefusal::SourceOff:
    finishItem(PasteOutcome::SourceOff);
    return true;
  case PasteRefusal::Busy:
    finishItem(PasteOutcome::Busy);
    return true;
  case PasteRefusal::TooLarge:
    finishItem(PasteOutcome::TooLarge);
    return true;
  case PasteRefusal::Unreadable:
    finishItem(PasteOutcome::Unreadable);
    return true;
  }
  // a reason the decoder lets through but this side does not know: keep waiting
  return false;
}

bool PasteWaiter::onPolicyRefused(const std::string &connection, uint32_t transferId)
{
  if (!m_active || m_phase != Phase::WaitingReply || transferId == 0 || connection != m_connection ||
      transferId != m_current.transferId) {
    return false;
  }
  finishItem(PasteOutcome::PolicyRejected);
  return true;
}

bool PasteWaiter::transferEnded(uint32_t transferId, TransferEnd end)
{
  if (!m_active || m_phase != Phase::Transferring || transferId == 0 || transferId != m_current.transferId) {
    return false;
  }
  switch (end) {
  case TransferEnd::Success:
    finishItem(PasteOutcome::Completed);
    return true;
  case TransferEnd::Failed:
    finishItem(PasteOutcome::TransferFailed);
    return true;
  case TransferEnd::Cancelled:
    finishItem(PasteOutcome::TransferCancelled);
    return true;
  }
  return false;
}

void PasteWaiter::tick(uint64_t nowMs)
{
  if (nowMs > m_nowMs) {
    m_nowMs = nowMs;
  }
  if (m_active && m_phase == Phase::WaitingReply && m_nowMs >= m_deadlineMs) {
    finishItem(PasteOutcome::NoAnswer);
  }
}

bool PasteWaiter::abort(AbortReason /*reason*/)
{
  if (m_inCallback || !isWaiting()) {
    return false;
  }
  if (m_active) {
    reportItem(m_current.transferId, PasteOutcome::Aborted);
    m_active = false;
  }
  while (!m_queue.empty()) {
    reportItem(0, PasteOutcome::Aborted); // a queued entry never made up an id of its own
    m_queue.pop_back();
  }
  return reportBatch();
}

bool PasteWaiter::isWaiting() const
{
  return m_active || !m_queue.empty();
}

void PasteWaiter::startNext()
{
  if (m_queue.empty()) {
    m_active = false;
    reportBatch();
    return;
  }
  m_current = m_queue.front();
  m_queue.erase(m_queue.begin());
  m_current.transferId = m_allocateId ? m_allocateId(m_connection) : 0;
  if (m_current.transferId == 0) {
    // no number the wire accepts: the entry ends as unanswered, without a
    // request going out, and what is queued after it ends with it
    finishItem(PasteOutcome::NoAnswer);
    return;
  }
  // waiting from here on, so an answer that comes back within the send itself
  // is judged like any other
  m_phase = Phase::WaitingReply;
  m_deadlineMs = m_nowMs + kReplyTimeoutMs;
  m_active = true;
  if (m_sendRequest) {
    PasteRequestMsg request;
    request.transferId = m_current.transferId;
    request.index = m_current.index;
    request.token = m_token;
    m_sendRequest(m_connection, request);
  }
}

void PasteWaiter::reportItem(uint32_t transferId, PasteOutcome outcome)
{
  PasteItemResult result;
  result.transferId = transferId;
  result.outcome = outcome;
  m_results.push_back(result);
  if (m_itemDone) {
    // a begin() or abort() from inside the report is ignored, not reported twice
    m_inCallback = true;
    m_itemDone(result);
    m_inCallback = false;
  }
}

bool PasteWaiter::reportBatch()
{
  if (m_batchDone) {
    m_inCallback = true;
    m_batchDone(m_results);
    m_inCallback = false;
  }
  return true;
}

void PasteWaiter::finishItem(PasteOutcome outcome)
{
  reportItem(m_current.transferId, outcome);
  if (endsBatch(outcome)) {
    // nothing would be answered for what is queued, so nothing is asked
    while (!m_queue.empty()) {
      reportItem(0, outcome);
      m_queue.pop_back();
    }
  }
  startNext();
}

} // namespace deskflow::clipboardpaste
