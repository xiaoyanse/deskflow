/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "FakeAppUtil.h"
#include "RealServerFixture.h"

#include "arch/Arch.h"
#include "base/DirectionTypes.h"
#include "base/Log.h"
#include "common/Settings.h"
#include "deskflow/OptionTypes.h"
#include "deskflow/ProtocolTypes.h"

#include <QTest>

#include <string>
#include <vector>

namespace {

using deskflow::test::kPrimaryName;
using deskflow::test::Peer;
using deskflow::test::RealServerFixture;
using Message = RealServerFixture::ReceivedMessage;

const int32_t kPrimaryWidth = 1920;
const int32_t kPrimaryHeight = 1080;

const std::string kEnter = "CINN";
const std::string kLeave = "COUT";
const std::string kLocalMode = "UCTL";

// Wire value of the relay local mode message
constexpr int32_t kModeRelay = 1;

// Delay settings that the tests wait out on the real clock. Long enough to be
// stable, short enough to keep the suite fast.
constexpr int32_t kDelayMs = 400;
constexpr int32_t kDelayShortMs = 300;
constexpr int32_t kTwoTapMs = 400;
constexpr int32_t kTwoTapShortMs = 200;

//! Takes messages of \p peer until one has the code \p code.
bool takeCode(RealServerFixture &fixture, Peer peer, const std::string &code, Message &message)
{
  for (int i = 0; i < 20; ++i) {
    if (!fixture.takeMessage(peer, message)) {
      return false;
    }
    if (message.code == code) {
      return true;
    }
  }
  return false;
}

bool receivedOnly(RealServerFixture &fixture, Peer peer, const std::string &code, Message &message)
{
  const bool found = takeCode(fixture, peer, code, message);
  Message extra;
  return found && !fixture.takeMessage(peer, extra);
}

//! \p peer got \p code and was not sent \p other after it.
bool receivedWithout(RealServerFixture &fixture, Peer peer, const std::string &code, const std::string &other)
{
  Message message;
  return takeCode(fixture, peer, code, message) && !takeCode(fixture, peer, other, message);
}

//! The cursor of \p peer enters its jump zone on \p direction at \p x, \p y.
void hitEdge(RealServerFixture &fixture, Peer peer, Direction direction, int16_t x, int16_t y)
{
  fixture.sendUpstream(peer, kMsgUEdgeHit, static_cast<int16_t>(direction), x, y);
}

//! The cursor of \p peer left its jump zone.
void leaveEdge(RealServerFixture &fixture, Peer peer)
{
  fixture.sendUpstream(peer, kMsgUEdgeHit, static_cast<int16_t>(Direction::NoDirection), int16_t(0), int16_t(0));
}

//! The delay timers of the server: the proxies keep timers of their own.
int edgeTimers(const RealServerFixture &fixture, int baseline)
{
  return fixture.events().timerCount() - baseline;
}

//! \p seconds of real time pass and the queue drives far enough for the timers
//! of that span to fire. The arbiter measures on the real clock, the fixture
//! timers on its own.
void waitOut(RealServerFixture &fixture, double seconds)
{
  Arch::sleep(seconds);
  fixture.advanceTime(seconds + 0.1);
  fixture.settle();
}

//! \p seconds pass without reaching further on the fixture clock, so a timer
//! set for later does not fire yet.
void elapse(RealServerFixture &fixture, double seconds)
{
  Arch::sleep(seconds);
  fixture.advanceTime(seconds);
  fixture.settle();
}

//! Forwards control to A by walking to the right edge of S, waiting out the
//! global switch delay. What A and B got is left unread.
void forwardControlToA(RealServerFixture &fixture)
{
  fixture.movePrimaryCursor(kPrimaryWidth - 1, kPrimaryHeight / 2);
  waitOut(fixture, 0.5);
  QCOMPARE(fixture.activeComputer(), std::string("A"));
  fixture.discardMessages(Peer::A);
  fixture.discardMessages(Peer::B);
}

} // namespace

class ServerArbiterTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // Tests are run in order top to bottom
  void initTestCase();
  void repeatedHit_doesNotRestartTheDelay();
  void hitOnNewSide_restartsTheDelay();
  void timeoutWithoutFreshHit_doesNotSwitchAfterALostLeave();
  void timeoutWithFreshHit_switches();
  void timeoutAfterBackOff_stillCountsAsFresh();
  void ownTimeout_switchesWhenItFiresThoughThePointerRested();
  void doubleTapWithoutDelay_secondTapSwitchesAtOnce();
  void doubleTapWithoutDelay_lateSecondTapStartsANewTap();
  void doubleTapWithDelay_leaveCancelsTheDelayButKeepsTheArming();
  void doubleTapWithDelay_restingMouseSwitchesOnceAtTheDelayEnd();
  void lockRefusesTheHitAndTheTimeout();
  void cornerLockOfTheHitComputer_perComputerOptions();
  void cornerLockOfTheHitComputer_globalFallback();
  void delayedHit_touchesNoOtherSlot();
  void cleanupTestCase();

private:
  // One of each per test program: the queue needs the arch layer, and the
  // proxies read the keyboard layouts through the app util.
  Arch m_arch;
  Log m_log;
  deskflow::test::FakeAppUtil m_appUtil;
};

void ServerArbiterTests::initTestCase()
{
  m_arch.init();
  Settings::setValue(Settings::Core::BidirectionalControl, true);

  // the config seeds the per-computer options from these on construction
  for (const char *name : {"A", "B"}) {
    Settings::setValue(Settings::Computer::SwitchCornerTopLeft.arg(name));
    Settings::setValue(Settings::Computer::SwitchCornerSize.arg(name));
  }
}

void ServerArbiterTests::cleanupTestCase()
{
  Settings::setValue(Settings::Core::BidirectionalControl);
}

// A repeated hit on the same side must not restart the running delay: the
// switch still happens one delay after the first hit.
void ServerArbiterTests::repeatedHit_doesNotRestartTheDelay()
{
  RealServerFixture::Options options;
  options.global.emplace(kOptionComputerSwitchDelay, kDelayMs);
  RealServerFixture fixture(options);
  Message message;
  const int timers = fixture.events().timerCount();

  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
  QCOMPARE(edgeTimers(fixture, timers), 1);
  QVERIFY(fixture.primaryMode() == LocalMode::Off);

  // a second hit half into the wait keeps the original schedule
  elapse(fixture, 0.3);
  hitEdge(fixture, Peer::B, Direction::Top, 401, 0);
  QCOMPARE(edgeTimers(fixture, timers), 1);
  QVERIFY(!fixture.takeMessage(Peer::B, message));
  QVERIFY(fixture.primaryMode() == LocalMode::Off);

  // one delay after the first hit the switch happens: had the delay been
  // restarted, the wait would reach only 0.15 of its 0.4 here
  waitOut(fixture, 0.15);
  QVERIFY(receivedOnly(fixture, Peer::B, kLocalMode, message));
  QCOMPARE(message.values, std::vector<int32_t>{kModeRelay});
  QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
  QCOMPARE(edgeTimers(fixture, timers), 0);
  QCOMPARE(fixture.switchCount(), 0);
  QCOMPARE(fixture.activeComputer(), kPrimaryName);
}

// A hit on another side restarts the delay: the switch happens one delay after
// the new hit, and leads to the neighbour of the new side.
void ServerArbiterTests::hitOnNewSide_restartsTheDelay()
{
  RealServerFixture::Options options;
  options.global.emplace(kOptionComputerSwitchDelay, kDelayMs);
  RealServerFixture fixture(options);
  Message message;
  const int timers = fixture.events().timerCount();

  forwardControlToA(fixture);
  QCOMPARE(fixture.switchCount(), 1);

  // the cursor is on A; S's own cursor enters its right edge, which faces A
  fixture.movePrimaryCursor(kPrimaryWidth - 1, kPrimaryHeight / 2);
  QCOMPARE(edgeTimers(fixture, timers), 1);

  // a hit on the bottom edge, which faces B, restarts the wait
  elapse(fixture, 0.3);
  fixture.movePrimaryCursor(kPrimaryWidth / 2, kPrimaryHeight - 1);
  QCOMPARE(edgeTimers(fixture, timers), 1);

  // 0.15 into the restarted wait nothing has happened yet: had the wait not
  // restarted, the first hit would have switched back to A here
  elapse(fixture, 0.15);
  QVERIFY(!fixture.takeMessage(Peer::A, message));
  QVERIFY(!fixture.takeMessage(Peer::B, message));
  QCOMPARE(fixture.switchCount(), 1);
  QCOMPARE(fixture.activeComputer(), std::string("A"));

  // one delay after the second hit the cursor goes to B
  waitOut(fixture, 0.3);
  QVERIFY(receivedOnly(fixture, Peer::A, kLeave, message));
  QVERIFY(receivedWithout(fixture, Peer::B, kEnter, kLeave));
  QCOMPARE(fixture.activeComputer(), std::string("B"));
  QCOMPARE(fixture.switchCount(), 2);
  QVERIFY(fixture.primaryMode() == LocalMode::Relay);
  QCOMPARE(edgeTimers(fixture, timers), 0);
}

