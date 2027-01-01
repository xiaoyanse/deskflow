/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "deskflow/clipboardpaste/PasteReceiver.h"

#include "deskflow/clipboardpaste/PasteFeature.h"

namespace deskflow::clipboardpaste {

namespace {

//! V, as the key id of a letter is the character
constexpr KeyID kPasteKeyV = 0x0076;

//! The outcome of an item, as the owner is told
PasteResultCode toResultCode(PasteOutcome outcome)
{
  switch (outcome) {
  case PasteOutcome::Completed:
    return PasteResultCode::Completed;
  case PasteOutcome::TransferFailed:
    return PasteResultCode::TransferFailed;
  case PasteOutcome::TransferCancelled:
    return PasteResultCode::TransferCancelled;
  case PasteOutcome::NoAnswer:
    return PasteResultCode::NoAnswer;
  case PasteOutcome::Expired:
    return PasteResultCode::Expired;
  case PasteOutcome::Used:
    return PasteResultCode::Used;
  case PasteOutcome::Changed:
    return PasteResultCode::Changed;
  case PasteOutcome::SourceOff:
    return PasteResultCode::SourceOff;
  case PasteOutcome::PolicyRejected:
    return PasteResultCode::PolicyRejected;
  case PasteOutcome::Busy:
    return PasteResultCode::Busy;
  case PasteOutcome::TooLarge:
    return PasteResultCode::TooLarge;
  case PasteOutcome::Unreadable:
    return PasteResultCode::Unreadable;
  case PasteOutcome::Aborted:
    return PasteResultCode::Aborted;
  }
  return PasteResultCode::Aborted;
}

} // namespace

PasteReceiver::PasteReceiver(
    PasteWaiter &waiter, RefBytesReader readRefBytes, SourceConnection connection, LocalSource isLocalSource
)
    : m_waiter(waiter), m_readRefBytes(std::move(readRefBytes)), m_connection(std::move(connection)),
      m_isLocalSource(std::move(isLocalSource))
{
  m_waiter.setItemDoneReport([this](const PasteItemResult &item) {
    if (m_inReport || !m_report) {
      return;
    }
    const PasteResult result{toResultCode(item.outcome), item.transferId, m_abortReason, m_ignoredEntries};
    m_inReport = true;
    m_report(result);
    m_inReport = false;
  });
  m_waiter.setBatchDoneReport([this](const std::vector<PasteItemResult> &) { m_ignoredEntries = 0; });
}

void PasteReceiver::setResultReport(ResultReport report)
{
  m_report = std::move(report);
}

bool PasteReceiver::isPasteKey(KeyID keyId, KeyModifierMask mask, const PasteKeyBits &bits)
{
  const bool ctrl = (mask & bits.ctrl) != 0;
  const bool shift = (mask & bits.shift) != 0;
  const bool other = (mask & bits.others) != 0;
  if (other) {
    return false;
  }
  if (keyId == kPasteKeyV) {
    return ctrl && !shift;
  }
  if (keyId == kKeyInsert) {
    return shift && !ctrl;
  }
  return false;
}

bool PasteReceiver::noteKeyDown(KeyID keyId, KeyModifierMask mask)
{
  if (m_inReport) {
    return false;
  }
  const bool repeat = keyId == m_heldKey;
  m_heldKey = keyId;
  if (repeat || !isPasteKey(keyId, mask)) {
    return false;
  }
  return startPaste();
}

void PasteReceiver::noteKeyUp(KeyID keyId)
{
  if (m_inReport) {
    return;
  }
  if (keyId == m_heldKey) {
    m_heldKey = 0;
  }
}

bool PasteReceiver::startPaste()
{
  if (!isEnabled() || m_waiter.isWaiting()) {
    return false;
  }
  // #11: this computer is the source, so the native paste is the right one
  if (m_isLocalSource && m_isLocalSource()) {
    return false;
  }
  if (!m_readRefBytes || !m_connection) {
    return false;
  }
  const std::string connection = m_connection();
  if (connection.empty()) {
    return false;
  }
  const std::string bytes = m_readRefBytes();
  if (bytes.empty() || bytes.size() > MaxFileRefBytes) {
    return false;
  }
  const FileRef ref = decodeFileRef(bytes);
  if (ref.entries.empty()) {
    return false;
  }
  // the first version pastes one file
  FileRef first;
  first.token = ref.token;
  first.entries = {ref.entries.front()};
  if (!m_waiter.begin(first, connection)) {
    return false;
  }
  m_ignoredEntries = static_cast<uint32_t>(ref.entries.size() - 1);
  return true;
}

bool PasteReceiver::endBatch(AbortReason reason)
{
  if (m_inReport) {
    return false;
  }
  m_abortReason = reason;
  return m_waiter.abort(reason);
}

OfferVerdict PasteReceiver::offer(
    const std::string &connection, uint32_t transferId, const std::string &name, uint64_t size
)
{
  if (m_inReport) {
    return OfferVerdict::Ask;
  }
  return m_waiter.onOffer(connection, transferId, name, size);
}

bool PasteReceiver::invalid(const std::string &connection, const PasteInvalidMsg &invalid)
{
  return !m_inReport && m_waiter.onInvalid(connection, invalid);
}

bool PasteReceiver::policyRefused(const std::string &connection, uint32_t transferId)
{
  return !m_inReport && m_waiter.onPolicyRefused(connection, transferId);
}

bool PasteReceiver::transferEnded(uint32_t transferId, TransferEnd end)
{
  return !m_inReport && m_waiter.transferEnded(transferId, end);
}

void PasteReceiver::tick(uint64_t nowMs)
{
  if (m_inReport) {
    return;
  }
  if (!isEnabled()) {
    // S4: the switch went off while nobody said so
    endBatch(AbortReason::FeatureOff);
    return;
  }
  m_waiter.tick(nowMs);
}

bool PasteReceiver::noteOtherInput()
{
  return endBatch(AbortReason::UserInput);
}

bool PasteReceiver::foregroundChanged()
{
  return endBatch(AbortReason::ForegroundChanged);
}

bool PasteReceiver::clipboardReplaced()
{
  return endBatch(AbortReason::ClipboardReplaced);
}

bool PasteReceiver::featureOff()
{
  return endBatch(AbortReason::FeatureOff);
}

bool PasteReceiver::isWaiting() const
{
  return m_waiter.isWaiting();
}

} // namespace deskflow::clipboardpaste
