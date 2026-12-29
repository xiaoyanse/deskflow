/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "FakeAppUtil.h"
#include "RealServerFixture.h"

#include "arch/Arch.h"
#include "base/Log.h"
#include "common/Settings.h"
#include "deskflow/OptionTypes.h"
#include "deskflow/ProtocolTypes.h"
#include "server/Server.h"

#include <QTest>

#include <algorithm>
#include <string>
#include <vector>

namespace {

using deskflow::test::kPrimaryName;
using deskflow::test::Layout;
using deskflow::test::Peer;
using deskflow::test::RealServerFixture;
using Message = RealServerFixture::ReceivedMessage;

const int32_t kPrimaryWidth = 1920;
const int32_t kPrimaryHeight = 1080;
const int32_t kPeerAWidth = 1024;

const std::string kEnter = "CINN";
const std::string kLeave = "COUT";

// A lease long enough that no test runs it out by accident
constexpr double kLongLease = 60.0;
constexpr double kShortLease = 0.3;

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

//! The codes of every message \p peer got.
std::vector<std::string> codesOf(RealServerFixture &fixture, Peer peer)
{
  std::vector<std::string> codes;
  Message message;
  while (fixture.takeMessage(peer, message)) {
    codes.push_back(message.code);
  }
  return codes;
}

bool contains(const std::vector<std::string> &codes, const std::string &code)
{
  return std::find(codes.begin(), codes.end(), code) != codes.end();
}

//! \p peer was left and did not get the cursor either.
bool wasLeft(const std::vector<std::string> &codes)
{
  return contains(codes, kLeave) && !contains(codes, kEnter);
}

//! The peer still has the cursor: no leave and no enter.
bool stays(const std::vector<std::string> &codes)
{
  return !contains(codes, kLeave) && !contains(codes, kEnter);
}

//! The cursor of \p peer enters its jump zone on \p direction at \p x, \p y.
void hitEdge(RealServerFixture &fixture, Peer peer, Direction direction, int16_t x, int16_t y)
{
  fixture.sendUpstream(peer, kMsgUEdgeHit, static_cast<int16_t>(direction), x, y);
}

//! The timers of the server above \p baseline: the proxies keep timers of
//! their own.  A running pause lease is one of them.
int timersSince(const RealServerFixture &fixture, int baseline)
{
  return fixture.events().timerCount() - baseline;
}

//! Fires the timers that ran out.  The slots of the arbiter measure the delay
//! on the system clock, so it is waited for real first.
void waitOut(RealServerFixture &fixture, double seconds)
{
  Arch::sleep(seconds + 0.04);
  fixture.advanceTime(seconds);
  fixture.settle();
}

//! B takes control and the cursor lands on A.  What A and B got is left
//! unread.
void letBControlA(RealServerFixture &fixture)
{
  hitEdge(fixture, Peer::B, Direction::Left, 0, 300);
  QVERIFY(fixture.activeComputer() == std::string("A"));
  fixture.discardMessages(Peer::A);
  fixture.discardMessages(Peer::B);
}

//! The physical cursor of S rests on its right edge, which leads to A.
void pushRightEdge(RealServerFixture &fixture)
{
  fixture.movePrimaryCursor(kPrimaryWidth - 1, kPrimaryHeight / 2);
}

//! A hotkey of S fires: switch to the computer named \p computer.
void postSwitchTo(RealServerFixture &fixture, const char *computer)
{
  Server::SwitchToComputerInfo info(computer);
  fixture.postHotkey(EventTypes::ServerSwitchToComputer, &info);
}

void pause(RealServerFixture &fixture, double seconds)
{
  fixture.server().setSwitchPaused(seconds);
  fixture.settle();
}

//! The cursor stays on S: A and B got nothing and the switch count is \p switches.
void staysOnServer(RealServerFixture &fixture, int switches)
{
  Message message;
  QVERIFY(!fixture.takeMessage(Peer::A, message));
  QVERIFY(!fixture.takeMessage(Peer::B, message));
  QCOMPARE(fixture.activeComputer(), kPrimaryName);
  QCOMPARE(fixture.switchCount(), switches);
}

} // namespace

class ServerPauseTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // Tests are run in order top to bottom
  void initTestCase();
  // forward switching
  void forward_withoutPause_switchesAsBeforeWithTheFeatureOff();
  void forward_paused_holdsTheCursorOnTheServerWithTheFeatureOff();
  void forward_paused_takesTheLiveEdgesAwayUntilReleased();
  void forward_pausedWhileWaitingForTheDelay_dropsTheWait();
  void forward_released_switchesWhenTheDelayIsOver();
  void forward_hotkeys_pausedAreIgnored();
  void forward_hotkeys_withoutPauseSwitchAsBefore();
  void forward_withTheFeatureOn_withoutPause_switchesAsBefore();
  // the lease
  void lease_expires_switchingResumes();
  void lease_isCappedAtThirtySeconds();
  void lease_renewed_movesTheTimerAndANegativeOneReleases();
  void lease_leavesNoTimerBehind();
  // reverse control
  void reverse_withoutPause_switchesAsBefore();
  void reverse_edgeHit_pausedIsRefused();
  void reverse_edgeHit_pausedWhileWaitingForTheDelay_dropsTheWait();
  void reverse_ownHitWhileTheCursorIsElsewhere_pausedIsRefused();
  void reverse_controllerMotion_pausedIsRefused();
  void reverse_controllerMotion_pausedWhileWaitingForTheDelay_dropsTheWait();
  void reverse_wayHome_pausedKeepsTheSession();
  void reverse_hotkey_pausedKeepsTheSession();
  void cleanupTestCase();

private:
  // One of each per test program: the queue needs the arch layer, and the
  // proxies read the keyboard layouts through the app util.
  Arch m_arch;
  Log m_log;
  deskflow::test::FakeAppUtil m_appUtil;
};

void ServerPauseTests::initTestCase()
{
  m_arch.init();
}

void ServerPauseTests::cleanupTestCase()
{
  Settings::setValue(Settings::Core::BidirectionalControl);
}

// Control: the feature off and no pause ever sent.
void ServerPauseTests::forward_withoutPause_switchesAsBeforeWithTheFeatureOff()
{
  RealServerFixture fixture;
  Message message;

  QVERIFY(!fixture.server().isSwitchPaused());
  QVERIFY(fixture.primary().activeSides() != 0);
  pushRightEdge(fixture);
  QVERIFY(takeCode(fixture, Peer::A, kEnter, message));
  QCOMPARE(fixture.activeComputer(), std::string("A"));
  QCOMPARE(fixture.switchCount(), 1);
}

// A pause counts whatever the feature switch says: there is no session here.
void ServerPauseTests::forward_paused_holdsTheCursorOnTheServerWithTheFeatureOff()
{
  RealServerFixture fixture;

  pause(fixture, kLongLease);
  QVERIFY(fixture.server().isSwitchPaused());

  pushRightEdge(fixture);
  staysOnServer(fixture, 0);

  // a second push changes nothing
  pushRightEdge(fixture);
  staysOnServer(fixture, 0);

  pause(fixture, 0);
  QVERIFY(!fixture.server().isSwitchPaused());

  Message message;
  pushRightEdge(fixture);
  QVERIFY(takeCode(fixture, Peer::A, kEnter, message));
  QCOMPARE(fixture.activeComputer(), std::string("A"));
  QCOMPARE(fixture.switchCount(), 1);
}

void ServerPauseTests::forward_paused_takesTheLiveEdgesAwayUntilReleased()
{
  RealServerFixture fixture;
  const uint32_t live = fixture.primary().activeSides();
  QVERIFY(live != 0);

  pause(fixture, kLongLease);
  // the primary is told that no edge is live, so its hook stops trapping
  QCOMPARE(fixture.primary().activeSides(), 0u);

  // a renewal does not hand the edges back in between
  pause(fixture, kLongLease);
  QCOMPARE(fixture.primary().activeSides(), 0u);

  pause(fixture, 0);
  QCOMPARE(fixture.primary().activeSides(), live);
}

