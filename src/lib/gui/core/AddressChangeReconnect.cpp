/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "gui/core/AddressChangeReconnect.h"

#include <QTimer>

namespace deskflow::gui {

AddressChangeReconnect::AddressChangeReconnect(QObject *parent) : QObject(parent), m_settleTimer{new QTimer(this)}
{
  m_settleTimer->setSingleShot(true);
  connect(m_settleTimer, &QTimer::timeout, this, &AddressChangeReconnect::onSettleTimer);
}

void AddressChangeReconnect::setIntervals(int settleMs, int cooldownMs)
{
  m_settleMs = qMax(settleMs, 0);
  m_cooldownMs = qMax(cooldownMs, 0);
}

void AddressChangeReconnect::addressesChanged(const QStringList &addresses)
{
  m_addresses = addresses;
  m_pending = true;
  m_settleTimer->start(m_settleMs);
}

void AddressChangeReconnect::onSettleTimer()
{
  if (!m_pending) {
    return;
  }
  m_pending = false;

  // An empty list means the network is down or being switched; wait for the new addresses.
  if (m_addresses.isEmpty()) {
    return;
  }
  if (!m_canReconnect || !m_canReconnect()) {
    return;
  }

  const auto now = m_clock ? m_clock() : 0;
  if (m_lastReconnectMs >= 0 && now - m_lastReconnectMs < m_cooldownMs) {
    return;
  }

  m_lastReconnectMs = now;
  Q_EMIT reconnectRequested();
}

} // namespace deskflow::gui
