/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "server/EdgeSwitchArbiter.h"

namespace deskflow::server {

namespace {

// A hit counts as recent within this window when the source has no hit history.
constexpr double kFreshHitWindow = 0.25;
// Backed-off sources repeat slowly, so the window grows with their hit interval.
constexpr double kFreshHitIntervals = 2.0;

bool isSide(Direction side)
{
  return side >= Direction::FirstDirection && side <= Direction::LastDirection;
}

} // namespace

Decision EdgeSwitchArbiter::hit(const std::string &source, Direction side, bool cornerLocked, double now)
{
  if (!isSide(side) || m_lockToComputer || cornerLocked) {
    return Decision::Refuse;
  }

  Slot &slot = m_slots[source];
  recordHit(slot, now);

  if (m_switchTwoTapEnabled) {
    return hitWithTwoTap(slot, side, now);
  }
  return hitWithDelay(slot, side, now);
}

Decision EdgeSwitchArbiter::timeout(const std::string &source, bool neighbourConnected, double now, bool needsFreshHit)
{
  const auto i = m_slots.find(source);
  if (i == m_slots.end()) {
    return Decision::Refuse;
  }

  Slot &slot = i->second;
  const bool wasWaiting = slot.isWaiting;
  const double delay = m_switchDelay;
  const double started = slot.waitStart;
  const bool isFresh = !needsFreshHit || (now - slot.lastHitTime) <= freshnessWindow(slot);
  clearPending(slot);

  const bool delayElapsed = wasWaiting && (now - started) >= delay;
  if (!delayElapsed || !neighbourConnected || !isFresh || m_lockToComputer) {
    return Decision::Refuse;
  }
  return Decision::SwitchNow;
}

void EdgeSwitchArbiter::cancel(const std::string &source)
{
  Slot *slot = findSlot(source);
  if (slot == nullptr) {
    return;
  }
  cancelSlot(*slot);
}

void EdgeSwitchArbiter::clear(const std::string &source)
{
  m_slots.erase(source);
}

void EdgeSwitchArbiter::setSwitchDelay(double delay)
{
  m_switchDelay = delay < 0.0 ? 0.0 : delay;
}

void EdgeSwitchArbiter::setSwitchTwoTapDelay(double delay)
{
  m_switchTwoTapDelay = delay < 0.0 ? 0.0 : delay;
}

void EdgeSwitchArbiter::setSwitchTwoTapEnabled(bool enabled)
{
  m_switchTwoTapEnabled = enabled;
}

void EdgeSwitchArbiter::setLockToComputer(bool locked)
{
  m_lockToComputer = locked;
}

bool EdgeSwitchArbiter::isWaiting(const std::string &source) const
{
  const Slot *slot = findSlot(source);
  return slot != nullptr && slot->isWaiting;
}

double EdgeSwitchArbiter::remainingDelay(const std::string &source, double now) const
{
  const Slot *slot = findSlot(source);
  if (slot == nullptr || !slot->isWaiting) {
    return 0.0;
  }
  const double elapsed = now - slot->waitStart;
  return elapsed >= m_switchDelay ? 0.0 : m_switchDelay - elapsed;
}

EdgeSwitchArbiter::Slot *EdgeSwitchArbiter::findSlot(const std::string &source)
{
  const auto i = m_slots.find(source);
  return i == m_slots.end() ? nullptr : &i->second;
}

const EdgeSwitchArbiter::Slot *EdgeSwitchArbiter::findSlot(const std::string &source) const
{
  const auto i = m_slots.find(source);
  return i == m_slots.end() ? nullptr : &i->second;
}

double EdgeSwitchArbiter::freshnessWindow(const Slot &slot) const
{
  if (!slot.hasPreviousHit) {
    return kFreshHitWindow;
  }
  const double lastInterval = slot.lastHitTime - slot.previousHitTime;
  const double window = kFreshHitIntervals * lastInterval;
  return window > kFreshHitWindow ? window : kFreshHitWindow;
}

void EdgeSwitchArbiter::clearPending(Slot &slot)
{
  slot.isWaiting = false;
  slot.waitSide = Direction::NoDirection;
  slot.isArmed = false;
  slot.armedSide = Direction::NoDirection;
  slot.leftSinceArmed = false;
}

// A leave message ends the delay but only marks the double tap as left, so the
// next hit on the edge counts as the second tap.
void EdgeSwitchArbiter::cancelSlot(Slot &slot)
{
  slot.isWaiting = false;
  slot.waitSide = Direction::NoDirection;
  if (slot.isArmed) {
    slot.leftSinceArmed = true;
  }
}

void EdgeSwitchArbiter::recordHit(Slot &slot, double now)
{
  if (slot.hasHit) {
    slot.previousHitTime = slot.lastHitTime;
    slot.hasPreviousHit = true;
  }
  slot.hasHit = true;
  slot.lastHitTime = now;
}

bool EdgeSwitchArbiter::isWaitingSide(const Slot &slot, Direction side) const
{
  return slot.isWaiting && slot.waitSide == side;
}

Decision EdgeSwitchArbiter::hitWithDelay(Slot &slot, Direction side, double now)
{
  if (m_switchDelay <= 0.0) {
    return Decision::SwitchNow;
  }
  startDelay(slot, side, now);
  return Decision::Wait;
}

// Same as the primary: start only when no delay is running or the side changed,
// so a repeated hit on the waiting side never restarts the delay.
void EdgeSwitchArbiter::startDelay(Slot &slot, Direction side, double now)
{
  if (m_switchDelay <= 0.0 || isWaitingSide(slot, side)) {
    return;
  }
  slot.isWaiting = true;
  slot.waitSide = side;
  slot.waitStart = now;
}

Decision EdgeSwitchArbiter::hitWithTwoTap(Slot &slot, Direction side, double now)
{
  // As the primary: the delay keeps running with the tap armed, so a tap that is
  // not followed by a second one still switches when the delay elapses.
  startDelay(slot, side, now);
  const Decision pending = m_switchDelay > 0.0 ? Decision::Wait : Decision::Armed;

  const bool inWindow = (now - slot.armedTime) <= m_switchTwoTapDelay;
  const bool isSameTap = slot.isArmed && slot.armedSide == side && inWindow;
  if (isSameTap && slot.leftSinceArmed) {
    clearPending(slot);
    return Decision::SwitchNow;
  }

  // A hit without a leave in between, a hit on another side or a late hit makes
  // this the first tap of a new double tap.
  if (!isSameTap) {
    slot.isArmed = true;
    slot.armedSide = side;
    slot.armedTime = now;
    slot.leftSinceArmed = false;
  }
  return pending;
}

} // namespace deskflow::server
