/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "server/EdgeSwitchArbiter.h"

#include <QTest>

#include <cmath>

namespace {

using deskflow::server::Decision;
using deskflow::server::EdgeSwitchArbiter;

constexpr double kTolerance = 1e-9;

bool near(double actual, double expected)
{
  return std::abs(actual - expected) < kTolerance;
}

bool decided(Decision actual, Decision expected)
{
  return actual == expected;
}

} // namespace

class EdgeSwitchArbiterTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // Tests are run in order top to bottom
  void hit_defaults_switchesNow();
  void hit_lockToComputer_refusesAndKeepsState();
  void hit_cornerLocked_refusesAndKeepsState();
  void hit_delayZero_switchesNow();
  void hit_delayPositive_waits();
  void hit_delayPositive_repeatedHitDoesNotRestart();
  void hit_delayPositive_sideChangeRestarts();
  void timeout_neighbourDisconnected_refuses();
  void timeout_staleHit_refuses();
  void timeout_withoutFreshHitRequired_switches();
  void timeout_slowClient_switches();
  void timeout_clearsPending();
  void timeout_lockToComputer_refuses();
  void hit_twoTap_firstHitArms();
  void hit_twoTap_secondHitSwitchesAndDisarms();
  void hit_twoTap_outsideWindowRestarts();
  void hit_twoTap_windowEdgeSwitches();
  void hit_twoTap_leaveThenSecondTapSwitches();
  void hit_twoTap_repeatWithoutLeaveIsNotSecondTap();
  void hit_twoTap_delayRunsWhileArmed();
  void hit_twoTap_delayWithNoSecondTap_switches();
  void hit_twoTap_delayWithSecondTap_switchesAtOnce();
  void hit_twoTap_otherSideRestarts();
  void hit_twoTap_timeoutDisarms();
  void sources_areIndependent();
  void sources_timeoutDoesNotTouchOther();
  void cancel_keepsHistory();
  void cancel_keepsArmedTap();
  void clear_resetsHistory();
  void unknownSource_isSafe();
  void invalidDirection_refuses();
};

void EdgeSwitchArbiterTests::hit_defaults_switchesNow()
{
  EdgeSwitchArbiter arbiter;
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 1.0), Decision::SwitchNow));
  QVERIFY(!arbiter.isWaiting("alpha"));
}

void EdgeSwitchArbiterTests::hit_lockToComputer_refusesAndKeepsState()
{
  EdgeSwitchArbiter arbiter;
  arbiter.setLockToComputer(true);
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 1.0), Decision::Refuse));
  QVERIFY(!arbiter.isWaiting("alpha"));
  QVERIFY(decided(arbiter.timeout("alpha", true, 1.1), Decision::Refuse));

  arbiter.setLockToComputer(false);
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 2.0), Decision::SwitchNow));
}

void EdgeSwitchArbiterTests::hit_cornerLocked_refusesAndKeepsState()
{
  EdgeSwitchArbiter arbiter;
  arbiter.setSwitchTwoTapEnabled(true);
  arbiter.setSwitchTwoTapDelay(1.0);

  QVERIFY(decided(arbiter.hit("alpha", Direction::Top, false, 1.0), Decision::Armed));
  QVERIFY(decided(arbiter.hit("alpha", Direction::Top, true, 1.5), Decision::Refuse));
  arbiter.cancel("alpha");
  QVERIFY(decided(arbiter.hit("alpha", Direction::Top, false, 1.6), Decision::SwitchNow));
}

void EdgeSwitchArbiterTests::hit_delayZero_switchesNow()
{
  EdgeSwitchArbiter arbiter;
  arbiter.setSwitchDelay(0.0);
  QVERIFY(decided(arbiter.hit("alpha", Direction::Right, false, 1.0), Decision::SwitchNow));
  QVERIFY(decided(arbiter.hit("alpha", Direction::Right, false, 1.1), Decision::SwitchNow));
  QVERIFY(!arbiter.isWaiting("alpha"));
  QVERIFY(near(arbiter.remainingDelay("alpha", 1.1), 0.0));
}

