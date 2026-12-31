/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

/**
 * @file ServerFileTransferRelay.cpp
 * @brief The part of the server's file transfer manager that hands the
 * offers made for another computer to the relay.
 */

#include "server/ServerFileTransferManager.h"

#include "base/Log.h"
#include "server/ServerFilePeer.h"
#include "server/ServerFileRelay.h"

#include <QString>

#include <cstdint>
#include <string>
#include <variant>

namespace deskflow::server {

namespace {

//! Tells, in one word, why an offer for another computer went no further.
QString relayRefusal(const QString &targetName, uint8_t answer)
{
  if (answer == proto::AnswerNoTarget) {
    return QString("no computer called \"%1\"").arg(targetName);
  }
  return QStringLiteral("busy");
}

} // namespace

proto::FileMessageSink *ServerFileTransferManager::outlet(const void *key) const
{
  auto *found = peer(key);
  return found != nullptr && found->bound() ? &found->port().out() : nullptr;
}

bool ServerFileTransferManager::relayMessage(const void *key, const RelayMessage &msg) const
{
  return std::visit([this, key](const auto &message) { return m_relay->forward(key, message); }, msg);
}

void ServerFileTransferManager::relayOffer(ServerFilePeer &source, const proto::FileOfferMsg &msg)
{
  const auto targetName = QString::fromStdString(msg.targetName);
  ServerFilePeer *target = peerNamed(targetName);
  uint8_t answer = proto::AnswerAccept;
  if (target == nullptr || !target->bound()) {
    answer = proto::AnswerNoTarget;
  } else if (source.send()->isActive() || target->send()->isActive()) {
    // an offer of this end on either connection could share its number with
    // one end of the relay, and its answers would be taken for the other's
    answer = proto::AnswerBusy;
  } else if (target->send()->lastWireId() == UINT32_MAX) {
    // the numbers of that connection are used up
    answer = proto::AnswerBusy;
  }
  if (answer != proto::AnswerAccept) {
    source.port().out().sendFileAccept(proto::FileAcceptMsg{msg.transferId, answer, 0});
    LOG_INFO(
        "file transfer relayed from \"%s\" to \"%s\" ended: \"%s\" (%llu bytes, %s)",
        source.name().toStdString().c_str(), targetName.toStdString().c_str(), msg.fileName.c_str(),
        static_cast<unsigned long long>(proto::joinFileSize(msg.sizeHigh, msg.sizeLow)),
        relayRefusal(targetName, answer).toStdString().c_str()
    );
    return;
  }

  // the number is the next of that connection, so no offer of this end can
  // share it, and this end starts above it from now on
  auto offer = msg;
  offer.transferId = target->send()->lastWireId() + 1;
  offer.targetName.clear();
  target->send()->noteWireId(offer.transferId);
  target->port().out().sendFileOffer(offer);
  m_relay->begin(source.key(), msg.transferId, source.name(), target->key(), offer.transferId, target->name(), msg);
}

} // namespace deskflow::server
