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
const int32_t kPeerAHeight = 768;

const std::string kEnter = "CINN";
const std::string kLeave = "COUT";
const std::string kLocalMode = "UCTL";

// Wire values of the local mode message
constexpr int32_t kModeWatch = 0;
constexpr int32_t kModeRelay = 1;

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

//! Every message \p peer got up to and including the one with \p last.
std::vector<Message> takeUntil(RealServerFixture &fixture, Peer peer, const std::string &last)
{
  std::vector<Message> messages;
  Message message;
  while (fixture.takeMessage(peer, message)) {
    messages.push_back(message);
    if (message.code == last) {
      break;
    }
  }
  return messages;
}

//! The codes of every message \p peer got.  A cursor that moves on a
//! computer is sent a message per step, so a switch is found by its code.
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

//! \p peer was left and did not get a local mode: it neither controls nor
//! stopped controlling.
bool wasLeft(const std::vector<std::string> &codes)
{
  return contains(codes, kLeave) && !contains(codes, kLocalMode);
}

//! The peer still has the cursor: no leave and no local mode.
bool stays(const std::vector<std::string> &codes)
{
  return !contains(codes, kLeave) && !contains(codes, kLocalMode);
}

//! The cursor of \p peer enters its jump zone on \p direction at \p x, \p y.
void hitEdge(RealServerFixture &fixture, Peer peer, Direction direction, int16_t x, int16_t y)
{
  fixture.sendUpstream(peer, kMsgUEdgeHit, static_cast<int16_t>(direction), x, y);
}

//! The delay timers of the server: the proxies keep timers of their own.
int edgeTimers(const RealServerFixture &fixture, int baseline)
{
  return fixture.events().timerCount() - baseline;
}

//! Puts the cursor on A, which is right of S, without a switch delay.  What A
//! got is left unread.
void switchToA(RealServerFixture &fixture)
{
  fixture.movePrimaryCursor(kPrimaryWidth / 2, kPrimaryHeight / 2);
  fixture.discardMessages(Peer::A);
  fixture.movePrimaryCursor(kPrimaryWidth - 1, kPrimaryHeight / 2);
  fixture.discardMessages(Peer::A);
}

//! B takes control and the cursor lands on A, right of its right edge.  What
//! A and B got is left unread.
void letBControlA(RealServerFixture &fixture)
{
  hitEdge(fixture, Peer::B, Direction::Left, 0, 300);
  QVERIFY(fixture.activeComputer() == std::string("A"));
  fixture.discardMessages(Peer::A);
  fixture.discardMessages(Peer::B);
}

//! What two pushes over the left edge of A do: one in the locked corner and
//! one away from it.
struct CornerWalk
{
  bool cornerSwitched = false;
  std::string afterCorner;
  bool openSwitched = false;
  std::string afterOpen;
};

//! S forwards control to A; the cursor goes to the top left corner of A and
//! pushes left, then moves down and pushes left again.
CornerWalk walkLockedCorner()
{
  // the corner size of a computer is read from the settings when the layout
  // is built, so it has to be set before the fixture
  Settings::setValue(Settings::Computer::SwitchCornerSize.arg("A"), 100);
  Settings::setValue(Settings::Computer::SwitchCornerTopLeft.arg("A"), true);
  RealServerFixture fixture;
  Settings::setValue(Settings::Computer::SwitchCornerSize.arg("A"));
  Settings::setValue(Settings::Computer::SwitchCornerTopLeft.arg("A"));

  switchToA(fixture);
  CornerWalk walk;
  fixture.moveRelativeInSteps(0, -(kPeerAHeight / 2 - 10));
  walk.cornerSwitched = fixture.moveRelativeInSteps(-kPeerAWidth, 0);
  walk.afterCorner = fixture.activeComputer();
  fixture.moveRelativeInSteps(0, kPeerAHeight / 2);
  walk.openSwitched = fixture.moveRelativeInSteps(-kPeerAWidth, 0);
  walk.afterOpen = fixture.activeComputer();
  return walk;
}

} // namespace

class ServerMotionTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // Tests are run in order top to bottom
  void initTestCase();
  void m1_wayBackHome_leadsToTheControllerWhereTheLayoutHasNone();
  void m2_controllerMotion_switchesToTheNeighbour();
  void m2_controllerMotion_withoutNeighbour_clampsAndKeepsTheSession();
  void m2_withoutNeighbour_clampsTheCursor();
  void m2_lockedCorner_refusesWithTheFeatureOnAndOff();
  void m2_doubleTap_switchesOnTheSecondPushWithTheFeatureOnAndOff();
  void m2_delay_switchesWhenOverAndEndsWhenTheCursorLeavesTheEdge();
  void m2_withoutSession_walksTheLayoutWithTheFeatureOnAndOff();
  void cleanupTestCase();