void EdgeSwitchArbiterTests::hit_delayPositive_waits()
{
  EdgeSwitchArbiter arbiter;
  arbiter.setSwitchDelay(1.0);

  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 1.0), Decision::Wait));
  QVERIFY(arbiter.isWaiting("alpha"));
  QVERIFY(near(arbiter.remainingDelay("alpha", 1.0), 1.0));
  QVERIFY(near(arbiter.remainingDelay("alpha", 1.4), 0.6));
}

void EdgeSwitchArbiterTests::hit_delayPositive_repeatedHitDoesNotRestart()
{
  EdgeSwitchArbiter arbiter;
  arbiter.setSwitchDelay(1.0);

  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 1.0), Decision::Wait));
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 1.4), Decision::Wait));
  QVERIFY(near(arbiter.remainingDelay("alpha", 1.4), 0.6));

  // Just before the delay elapses: refused, and the wait ends with the timeout.
  QVERIFY(decided(arbiter.timeout("alpha", true, 1.9), Decision::Refuse));
  QVERIFY(!arbiter.isWaiting("alpha"));

  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 3.0), Decision::Wait));
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 3.5), Decision::Wait));
  QVERIFY(decided(arbiter.timeout("alpha", true, 4.0), Decision::SwitchNow));
  QVERIFY(!arbiter.isWaiting("alpha"));
}

void EdgeSwitchArbiterTests::hit_delayPositive_sideChangeRestarts()
{
  EdgeSwitchArbiter arbiter;
  arbiter.setSwitchDelay(1.0);

  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 1.0), Decision::Wait));
  QVERIFY(decided(arbiter.hit("alpha", Direction::Right, false, 1.5), Decision::Wait));
  QVERIFY(near(arbiter.remainingDelay("alpha", 1.5), 1.0));
  QVERIFY(near(arbiter.remainingDelay("alpha", 1.6), 0.9));

  QVERIFY(decided(arbiter.hit("alpha", Direction::Right, false, 2.3), Decision::Wait));
  QVERIFY(decided(arbiter.timeout("alpha", true, 2.5), Decision::SwitchNow));
}

void EdgeSwitchArbiterTests::timeout_neighbourDisconnected_refuses()
{
  EdgeSwitchArbiter arbiter;
  arbiter.setSwitchDelay(1.0);

  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 10.0), Decision::Wait));
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 10.8), Decision::Wait));
  QVERIFY(decided(arbiter.timeout("alpha", false, 11.0), Decision::Refuse));
  QVERIFY(!arbiter.isWaiting("alpha"));
}

void EdgeSwitchArbiterTests::timeout_staleHit_refuses()
{
  EdgeSwitchArbiter arbiter;
  arbiter.setSwitchDelay(1.0);

  // A hit 100 ms before the delay elapsed is inside the fixed 250 ms window.
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 10.0), Decision::Wait));
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 10.9), Decision::Wait));
  QVERIFY(decided(arbiter.timeout("alpha", true, 11.0), Decision::SwitchNow));

  // Short history keeps the window small: 300 ms since the last hit is stale.
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 20.0), Decision::Wait));
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 20.9), Decision::Wait));
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 21.0), Decision::Wait));
  QVERIFY(decided(arbiter.timeout("alpha", true, 21.3), Decision::Refuse));

  // 350 ms is fresh once the interval grows to 200 ms (window 400 ms).
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 30.0), Decision::Wait));
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 30.8), Decision::Wait));
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 31.0), Decision::Wait));
  QVERIFY(decided(arbiter.timeout("alpha", true, 31.35), Decision::SwitchNow));
}