void ServerPauseTests::forward_pausedWhileWaitingForTheDelay_dropsTheWait()
{
  RealServerFixture::Options options;
  options.global.emplace(kOptionComputerSwitchDelay, 400);
  RealServerFixture fixture(options);
  const int timers = fixture.events().timerCount();

  // the cursor is on the edge and the switch waits for its delay
  pushRightEdge(fixture);
  QCOMPARE(timersSince(fixture, timers), 1);
  staysOnServer(fixture, 0);

  // the delay is over and its timer event is queued, not yet delivered.
  //  The pause comes first: the timer is gone and the late event is refused
  fixture.advanceTime(1.0);
  pause(fixture, kLongLease);
  // only the lease timer is left
  QCOMPARE(timersSince(fixture, timers), 1);
  staysOnServer(fixture, 0);

  // released: nothing switches until the cursor moves again
  pause(fixture, 0);
  QCOMPARE(timersSince(fixture, timers), 0);
  staysOnServer(fixture, 0);
  pushRightEdge(fixture);
  QCOMPARE(timersSince(fixture, timers), 1);
  staysOnServer(fixture, 0);
}

void ServerPauseTests::forward_released_switchesWhenTheDelayIsOver()
{
  // short enough for the test to wait it out
  RealServerFixture::Options options;
  options.global.emplace(kOptionComputerSwitchDelay, 40);
  RealServerFixture fixture(options);
  Message message;
  const int timers = fixture.events().timerCount();

  // paused, the push starts no delay timer
  pause(fixture, kLongLease);
  pushRightEdge(fixture);
  QCOMPARE(timersSince(fixture, timers), 1);
  waitOut(fixture, 0.1);
  staysOnServer(fixture, 0);

  // released: the next push waits for the delay and then switches
  pause(fixture, 0);
  QCOMPARE(timersSince(fixture, timers), 0);
  pushRightEdge(fixture);
  QCOMPARE(timersSince(fixture, timers), 1);
  staysOnServer(fixture, 0);
  waitOut(fixture, 0.1);
  QVERIFY(takeCode(fixture, Peer::A, kEnter, message));
  QCOMPARE(fixture.activeComputer(), std::string("A"));
  QCOMPARE(timersSince(fixture, timers), 0);
}

void ServerPauseTests::forward_hotkeys_pausedAreIgnored()
{
  RealServerFixture fixture;
  Message message;

  // all three hotkeys are ignored while paused
  pause(fixture, kLongLease);
  postSwitchTo(fixture, "A");
  staysOnServer(fixture, 0);
  fixture.postSwitchInDirection(Direction::Right);
  staysOnServer(fixture, 0);
  fixture.postToggleComputer();
  staysOnServer(fixture, 0);

  // released: every one of them switches as before
  pause(fixture, 0);
  fixture.postSwitchInDirection(Direction::Right);
  QVERIFY(takeCode(fixture, Peer::A, kEnter, message));
  QCOMPARE(fixture.activeComputer(), std::string("A"));

  postSwitchTo(fixture, "B");
  QVERIFY(takeCode(fixture, Peer::B, kEnter, message));
  QCOMPARE(fixture.activeComputer(), std::string("B"));

  fixture.postToggleComputer();
  QCOMPARE(fixture.switchCount(), 3);
}

// Control: the same three hotkeys without a pause.
void ServerPauseTests::forward_hotkeys_withoutPauseSwitchAsBefore()
{
  RealServerFixture fixture;
  Message message;

  postSwitchTo(fixture, "A");
  QVERIFY(takeCode(fixture, Peer::A, kEnter, message));
  QCOMPARE(fixture.activeComputer(), std::string("A"));

  // A's left edge leads back to S; B is not involved
  fixture.postSwitchInDirection(Direction::Left);
  QVERIFY(!fixture.takeMessage(Peer::B, message));
  QCOMPARE(fixture.activeComputer(), kPrimaryName);
  QCOMPARE(fixture.switchCount(), 2);

  fixture.postToggleComputer();
  QCOMPARE(fixture.switchCount(), 3);
}