// A secondary whose hits went silent switches nothing when the delay is over:
// the cursor may have left the zone with its message lost.
void ServerArbiterTests::timeoutWithoutFreshHit_doesNotSwitchAfterALostLeave()
{
  RealServerFixture::Options options;
  options.global.emplace(kOptionComputerSwitchDelay, kDelayShortMs);
  RealServerFixture fixture(options);
  Message message;
  const int timers = fixture.events().timerCount();

  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
  QCOMPARE(edgeTimers(fixture, timers), 1);
  QVERIFY(fixture.primaryMode() == LocalMode::Off);

  // no further hit arrives; the delay is over after 0.3 but the hit is stale
  waitOut(fixture, 0.4);

  QVERIFY(!fixture.takeMessage(Peer::B, message));
  QVERIFY(!fixture.takeMessage(Peer::A, message));
  QCOMPARE(fixture.switchCount(), 0);
  QVERIFY(fixture.primaryMode() == LocalMode::Off);
  QCOMPARE(edgeTimers(fixture, timers), 0);
}

// A hit shortly before the delay ends is fresh and the switch happens.
void ServerArbiterTests::timeoutWithFreshHit_switches()
{
  RealServerFixture::Options options;
  options.global.emplace(kOptionComputerSwitchDelay, kDelayMs);
  RealServerFixture fixture(options);
  Message message;
  const int timers = fixture.events().timerCount();

  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
  elapse(fixture, 0.35);
  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
  waitOut(fixture, 0.1);

  QVERIFY(receivedOnly(fixture, Peer::B, kLocalMode, message));
  QCOMPARE(message.values, std::vector<int32_t>{kModeRelay});
  QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
  QCOMPARE(edgeTimers(fixture, timers), 0);
  QCOMPARE(fixture.switchCount(), 0);
}

// A client that backs off repeats slowly. The fresh window grows with its last
// hit interval, so a hit 0.3 s ago still counts: the plain 0.25 s window
// would refuse it.
void ServerArbiterTests::timeoutAfterBackOff_stillCountsAsFresh()
{
  RealServerFixture::Options options;
  options.global.emplace(kOptionComputerSwitchDelay, kDelayMs);
  RealServerFixture fixture(options);
  Message message;
  const int timers = fixture.events().timerCount();

  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
  elapse(fixture, 0.2);
  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
  // the last interval was 0.2 s, so the window is 0.4 s; the timeout fires
  // 0.3 s after the last hit, which is fresh by the grown window only
  waitOut(fixture, 0.35);

  QVERIFY(receivedOnly(fixture, Peer::B, kLocalMode, message));
  QCOMPARE(message.values, std::vector<int32_t>{kModeRelay});
  QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
  QCOMPARE(edgeTimers(fixture, timers), 0);
}

// The server's own pointer rests on the edge during the delay and its hook
// reports only while it moves, so its timeout needs no fresh hit: it switches
// when it fires, however long the pointer rested.
void ServerArbiterTests::ownTimeout_switchesWhenItFiresThoughThePointerRested()
{
  RealServerFixture::Options options;
  options.global.emplace(kOptionComputerSwitchDelay, kDelayMs);
  RealServerFixture fixture(options);
  Message message;
  const int timers = fixture.events().timerCount();

  forwardControlToA(fixture);
  QCOMPARE(fixture.switchCount(), 1);

  // the cursor is on A; S's own cursor enters its bottom edge, which faces B,
  // and rests there: no hit of the server follows
  fixture.movePrimaryCursor(kPrimaryWidth / 2, kPrimaryHeight - 1);
  QCOMPARE(edgeTimers(fixture, timers), 1);
  QVERIFY(!fixture.takeMessage(Peer::A, message));

  // far past the window in which a hit would count as fresh for a secondary
  waitOut(fixture, 1.0);

  QVERIFY(receivedOnly(fixture, Peer::A, kLeave, message));
  QVERIFY(receivedWithout(fixture, Peer::B, kEnter, kLeave));
  QCOMPARE(fixture.activeComputer(), std::string("B"));
  QCOMPARE(fixture.switchCount(), 2);
  QVERIFY(fixture.primaryMode() == LocalMode::Relay);
  QCOMPARE(edgeTimers(fixture, timers), 0);
}