void EdgeSwitchArbiterTests::timeout_withoutFreshHitRequired_switches()
{
  EdgeSwitchArbiter arbiter;
  arbiter.setSwitchDelay(1.0);

  // The source reported once and rests on the edge: no hit is fresh any more.
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 10.0), Decision::Wait));
  QVERIFY(decided(arbiter.timeout("alpha", true, 11.0, false), Decision::SwitchNow));
  QVERIFY(!arbiter.isWaiting("alpha"));

  // Everything else still applies: the neighbour and the lock.
  QVERIFY(decided(arbiter.hit("alpha", Direction::Right, false, 20.0), Decision::Wait));
  QVERIFY(decided(arbiter.timeout("alpha", false, 21.0, false), Decision::Refuse));
  QVERIFY(decided(arbiter.hit("alpha", Direction::Right, false, 30.0), Decision::Wait));
  arbiter.setLockToComputer(true);
  QVERIFY(decided(arbiter.timeout("alpha", true, 31.0, false), Decision::Refuse));
  arbiter.setLockToComputer(false);

  // The default keeps the freshness rule for sources that repeat their hits.
  arbiter.clear("alpha");
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 40.0), Decision::Wait));
  QVERIFY(decided(arbiter.timeout("alpha", true, 41.0), Decision::Refuse));
}

void EdgeSwitchArbiterTests::timeout_slowClient_switches()
{
  EdgeSwitchArbiter arbiter;
  arbiter.setSwitchDelay(1.0);

  // A client backed off to one hit every two seconds.
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 10.0), Decision::Wait));
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 12.0), Decision::Wait));
  QVERIFY(decided(arbiter.timeout("alpha", true, 16.0), Decision::SwitchNow));

  // Beyond twice the interval the hit is stale again.
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 20.0), Decision::Wait));
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 22.0), Decision::Wait));
  QVERIFY(decided(arbiter.timeout("alpha", true, 26.001), Decision::Refuse));
}

void EdgeSwitchArbiterTests::timeout_clearsPending()
{
  EdgeSwitchArbiter arbiter;
  arbiter.setSwitchDelay(1.0);

  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 10.0), Decision::Wait));
  QVERIFY(decided(arbiter.timeout("alpha", true, 10.1), Decision::Refuse));
  QVERIFY(!arbiter.isWaiting("alpha"));
  QVERIFY(decided(arbiter.timeout("alpha", true, 11.0), Decision::Refuse));

  // The next hit starts a new wait.
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 12.0), Decision::Wait));
  QVERIFY(near(arbiter.remainingDelay("alpha", 12.0), 1.0));
}

void EdgeSwitchArbiterTests::hit_twoTap_firstHitArms()
{
  EdgeSwitchArbiter arbiter;
  arbiter.setSwitchTwoTapEnabled(true);
  arbiter.setSwitchTwoTapDelay(1.0);

  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 1.0), Decision::Armed));
  QVERIFY(!arbiter.isWaiting("alpha"));
  QVERIFY(decided(arbiter.timeout("alpha", true, 1.1), Decision::Refuse));
}

void EdgeSwitchArbiterTests::hit_twoTap_secondHitSwitchesAndDisarms()
{
  EdgeSwitchArbiter arbiter;
  arbiter.setSwitchTwoTapEnabled(true);
  arbiter.setSwitchTwoTapDelay(1.0);

  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 1.0), Decision::Armed));
  arbiter.cancel("alpha");
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 1.5), Decision::SwitchNow));

  // The switch consumed the armed tap.
  arbiter.cancel("alpha");
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 1.6), Decision::Armed));
  arbiter.cancel("alpha");
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 1.7), Decision::SwitchNow));
}

void EdgeSwitchArbiterTests::hit_twoTap_outsideWindowRestarts()
{
  EdgeSwitchArbiter arbiter;
  arbiter.setSwitchTwoTapEnabled(true);
  arbiter.setSwitchTwoTapDelay(1.0);

  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 5.0), Decision::Armed));
  arbiter.cancel("alpha");
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 6.001), Decision::Armed));
  arbiter.cancel("alpha");
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 6.5), Decision::SwitchNow));
}

