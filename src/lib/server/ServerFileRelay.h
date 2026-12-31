/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#pragma once

#include "deskflow/filetransfer/FileMessageSink.h"
#include "deskflow/filetransfer/FileMessages.h"
#include "deskflow/filetransfer/FileSessionTypes.h"

#include <QString>

#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <type_traits>
#include <variant>
#include <vector>

//! Where the file transfer of the primary computer meets the outside world.
namespace deskflow::server {

namespace proto = ::deskflow::filetransfer;

/**
 * @brief RelayMessage is a message of a transfer that may be one relayed
 * through this computer.
 */
using RelayMessage = std::variant<
    proto::FileAcceptMsg, proto::WindowUpdateMsg, proto::FileCancelMsg, proto::FileChunkMsg, proto::FileAckMsg,
    proto::FileDataEndMsg, proto::FileResultMsg>;

/**
 * @brief ServerFileRelay carries the file messages of transfers that go from
 * one peer of the primary to another: the primary is in between and writes
 * nothing to disk. The endpoints of neither connection take part; the
 * integrity of the file is between the sender and the receiver, which check
 * it with the digest and the result of the transfer.
 *
 * A relayed transfer is in one of two states. Offering: the offer went on to
 * the receiver and its answer is waited for. Active: the answer was accept
 * and the chunks flow. The first result, or a cancel from either end, ends
 * it, as does the departure of a peer.
 *
 * The object is used on one thread, that of its owner.
 */
class ServerFileRelay
{
public:
  /**
   * @brief Outlet is where the messages to the peer of a key go; it answers
   * null for a peer that is gone.
   */
  using Outlet = std::function<proto::FileMessageSink *(const void *key)>;

  explicit ServerFileRelay(Outlet outlet);

  /**
   * @brief begin notes that the offer \p msg, which the peer \p source sent
   * as \p sourceId, is relayed to the peer \p target as \p targetId. The
   * offer itself is written by the caller, which chose \p targetId.
   */
  void begin(
      const void *source, uint32_t sourceId, const QString &sourceName, const void *target, uint32_t targetId,
      const QString &targetName, const proto::FileOfferMsg &msg
  );

  /**
   * @brief forward relays \p msg, which the peer \p key sent, to the other
   * end of the relayed transfer it belongs to.
   * @return false when \p msg belongs to no relayed transfer, so it is left
   * to the endpoints of the connection.
   */
  bool forward(const void *key, const proto::FileAcceptMsg &msg);
  bool forward(const void *key, const proto::WindowUpdateMsg &msg);
  bool forward(const void *key, const proto::FileCancelMsg &msg);
  bool forward(const void *key, const proto::FileChunkMsg &msg);
  bool forward(const void *key, const proto::FileAckMsg &msg);
  bool forward(const void *key, const proto::FileDataEndMsg &msg);
  bool forward(const void *key, const proto::FileResultMsg &msg);

  /// peerGone ends every relayed transfer the peer \p key is an end of and
  /// tells the other end of each that the peer went away.
  void peerGone(const void *key);

  /// isRelayed tells whether the peer \p key is an end of a relay in progress.
  bool isRelayed(const void *key) const;

  size_t size() const
  {
    return m_transfers.size();
  }

private:
  enum class State : uint8_t
  {
    Offering,
    Active
  };

  /**
   * @brief Transfer is one relayed transfer: its two ends by connection and
   * wire number, and what the memory limit needs.
   */
  struct Transfer
  {
    const void *source = nullptr;
    uint32_t sourceId = 0;
    const void *target = nullptr;
    uint32_t targetId = 0;
    QString sourceName;
    QString targetName;
    QString fileName;
    uint64_t size = 0;
    State state = State::Offering;
    /// topCredit is the largest window credit the receiver gave.
    uint16_t topCredit = 0;
    /// unacked holds the size of every chunk forwarded and not acknowledged.
    std::deque<uint32_t> unacked;
    uint64_t inFlight = 0;
  };

  /// sendOne writes \p msg to \p out by its typed method.
  template <typename Msg> static void sendOne(proto::FileMessageSink &out, const Msg &msg)
  {
    if constexpr (std::is_same_v<Msg, proto::FileAcceptMsg>) {
      out.sendFileAccept(msg);
    } else if constexpr (std::is_same_v<Msg, proto::WindowUpdateMsg>) {
      out.sendWindowUpdate(msg);
    } else if constexpr (std::is_same_v<Msg, proto::FileCancelMsg>) {
      out.sendFileCancel(msg);
    } else if constexpr (std::is_same_v<Msg, proto::FileChunkMsg>) {
      out.sendFileChunk(msg);
    } else if constexpr (std::is_same_v<Msg, proto::FileAckMsg>) {
      out.sendFileAck(msg);
    } else if constexpr (std::is_same_v<Msg, proto::FileDataEndMsg>) {
      out.sendFileDataEnd(msg);
    } else {
      out.sendFileResult(msg);
    }
  }
  /// send writes \p msg to the peer \p key; a peer that is gone gets nothing.
  template <typename Msg> void send(const void *key, const Msg &msg) const
  {
    if (auto *out = m_outlet(key); out != nullptr) {
      sendOne(*out, msg);
    }
  }
  /// toSource and toTarget write to the end of \p transfer that sends and
  /// receives the file.
  template <typename Msg> void toSource(const Transfer &transfer, const Msg &msg) const
  {
    send(transfer.source, msg);
  }
  template <typename Msg> void toTarget(const Transfer &transfer, const Msg &msg) const
  {
    send(transfer.target, msg);
  }

  /// relayed is the transfer of which \p key is the receiving end, or the
  /// sending end when \p fromSource, with the number \p wireId; else null.
  Transfer *relayed(const void *key, uint32_t wireId, bool fromSource);

  /// end logs the outcome of \p transfer and forgets it; the pointer is dead after.
  void end(const Transfer *transfer, const QString &outcome);

  /// abortOverrun cancels \p transfer at both ends: more is in flight than allowed.
  void abortOverrun(const Transfer &transfer) const;

  const Outlet m_outlet;
  std::vector<std::unique_ptr<Transfer>> m_transfers;
};

} // namespace deskflow::server
