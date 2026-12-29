/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

//! The switch pause lease of Server: members that live outside Server.cpp to
//! keep that file from growing.

#include "server/Server.h"

#include "base/EventQueueTimer.h"
#include "base/Log.h"
#include "server/PrimaryClient.h"

#include <algorithm>
#include <string>
#include <vector>

namespace {

//! Longest lease accepted; a pause never outlives a sender that stopped renewing
constexpr double kMaxSwitchPauseSeconds = 30.0;

} // namespace

bool Server::isSwitchPaused() const
{
  return m_switchPaused;
}

void Server::setSwitchPaused(double seconds)
{
  if (seconds <= 0.0) {
    clearSwitchPaused();
    return;
  }

  // a renewal only moves the lease: the edges stay as they are
  const bool wasPaused = m_switchPaused;
  if (m_switchPause.timer != nullptr) {
    m_events->deleteTimer(m_switchPause.timer);
    m_switchPause.timer = nullptr;
  }

  if (!wasPaused) {
    // a switch that waits for its delay is dropped, not held until the pause
    // ends: the cursor may be somewhere else by then
    stopSwitch();
    std::vector<std::string> waiting;
    for (const auto &wait : m_edgeWaits) {
      waiting.push_back(wait.first);
    }
    for (const auto &name : waiting) {
      cancelEdgeWait(name);
      m_arbiter.cancel(name);
    }
    leaveMotionEdge(getName(motionController()));
    m_switchPaused = true;
    LOG_DEBUG("switching is paused for %d ms", static_cast<int>(std::min(seconds, kMaxSwitchPauseSeconds) * 1000));
    // no live edge: the hook of the primary stops holding the cursor
    m_primaryClient->reconfigure(getActivePrimarySides());
  }

  m_switchPause.timer = m_events->newOneShotTimer(std::min(seconds, kMaxSwitchPauseSeconds), &m_switchPause);
}

void Server::clearSwitchPaused()
{
  if (!m_switchPaused) {
    return;
  }
  if (m_switchPause.timer != nullptr) {
    m_events->deleteTimer(m_switchPause.timer);
    m_switchPause.timer = nullptr;
  }
  m_switchPaused = false;
  LOG_DEBUG("switch pause is released");
  m_primaryClient->reconfigure(getActivePrimarySides());
}

void Server::handleSwitchPauseTimeout()
{
  clearSwitchPaused();
}
