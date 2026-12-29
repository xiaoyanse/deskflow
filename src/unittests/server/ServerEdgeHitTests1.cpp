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

#include <string>

namespace {

using deskflow::test::kPrimaryName;
using deskflow::test::Peer;
using deskflow::test::RealServerFixture;
using Message = RealServerFixture::ReceivedMessage;

const int32_t kPrimaryWidth = 1920;
const int32_t kPrimaryHeight = 1080;
const int32_t kPeerAWidth = 1024;

const std::string kEnter = "CINN";
const std::string kLeave = "COUT";
const std::string kLocalMode = "UCTL";

// Wire values of the local mode message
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

//! \p peer got \p code and was not sent \p other after it.  Whatever else it
//! got, such as the clipboard that follows every enter, is left unread.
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

//! Puts the cursor on A, which is right of S. What A got is left unread.
void switchToA(RealServerFixture &fixture)
{
  fixture.movePrimaryCursor(kPrimaryWidth / 2, kPrimaryHeight / 2);
  fixture.discardMessages(Peer::A);
  fixture.movePrimaryCursor(kPrimaryWidth - 1, kPrimaryHeight / 2);
}

//! The delay timers of the server: the proxies keep timers of their own.
int edgeTimers(const RealServerFixture &fixture, int baseline)
{
  return fixture.events().timerCount() - baseline;
}

//! B takes control of S, where the cursor is: S ends up suppressed.
void letBTakeControl(RealServerFixture &fixture)
{
  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
  fixture.discardMessages(Peer::B);
}

} // namespace

class ServerEdgeHitTests1 : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // Tests are run in order top to bottom
  void initTestCase();
  void idleSecondaryHit_takesControlWhereTheCursorIs();
  void hitFromCursorComputer_takesControlOfTheServer();
  void hitFromServerWhileCursorElsewhere_switchesStraightToTheNeighbour();
  void repeatedHitOfTheController_isIgnored();
  void hitWithoutNeighbour_changesNothing();
  void invalidHit_isDropped();
  void upstreamInputFromNonController_isIgnored();
  void leftEdge_cancelsTheDelay();
  void delayedHit_switchesWhenTheDelayIsOver();
  void ownHitWhileCursorElsewhere_switchesWhenTheDelayIsOverThoughThePointerRests();
  void featureOff_hitsChangeNothingAndForwardControlIsUnchanged();
  void cleanupTestCase();

private:
  // One of each per test program: the queue needs the arch layer, and the
  // proxies read the keyboard layouts through the app util.
  Arch m_arch;
  Log m_log;
  deskflow::test::FakeAppUtil m_appUtil;
};

void ServerEdgeHitTests1::initTestCase()
{
  m_arch.init();
  Settings::setValue(Settings::Core::BidirectionalControl, true);
}

void ServerEdgeHitTests1::cleanupTestCase()
{
  Settings::setValue(Settings::Core::BidirectionalControl);
}

void ServerEdgeHitTests1::idleSecondaryHit_takesControlWhereTheCursorIs()
{
  RealServerFixture fixture;
  Message message;

  // B is idle below S and pushes its cursor to its top edge, which faces S
  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);

  // the neighbour is S itself, so the cursor lands there at once: one message
  // to B, which starts relaying, and S stops working its own input
  QVERIFY(receivedOnly(fixture, Peer::B, kLocalMode, message));
  QCOMPARE(message.values, std::vector<int32_t>{kModeRelay});
  QVERIFY(!fixture.takeMessage(Peer::A, message));
  QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
  QCOMPARE(fixture.switchCount(), 0);
  QCOMPARE(fixture.activeComputer(), kPrimaryName);

  // it lands one pixel inside the bottom edge of S, at the mapped position
  int32_t x = -1;
  int32_t y = -1;
  fixture.primary().getCursorPos(x, y);
  QVERIFY(x >= 0 && x < kPrimaryWidth);
  QCOMPARE(y, kPrimaryHeight - 2);
}

