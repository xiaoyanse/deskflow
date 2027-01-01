/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2027 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QtGlobal>

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>

namespace deskflow::filetransfer {

/**
 * @brief SendThrottle is the token bucket that caps how fast this computer
 *        sends files. All sends of the process share the one instance, so the
 *        cap is on the total of what goes out, not on each transfer.
 *
 * The bucket holds one second worth of bytes at the set rate, but never less
 * than one chunk. What a quiet period accumulates is therefore bounded, and a
 * transfer shorter than the bucket is not slowed at all. An unlimited throttle
 * grants every ask and keeps no state, so the sending engine behaves exactly
 * as it did before there was a throttle.
 *
 * The clock tells seconds of a monotonic clock, the same kind the send engine
 * is driven with; tests hand a fake one to their own instance. The product
 * uses instance().
 *
 * The one instance is shared by the thread that pushes the settings and every
 * thread that sends, so both entries lock the same mutex.
 */
class SendThrottle
{
public:
  explicit SendThrottle(std::function<double()> clock);

  /// instance is the one throttle of this process that every sender shares.
  static std::shared_ptr<SendThrottle> instance();

  /// configureRateKb sets the cap in KiB per second; zero means unlimited.
  /// It takes effect at once, on the sends that are running already.
  void configureRateKb(qint64 rateKb);

  bool limited() const
  {
    return m_rateBytesPerSec > 0;
  }

  qint64 rateBytesPerSec() const
  {
    return m_rateBytesPerSec;
  }

  /// acquire asks to send \p bytes now; false means the bucket is empty and
  /// the send must wait for it to refill.
  bool acquire(uint32_t bytes);

private:
  std::function<double()> m_clock;
  std::mutex m_mutex;
  qint64 m_rateBytesPerSec = 0;
  double m_tokens = 0.0;
  double m_lastRefill = 0.0;
  bool m_started = false;
};

} // namespace deskflow::filetransfer
