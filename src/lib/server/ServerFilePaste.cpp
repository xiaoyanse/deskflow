/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

/**
 * @file ServerFilePaste.cpp
 * @brief The paste-to-send-files feature of the primary: what a paste key of
 * the local user starts, what the peers ask of the files copied here, and how
 * a pasted file ended.
 */

#include "server/ServerFileTransferManager.h"

#include "base/Log.h"
#include "deskflow/clipboardpaste/PasteFeature.h"
#include "deskflow/clipboardpaste/PasteSource.h"
#include "server/ServerFilePeer.h"

#include <QString>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace deskflow::server {

namespace {

//! lastElement is the last element of a path, whichever separator it uses.
QString lastElementOf(const QString &path)
{
  const auto slash = path.lastIndexOf(QChar(u'/'));
  const auto backslash = path.lastIndexOf(QChar(u'\\'));
  return path.mid((std::max)(slash, backslash) + 1);
}

} // namespace

void ServerFileTransferManager::setPasteSource(paste::PasteSource *source)
{
  m_pasteSource = source;
}

bool ServerFileTransferManager::pasteCarried(const void *key) const
{
  const auto *found = peer(key);
  // on only while both switches are on: the paste is part of the file transfer
  return found != nullptr && found->bound() && found->minorVersion() >= paste::kMinorVersion && paste::isEnabled() &&
         m_settings.enabled;
}

void ServerFileTransferManager::onPasteRequest(const void *key, const paste::PasteRequestMsg &msg)
{
  if (!pasteCarried(key) || m_pasteSource == nullptr) {
    return;
  }
  // not const: the handle is moved out of it below
  auto result = m_pasteSource->resolveAndOpen(
      paste::tokenFromWords(msg.token), msg.index, paste::Requester::fromConnection(reinterpret_cast<uintptr_t>(key))
  );
  using paste::PasteRequestStatus;
  switch (result.status) {
  case PasteRequestStatus::Available:
    break;
  case PasteRequestStatus::Used:
    refusePaste(key, msg, paste::PasteRefusal::Used);
    return;
  case PasteRequestStatus::Changed:
    refusePaste(key, msg, paste::PasteRefusal::Changed);
    return;
  case PasteRequestStatus::SourceOff:
    refusePaste(key, msg, paste::PasteRefusal::SourceOff);
    return;
  case PasteRequestStatus::OutOfRange:
  case PasteRequestStatus::Expired:
    // the wire has no word of its own for an index past the reference: the
    // reference names no such file, which is what a paste cannot use
    refusePaste(key, msg, paste::PasteRefusal::Expired);
    return;
  case PasteRequestStatus::Unreadable:
    refusePaste(key, msg, paste::PasteRefusal::Unreadable);
    return;
  }

  // the handle is read, never the name; it is held as long as the transfer reads
  const uint64_t size = result.opened.size();
  auto handle = std::make_shared<paste::OpenedFile>(std::move(result.opened));
  const proto::ReadCallback source = [handle](uint32_t maxBytes) {
    const auto data = handle->read(maxBytes);
    if (!data.has_value()) {
      return proto::SourceResult{std::string(), false, true};
    }
    const bool end = data->empty();
    return proto::SourceResult{std::move(*data), end, false};
  };
  auto *found = peer(key);
  std::optional<proto::FileFailure> refusal;
  const QString path = QString::fromStdString(result.file.path);
  const bool sent = found->send()->sendFileAs(msg.transferId, lastElementOf(path), size, source, refusal);
  if (!sent) {
    using paste::PasteRefusal;
    switch (refusal.value_or(proto::FileFailure::Disabled)) {
    case proto::FileFailure::Busy:
      refusePaste(key, msg, PasteRefusal::Busy);
      break;
    case proto::FileFailure::TooLarge:
      refusePaste(key, msg, PasteRefusal::TooLarge);
      break;
    default:
      refusePaste(key, msg, PasteRefusal::Unreadable);
      break;
    }
    return;
  }
  startSend(*found, path, msg.transferId, size);
}

void ServerFileTransferManager::refusePaste(
    const void *key, const paste::PasteRequestMsg &msg, paste::PasteRefusal reason
)
{
  auto *found = peer(key);
  if (found != nullptr && pasteCarried(key)) {
    found->port().pasteInvalid(paste::PasteInvalidMsg{msg.transferId, reason});
  }
}