// With only the double-tap window set, the first hit arms the slot and the
// second tap, after the cursor left the zone in between, switches at once.
void ServerArbiterTests::doubleTapWithoutDelay_secondTapSwitchesAtOnce()
{
  RealServerFixture::Options options;
  options.global.emplace(kOptionComputerSwitchTwoTap, kTwoTapMs);
  RealServerFixture fixture(options);
  Message message;
  const int timers = fixture.events().timerCount();

  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
  QVERIFY(!fixture.takeMessage(Peer::B, message));
  QVERIFY(fixture.primaryMode() == LocalMode::Off);
  QCOMPARE(edgeTimers(fixture, timers), 0);
  QCOMPARE(fixture.switchCount(), 0);

  // a repeated hit without a leave in between is not a second tap
  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
  QVERIFY(!fixture.takeMessage(Peer::B, message));
  QVERIFY(fixture.primaryMode() == LocalMode::Off);
  QCOMPARE(fixture.switchCount(), 0);

  // the cursor left the zone; the second tap inside the window switches now
  leaveEdge(fixture, Peer::B);
  waitOut(fixture, 0.1);
  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);

  QVERIFY(receivedOnly(fixture, Peer::B, kLocalMode, message));
  QCOMPARE(message.values, std::vector<int32_t>{kModeRelay});
  QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
  QCOMPARE(fixture.switchCount(), 0);
  QCOMPARE(edgeTimers(fixture, timers), 0);
}

// A second tap after the double-tap window is a new first tap: it does not
// switch, and its own second tap does.
void ServerArbiterTests::doubleTapWithoutDelay_lateSecondTapStartsANewTap()
{
  RealServerFixture::Options options;
  options.global.emplace(kOptionComputerSwitchTwoTap, kTwoTapShortMs);
  RealServerFixture fixture(options);
  Message message;
  const int timers = fixture.events().timerCount();

  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
  leaveEdge(fixture, Peer::B);
  waitOut(fixture, 0.35);

  // outside the window the hit arms a new tap and switches nothing
  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
  QVERIFY(!fixture.takeMessage(Peer::B, message));
  QVERIFY(fixture.primaryMode() == LocalMode::Off);
  QCOMPARE(fixture.switchCount(), 0);

  // the second tap of the new pair is inside the window and switches
  leaveEdge(fixture, Peer::B);
  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);

  QVERIFY(receivedOnly(fixture, Peer::B, kLocalMode, message));
  QCOMPARE(message.values, std::vector<int32_t>{kModeRelay});
  QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
  QCOMPARE(fixture.switchCount(), 0);
  QCOMPARE(edgeTimers(fixture, timers), 0);
}

// With delay and double tap both set, a leave ends the delay wait but keeps
// the arming, so the next hit is a second tap that switches at once.
void ServerArbiterTests::doubleTapWithDelay_leaveCancelsTheDelayButKeepsTheArming()
{
  RealServerFixture::Options options;
  options.global.emplace(kOptionComputerSwitchDelay, kDelayShortMs);
  options.global.emplace(kOptionComputerSwitchTwoTap, kTwoTapShortMs);
  RealServerFixture fixture(options);
  Message message;
  const int timers = fixture.events().timerCount();

  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
  QCOMPARE(edgeTimers(fixture, timers), 1);
  QVERIFY(fixture.primaryMode() == LocalMode::Off);

  // the leave cancels the timer; the delay must not fire on its own
  leaveEdge(fixture, Peer::B);
  QCOMPARE(edgeTimers(fixture, timers), 0);
  fixture.advanceTime(0.5);
  fixture.settle();
  QVERIFY(!fixture.takeMessage(Peer::B, message));
  QVERIFY(fixture.primaryMode() == LocalMode::Off);
  QCOMPARE(fixture.switchCount(), 0);

  // the slot is still armed: the next hit is a second tap and switches at
  // once, with no timer and no further waiting
  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
  QVERIFY(receivedOnly(fixture, Peer::B, kLocalMode, message));
  QCOMPARE(message.values, std::vector<int32_t>{kModeRelay});
  QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
  QCOMPARE(fixture.switchCount(), 0);
  QCOMPARE(edgeTimers(fixture, timers), 0);
}

