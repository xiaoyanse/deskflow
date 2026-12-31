/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "deskflow/filetransfer/FileMessages.h"
#include "deskflow/filetransfer/FileTransferWorker.h"

#include <QtGlobal>

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace deskflow::filetransfer {

//! MaxPendingAsks is how many offers may wait for an answer at once; an
//! offer that comes while they are all taken is answered busy.
constexpr size_t MaxPendingAsks = 4;

/**
 * @brief AskRequest is an offer held back until the user of this computer
 * said yes: nothing was written and no answer but "asked" went to the peer.
 */
struct AskRequest
{
  /// key is the connection the offer came on, as its owner knows it.
  const void *key = nullptr;
  /// guiId is the number the GUI knows the request by.
  quint32 guiId = 0;
  /// accept hands the offer to the endpoint, as the user agreed.
  std::function<void()> accept;
  FileOfferMsg offer;
  /// deadline is the clock time after which nobody's answer counts.
  double deadline = 0.0;
};

/**
 * @brief FileAskGate holds the offers of a computer that asks before it
 * takes a file, until one of four things ends the wait: the answer of the
 * user, the deadline, a cancel of the sender, or the connection going away.
 *
 * The gate only keeps the requests and tells the time; what becomes of one
 * that ends is left to its owner, who is handed the request back. The clock
 * is the one of the endpoints, so a test turns the time.
 *
 * The object is used on one thread. An accept callback runs inside reply(),
 * after the request left the gate, so it may make a new request of its own.
 */
class FileAskGate
{
public:
  /**
   * @param timeoutSeconds is how long a request waits for the user.
   */
  FileAskGate(Clock clock, double timeoutSeconds);

  /// size is how many requests wait for an answer.
  size_t size() const;
  /// full tells whether every place is taken, so no offer is kept.
  bool full() const;
  /// holds tells whether the offer \p wireId of \p key waits here.
  bool holds(const void *key, uint32_t wireId) const;
  /**
   * @brief hold keeps the offer \p msg of \p key under \p guiId.
   * @return false when the gate is full and the offer was not kept.
   */
  bool hold(const void *key, quint32 guiId, const FileOfferMsg &msg, std::function<void()> accept);
  /// reply takes the request the GUI knows as \p guiId, if it still waits.
  std::optional<AskRequest> reply(quint32 guiId);
  /// takeWire takes the request of the offer \p wireId of \p key, if any.
  std::optional<AskRequest> takeWire(const void *key, uint32_t wireId);
  /// takeOf takes every request that came on \p key.
  std::vector<AskRequest> takeOf(const void *key);
  /// expire takes every request whose deadline has passed.
  std::vector<AskRequest> expire();

private:
  std::vector<AskRequest> m_requests;
  const Clock m_clock;
  const double m_timeoutSeconds;
};

} // namespace deskflow::filetransfer