void EdgeSwitchArbiterTests::hit_twoTap_windowEdgeSwitches()
{
  EdgeSwitchArbiter arbiter;
  arbiter.setSwitchTwoTapEnabled(true);
  arbiter.setSwitchTwoTapDelay(1.0);

  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 7.0), Decision::Armed));
  arbiter.cancel("alpha");
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 8.0), Decision::SwitchNow));
}

void EdgeSwitchArbiterTests::hit_twoTap_leaveThenSecondTapSwitches()
{
  EdgeSwitchArbiter arbiter;
  arbiter.setSwitchTwoTapEnabled(true);
  arbiter.setSwitchTwoTapDelay(1.0);

  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 9.0), Decision::Armed));
  arbiter.cancel("alpha");
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 9.2), Decision::SwitchNow));
}

void EdgeSwitchArbiterTests::hit_twoTap_otherSideRestarts()
{
  EdgeSwitchArbiter arbiter;
  arbiter.setSwitchTwoTapEnabled(true);
  arbiter.setSwitchTwoTapDelay(1.0);

  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 10.0), Decision::Armed));
  QVERIFY(decided(arbiter.hit("alpha", Direction::Right, false, 10.1), Decision::Armed));
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 10.2), Decision::Armed));
  arbiter.cancel("alpha");
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 10.3), Decision::SwitchNow));
}

void EdgeSwitchArbiterTests::hit_twoTap_timeoutDisarms()
{
  EdgeSwitchArbiter arbiter;
  arbiter.setSwitchTwoTapEnabled(true);
  arbiter.setSwitchTwoTapDelay(1.0);

  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 11.0), Decision::Armed));
  QVERIFY(decided(arbiter.timeout("alpha", true, 11.1), Decision::Refuse));
  arbiter.cancel("alpha");
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 11.2), Decision::Armed));
}

void EdgeSwitchArbiterTests::sources_areIndependent()
{
  EdgeSwitchArbiter arbiter;
  arbiter.setSwitchTwoTapEnabled(true);
  arbiter.setSwitchTwoTapDelay(1.0);
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 1.0), Decision::Armed));
  arbiter.cancel("alpha");
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 1.1), Decision::SwitchNow));

  arbiter.setSwitchTwoTapEnabled(false);
  arbiter.setSwitchDelay(1.0);
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 2.0), Decision::Wait));
  QVERIFY(decided(arbiter.hit("beta", Direction::Right, true, 2.5), Decision::Refuse));
  QVERIFY(!arbiter.isWaiting("beta"));
  arbiter.cancel("beta");
  arbiter.clear("beta");

  QVERIFY(arbiter.isWaiting("alpha"));
  QVERIFY(near(arbiter.remainingDelay("alpha", 2.5), 0.5));
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 2.8), Decision::Wait));
  QVERIFY(near(arbiter.remainingDelay("alpha", 2.8), 0.2));
  QVERIFY(decided(arbiter.timeout("alpha", true, 3.0), Decision::SwitchNow));

  // An armed double tap survives anything done to another source.
  arbiter.setSwitchDelay(0.0);
  arbiter.setSwitchTwoTapEnabled(true);
  QVERIFY(decided(arbiter.hit("alpha", Direction::Top, false, 4.0), Decision::Armed));
  arbiter.cancel("alpha");
  QVERIFY(decided(arbiter.hit("beta", Direction::Right, true, 4.1), Decision::Refuse));
  arbiter.cancel("beta");
  arbiter.clear("beta");
  QVERIFY(decided(arbiter.hit("alpha", Direction::Top, false, 4.2), Decision::SwitchNow));

  // A waiting source is not touched by another source's timeout either.
  arbiter.setSwitchTwoTapEnabled(false);
  arbiter.setSwitchDelay(1.0);
  QVERIFY(decided(arbiter.hit("alpha", Direction::Top, false, 5.0), Decision::Wait));
  QVERIFY(decided(arbiter.hit("beta", Direction::Right, false, 5.0), Decision::Wait));
  QVERIFY(decided(arbiter.timeout("beta", false, 6.0), Decision::Refuse));
  QVERIFY(arbiter.isWaiting("alpha"));
  QVERIFY(near(arbiter.remainingDelay("alpha", 6.0), 0.0));
}

