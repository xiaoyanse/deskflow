/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

/**
 * @file ServerFileTransferAsk.cpp
 * @brief The part of the server's file transfer manager that holds an offer
 * back until the user of this computer said yes.
 */

#include "server/ServerFileTransferManager.h"

#include "base/Log.h"
#include "server/ServerFilePeer.h"
#include "server/ServerFileWords.h"

#include <QString>

#include <cstdint>
#include <utility>

namespace deskflow::server {

namespace {

//! refusalOf says how a request that ended without a yes is answered on the
//! wire: only a peer of 1.11 or later knows \p answer, an older one gets the
//! denial it knows.
uint8_t refusalOf(uint8_t answer, int minorVersion)
{
  return minorVersion >= kAskMinorVersion ? answer : proto::AnswerDenied;
}

} // namespace

void ServerFileTransferManager::holdOffer(ServerFilePeer &peer, const proto::FileOfferMsg &msg)
{
  if (m_ask.holds(peer.key(), msg.transferId)) {
    // the same offer again while it waits: nothing new to ask
    return;
  }
  if (m_ask.full()) {
    // one request too many: answered busy, and reported like any refusal
    peer.receive()->rejectOffer(msg, proto::AnswerBusy);
    return;
  }
  const auto id = m_nextId++;
  m_ask.hold(peer.key(), id, msg, [this, key = peer.key(), msg] { takeOffer(key, msg); });
  if (peer.minorVersion() >= kAskMinorVersion) {
    // the sender is told to wait on, and shows that to its user
    peer.port().out().sendFileAccept(proto::FileAcceptMsg{msg.transferId, proto::AnswerAsked, 0});
  }
  LOG_INFO(
      "file transfer with \"%s\" asked about: \"%s\" (%llu bytes)", peer.name().toStdString().c_str(),
      fileWords::displayName(QString::fromStdString(msg.fileName)).toStdString().c_str(),
      static_cast<unsigned long long>(proto::joinFileSize(msg.sizeHigh, msg.sizeLow))
  );
  if (m_env.gui.receiveRequest) {
    // the name and the source are the text of the peer, shown as such
    payload::FileReceiveRequest request;
    request.id = id;
    request.name = fileWords::displayName(QString::fromStdString(msg.fileName));
    request.size = static_cast<qint64>(proto::joinFileSize(msg.sizeHigh, msg.sizeLow));
    request.source = fileWords::displayName(peer.name());
    m_env.gui.receiveRequest(request);
  }
}

bool ServerFileTransferManager::takeCancel(const void *key, uint32_t wireId)
{
  const auto request = m_ask.takeWire(key, wireId);
  if (!request.has_value()) {
    return false;
  }
  // the sender withdrew the offer: nothing runs here, so nothing is answered
  // and the endpoint is not told
  resolveAsk(*request, payload::ReceiveResolutionReasons::Cancelled);
  return true;
}

void ServerFileTransferManager::dropAsksOf(const void *key)
{
  if (m_closing) {
    return;
  }
  for (const auto &request : m_ask.takeOf(key)) {
    resolveAsk(request, payload::ReceiveResolutionReasons::Cancelled);
  }
}

void ServerFileTransferManager::expireAsks()
{
  for (const auto &request : m_ask.expire()) {
    // nobody answered before the deadline: the sender is let go
    endAsk(request, proto::AnswerAskTimedOut, payload::ReceiveResolutionReasons::TimedOut);
  }
}

void ServerFileTransferManager::replyFileReceive(quint32 id, bool accept)
{
  const auto request = m_ask.reply(id);
  if (!request.has_value()) {
    // the request timed out, or the sender withdrew the offer, before the
    // answer came
    LOG_DEBUG("file receive reply (id: %u, accept: %d) has no request to answer", id, accept ? 1 : 0);
    return;
  }
  if (accept) {
    auto *found = peer(request->key);
    if (found != nullptr && found->receive()->isAnswered(request->offer.transferId)) {
      // a later offer of the same peer was answered while this one waited:
      // the endpoint would ignore it, so the sender is let go as busy
      endAsk(*request, proto::AnswerBusy, payload::ReceiveResolutionReasons::Declined);
      return;
    }
    resolveAsk(*request, payload::ReceiveResolutionReasons::Accepted);
    request->accept();
    return;
  }
  endAsk(*request, proto::AnswerDeclined, payload::ReceiveResolutionReasons::Declined);
}

void ServerFileTransferManager::resolveAsk(const proto::AskRequest &request, const QString &reason)
{
  if (m_env.gui.receiveResolved) {
    m_env.gui.receiveResolved(payload::FileReceiveResolved{request.guiId, reason});
  }
}

void ServerFileTransferManager::endAsk(const proto::AskRequest &request, uint8_t answer, const QString &reason)
{
  auto *found = peer(request.key);
  if (found == nullptr) {
    return;
  }
  const uint8_t onTheWire = refusalOf(answer, found->minorVersion());
  if (found->receive()->isAnswered(request.offer.transferId)) {
    // a later offer of this peer was answered, so the endpoint would say
    // nothing: the refusal is written for it
    found->port().out().sendFileAccept(proto::FileAcceptMsg{request.offer.transferId, onTheWire, 0});
  } else {
    // the endpoint marks the offer as answered and sends the refusal; the
    // report it raises is held back, as the GUI is told by the resolution
    found->setAskRefused(request.offer.transferId);
    found->receive()->rejectOffer(request.offer, onTheWire);
  }
  resolveAsk(request, reason);
}

} // namespace deskflow::server
