/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "client/UpstreamInput.h"

#include "base/IEventQueue.h"
#include "base/Log.h"
#include "arch/Arch.h"
#include "client/ServerProxy1_11.h"
#include "client/ServerProxy1_9.h"
#include "deskflow/AppUtil.h"
#include "deskflow/IPrimaryComputer.h"

#include <algorithm>
#include <array>

namespace {

// edge hit resend cadence: every 100 ms for the first second, then back off
// and stay at 2 s.  the fast phase covers the usual switch delays, the
// back-off keeps a cursor resting at the edge fresh without flooding the
// server.
// at most this many local input activity reports per second; the first is sent
// at once, and the server ends the session on the first it accepts
constexpr double kActivityMinInterval = 0.05;

constexpr double kEdgeFastResendInterval = 0.1;
constexpr uint32_t kEdgeFastResendCount = 10;
constexpr std::array<double, 5> kEdgeBackoffIntervals = {0.2, 0.4, 0.8, 1.6, 2.0};

double edgeResendInterval(uint32_t sentResends)
{
  if (sentResends < kEdgeFastResendCount) {
    return kEdgeFastResendInterval;
  }
  const auto index = std::min<size_t>(sentResends - kEdgeFastResendCount, kEdgeBackoffIntervals.size() - 1);
  return kEdgeBackoffIntervals[index];
}

} // namespace

UpstreamInput::UpstreamInput(
    IEventQueue *events, std::function<ServerProxy1_9 *()> proxy, std::function<LocalMode()> localMode,
    std::function<void(int32_t, int32_t)> moveCursor
)
    : m_events(events),
      m_proxy(std::move(proxy)),
      m_localMode(std::move(localMode)),
      m_moveCursor(std::move(moveCursor))
{
  assert(m_events != nullptr);
}

UpstreamInput::~UpstreamInput()
{
  cancelEdgeResendTimer();
}

void UpstreamInput::addHandlers(void *target)
{
  m_events->addHandler(EventTypes::LocalEdgeHit, target, [this](const auto &e) { handleLocalEdgeHit(e); });
  m_events->addHandler(EventTypes::KeyStateKeyDown, target, [this](const auto &e) { handleLocalKeyDown(e); });
  m_events->addHandler(EventTypes::KeyStateKeyUp, target, [this](const auto &e) { handleLocalKeyUp(e); });
  m_events->addHandler(EventTypes::KeyStateKeyRepeat, target, [this](const auto &e) { handleLocalKeyRepeat(e); });
  m_events->addHandler(EventTypes::PrimaryComputerButtonDown, target, [this](const auto &e) {
    handleLocalButtonDown(e);
  });
  m_events->addHandler(EventTypes::PrimaryComputerButtonUp, target, [this](const auto &e) { handleLocalButtonUp(e); });
  m_events->addHandler(EventTypes::PrimaryComputerMotionOnSecondary, target, [this](const auto &e) {
    handleLocalMotion(e);
  });
  m_events->addHandler(EventTypes::PrimaryComputerWheel, target, [this](const auto &e) { handleLocalWheel(e); });
  m_events->addHandler(EventTypes::LocalInputActivity, target, [this](const auto &e) { handleLocalActivity(e); });
}

void UpstreamInput::removeHandlers(void *target)
{
  reset();
  m_events->removeHandler(EventTypes::LocalEdgeHit, target);
  m_events->removeHandler(EventTypes::KeyStateKeyDown, target);
  m_events->removeHandler(EventTypes::KeyStateKeyUp, target);
  m_events->removeHandler(EventTypes::KeyStateKeyRepeat, target);
  m_events->removeHandler(EventTypes::PrimaryComputerButtonDown, target);
  m_events->removeHandler(EventTypes::PrimaryComputerButtonUp, target);
  m_events->removeHandler(EventTypes::PrimaryComputerMotionOnSecondary, target);
  m_events->removeHandler(EventTypes::PrimaryComputerWheel, target);
  m_events->removeHandler(EventTypes::LocalInputActivity, target);
}

void UpstreamInput::reset()
{
  cancelEdgeResendTimer();
  m_inEdgeZone = false;
  m_edgeResendsSent = 0;
  m_hasLastEdgeHit = false;
  m_activitySent = false;
}

void UpstreamInput::cancelZoneTracking()
{
  cancelEdgeResendTimer();
  m_inEdgeZone = false;
  m_edgeResendsSent = 0;
}

void UpstreamInput::handleModeChange(LocalMode mode, bool backToWatch)
{
  // whatever the change, the next local input in Watch is reported at once
  m_activitySent = false;

  if (backToWatch) {
    placeCursorForReturnToWatch();
  } else if (mode != LocalMode::Watch) {
    cancelZoneTracking();
  }
}

void UpstreamInput::setClock(std::function<double()> now)
{
  m_now = std::move(now);
}

void UpstreamInput::placeCursorForReturnToWatch()
{
  cancelZoneTracking();

  if (!m_hasLastEdgeHit) {
    return;
  }

  auto x = m_lastEdgeHit.x;
  auto y = m_lastEdgeHit.y;
  switch (m_lastEdgeHit.direction) {
  case Direction::Left:
    ++x;
    break;
  case Direction::Right:
    --x;
    break;
  case Direction::Top:
    ++y;
    break;
  case Direction::Bottom:
    --y;
    break;
  case Direction::NoDirection:
    return;
  }

  m_moveCursor(x, y);
}