void EdgeSwitchArbiterTests::sources_timeoutDoesNotTouchOther()
{
  EdgeSwitchArbiter arbiter;
  arbiter.setSwitchDelay(1.0);

  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 1.0), Decision::Wait));
  QVERIFY(decided(arbiter.hit("beta", Direction::Right, false, 1.0), Decision::Wait));

  QVERIFY(decided(arbiter.timeout("beta", false, 1.5), Decision::Refuse));
  QVERIFY(!arbiter.isWaiting("beta"));
  QVERIFY(arbiter.isWaiting("alpha"));
  QVERIFY(near(arbiter.remainingDelay("alpha", 1.5), 0.5));

  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 1.8), Decision::Wait));
  QVERIFY(decided(arbiter.timeout("alpha", true, 2.0), Decision::SwitchNow));
  QVERIFY(!arbiter.isWaiting("alpha"));
}

void EdgeSwitchArbiterTests::cancel_keepsHistory()
{
  EdgeSwitchArbiter arbiter;
  arbiter.setSwitchDelay(1.0);

  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 10.0), Decision::Wait));
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 12.0), Decision::Wait));
  arbiter.cancel("alpha");
  QVERIFY(!arbiter.isWaiting("alpha"));

  // The 500 ms interval widens the fresh window to 1000 ms.
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 12.5), Decision::Wait));
  QVERIFY(near(arbiter.remainingDelay("alpha", 12.5), 1.0));
  QVERIFY(decided(arbiter.timeout("alpha", true, 13.5), Decision::SwitchNow));
}

void EdgeSwitchArbiterTests::clear_resetsHistory()
{
  EdgeSwitchArbiter arbiter;
  arbiter.setSwitchDelay(1.0);

  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 10.0), Decision::Wait));
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 12.0), Decision::Wait));
  arbiter.clear("alpha");
  QVERIFY(!arbiter.isWaiting("alpha"));

  // An empty slot has no history, so the window is the fixed 250 ms.
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 12.5), Decision::Wait));
  QVERIFY(near(arbiter.remainingDelay("alpha", 12.5), 1.0));
  QVERIFY(decided(arbiter.timeout("alpha", true, 13.5), Decision::Refuse));
}

void EdgeSwitchArbiterTests::unknownSource_isSafe()
{
  EdgeSwitchArbiter arbiter;
  QVERIFY(decided(arbiter.timeout("ghost", true, 1.0), Decision::Refuse));
  QVERIFY(!arbiter.isWaiting("ghost"));
  QVERIFY(near(arbiter.remainingDelay("ghost", 1.0), 0.0));
  arbiter.cancel("ghost");
  arbiter.clear("ghost");
  QVERIFY(decided(arbiter.timeout("ghost", true, 2.0), Decision::Refuse));
}

void EdgeSwitchArbiterTests::invalidDirection_refuses()
{
  EdgeSwitchArbiter arbiter;
  arbiter.setSwitchDelay(1.0);
  const auto badSide = static_cast<Direction>(99);

  QVERIFY(decided(arbiter.hit("alpha", Direction::NoDirection, false, 1.0), Decision::Refuse));
  QVERIFY(decided(arbiter.hit("alpha", badSide, false, 1.0), Decision::Refuse));
  QVERIFY(!arbiter.isWaiting("alpha"));
  QVERIFY(decided(arbiter.hit("alpha", Direction::Bottom, false, 2.0), Decision::Wait));
}