private:
  // One of each per test program: the queue needs the arch layer, and the
  // proxies read the keyboard layouts through the app util.
  Arch m_arch;
  Log m_log;
  deskflow::test::FakeAppUtil m_appUtil;
};

void ServerMotionTests::initTestCase()
{
  m_arch.init();
  Settings::setValue(Settings::Core::BidirectionalControl, true);
}

void ServerMotionTests::cleanupTestCase()
{
  Settings::setValue(Settings::Core::BidirectionalControl);
}

void ServerMotionTests::m1_wayBackHome_leadsToTheControllerWhereTheLayoutHasNone()
{
  // A switch delay would hold every other switch back
  RealServerFixture::Options options;
  options.global.emplace(kOptionComputerSwitchDelay, 40);
  RealServerFixture fixture(options, Layout::Chain);
  Message message;
  const int timers = fixture.events().timerCount();

  // B pushes left into A: with a switch delay the hit only starts a timer
  hitEdge(fixture, Peer::B, Direction::Left, 0, 300);
  QCOMPARE(edgeTimers(fixture, timers), 1);
  Arch::sleep(0.08);
  fixture.advanceTime(0.1);
  fixture.settle();
  fixture.discardMessages(Peer::A);
  fixture.discardMessages(Peer::B);
  QCOMPARE(fixture.activeComputer(), std::string("A"));
  QCOMPARE(fixture.switchCount(), 1);
  QCOMPARE(edgeTimers(fixture, timers), 0);
  QVERIFY(fixture.primaryMode() == LocalMode::Watch);

  // B moves the cursor off the right edge of A.  Nothing leads there in the
  // layout, but it is the side B came in through, so B gets the cursor back
  // at once: no delay timer, and the session ends before the enter
  fixture.moveRelative(1, 0);
  QCOMPARE(edgeTimers(fixture, timers), 0);
  QVERIFY(receivedOnly(fixture, Peer::A, kLeave, message));

  // back to watch mode first, then the enter at the mapped height
  const std::vector<Message> messages = takeUntil(fixture, Peer::B, kEnter);
  QCOMPARE(messages.size(), 2u);
  QCOMPARE(messages.at(0).code, kLocalMode);
  QCOMPARE(messages.at(0).values, std::vector<int32_t>{kModeWatch});
  QCOMPARE(messages.at(1).code, kEnter);
  QCOMPARE(messages.at(1).values.at(0), 0);
  QCOMPARE(messages.at(1).values.at(1), 384 * 600 / kPeerAHeight);
  QVERIFY(!takeCode(fixture, Peer::B, kLeave, message));
  QCOMPARE(fixture.activeComputer(), std::string("B"));
  QCOMPARE(fixture.switchCount(), 2);
  QVERIFY(fixture.primaryMode() == LocalMode::Relay);
}

void ServerMotionTests::m2_controllerMotion_switchesToTheNeighbour()
{
  RealServerFixture fixture(RealServerFixture::Options(), Layout::Chain);

  letBControlA(fixture);

  // B moves the cursor off the left edge of A, which is not the way it came
  // in: the neighbour takes it and B keeps control
  QVERIFY(fixture.moveRelativeInSteps(-kPeerAWidth, 0));
  QVERIFY(wasLeft(codesOf(fixture, Peer::A)));
  QVERIFY(stays(codesOf(fixture, Peer::B)));
  QCOMPARE(fixture.activeComputer(), kPrimaryName);
  QCOMPARE(fixture.switchCount(), 2);
  QVERIFY(fixture.primaryMode() == LocalMode::Suppress);

  // it lands clear of the jump zone of the right edge of S, facing A, at the
  // mapped height
  int32_t x = -1;
  int32_t y = -1;
  fixture.primary().getCursorPos(x, y);
  QCOMPARE(x, kPrimaryWidth - 2);
  QCOMPARE(y, 384 * kPrimaryHeight / kPeerAHeight);
}

