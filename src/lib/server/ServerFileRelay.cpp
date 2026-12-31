/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

/**
 * @file ServerFileRelay.cpp
 * @brief The file transfers that go through the primary from one peer to
 * another, message by message.
 */

#include "server/ServerFileRelay.h"

#include "base/Log.h"

#include <QString>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <utility>

namespace deskflow::server {

namespace {

//! How many times the window of the receiver may be in flight, in chunks.
constexpr uint64_t kInFlightChunks = 2;

//! bytes is \p size for the log, as the transfer logs write it.
QString bytes(uint64_t size)
{
  return QString::number(static_cast<qulonglong>(size));
}

} // namespace

ServerFileRelay::ServerFileRelay(Outlet outlet) : m_outlet(std::move(outlet))
{
  // do nothing
}

void ServerFileRelay::begin(
    const void *source, uint32_t sourceId, const QString &sourceName, const void *target, uint32_t targetId,
    const QString &targetName, const proto::FileOfferMsg &msg
)
{
  auto transfer = std::make_unique<Transfer>();
  transfer->source = source;
  transfer->sourceId = sourceId;
  transfer->target = target;
  transfer->targetId = targetId;
  transfer->sourceName = sourceName;
  transfer->targetName = targetName;
  transfer->fileName = QString::fromStdString(msg.fileName);
  transfer->size = proto::joinFileSize(msg.sizeHigh, msg.sizeLow);
  m_transfers.push_back(std::move(transfer));
}

ServerFileRelay::Transfer *ServerFileRelay::relayed(const void *key, uint32_t wireId, bool fromSource)
{
  for (auto &transfer : m_transfers) {
    const bool mine = fromSource ? transfer->source == key && transfer->sourceId == wireId
                                 : transfer->target == key && transfer->targetId == wireId;
    if (mine) {
      return transfer.get();
    }
  }
  return nullptr;
}

void ServerFileRelay::end(const Transfer *transfer, const QString &outcome)
{
  const auto name = transfer->fileName.toStdString();
  LOG_INFO(
      "file transfer relayed from \"%s\" to \"%s\" ended: \"%s\" (%s bytes, %s)",
      transfer->sourceName.toStdString().c_str(), transfer->targetName.toStdString().c_str(), name.c_str(),
      bytes(transfer->size).toStdString().c_str(), outcome.toStdString().c_str()
  );
  std::erase_if(m_transfers, [transfer](const auto &kept) { return kept.get() == transfer; });
}

void ServerFileRelay::abortOverrun(const Transfer &transfer) const
{
  toTarget(transfer, proto::FileCancelMsg{transfer.targetId, static_cast<uint8_t>(proto::CancelReason::Error)});
  toSource(transfer, proto::FileCancelMsg{transfer.sourceId, static_cast<uint8_t>(proto::CancelReason::Error)});
}

bool ServerFileRelay::forward(const void *key, const proto::FileAcceptMsg &msg)
{
  auto *transfer = relayed(key, msg.transferId, false);
  if (transfer == nullptr) {
    return false;
  }
  toSource(*transfer, proto::FileAcceptMsg{transfer->sourceId, msg.result, msg.credit});
  if (msg.result == proto::AnswerAccept) {
    transfer->state = State::Active;
    transfer->topCredit = msg.credit;
    const auto name = transfer->fileName.toStdString();
    LOG_INFO(
        "file transfer relayed from \"%s\" to \"%s\": \"%s\" (0/%s bytes)",
        transfer->sourceName.toStdString().c_str(), transfer->targetName.toStdString().c_str(), name.c_str(),
        bytes(transfer->size).toStdString().c_str()
    );
  } else if (msg.result != proto::AnswerAsked) {
    end(transfer, QString("refused (%1)").arg(msg.result));
  }
  return true;
}

bool ServerFileRelay::forward(const void *key, const proto::WindowUpdateMsg &msg)
{
  auto *transfer = relayed(key, msg.transferId, false);
  if (transfer == nullptr) {
    return false;
  }
  toSource(*transfer, proto::WindowUpdateMsg{transfer->sourceId, msg.credit});
  // the limit follows the widest window: a window made smaller does not make
  // the chunks already in flight too many
  transfer->topCredit = (std::max)(transfer->topCredit, msg.credit);
  return true;
}

bool ServerFileRelay::forward(const void *key, const proto::FileCancelMsg &msg)
{
  auto *cancelled = relayed(key, msg.transferId, true);
  if (cancelled != nullptr) {
    toTarget(*cancelled, proto::FileCancelMsg{cancelled->targetId, msg.reason});
    end(cancelled, QStringLiteral("cancelled by the sender"));
    return true;
  }
  cancelled = relayed(key, msg.transferId, false);
  if (cancelled != nullptr) {
    toSource(*cancelled, proto::FileCancelMsg{cancelled->sourceId, msg.reason});
    end(cancelled, QStringLiteral("cancelled by the receiver"));
    return true;
  }
  return false;
}

bool ServerFileRelay::forward(const void *key, const proto::FileChunkMsg &msg)
{
  auto *transfer = relayed(key, msg.transferId, true);
  if (transfer == nullptr) {
    return false;
  }
  // nothing runs before the answer
  if (transfer->state != State::Active) {
    return true;
  }
  const uint64_t limit = kInFlightChunks * transfer->topCredit * proto::MaxChunkBytes;
  if (msg.data.size() > limit - transfer->inFlight) {
    abortOverrun(*transfer);
    end(transfer, QStringLiteral("too much in flight"));
    return true;
  }
  const auto size = static_cast<uint32_t>(msg.data.size());
  toTarget(*transfer, proto::FileChunkMsg{transfer->targetId, msg.chunkIndex, msg.data});
  transfer->unacked.push_back(size);
  transfer->inFlight += size;
  return true;
}

bool ServerFileRelay::forward(const void *key, const proto::FileAckMsg &msg)
{
  auto *transfer = relayed(key, msg.transferId, false);
  if (transfer == nullptr) {
    return false;
  }
  toSource(*transfer, proto::FileAckMsg{transfer->sourceId, msg.chunkIndex});
  if (!transfer->unacked.empty()) {
    transfer->inFlight -= transfer->unacked.front();
    transfer->unacked.pop_front();
  }
  return true;
}

bool ServerFileRelay::forward(const void *key, const proto::FileDataEndMsg &msg)
{
  auto *transfer = relayed(key, msg.transferId, true);
  if (transfer == nullptr) {
    return false;
  }
  if (transfer->state == State::Active) {
    auto forwarded = msg;
    forwarded.transferId = transfer->targetId;
    toTarget(*transfer, forwarded);
  }
  return true;
}

bool ServerFileRelay::forward(const void *key, const proto::FileResultMsg &msg)
{
  auto *transfer = relayed(key, msg.transferId, false);
  if (transfer == nullptr) {
    return false;
  }
  toSource(*transfer, proto::FileResultMsg{transfer->sourceId, msg.status, msg.fileName});
  end(transfer, msg.status == proto::TransferResultOk ? QStringLiteral("finished")
                                                      : QString("failed (%1)").arg(msg.status));
  return true;
}

void ServerFileRelay::peerGone(const void *key)
{
  // a copy: ending a transfer edits the list
  std::vector<Transfer *> ending;
  for (auto &transfer : m_transfers) {
    if (transfer->source == key || transfer->target == key) {
      ending.push_back(transfer.get());
    }
  }
  for (auto *transfer : ending) {
    const bool wasSource = transfer->source == key;
    const void *other = wasSource ? transfer->target : transfer->source;
    const auto otherId = wasSource ? transfer->targetId : transfer->sourceId;
    if (other != key) {
      send(other, proto::FileCancelMsg{otherId, static_cast<uint8_t>(proto::CancelReason::PeerGone)});
    }
    end(transfer, QStringLiteral("peer gone"));
  }
}

bool ServerFileRelay::isRelayed(const void *key) const
{
  return std::any_of(m_transfers.begin(), m_transfers.end(), [key](const auto &transfer) {
    return transfer->source == key || transfer->target == key;
  });
}

} // namespace deskflow::server
