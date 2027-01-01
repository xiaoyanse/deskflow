/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2027 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QHash>

#include <cstdint>

namespace deskflow::gui {

/**
 * @brief RetryGate keeps a transfer from being sent again in a burst: one
 *        attempt per cooldown, counted per entry. The core refuses a second
 *        transfer of a busy direction on its own; the gate keeps the user from
 *        clicking into that refusal.
 */
class RetryGate
{
public:
  explicit RetryGate(qint64 cooldownMs = 3000) : m_cooldownMs(cooldownMs)
  {
  }

  /// canAttempt tells whether an entry may be sent again at \p nowMs.
  bool canAttempt(quint64 id, qint64 nowMs) const
  {
    const auto last = m_lastAttempt.constFind(id);
    return last == m_lastAttempt.constEnd() || nowMs - *last >= m_cooldownMs;
  }

  /// markAttempt notes an attempt of \p id at \p nowMs.
  void markAttempt(quint64 id, qint64 nowMs)
  {
    m_lastAttempt.insert(id, nowMs);
  }

private:
  qint64 m_cooldownMs = 0;
  QHash<quint64, qint64> m_lastAttempt;
};

} // namespace deskflow::gui
