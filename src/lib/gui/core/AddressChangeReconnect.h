/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QObject>
#include <QStringList>

#include <functional>

class QTimer;

namespace deskflow::gui {

/**
 * @brief kAddressSettleMs is how long the address list must be stable before a reconnect is considered.
 */
constexpr int kAddressSettleMs = 5000;

/**
 * @brief kReconnectCooldownMs is the minimum time between two reconnects caused by address changes.
 */
constexpr int kReconnectCooldownMs = 30000;

/**
 * @brief AddressChangeReconnect asks for one reconnect after the local addresses settle on a new list.
 *
 * Switching networks usually reports an empty list first and the new addresses a moment later,
 * so the request is delayed until the list is stable, and rate limited by a cooldown.
 */
class AddressChangeReconnect : public QObject
{
  Q_OBJECT

public:
  using Clock = std::function<qint64()>;

  explicit AddressChangeReconnect(QObject *parent = nullptr);

  /**
   * @brief setIntervals replaces the settle and cooldown times; tests pass short values.
   */
  void setIntervals(int settleMs, int cooldownMs);
  void setClock(Clock clock) { m_clock = std::move(clock); }

  /**
   * @brief setCanReconnect decides whether a reconnect makes sense now (core started, not connected).
   */
  void setCanReconnect(std::function<bool()> canReconnect) { m_canReconnect = std::move(canReconnect); }

  /**
   * @brief addressesChanged restarts the settle timer; an empty list never triggers a reconnect by itself.
   */
  void addressesChanged(const QStringList &addresses);

Q_SIGNALS:
  void reconnectRequested();

private Q_SLOTS:
  // private slot: a test raises the settle moment by name instead of waiting on a timer
  void onSettleTimer();

private:
  QTimer *m_settleTimer;
  Clock m_clock;
  std::function<bool()> m_canReconnect;
  QStringList m_addresses;
  int m_settleMs = kAddressSettleMs;
  int m_cooldownMs = kReconnectCooldownMs;
  qint64 m_lastReconnectMs = -1;
  bool m_pending = false;
};

} // namespace deskflow::gui