// Control: the feature on and no pause, the forward switch is the same.
void ServerPauseTests::forward_withTheFeatureOn_withoutPause_switchesAsBefore()
{
  Settings::setValue(Settings::Core::BidirectionalControl, true);
  RealServerFixture fixture;
  Message message;

  pushRightEdge(fixture);
  QVERIFY(takeCode(fixture, Peer::A, kEnter, message));
  QCOMPARE(fixture.activeComputer(), std::string("A"));
  QCOMPARE(fixture.switchCount(), 1);
  Settings::setValue(Settings::Core::BidirectionalControl);
}

void ServerPauseTests::lease_expires_switchingResumes()
{
  RealServerFixture fixture;
  const int timers = fixture.events().timerCount();

  pause(fixture, kShortLease);
  Arch::sleep(0.1);
  fixture.advanceTime(0.05);
  fixture.settle();
  QVERIFY(fixture.server().isSwitchPaused());
  pushRightEdge(fixture);
  staysOnServer(fixture, 0);

  // the lease runs out: the pause ends by itself and switching works again
  waitOut(fixture, kShortLease);
  QVERIFY(!fixture.server().isSwitchPaused());
  QCOMPARE(timersSince(fixture, timers), 0);

  Message message;
  pushRightEdge(fixture);
  QVERIFY(takeCode(fixture, Peer::A, kEnter, message));
  QCOMPARE(fixture.activeComputer(), std::string("A"));
  QCOMPARE(fixture.switchCount(), 1);
}

void ServerPauseTests::lease_isCappedAtThirtySeconds()
{
  RealServerFixture fixture;

  // no caller can park switching for good
  pause(fixture, 3600.0);
  QVERIFY(fixture.server().isSwitchPaused());
  fixture.advanceTime(29.0);
  fixture.settle();
  QVERIFY(fixture.server().isSwitchPaused());
  fixture.advanceTime(1.5);
  fixture.settle();
  QVERIFY(!fixture.server().isSwitchPaused());
}

void ServerPauseTests::lease_renewed_movesTheTimerAndANegativeOneReleases()
{
  RealServerFixture fixture;
  const int timers = fixture.events().timerCount();

  pause(fixture, kShortLease);
  QCOMPARE(timersSince(fixture, timers), 1);

  // renewed before the first lease ran out: still one timer, counted from now
  fixture.advanceTime(0.2);
  pause(fixture, kShortLease);
  QVERIFY(fixture.server().isSwitchPaused());
  QCOMPARE(timersSince(fixture, timers), 1);

  // the first lease would be over here; the renewed one holds
  fixture.advanceTime(0.2);
  fixture.settle();
  QVERIFY(fixture.server().isSwitchPaused());
  fixture.advanceTime(0.1);
  fixture.settle();
  QVERIFY(!fixture.server().isSwitchPaused());
  QCOMPARE(timersSince(fixture, timers), 0);

  // a lease of zero or less releases at once, and is no pause when idle
  pause(fixture, kLongLease);
  QVERIFY(fixture.server().isSwitchPaused());
  pause(fixture, -1.0);
  QVERIFY(!fixture.server().isSwitchPaused());
  pause(fixture, -1.0);
  QVERIFY(!fixture.server().isSwitchPaused());
  QCOMPARE(timersSince(fixture, timers), 0);
}