void ServerMotionTests::m2_controllerMotion_withoutNeighbour_clampsAndKeepsTheSession()
{
  RealServerFixture fixture(RealServerFixture::Options(), Layout::Chain);
  Message message;

  letBControlA(fixture);

  // B moves the cursor off the top of A, where nothing is connected
  QVERIFY(!fixture.moveRelativeInSteps(0, -kPeerAHeight));
  QVERIFY(stays(codesOf(fixture, Peer::A)));
  QVERIFY(stays(codesOf(fixture, Peer::B)));
  QCOMPARE(fixture.activeComputer(), std::string("A"));
  QCOMPARE(fixture.switchCount(), 1);
  QVERIFY(fixture.primaryMode() == LocalMode::Watch);

  // the cursor stopped at the top edge: the way back home starts from there
  fixture.moveRelative(1, 0);
  QVERIFY(takeCode(fixture, Peer::B, kEnter, message));
  QCOMPARE(message.values.at(0), 0);
  QCOMPARE(message.values.at(1), 0);
  QCOMPARE(fixture.activeComputer(), std::string("B"));
  QCOMPARE(fixture.switchCount(), 2);
}

void ServerMotionTests::m2_withoutNeighbour_clampsTheCursor()
{
  RealServerFixture fixture;

  switchToA(fixture);
  QCOMPARE(fixture.activeComputer(), std::string("A"));

  // nothing is above A: the cursor stops at its top edge
  QVERIFY(!fixture.moveRelativeInSteps(0, -kPeerAHeight));
  QVERIFY(stays(codesOf(fixture, Peer::A)));
  QCOMPARE(fixture.switchCount(), 1);
  QCOMPARE(fixture.activeComputer(), std::string("A"));

  // walking left from there reaches S at the top, as the clamp left it
  QVERIFY(fixture.moveRelativeInSteps(-kPeerAWidth, 0));
  QVERIFY(wasLeft(codesOf(fixture, Peer::A)));
  int32_t x = -1;
  int32_t y = -1;
  fixture.primary().getCursorPos(x, y);
  QCOMPARE(x, kPrimaryWidth - 2);
  QCOMPARE(y, 0);
}

void ServerMotionTests::m2_lockedCorner_refusesWithTheFeatureOnAndOff()
{
  CornerWalk results[2];
  for (const bool on : {true, false}) {
    Settings::setValue(Settings::Core::BidirectionalControl, on);
    results[on ? 1 : 0] = walkLockedCorner();
  }
  Settings::setValue(Settings::Core::BidirectionalControl, true);

  // the lock belongs to the computer the cursor is on, whichever slot decides
  for (const CornerWalk &walk : results) {
    QVERIFY(!walk.cornerSwitched);
    QCOMPARE(walk.afterCorner, std::string("A"));
    QVERIFY(walk.openSwitched);
    QCOMPARE(walk.afterOpen, kPrimaryName);
  }
  QCOMPARE(results[0].cornerSwitched, results[1].cornerSwitched);
  QCOMPARE(results[0].afterCorner, results[1].afterCorner);
  QCOMPARE(results[0].openSwitched, results[1].openSwitched);
  QCOMPARE(results[0].afterOpen, results[1].afterOpen);
}

void ServerMotionTests::m2_doubleTap_switchesOnTheSecondPushWithTheFeatureOnAndOff()
{
  for (const bool on : {true, false}) {
    Settings::setValue(Settings::Core::BidirectionalControl, on);
    RealServerFixture::Options options;
    options.global.emplace(kOptionComputerSwitchTwoTap, 1000);
    RealServerFixture fixture(options);

    // forward control needs a double tap too: two pushes at the right of S.
    // The cursor lands on the left edge of A.
    fixture.movePrimaryCursor(kPrimaryWidth - 1, kPrimaryHeight / 2);
    fixture.movePrimaryCursor(kPrimaryWidth - 20, kPrimaryHeight / 2);
    fixture.movePrimaryCursor(kPrimaryWidth - 120, kPrimaryHeight / 2);
    fixture.movePrimaryCursor(kPrimaryWidth - 1, kPrimaryHeight / 2);
    QCOMPARE(fixture.activeComputer(), std::string("A"));
    QCOMPARE(fixture.switchCount(), 1);
    fixture.discardMessages(Peer::A);

    // a push over the left edge of A is the first tap
    fixture.moveRelative(-1, 0);
    QVERIFY(stays(codesOf(fixture, Peer::A)));
    QCOMPARE(fixture.switchCount(), 1);
    QCOMPARE(fixture.activeComputer(), std::string("A"));

    // pushing again without leaving the edge is not a second tap
    fixture.moveRelative(-1, 0);
    QVERIFY(stays(codesOf(fixture, Peer::A)));
    QCOMPARE(fixture.switchCount(), 1);

    // leaving the edge and pushing again is
    fixture.moveRelativeInSteps(10, 0);
    QVERIFY(!fixture.moveRelativeInSteps(-10, 0));
    fixture.moveRelative(-1, 0);
    QVERIFY(wasLeft(codesOf(fixture, Peer::A)));
    QCOMPARE(fixture.switchCount(), 2);
    QCOMPARE(fixture.activeComputer(), kPrimaryName);
  }
  Settings::setValue(Settings::Core::BidirectionalControl, true);
}