void UpstreamInput::handleLocalActivity(const Event &)
{
  // only local input made in Watch is reported: Relay forwards it event by event
  if (m_localMode() != LocalMode::Watch) {
    return;
  }

  // the first is sent at once, the rest are rate limited: a moving mouse makes
  // a thousand events a second and the server ends the session on the first
  if (m_activitySent && m_now() - m_activityTime < kActivityMinInterval) {
    return;
  }

  // only a proxy of 1.11 knows the message
  auto *proxy = dynamic_cast<ServerProxy1_11 *>(m_proxy());
  if (proxy == nullptr) {
    return;
  }

  m_activitySent = true;
  m_activityTime = m_now();
  proxy->sendLocalInputActivity();
}

void UpstreamInput::handleLocalEdgeHit(const Event &event)
{
  const auto *info = static_cast<const deskflow::EdgeHitInfo *>(event.getData());
  auto *proxy = m_proxy();
  if (info == nullptr || proxy == nullptr || m_localMode() != LocalMode::Watch) {
    return;
  }

  if (info->direction == Direction::NoDirection) {
    // leaving the zone ends the current hit and its resends; the next hit is
    // only reported after the cursor has left the zone once
    if (m_inEdgeZone) {
      proxy->sendEdgeHit(Direction::NoDirection, info->x, info->y);
      cancelZoneTracking();
    }
    return;
  }

  // remember the last hit for the resends and for the return to Watch
  m_hasLastEdgeHit = true;
  m_lastEdgeHit = *info;

  if (m_inEdgeZone) {
    return;
  }

  m_inEdgeZone = true;
  m_edgeResendsSent = 0;
  proxy->sendEdgeHit(m_lastEdgeHit.direction, m_lastEdgeHit.x, m_lastEdgeHit.y);
  scheduleEdgeResend();
}

void UpstreamInput::handleEdgeResendTimer()
{
  cancelEdgeResendTimer();
  if (!m_inEdgeZone) {
    return;
  }

  auto *proxy = m_proxy();
  if (proxy == nullptr || m_localMode() != LocalMode::Watch) {
    cancelZoneTracking();
    return;
  }

  proxy->sendEdgeHit(m_lastEdgeHit.direction, m_lastEdgeHit.x, m_lastEdgeHit.y);
  ++m_edgeResendsSent;
  scheduleEdgeResend();
}

void UpstreamInput::scheduleEdgeResend()
{
  cancelEdgeResendTimer();
  m_edgeTimer = m_events->newOneShotTimer(edgeResendInterval(m_edgeResendsSent), nullptr);
  m_events->addHandler(EventTypes::Timer, m_edgeTimer, [this](const auto &) { handleEdgeResendTimer(); });
}

void UpstreamInput::cancelEdgeResendTimer()
{
  if (m_edgeTimer != nullptr) {
    m_events->removeHandler(EventTypes::Timer, m_edgeTimer);
    m_events->deleteTimer(m_edgeTimer);
    m_edgeTimer = nullptr;
  }
}

void UpstreamInput::handleLocalKeyDown(const Event &event)
{
  const auto *info = static_cast<const IKeyState::KeyInfo *>(event.getData());
  auto *proxy = m_proxy();
  if (info == nullptr || proxy == nullptr || m_localMode() != LocalMode::Relay) {
    return;
  }

  proxy->sendKeyDown(info->m_key, info->m_mask, info->m_button, AppUtil::instance().getCurrentLanguageCode());
}

void UpstreamInput::handleLocalKeyUp(const Event &event)
{
  const auto *info = static_cast<const IKeyState::KeyInfo *>(event.getData());
  auto *proxy = m_proxy();
  if (info == nullptr || proxy == nullptr || m_localMode() != LocalMode::Relay) {
    return;
  }

  proxy->sendKeyUp(info->m_key, info->m_mask, info->m_button);
}

void UpstreamInput::handleLocalKeyRepeat(const Event &event)
{
  const auto *info = static_cast<const IKeyState::KeyInfo *>(event.getData());
  auto *proxy = m_proxy();
  if (info == nullptr || proxy == nullptr || m_localMode() != LocalMode::Relay) {
    return;
  }

  proxy->sendKeyRepeat(
      info->m_key, info->m_mask, static_cast<uint16_t>(info->m_count), info->m_button,
      AppUtil::instance().getCurrentLanguageCode()
  );
}

void UpstreamInput::handleLocalButtonDown(const Event &event)
{
  const auto *info = static_cast<const IPrimaryComputer::ButtonInfo *>(event.getData());
  auto *proxy = m_proxy();
  if (info == nullptr || proxy == nullptr || m_localMode() != LocalMode::Relay) {
    return;
  }

  proxy->sendMouseDown(info->m_button);
}

void UpstreamInput::handleLocalButtonUp(const Event &event)
{
  const auto *info = static_cast<const IPrimaryComputer::ButtonInfo *>(event.getData());
  auto *proxy = m_proxy();
  if (info == nullptr || proxy == nullptr || m_localMode() != LocalMode::Relay) {
    return;
  }

  proxy->sendMouseUp(info->m_button);
}

void UpstreamInput::handleLocalMotion(const Event &event)
{
  const auto *info = static_cast<const IPrimaryComputer::MotionInfo *>(event.getData());
  auto *proxy = m_proxy();
  if (info == nullptr || proxy == nullptr || m_localMode() != LocalMode::Relay) {
    return;
  }

  proxy->sendMouseRelativeMove(info->m_x, info->m_y);
}

void UpstreamInput::handleLocalWheel(const Event &event)
{
  const auto *info = static_cast<const IPrimaryComputer::WheelInfo *>(event.getData());
  auto *proxy = m_proxy();
  if (info == nullptr || proxy == nullptr || m_localMode() != LocalMode::Relay) {
    return;
  }

  proxy->sendMouseWheel(info->m_xDelta, info->m_yDelta);
}