void ServerPauseTests::lease_leavesNoTimerBehind()
{
  RealServerFixture fixture;
  const int timers = fixture.events().timerCount();

  // every renewal replaces the timer of the lease before it
  pause(fixture, kShortLease);
  pause(fixture, kShortLease);
  pause(fixture, kLongLease);
  QCOMPARE(timersSince(fixture, timers), 1);
  pause(fixture, 0);
  QCOMPARE(timersSince(fixture, timers), 0);

  pause(fixture, kShortLease);
  waitOut(fixture, kShortLease);
  QCOMPARE(timersSince(fixture, timers), 0);
  pause(fixture, 0);
  QCOMPARE(timersSince(fixture, timers), 0);
}

// Control: with the feature on and no pause, a hit of B takes the cursor to
// A and the motion of B takes it on to S.
void ServerPauseTests::reverse_withoutPause_switchesAsBefore()
{
  Settings::setValue(Settings::Core::BidirectionalControl, true);
  RealServerFixture fixture(RealServerFixture::Options(), Layout::Chain);
  Message message;
  QVERIFY(!fixture.server().isSwitchPaused());

  hitEdge(fixture, Peer::B, Direction::Left, 0, 300);
  QCOMPARE(fixture.activeComputer(), std::string("A"));
  QCOMPARE(fixture.switchCount(), 1);
  fixture.discardMessages(Peer::A);
  fixture.discardMessages(Peer::B);

  QVERIFY(fixture.moveRelativeInSteps(-kPeerAWidth, 0));
  QVERIFY(wasLeft(codesOf(fixture, Peer::A)));
  QVERIFY(stays(codesOf(fixture, Peer::B)));
  QCOMPARE(fixture.activeComputer(), kPrimaryName);
  QCOMPARE(fixture.switchCount(), 2);
  QVERIFY(!fixture.takeMessage(Peer::A, message));
  QVERIFY(!fixture.takeMessage(Peer::B, message));
  Settings::setValue(Settings::Core::BidirectionalControl);
}

void ServerPauseTests::reverse_edgeHit_pausedIsRefused()
{
  Settings::setValue(Settings::Core::BidirectionalControl, true);
  RealServerFixture fixture(RealServerFixture::Options(), Layout::Chain);
  Message message;

  // B pushes its cursor towards A while paused: no switch, no message
  pause(fixture, kLongLease);
  hitEdge(fixture, Peer::B, Direction::Left, 0, 300);
  staysOnServer(fixture, 0);
  QVERIFY(fixture.primaryMode() == LocalMode::Off);

  // released: the same hit takes control and moves the cursor to A
  pause(fixture, 0);
  hitEdge(fixture, Peer::B, Direction::Left, 0, 300);
  QCOMPARE(fixture.activeComputer(), std::string("A"));
  QCOMPARE(fixture.switchCount(), 1);
  QVERIFY(takeCode(fixture, Peer::A, kEnter, message));
  Settings::setValue(Settings::Core::BidirectionalControl);
}

void ServerPauseTests::reverse_edgeHit_pausedWhileWaitingForTheDelay_dropsTheWait()
{
  // short enough for the test to wait it out
  Settings::setValue(Settings::Core::BidirectionalControl, true);
  RealServerFixture::Options options;
  options.global.emplace(kOptionComputerSwitchDelay, 40);
  RealServerFixture fixture(options, Layout::Chain);
  const int timers = fixture.events().timerCount();

  // the hit waits for its delay
  hitEdge(fixture, Peer::B, Direction::Left, 0, 300);
  QCOMPARE(timersSince(fixture, timers), 1);

  // a pause before the delay is over drops the wait; only the lease is left
  pause(fixture, kLongLease);
  QCOMPARE(timersSince(fixture, timers), 1);
  waitOut(fixture, 0.1);
  staysOnServer(fixture, 0);
  QCOMPARE(timersSince(fixture, timers), 1);

  // released: a new hit starts a new wait, which switches when it is over
  pause(fixture, 0);
  QCOMPARE(timersSince(fixture, timers), 0);
  hitEdge(fixture, Peer::B, Direction::Left, 0, 300);
  QCOMPARE(timersSince(fixture, timers), 1);
  waitOut(fixture, 0.1);
  QCOMPARE(fixture.activeComputer(), std::string("A"));
  QCOMPARE(fixture.switchCount(), 1);
  QCOMPARE(timersSince(fixture, timers), 0);
  Settings::setValue(Settings::Core::BidirectionalControl);
}