void EdgeSwitchArbiterTests::hit_twoTap_repeatWithoutLeaveIsNotSecondTap()
{
  EdgeSwitchArbiter arbiter;
  arbiter.setSwitchTwoTapEnabled(true);
  arbiter.setSwitchTwoTapDelay(1.0);

  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 1.0), Decision::Armed));
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 1.2), Decision::Armed));
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 1.4), Decision::Armed));
  arbiter.cancel("alpha");
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 1.5), Decision::SwitchNow));
}

void EdgeSwitchArbiterTests::hit_twoTap_delayRunsWhileArmed()
{
  EdgeSwitchArbiter arbiter;
  arbiter.setSwitchTwoTapEnabled(true);
  arbiter.setSwitchTwoTapDelay(1.0);

  arbiter.setSwitchDelay(1.0);
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 10.0), Decision::Wait));
  QVERIFY(arbiter.isWaiting("alpha"));
  QVERIFY(near(arbiter.remainingDelay("alpha", 10.0), 1.0));

  // A repeated hit does not restart the delay.
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 10.4), Decision::Wait));
  QVERIFY(near(arbiter.remainingDelay("alpha", 10.4), 0.6));
}

void EdgeSwitchArbiterTests::hit_twoTap_delayWithNoSecondTap_switches()
{
  EdgeSwitchArbiter arbiter;
  arbiter.setSwitchTwoTapEnabled(true);
  arbiter.setSwitchTwoTapDelay(1.0);

  arbiter.setSwitchDelay(1.0);
  // The pointer stays on the edge and the source keeps repeating its hit.
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 20.0), Decision::Wait));
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 20.4), Decision::Wait));
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 20.9), Decision::Wait));
  QVERIFY(decided(arbiter.timeout("alpha", true, 21.0), Decision::SwitchNow));
  QVERIFY(!arbiter.isWaiting("alpha"));
}

void EdgeSwitchArbiterTests::hit_twoTap_delayWithSecondTap_switchesAtOnce()
{
  EdgeSwitchArbiter arbiter;
  arbiter.setSwitchTwoTapEnabled(true);
  arbiter.setSwitchTwoTapDelay(1.0);

  arbiter.setSwitchDelay(1.0);
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 30.0), Decision::Wait));
  arbiter.cancel("alpha");
  QVERIFY(!arbiter.isWaiting("alpha"));
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 30.5), Decision::SwitchNow));
  QVERIFY(!arbiter.isWaiting("alpha"));
}

void EdgeSwitchArbiterTests::cancel_keepsArmedTap()
{
  EdgeSwitchArbiter arbiter;
  arbiter.setSwitchTwoTapEnabled(true);
  arbiter.setSwitchTwoTapDelay(1.0);

  arbiter.setSwitchDelay(1.0);
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 40.0), Decision::Wait));
  arbiter.cancel("alpha");
  QVERIFY(!arbiter.isWaiting("alpha"));
  QVERIFY(decided(arbiter.timeout("alpha", true, 40.5), Decision::Refuse));

  // The timeout disarmed the tap, so the next hit is a first tap again.
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 40.6), Decision::Wait));
  arbiter.cancel("alpha");
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 40.8), Decision::SwitchNow));
}

void EdgeSwitchArbiterTests::timeout_lockToComputer_refuses()
{
  EdgeSwitchArbiter arbiter;
  arbiter.setSwitchDelay(1.0);
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 10.0), Decision::Wait));
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 10.9), Decision::Wait));
  arbiter.setLockToComputer(true);
  QVERIFY(decided(arbiter.timeout("alpha", true, 11.0), Decision::Refuse));
  QVERIFY(!arbiter.isWaiting("alpha"));

  arbiter.setLockToComputer(false);
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 12.0), Decision::Wait));
  QVERIFY(decided(arbiter.hit("alpha", Direction::Left, false, 12.9), Decision::Wait));
  QVERIFY(decided(arbiter.timeout("alpha", true, 13.0), Decision::SwitchNow));
}

QTEST_GUILESS_MAIN(EdgeSwitchArbiterTests)
#include "EdgeSwitchArbiterTests.moc"