void ServerMotionTests::m2_delay_switchesWhenOverAndEndsWhenTheCursorLeavesTheEdge()
{
  // short enough for the test to wait it out on the real clock
  RealServerFixture::Options options;
  options.global.emplace(kOptionComputerSwitchDelay, 40);

  for (const bool on : {true, false}) {
    Settings::setValue(Settings::Core::BidirectionalControl, on);
    RealServerFixture fixture(options);
    const int timers = fixture.events().timerCount();

    // forward control waits the delay out on the right edge of S; the
    // cursor lands on the left edge of A
    fixture.movePrimaryCursor(kPrimaryWidth - 1, kPrimaryHeight / 2);
    QCOMPARE(edgeTimers(fixture, timers), 1);
    Arch::sleep(0.08);
    fixture.advanceTime(0.1);
    fixture.settle();
    QCOMPARE(fixture.activeComputer(), std::string("A"));
    QCOMPARE(fixture.switchCount(), 1);
    fixture.discardMessages(Peer::A);

    // a push over the left edge of A starts a timer
    fixture.moveRelative(-1, 0);
    QVERIFY(stays(codesOf(fixture, Peer::A)));
    QCOMPARE(edgeTimers(fixture, timers), 1);
    QCOMPARE(fixture.switchCount(), 1);

    // it leaves the edge before the delay is over: the timer goes and
    // nothing switches when the delay would have ended
    fixture.moveRelativeInSteps(10, 0);
    QCOMPARE(edgeTimers(fixture, timers), 0);
    fixture.advanceTime(1.0);
    fixture.settle();
    QVERIFY(stays(codesOf(fixture, Peer::A)));
    QCOMPARE(fixture.switchCount(), 1);
    QCOMPARE(fixture.activeComputer(), std::string("A"));

    // pushing again waits the delay out, then switches
    QVERIFY(!fixture.moveRelativeInSteps(-10, 0));
    fixture.moveRelative(-1, 0);
    QCOMPARE(edgeTimers(fixture, timers), 1);
    Arch::sleep(0.08);
    fixture.advanceTime(0.1);
    fixture.settle();
    QVERIFY(wasLeft(codesOf(fixture, Peer::A)));
    QCOMPARE(fixture.switchCount(), 2);
    QCOMPARE(fixture.activeComputer(), kPrimaryName);
    QCOMPARE(edgeTimers(fixture, timers), 0);
  }
  Settings::setValue(Settings::Core::BidirectionalControl, true);
}

void ServerMotionTests::m2_withoutSession_walksTheLayoutWithTheFeatureOnAndOff()
{
  // no session can start: B's hit is refused without a neighbour on the
  // other side, so with the feature on S forwards control as with it off
  for (const bool on : {true, false}) {
    Settings::setValue(Settings::Core::BidirectionalControl, on);
    RealServerFixture fixture(RealServerFixture::Options(), Layout::Chain);
    Message message;

    switchToA(fixture);
    QCOMPARE(fixture.activeComputer(), std::string("A"));
    QCOMPARE(fixture.switchCount(), 1);

    // the layout has no way right of A: forward control stops at the edge
    QVERIFY(!fixture.moveRelativeInSteps(kPeerAWidth, 0));
    QVERIFY(stays(codesOf(fixture, Peer::A)));
    QVERIFY(stays(codesOf(fixture, Peer::B)));
    QCOMPARE(fixture.switchCount(), 1);
    QCOMPARE(fixture.activeComputer(), std::string("A"));

    // and comes home over the left edge as before
    QVERIFY(fixture.moveRelativeInSteps(-kPeerAWidth, 0));
    QVERIFY(wasLeft(codesOf(fixture, Peer::A)));
    QCOMPARE(fixture.switchCount(), 2);
    QCOMPARE(fixture.activeComputer(), kPrimaryName);
  }
  Settings::setValue(Settings::Core::BidirectionalControl, true);
}

QTEST_MAIN(ServerMotionTests)
#include "ServerMotionTests.moc"