// With both settings on, a mouse that rests at the edge switches once when
// the delay is over; a repeated hit without a leave is not a second tap.
void ServerArbiterTests::doubleTapWithDelay_restingMouseSwitchesOnceAtTheDelayEnd()
{
  RealServerFixture::Options options;
  options.global.emplace(kOptionComputerSwitchDelay, kDelayShortMs);
  options.global.emplace(kOptionComputerSwitchTwoTap, kTwoTapShortMs);
  RealServerFixture fixture(options);
  Message message;
  const int timers = fixture.events().timerCount();

  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
  QCOMPARE(edgeTimers(fixture, timers), 1);

  // the client repeats the hit while the cursor stays at the edge
  elapse(fixture, 0.15);
  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
  QVERIFY(!fixture.takeMessage(Peer::B, message));
  QVERIFY(fixture.primaryMode() == LocalMode::Off);
  QCOMPARE(edgeTimers(fixture, timers), 1);
  QCOMPARE(fixture.switchCount(), 0);

  // the delay ends and the switch happens exactly once
  waitOut(fixture, 0.2);
  QVERIFY(receivedOnly(fixture, Peer::B, kLocalMode, message));
  QCOMPARE(message.values, std::vector<int32_t>{kModeRelay});
  QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
  QCOMPARE(fixture.switchCount(), 0);
  QCOMPARE(edgeTimers(fixture, timers), 0);
}

// Lock to computer refuses a hit outright and refuses the timeout of a wait
// that started before the lock. The lock hotkey settles the server, so its
// mode is Watch while it holds the cursor.
void ServerArbiterTests::lockRefusesTheHitAndTheTimeout()
{
  RealServerFixture::Options options;
  options.global.emplace(kOptionComputerSwitchDelay, kDelayShortMs);
  RealServerFixture fixture(options);
  Message message;
  const int timers = fixture.events().timerCount();

  // a hit while locked starts nothing
  fixture.postLockToComputer(true);
  QVERIFY(fixture.primaryMode() == LocalMode::Watch);
  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
  QVERIFY(!fixture.takeMessage(Peer::B, message));
  QVERIFY(fixture.primaryMode() == LocalMode::Watch);
  QCOMPARE(edgeTimers(fixture, timers), 0);

  // unlocked, the hit waits
  fixture.postLockToComputer(false);
  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
  QCOMPARE(edgeTimers(fixture, timers), 1);

  // locked again, the timeout refuses to switch
  fixture.postLockToComputer(true);
  waitOut(fixture, 0.35);
  QVERIFY(!fixture.takeMessage(Peer::B, message));
  QVERIFY(fixture.primaryMode() == LocalMode::Watch);
  QCOMPARE(fixture.switchCount(), 0);
  QCOMPARE(edgeTimers(fixture, timers), 0);

  // unlocked and hit again, the switch happens
  fixture.postLockToComputer(false);
  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
  QCOMPARE(edgeTimers(fixture, timers), 1);
  waitOut(fixture, 0.35);
  QVERIFY(receivedOnly(fixture, Peer::B, kLocalMode, message));
  QCOMPARE(message.values, std::vector<int32_t>{kModeRelay});
  QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
  QCOMPARE(fixture.switchCount(), 0);
  QCOMPARE(edgeTimers(fixture, timers), 0);
}