void ServerPauseTests::reverse_ownHitWhileTheCursorIsElsewhere_pausedIsRefused()
{
  Settings::setValue(Settings::Core::BidirectionalControl, true);
  // A is right of S and B is below it: the hit of S below leads to B
  RealServerFixture fixture(RealServerFixture::Options(), Layout::Default);

  // the cursor is on A and S forwards; S's own cursor enters its bottom edge
  // while paused: nothing switches
  fixture.movePrimaryCursor(kPrimaryWidth / 2, kPrimaryHeight / 2);
  fixture.discardMessages(Peer::A);
  pushRightEdge(fixture);
  QCOMPARE(fixture.activeComputer(), std::string("A"));
  QCOMPARE(fixture.switchCount(), 1);
  fixture.discardMessages(Peer::A);
  fixture.discardMessages(Peer::B);

  pause(fixture, kLongLease);
  fixture.movePrimaryCursor(kPrimaryWidth / 2, kPrimaryHeight - 1);
  QVERIFY(stays(codesOf(fixture, Peer::A)));
  QVERIFY(stays(codesOf(fixture, Peer::B)));
  QCOMPARE(fixture.activeComputer(), std::string("A"));
  QCOMPARE(fixture.switchCount(), 1);

  // released: the same hit moves the cursor straight to B
  pause(fixture, 0);
  fixture.movePrimaryCursor(kPrimaryWidth / 2, kPrimaryHeight - 2);
  fixture.movePrimaryCursor(kPrimaryWidth / 2, kPrimaryHeight - 1);
  QVERIFY(wasLeft(codesOf(fixture, Peer::A)));
  QVERIFY(contains(codesOf(fixture, Peer::B), kEnter));
  QCOMPARE(fixture.activeComputer(), std::string("B"));
  QCOMPARE(fixture.switchCount(), 2);
  QVERIFY(fixture.primaryMode() == LocalMode::Relay);
  Settings::setValue(Settings::Core::BidirectionalControl);
}

void ServerPauseTests::reverse_controllerMotion_pausedIsRefused()
{
  Settings::setValue(Settings::Core::BidirectionalControl, true);
  RealServerFixture fixture(RealServerFixture::Options(), Layout::Chain);
  letBControlA(fixture);

  // B pushes the cursor off the left edge of A while paused: the cursor is
  // held on the edge and the session stays
  pause(fixture, kLongLease);
  QVERIFY(!fixture.moveRelativeInSteps(-kPeerAWidth, 0));
  QVERIFY(stays(codesOf(fixture, Peer::A)));
  QVERIFY(stays(codesOf(fixture, Peer::B)));
  QCOMPARE(fixture.activeComputer(), std::string("A"));
  QCOMPARE(fixture.switchCount(), 1);

  // released: the same motion switches to S and B keeps control
  pause(fixture, 0);
  QVERIFY(fixture.moveRelativeInSteps(-kPeerAWidth, 0));
  QVERIFY(wasLeft(codesOf(fixture, Peer::A)));
  QVERIFY(stays(codesOf(fixture, Peer::B)));
  QCOMPARE(fixture.activeComputer(), kPrimaryName);
  QCOMPARE(fixture.switchCount(), 2);
  Settings::setValue(Settings::Core::BidirectionalControl);
}

