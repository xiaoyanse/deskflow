/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "base/DirectionTypes.h"

#include <map>
#include <string>

namespace deskflow::server {

enum class Decision
{
  SwitchNow,
  Wait,
  Armed,
  Refuse
};

//! Edge switch arbitration with one slot per source computer
/*!
Decides edge hits reported by secondary computers. A double tap switches only on
a hit that follows a leave message from the source, inside the double tap window. All times are seconds on the
caller's clock; no system clock or event queue is used. Each source has its own
slot and no call touches the slot of another source.
*/
class EdgeSwitchArbiter
{
public:
  Decision hit(const std::string &source, Direction side, bool cornerLocked, double now);
  //! \p needsFreshHit false for a source that reports only while its pointer
  //! moves, such as the server: its pointer rests on the edge during the delay
  Decision timeout(const std::string &source, bool neighbourConnected, double now, bool needsFreshHit = true);
  void cancel(const std::string &source);
  void clear(const std::string &source);

  void setSwitchDelay(double delay);
  void setSwitchTwoTapDelay(double delay);
  void setSwitchTwoTapEnabled(bool enabled);
  void setLockToComputer(bool locked);

  //! True while the source waits for its switch delay to elapse
  bool isWaiting(const std::string &source) const;
  //! Seconds until the switch delay of a waiting source elapses, else zero
  double remainingDelay(const std::string &source, double now) const;

private:
  struct Slot
  {
    bool isWaiting = false;
    Direction waitSide = Direction::NoDirection;
    double waitStart = 0.0;

    bool isArmed = false;
    Direction armedSide = Direction::NoDirection;
    double armedTime = 0.0;
    // The source reported leaving the edge since the tap was armed
    bool leftSinceArmed = false;

    // Hit history, kept across cancel() and reset by clear()
    bool hasHit = false;
    bool hasPreviousHit = false;
    double previousHitTime = 0.0;
    double lastHitTime = 0.0;
  };

  Slot *findSlot(const std::string &source);
  const Slot *findSlot(const std::string &source) const;
  double freshnessWindow(const Slot &slot) const;
  void clearPending(Slot &slot);
  void cancelSlot(Slot &slot);
  Decision hitWithDelay(Slot &slot, Direction side, double now);
  void startDelay(Slot &slot, Direction side, double now);
  Decision hitWithTwoTap(Slot &slot, Direction side, double now);
  void recordHit(Slot &slot, double now);
  bool isWaitingSide(const Slot &slot, Direction side) const;

  std::map<std::string, Slot> m_slots;
  double m_switchDelay = 0.0;
  double m_switchTwoTapDelay = 0.0;
  bool m_switchTwoTapEnabled = false;
  bool m_lockToComputer = false;
};

} // namespace deskflow::server