void ServerEdgeHitTests1::hitFromCursorComputer_takesControlOfTheServer()
{
  RealServerFixture fixture;
  Message message;

  // S forwards control to A, then A's own cursor goes to its left edge
  switchToA(fixture);
  QCOMPARE(fixture.switchCount(), 1);
  hitEdge(fixture, Peer::A, Direction::Left, 0, 384);

  QVERIFY(takeCode(fixture, Peer::A, kLocalMode, message));
  QCOMPARE(message.values, std::vector<int32_t>{kModeRelay});
  QVERIFY(receivedOnly(fixture, Peer::A, kLeave, message));
  QVERIFY(!fixture.takeMessage(Peer::B, message));
  QCOMPARE(fixture.activeComputer(), kPrimaryName);
  QCOMPARE(fixture.switchCount(), 2);
  QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
}

void ServerEdgeHitTests1::hitFromServerWhileCursorElsewhere_switchesStraightToTheNeighbour()
{
  RealServerFixture fixture;
  Message message;

  // the cursor is on A; S's own cursor enters its bottom edge, which faces B
  switchToA(fixture);
  fixture.discardMessages(Peer::A);
  fixture.movePrimaryCursor(kPrimaryWidth / 2, kPrimaryHeight - 1);

  // one hit moves the cursor straight to B, which is entered and not left
  // again, and S relays
  QVERIFY(receivedOnly(fixture, Peer::A, kLeave, message));
  QVERIFY(receivedWithout(fixture, Peer::B, kEnter, kLeave));
  QCOMPARE(fixture.activeComputer(), std::string("B"));
  QCOMPARE(fixture.switchCount(), 2);
  QVERIFY(fixture.primaryMode() == LocalMode::Relay);
}

void ServerEdgeHitTests1::repeatedHitOfTheController_isIgnored()
{
  {
    RealServerFixture fixture;
    Message message;

    // B controls S; a repeated or stale hit of B must not toggle the session
    letBTakeControl(fixture);
    hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
    hitEdge(fixture, Peer::B, Direction::Top, 401, 0);

    QVERIFY(!fixture.takeMessage(Peer::B, message));
    QVERIFY(!fixture.takeMessage(Peer::A, message));
    QCOMPARE(fixture.switchCount(), 0);
    QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
  }
  {
    RealServerFixture fixture;
    Message message;

    // the same for S once its own hit started a session: the cursor is on B
    switchToA(fixture);
    fixture.discardMessages(Peer::A);
    fixture.movePrimaryCursor(kPrimaryWidth / 2, kPrimaryHeight - 1);
    QCOMPARE(fixture.switchCount(), 2);
    QVERIFY(fixture.primaryMode() == LocalMode::Relay);
    fixture.discardMessages(Peer::A);
    fixture.discardMessages(Peer::B);

    fixture.movePrimaryCursor(kPrimaryWidth / 2 + 1, kPrimaryHeight - 1);
    QVERIFY(!fixture.takeMessage(Peer::A, message));
    QVERIFY(!fixture.takeMessage(Peer::B, message));
    QCOMPARE(fixture.switchCount(), 2);
    QVERIFY(fixture.primaryMode() == LocalMode::Relay);
  }
}

void ServerEdgeHitTests1::hitWithoutNeighbour_changesNothing()
{
  RealServerFixture fixture;
  Message message;

  // the cursor is on A and S's own cursor enters its left edge, where
  // nothing is connected
  switchToA(fixture);
  fixture.discardMessages(Peer::A);
  fixture.movePrimaryCursor(0, kPrimaryHeight / 2);

  QVERIFY(!fixture.takeMessage(Peer::A, message));
  QVERIFY(!fixture.takeMessage(Peer::B, message));
  QCOMPARE(fixture.switchCount(), 1);
  QCOMPARE(fixture.activeComputer(), std::string("A"));
  // S forwards control: it is in relay
  QVERIFY(fixture.primaryMode() == LocalMode::Relay);

  // the cursor record of A is intact: walking left still gets home to S
  QVERIFY(fixture.moveRelativeInSteps(-kPeerAWidth, 0));
  QCOMPARE(fixture.activeComputer(), kPrimaryName);
}