// The corner lock of an edge hit is judged on the hit computer's own options:
// a hit in a locked corner of B starts nothing, a hit off the corner switches.
// The config reads the corner of a computer from its settings, so the lock is
// set the way the settings dialog does it.
void ServerArbiterTests::cornerLockOfTheHitComputer_perComputerOptions()
{
  Settings::setValue(Settings::Computer::SwitchCornerTopLeft.arg("B"), true);
  Settings::setValue(Settings::Computer::SwitchCornerSize.arg("B"), 100);
  RealServerFixture fixture;
  Message message;
  const int timers = fixture.events().timerCount();

  // the top-left corner of B is locked
  hitEdge(fixture, Peer::B, Direction::Top, 50, 0);
  QVERIFY(!fixture.takeMessage(Peer::B, message));
  QVERIFY(!fixture.takeMessage(Peer::A, message));
  QVERIFY(fixture.primaryMode() == LocalMode::Off);
  QCOMPARE(fixture.switchCount(), 0);
  QCOMPARE(edgeTimers(fixture, timers), 0);
  QCOMPARE(fixture.pendingUpstream(Peer::B), 0u);

  // the same edge away from the corner switches at once
  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
  QVERIFY(receivedOnly(fixture, Peer::B, kLocalMode, message));
  QCOMPARE(message.values, std::vector<int32_t>{kModeRelay});
  QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
  QCOMPARE(fixture.switchCount(), 0);
  QCOMPARE(edgeTimers(fixture, timers), 0);

  Settings::setValue(Settings::Computer::SwitchCornerTopLeft.arg("B"));
  Settings::setValue(Settings::Computer::SwitchCornerSize.arg("B"));
}

// Records today's behaviour: a computer without its own corner settings is
// NOT locked by the global corner options, because the config seeds the
// per-computer corner options for every computer, so the global fallback of
// isCornerLocked is unreachable. The design says a hit computer without
// options of its own falls back to the global corner lock; if that gap is
// ever fixed, this test must be updated to expect the refusal.
void ServerArbiterTests::cornerLockOfTheHitComputer_globalFallback()
{
  RealServerFixture::Options options;
  options.global.emplace(kOptionComputerSwitchCorners, s_topLeftCornerMask);
  options.global.emplace(kOptionComputerSwitchCornerSize, 100);
  RealServerFixture fixture(options);
  Message message;
  const int timers = fixture.events().timerCount();

  // the corner of A is on the global lock list, but A's own (seeded) options
  // win: the hit switches
  hitEdge(fixture, Peer::A, Direction::Left, 0, 50);
  QVERIFY(receivedOnly(fixture, Peer::A, kLocalMode, message));
  QCOMPARE(message.values, std::vector<int32_t>{kModeRelay});
  QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
  QCOMPARE(fixture.switchCount(), 0);
  QCOMPARE(edgeTimers(fixture, timers), 0);

  // a hit off the corner switches just the same
  hitEdge(fixture, Peer::A, Direction::Left, 0, 384);
  QVERIFY(!fixture.takeMessage(Peer::A, message));
  QCOMPARE(fixture.switchCount(), 0);
  QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
  QCOMPARE(edgeTimers(fixture, timers), 0);
}

// A delayed or cancelled hit of one computer leaves the slot of another
// computer alone: B's wait ends with its leave while A's runs out and
// switches.
void ServerArbiterTests::delayedHit_touchesNoOtherSlot()
{
  RealServerFixture::Options options;
  options.global.emplace(kOptionComputerSwitchDelay, 200);
  RealServerFixture fixture(options);
  Message message;
  const int timers = fixture.events().timerCount();

  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
  hitEdge(fixture, Peer::A, Direction::Left, 0, 384);
  QCOMPARE(edgeTimers(fixture, timers), 2);

  // only the wait of B is cancelled
  leaveEdge(fixture, Peer::B);
  QCOMPARE(edgeTimers(fixture, timers), 1);

  // A keeps its wait fresh and switches; B gets nothing at any point
  elapse(fixture, 0.1);
  hitEdge(fixture, Peer::A, Direction::Left, 0, 384);
  waitOut(fixture, 0.15);

  QVERIFY(receivedOnly(fixture, Peer::A, kLocalMode, message));
  QCOMPARE(message.values, std::vector<int32_t>{kModeRelay});
  QVERIFY(!fixture.takeMessage(Peer::B, message));
  QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
  QCOMPARE(fixture.switchCount(), 0);
  QCOMPARE(fixture.activeComputer(), kPrimaryName);
  QCOMPARE(edgeTimers(fixture, timers), 0);
}

QTEST_MAIN(ServerArbiterTests)
#include "ServerArbiterTests.moc"