void ServerFileTransferManager::onPasteInvalid(const void *key, const paste::PasteInvalidMsg &msg)
{
  const auto *found = peer(key);
  if (found != nullptr && m_pasteReceiver != nullptr) {
    m_pasteReceiver->invalid(found->name().toStdString(), msg);
  }
}

void ServerFileTransferManager::noteLocalKey(KeyID keyId, KeyModifierMask mask, bool down)
{
  if (m_pasteReceiver == nullptr || !paste::isEnabled() || !m_settings.enabled) {
    return;
  }
  if (!down) {
    m_pasteReceiver->noteKeyUp(keyId);
    return;
  }
  // the clock is told first: the waiter measures its deadline from the last
  // time it was told, and a first tick long after the request would end it
  advancePasteClock();
  const bool pasteKey = paste::PasteReceiver::isPasteKey(keyId, mask);
  m_pasteReceiver->noteKeyDown(keyId, mask);
  // E3: any other key of the user ends a paste that waits
  if (!pasteKey && m_pasteReceiver->isWaiting()) {
    m_pasteReceiver->noteOtherInput();
  }
}

bool ServerFileTransferManager::isPasteOffer(const void *key, const proto::FileOfferMsg &msg)
{
  // the switch of the files is part of the switch of the paste (the GUI
  // disables the one with the other), so the endpoint is on for the offer
  if (m_pasteReceiver == nullptr || !m_settings.enabled || !paste::isEnabled()) {
    return false;
  }
  return m_pasteReceiver->offer(
             peer(key) != nullptr ? peer(key)->name().toStdString() : std::string(), msg.transferId, msg.fileName,
             proto::joinFileSize(msg.sizeHigh, msg.sizeLow)
         ) == paste::OfferVerdict::AutoAccept;
}

void ServerFileTransferManager::pasteFeatureOff()
{
  // S4: told before the endpoints end the transfer, so the paste is given up
  // with its own reason rather than left to the clock
  if (m_pasteReceiver != nullptr) {
    m_pasteReceiver->featureOff();
  }
}

bool ServerFileTransferManager::isPasteWaiting() const
{
  return m_pasteReceiver != nullptr && m_pasteReceiver->isWaiting();
}

std::string ServerFileTransferManager::pasteConnection() const
{
  // the paste goes to the secondary that owns the clipboard, and only over a
  // connection that carries the messages
  const std::string owner = m_env.clipboardOwner ? m_env.clipboardOwner(kClipboardClipboard) : std::string();
  const auto *found = peerNamed(QString::fromStdString(owner));
  if (found == nullptr || !pasteCarried(found->key())) {
    return std::string();
  }
  return owner;
}

void ServerFileTransferManager::sendPasteRequest(const std::string &connection, const paste::PasteRequestMsg &request)
{
  auto *found = peerNamed(QString::fromStdString(connection));
  if (found == nullptr || !pasteCarried(found->key()) || !found->port().pasteRequest(request)) {
    return;
  }
  m_pasteConnection = connection;
}

uint32_t ServerFileTransferManager::nextPasteId(const std::string &connection)
{
  // the request numbers above everything answered on this connection and the
  // last request of it: an offer of a number under those counts as answered
  // already. the offers of this computer live at kPrimaryFirstWireId and
  // above, so a request that would reach them leaves no number to ask with.
  auto *found = peerNamed(QString::fromStdString(connection));
  if (found == nullptr || found->receive() == nullptr) {
    return 0;
  }
  const uint32_t next = (std::max)(found->receive()->lastOfferId(), found->lastPasteRequestId()) + 1;
  if (next == 0 || next >= kPrimaryFirstWireId) {
    return 0;
  }
  found->notePasteRequestId(next);
  return next;
}

void ServerFileTransferManager::advancePasteClock()
{
  // the clock of the endpoints is a monotonic one by its contract, in
  // seconds; the waiter takes the same time in milliseconds, and never one
  // before the last it was told
  const double seconds = m_env.clock();
  const auto nowMs = static_cast<uint64_t>((std::max)(0.0, seconds) * 1000.0);
  if (nowMs < m_pasteNowMs) {
    return;
  }
  m_pasteNowMs = nowMs;
  m_pasteReceiver->tick(m_pasteNowMs);
}

} // namespace deskflow::server