void ServerEdgeHitTests1::invalidHit_isDropped()
{
  RealServerFixture fixture;
  Message message;
  const int timers = fixture.events().timerCount();

  // a side that does not exist
  fixture.sendUpstream(Peer::B, kMsgUEdgeHit, int16_t(9), int16_t(400), int16_t(0));
  // a point outside the shape of B
  hitEdge(fixture, Peer::B, Direction::Top, 4000, 0);

  QVERIFY(!fixture.takeMessage(Peer::A, message));
  QVERIFY(!fixture.takeMessage(Peer::B, message));
  QCOMPARE(fixture.switchCount(), 0);
  QVERIFY(fixture.primaryMode() == LocalMode::Off);
  QCOMPARE(edgeTimers(fixture, timers), 0);
  // both messages were consumed whole
  QCOMPARE(fixture.pendingUpstream(Peer::B), 0u);
  QVERIFY(fixture.isConnected(Peer::B));
}

void ServerEdgeHitTests1::upstreamInputFromNonController_isIgnored()
{
  RealServerFixture fixture;
  Message message;

  // B controls S; A is not the controller and nothing it sends has an effect
  letBTakeControl(fixture);
  fixture.sendUpstream(Peer::A, kMsgUKeyUp, uint16_t(0x0061), uint16_t(0), uint16_t(0));
  fixture.sendUpstream(Peer::A, kMsgUMouseDown, int8_t(1));
  fixture.sendUpstream(Peer::A, kMsgUMouseUp, int8_t(1));
  fixture.sendUpstream(Peer::A, kMsgUMouseWheel, int16_t(0), int16_t(120));
  fixture.sendUpstream(Peer::A, kMsgUMouseMove, int16_t(-3), int16_t(2));

  QVERIFY(fixture.primaryInput().empty());
  QVERIFY(!fixture.takeMessage(Peer::A, message));
  QVERIFY(!fixture.takeMessage(Peer::B, message));
  QCOMPARE(fixture.switchCount(), 0);
  QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
  QCOMPARE(fixture.pendingUpstream(Peer::A), 0u);
}

void ServerEdgeHitTests1::leftEdge_cancelsTheDelay()
{
  RealServerFixture::Options options;
  options.global.emplace(kOptionComputerSwitchDelay, 500);
  RealServerFixture fixture(options);
  Message message;
  const int timers = fixture.events().timerCount();

  // with a switch delay the hit only starts a timer
  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
  QCOMPARE(edgeTimers(fixture, timers), 1);
  QVERIFY(!fixture.takeMessage(Peer::B, message));
  QVERIFY(fixture.primaryMode() == LocalMode::Off);

  // B's cursor left the zone before the delay was over
  leaveEdge(fixture, Peer::B);
  QCOMPARE(edgeTimers(fixture, timers), 0);

  fixture.advanceTime(2.0);
  fixture.settle();
  QVERIFY(!fixture.takeMessage(Peer::B, message));
  QVERIFY(fixture.primaryMode() == LocalMode::Off);
  QCOMPARE(fixture.switchCount(), 0);
}