void ServerPauseTests::reverse_controllerMotion_pausedWhileWaitingForTheDelay_dropsTheWait()
{
  Settings::setValue(Settings::Core::BidirectionalControl, true);
  RealServerFixture::Options options;
  options.global.emplace(kOptionComputerSwitchDelay, 40);
  RealServerFixture fixture(options, Layout::Chain);
  const int timers = fixture.events().timerCount();

  // the delay applies to the hit of B as well
  hitEdge(fixture, Peer::B, Direction::Left, 0, 300);
  waitOut(fixture, 0.1);
  QCOMPARE(fixture.activeComputer(), std::string("A"));
  QCOMPARE(timersSince(fixture, timers), 0);
  fixture.discardMessages(Peer::A);
  fixture.discardMessages(Peer::B);

  // the motion of B waits for its delay
  QVERIFY(!fixture.moveRelativeInSteps(-kPeerAWidth, 0));
  QCOMPARE(timersSince(fixture, timers), 1);

  // the delay is over and its timer event is queued, not yet delivered.  The
  // pause comes first: the timer is gone and the late event is refused; only
  // the lease is left
  fixture.advanceTime(0.1);
  pause(fixture, kLongLease);
  QCOMPARE(timersSince(fixture, timers), 1);
  QVERIFY(stays(codesOf(fixture, Peer::A)));
  QVERIFY(stays(codesOf(fixture, Peer::B)));
  QCOMPARE(fixture.switchCount(), 1);

  // released: a new motion waits again and then switches
  pause(fixture, 0);
  QCOMPARE(timersSince(fixture, timers), 0);
  QVERIFY(!fixture.moveRelativeInSteps(-kPeerAWidth, 0));
  QCOMPARE(timersSince(fixture, timers), 1);
  waitOut(fixture, 0.1);
  QVERIFY(wasLeft(codesOf(fixture, Peer::A)));
  QCOMPARE(fixture.activeComputer(), kPrimaryName);
  QCOMPARE(fixture.switchCount(), 2);
  QCOMPARE(timersSince(fixture, timers), 0);
  Settings::setValue(Settings::Core::BidirectionalControl);
}

void ServerPauseTests::reverse_wayHome_pausedKeepsTheSession()
{
  Settings::setValue(Settings::Core::BidirectionalControl, true);
  RealServerFixture fixture(RealServerFixture::Options(), Layout::Chain);
  Message message;
  letBControlA(fixture);

  // the cursor leaves A on the side B came in through, the way back home.
  // Paused it stays on A and the session goes on
  pause(fixture, kLongLease);
  fixture.moveRelative(1, 0);
  QVERIFY(stays(codesOf(fixture, Peer::A)));
  QVERIFY(stays(codesOf(fixture, Peer::B)));
  QCOMPARE(fixture.activeComputer(), std::string("A"));
  QCOMPARE(fixture.switchCount(), 1);

  // released: the same motion returns the cursor to B and ends the session
  pause(fixture, 0);
  fixture.moveRelative(1, 0);
  QVERIFY(wasLeft(codesOf(fixture, Peer::A)));
  QVERIFY(takeCode(fixture, Peer::B, kEnter, message));
  QCOMPARE(fixture.activeComputer(), std::string("B"));
  QCOMPARE(fixture.switchCount(), 2);
  Settings::setValue(Settings::Core::BidirectionalControl);
}

void ServerPauseTests::reverse_hotkey_pausedKeepsTheSession()
{
  Settings::setValue(Settings::Core::BidirectionalControl, true);
  RealServerFixture fixture(RealServerFixture::Options(), Layout::Chain);
  letBControlA(fixture);

  // a switch hotkey of S would end the session of B first.  Paused it does
  // nothing at all
  pause(fixture, kLongLease);
  postSwitchTo(fixture, "B");
  QVERIFY(stays(codesOf(fixture, Peer::A)));
  QVERIFY(stays(codesOf(fixture, Peer::B)));
  fixture.postSwitchInDirection(Direction::Right);
  QVERIFY(stays(codesOf(fixture, Peer::A)));
  QVERIFY(stays(codesOf(fixture, Peer::B)));
  QCOMPARE(fixture.activeComputer(), std::string("A"));
  QCOMPARE(fixture.switchCount(), 1);
  Settings::setValue(Settings::Core::BidirectionalControl);
}

QTEST_MAIN(ServerPauseTests)
#include "ServerPauseTests.moc"
