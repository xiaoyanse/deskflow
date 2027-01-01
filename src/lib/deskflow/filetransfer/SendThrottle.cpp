/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2027 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/filetransfer/SendThrottle.h"

#include "deskflow/filetransfer/FileMessages.h"
#include "deskflow/filetransfer/FileTransferWorker.h"

#include <algorithm>

namespace deskflow::filetransfer {

namespace {

//! capacityFor is what the bucket holds at most: one second of the rate, but
//! never less than one chunk, so even the slowest rate lets a chunk go.
double capacityFor(qint64 rateBytesPerSec)
{
  return std::max<double>(static_cast<double>(MaxChunkBytes), static_cast<double>(rateBytesPerSec));
}

} // namespace

SendThrottle::SendThrottle(std::function<double()> clock) : m_clock(std::move(clock))
{
}

std::shared_ptr<SendThrottle> SendThrottle::instance()
{
  static const std::shared_ptr<SendThrottle> one{std::make_shared<SendThrottle>(&steadyNow)};
  return one;
}

void SendThrottle::configureRateKb(qint64 rateKb)
{
  std::lock_guard<std::mutex> lock(m_mutex);
  m_rateBytesPerSec = rateKb * 1024;
  // the bucket starts over, so a change of the cap cannot spend tokens that
  // the old cap had put aside
  m_tokens = capacityFor(m_rateBytesPerSec);
  m_lastRefill = m_clock();
  m_started = true;
}

bool SendThrottle::acquire(uint32_t bytes)
{
  std::lock_guard<std::mutex> lock(m_mutex);
  // unlimited keeps no state at all: the engine runs as it did before there
  // was a throttle, to the last timing
  if (!limited()) {
    return true;
  }

  const double now = m_clock();
  if (!m_started) {
    // the first ask draws on a full bucket
    m_tokens = capacityFor(m_rateBytesPerSec);
    m_lastRefill = now;
    m_started = true;
  } else {
    const double capacity = capacityFor(m_rateBytesPerSec);
    m_tokens = std::min(capacity, m_tokens + (now - m_lastRefill) * static_cast<double>(m_rateBytesPerSec));
    m_lastRefill = now;
  }
  if (m_tokens < static_cast<double>(bytes)) {
    return false;
  }
  m_tokens -= static_cast<double>(bytes);
  return true;
}

} // namespace deskflow::filetransfer