void ServerEdgeHitTests1::delayedHit_switchesWhenTheDelayIsOver()
{
  // short enough for the test to wait it out on the real clock
  RealServerFixture::Options options;
  options.global.emplace(kOptionComputerSwitchDelay, 40);
  RealServerFixture fixture(options);
  Message message;
  const int timers = fixture.events().timerCount();

  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
  QVERIFY(!fixture.takeMessage(Peer::B, message));
  QVERIFY(fixture.primaryMode() == LocalMode::Off);
  QCOMPARE(edgeTimers(fixture, timers), 1);

  // the slot measures the delay on the system clock, the fixture fires timers
  Arch::sleep(0.08);
  fixture.advanceTime(0.1);
  fixture.settle();

  QVERIFY(receivedOnly(fixture, Peer::B, kLocalMode, message));
  QCOMPARE(message.values, std::vector<int32_t>{kModeRelay});
  QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
  QCOMPARE(edgeTimers(fixture, timers), 0);
}

void ServerEdgeHitTests1::ownHitWhileCursorElsewhere_switchesWhenTheDelayIsOverThoughThePointerRests()
{
  // longer than the window in which a hit counts as recent
  RealServerFixture::Options options;
  options.global.emplace(kOptionComputerSwitchDelay, 400);
  RealServerFixture fixture(options);
  Message message;
  const int timers = fixture.events().timerCount();

  // forward control to A waits the delay out on the right edge of S
  fixture.movePrimaryCursor(kPrimaryWidth - 1, kPrimaryHeight / 2);
  Arch::sleep(0.5);
  fixture.advanceTime(0.6);
  fixture.settle();
  QCOMPARE(fixture.activeComputer(), std::string("A"));
  QCOMPARE(edgeTimers(fixture, timers), 0);
  fixture.discardMessages(Peer::A);
  fixture.discardMessages(Peer::B);

  // the cursor is on A; S's own cursor enters its bottom edge and rests there
  fixture.movePrimaryCursor(kPrimaryWidth / 2, kPrimaryHeight - 1);
  QCOMPARE(edgeTimers(fixture, timers), 1);
  QVERIFY(!fixture.takeMessage(Peer::A, message));

  // the hook reports only while the pointer moves, so no hit follows
  Arch::sleep(0.5);
  fixture.advanceTime(0.6);
  fixture.settle();

  QVERIFY(receivedOnly(fixture, Peer::A, kLeave, message));
  QCOMPARE(fixture.activeComputer(), std::string("B"));
  QCOMPARE(fixture.switchCount(), 2);
  QCOMPARE(edgeTimers(fixture, timers), 0);
}

void ServerEdgeHitTests1::featureOff_hitsChangeNothingAndForwardControlIsUnchanged()
{
  Settings::setValue(Settings::Core::BidirectionalControl, false);
  RealServerFixture fixture;
  Message message;
  const int timers = fixture.events().timerCount();

  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
  hitEdge(fixture, Peer::A, Direction::Left, 0, 384);
  leaveEdge(fixture, Peer::B);

  QVERIFY(!fixture.takeMessage(Peer::A, message));
  QVERIFY(!fixture.takeMessage(Peer::B, message));
  QCOMPARE(fixture.switchCount(), 0);
  QVERIFY(fixture.primaryMode() == LocalMode::Off);

  // forward control is what it was: S's edge sends A an enter, and S's own
  // motion is dropped while the cursor is on A
  switchToA(fixture);
  QVERIFY(receivedWithout(fixture, Peer::A, kEnter, kLeave));
  QCOMPARE(fixture.activeComputer(), std::string("A"));
  // the clipboard that follows the enter is not under test
  fixture.discardMessages(Peer::A);

  fixture.movePrimaryCursor(kPrimaryWidth / 2, kPrimaryHeight - 1);
  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
  QVERIFY(!fixture.takeMessage(Peer::A, message));
  QVERIFY(!fixture.takeMessage(Peer::B, message));
  QCOMPARE(fixture.switchCount(), 1);
  QVERIFY(fixture.primaryMode() == LocalMode::Off);
  QCOMPARE(edgeTimers(fixture, timers), 0);

  Settings::setValue(Settings::Core::BidirectionalControl, true);
}

QTEST_MAIN(ServerEdgeHitTests1)
#include "ServerEdgeHitTests1.moc"
