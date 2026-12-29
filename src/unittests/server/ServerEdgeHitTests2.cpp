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
#include <vector>

namespace {

using deskflow::test::kPrimaryName;
using deskflow::test::Peer;
using deskflow::test::RealServerFixture;
using Message = RealServerFixture::ReceivedMessage;

const int32_t kPrimaryWidth = 1920;
const int32_t kPrimaryHeight = 1080;
const int32_t kPeerAWidth = 1024;

const std::string kLeave = "COUT";
const std::string kLocalMode = "UCTL";
const std::string kPeerBName = "B";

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

//! Waits out the switch delay of \p delayMs so the pending edge wait fires,
//! inside the 250 ms freshness window of a single hit.
void waitOutDelay(RealServerFixture &fixture, double delayMs)
{
  Arch::sleep(delayMs / 1000.0 + 0.05);
  fixture.advanceTime(delayMs / 1000.0 + 0.2);
  fixture.settle();
}

} // namespace

class ServerEdgeHitTests2 : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // Tests are run in order top to bottom
  void initTestCase();
  void noNeighbourHit_leavesAnotherSlotIntact();
  void unconnectedNeighbourHit_leavesAnotherSlotIntact();
  void cornerLockedHit_leavesAnotherSlotIntact();
  void hitWhileAnotherControls_takesOverTheSession();
  void edgeLeft_cancelsDelayArmsSecondTap_andChangesNothingElse();
  void controllerHits_areIgnoredCompletely();
  void staleHit_doesNotSwitchWhenDelayExpires();
  void invalidFields_areDroppedAndLeaveAnotherSlotIntact();
  void cleanupTestCase();

private:
  // One of each per test program: the queue needs the arch layer, and the
  // proxies read the keyboard layouts through the app util.
  Arch m_arch;
  Log m_log;
  deskflow::test::FakeAppUtil m_appUtil;
};

void ServerEdgeHitTests2::initTestCase()
{
  m_arch.init();
  Settings::setValue(Settings::Core::BidirectionalControl, true);
}

void ServerEdgeHitTests2::cleanupTestCase()
{
  Settings::setValue(Settings::Core::BidirectionalControl);
}

void ServerEdgeHitTests2::noNeighbourHit_leavesAnotherSlotIntact()
{
  RealServerFixture::Options options;
  options.global.emplace(kOptionComputerSwitchDelay, 100);
  RealServerFixture fixture(options);
  Message message;
  const int timers = fixture.events().timerCount();

  // B waits for its switch delay on the edge facing S
  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
  QCOMPARE(edgeTimers(fixture, timers), 1);

  // A pushes into its right edge, where nothing is linked: A's hit must not
  // touch the slot of B, and must start nothing of its own
  hitEdge(fixture, Peer::A, Direction::Right, kPeerAWidth - 1, 384);
  QVERIFY(!fixture.takeMessage(Peer::A, message));
  QVERIFY(!fixture.takeMessage(Peer::B, message));
  QCOMPARE(edgeTimers(fixture, timers), 1);
  QCOMPARE(fixture.switchCount(), 0);
  QVERIFY(fixture.primaryMode() == LocalMode::Off);

  // the slot of B is intact: its delay still switches it
  waitOutDelay(fixture, 100);
  QVERIFY(receivedOnly(fixture, Peer::B, kLocalMode, message));
  QCOMPARE(message.values, std::vector<int32_t>{kModeRelay});
  QVERIFY(!fixture.takeMessage(Peer::A, message));
  QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
  QCOMPARE(fixture.switchCount(), 0);
  QCOMPARE(fixture.activeComputer(), kPrimaryName);
  QCOMPARE(edgeTimers(fixture, timers), 0);
  QCOMPARE(fixture.pendingUpstream(Peer::A), 0u);
}

void ServerEdgeHitTests2::unconnectedNeighbourHit_leavesAnotherSlotIntact()
{
  RealServerFixture::Options options;
  options.global.emplace(kOptionComputerSwitchDelay, 100);
  RealServerFixture fixture(options);
  Message message;

  // B is in the layout but not connected any more; the baseline for the
  // server's delay timers is taken after the disconnect released the proxy
  // timers of B
  fixture.disconnectPeer(Peer::B);
  QVERIFY(!fixture.isConnected(Peer::B));
  const int timers = fixture.events().timerCount();

  // the cursor moves to A; with a switch delay the forward control waits for
  // its timer, so the switch happens only after the time is moved forward
  fixture.movePrimaryCursor(kPrimaryWidth / 2, kPrimaryHeight / 2);
  fixture.movePrimaryCursor(kPrimaryWidth - 1, kPrimaryHeight / 2);
  fixture.advanceTime(0.3);
  fixture.settle();
  QCOMPARE(fixture.switchCount(), 1);
  fixture.discardMessages(Peer::A);
  hitEdge(fixture, Peer::A, Direction::Left, 0, 384);
  QCOMPARE(edgeTimers(fixture, timers), 1);

  // S pushes into its bottom edge, which links to B, but B is not connected:
  // nothing changes, not even the pending slot of A
  fixture.movePrimaryCursor(kPrimaryWidth / 2, kPrimaryHeight - 1);
  QVERIFY(!fixture.takeMessage(Peer::A, message));
  QCOMPARE(edgeTimers(fixture, timers), 1);
  QCOMPARE(fixture.switchCount(), 1);
  QCOMPARE(fixture.activeComputer(), std::string("A"));

  // the slot of A is intact: its delay still takes control; A starts
  // relaying and then leaves the computer the cursor was on
  waitOutDelay(fixture, 100);
  QVERIFY(takeCode(fixture, Peer::A, kLocalMode, message));
  QCOMPARE(message.values, std::vector<int32_t>{kModeRelay});
  QVERIFY(receivedOnly(fixture, Peer::A, kLeave, message));
  QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
  QCOMPARE(fixture.switchCount(), 2);
  QCOMPARE(fixture.activeComputer(), kPrimaryName);
  QCOMPARE(edgeTimers(fixture, timers), 0);
}

void ServerEdgeHitTests2::cornerLockedHit_leavesAnotherSlotIntact()
{
  RealServerFixture::Options options;
  options.global.emplace(kOptionComputerSwitchDelay, 100);
  const RealServerFixture::ScreenOptions bOptions = {
      {kOptionComputerSwitchCorners, s_topLeftCornerMask}, {kOptionComputerSwitchCornerSize, 200}
  };
  options.computers.emplace(kPeerBName, bOptions);
  RealServerFixture fixture(options);
  Message message;
  const int timers = fixture.events().timerCount();

  // B waits for its switch delay away from the locked corner
  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
  QCOMPARE(edgeTimers(fixture, timers), 1);

  // B pushes into the locked top-left corner of its own shape: the hit is
  // refused and the pending slot of B keeps running
  hitEdge(fixture, Peer::B, Direction::Top, 10, 0);
  QVERIFY(!fixture.takeMessage(Peer::A, message));
  QVERIFY(!fixture.takeMessage(Peer::B, message));
  QCOMPARE(edgeTimers(fixture, timers), 1);
  QCOMPARE(fixture.switchCount(), 0);
  QVERIFY(fixture.primaryMode() == LocalMode::Off);

  // the pending hit of B still switches when the delay is over
  waitOutDelay(fixture, 100);
  QVERIFY(receivedOnly(fixture, Peer::B, kLocalMode, message));
  QCOMPARE(message.values, std::vector<int32_t>{kModeRelay});
  QVERIFY(!fixture.takeMessage(Peer::A, message));
  QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
  QCOMPARE(fixture.switchCount(), 0);
  QCOMPARE(fixture.activeComputer(), kPrimaryName);
  QCOMPARE(edgeTimers(fixture, timers), 0);
}

void ServerEdgeHitTests2::hitWhileAnotherControls_takesOverTheSession()
{
  RealServerFixture fixture;
  Message message;

  // S forwards control to A
  switchToA(fixture);
  QCOMPARE(fixture.switchCount(), 1);
  fixture.discardMessages(Peer::A);
  fixture.discardMessages(Peer::B);

  // B pushes into its edge facing S: the session of S ends, A is released
  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);

  // B starts relaying; the cursor was not on B, so B gets the mode only
  QVERIFY(receivedOnly(fixture, Peer::B, kLocalMode, message));
  QCOMPARE(message.values, std::vector<int32_t>{kModeRelay});
  // A loses the cursor: its computer is left and it gets nothing else, the
  // old controller was S itself and is told nothing
  QVERIFY(receivedOnly(fixture, Peer::A, kLeave, message));

  // the cursor moved to S through the bottom edge, S is suppressed
  int32_t x = -1;
  int32_t y = -1;
  fixture.primary().getCursorPos(x, y);
  QCOMPARE(y, kPrimaryHeight - 2);
  QVERIFY(x >= 0 && x < kPrimaryWidth);
  QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
  QCOMPARE(fixture.activeComputer(), kPrimaryName);
  QCOMPARE(fixture.switchCount(), 2);

  // the slot of A is untouched: it takes over from B on its own edge again;
  // B returns to watch and A starts relaying
  hitEdge(fixture, Peer::A, Direction::Left, 0, 384);
  QVERIFY(takeCode(fixture, Peer::B, kLocalMode, message));
  QCOMPARE(message.values, std::vector<int32_t>{kModeWatch});
  QVERIFY(!fixture.takeMessage(Peer::B, message));
  QVERIFY(takeCode(fixture, Peer::A, kLocalMode, message));
  QCOMPARE(message.values, std::vector<int32_t>{kModeRelay});
  QVERIFY(!fixture.takeMessage(Peer::A, message));
  QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
  QCOMPARE(fixture.activeComputer(), kPrimaryName);
  QCOMPARE(fixture.switchCount(), 2);
}

void ServerEdgeHitTests2::edgeLeft_cancelsDelayArmsSecondTap_andChangesNothingElse()
{
  RealServerFixture::Options options;
  options.global.emplace(kOptionComputerSwitchDelay, 500);
  options.global.emplace(kOptionComputerSwitchTwoTap, 400);
  RealServerFixture fixture(options);
  Message message;
  const int timers = fixture.events().timerCount();

  // the hit of B only starts the delay
  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
  QCOMPARE(edgeTimers(fixture, timers), 1);
  QVERIFY(!fixture.takeMessage(Peer::B, message));
  QVERIFY(fixture.primaryMode() == LocalMode::Off);

  // B left the zone: the delay is cancelled, the arming stays, nothing else
  // happens
  leaveEdge(fixture, Peer::B);
  QCOMPARE(edgeTimers(fixture, timers), 0);
  QVERIFY(!fixture.takeMessage(Peer::A, message));
  QVERIFY(!fixture.takeMessage(Peer::B, message));
  QVERIFY(fixture.primaryMode() == LocalMode::Off);
  QCOMPARE(fixture.switchCount(), 0);

  // the next hit is the second tap: it switches at once, despite the delay
  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
  QVERIFY(receivedOnly(fixture, Peer::B, kLocalMode, message));
  QCOMPARE(message.values, std::vector<int32_t>{kModeRelay});
  QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
  QCOMPARE(fixture.switchCount(), 0);
  QCOMPARE(fixture.activeComputer(), kPrimaryName);
  QCOMPARE(edgeTimers(fixture, timers), 0);

  // a leave of a computer with no pending state starts nothing
  leaveEdge(fixture, Peer::A);
  QCOMPARE(edgeTimers(fixture, timers), 0);
  QVERIFY(!fixture.takeMessage(Peer::A, message));
  QVERIFY(!fixture.takeMessage(Peer::B, message));
  QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
}

void ServerEdgeHitTests2::controllerHits_areIgnoredCompletely()
{
  RealServerFixture fixture;
  Message message;

  // B takes control of S, where the cursor is
  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
  QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
  fixture.discardMessages(Peer::B);
  const int timers = fixture.events().timerCount();

  // every further hit of the controller is ignored: the same side, another
  // side, an invalid side, an invalid point and a stale leave do nothing
  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
  hitEdge(fixture, Peer::B, Direction::Left, 0, 300);
  fixture.sendUpstream(Peer::B, kMsgUEdgeHit, int16_t(9), int16_t(400), int16_t(0));
  hitEdge(fixture, Peer::B, Direction::Top, 4000, 0);
  leaveEdge(fixture, Peer::B);

  QVERIFY(!fixture.takeMessage(Peer::A, message));
  QVERIFY(!fixture.takeMessage(Peer::B, message));
  QCOMPARE(edgeTimers(fixture, timers), 0);
  QCOMPARE(fixture.switchCount(), 0);
  QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
  QCOMPARE(fixture.activeComputer(), kPrimaryName);
  QCOMPARE(fixture.pendingUpstream(Peer::B), 0u);
  QVERIFY(fixture.isConnected(Peer::B));
}

void ServerEdgeHitTests2::staleHit_doesNotSwitchWhenDelayExpires()
{
  // longer than the 250 ms freshness window of a single hit
  RealServerFixture::Options options;
  options.global.emplace(kOptionComputerSwitchDelay, 500);
  RealServerFixture fixture(options);
  Message message;
  const int timers = fixture.events().timerCount();

  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
  QCOMPARE(edgeTimers(fixture, timers), 1);
  QVERIFY(!fixture.takeMessage(Peer::B, message));
  QVERIFY(fixture.primaryMode() == LocalMode::Off);

  // the delay is over, but the hit is no longer fresh: nothing switches and
  // the slot holds no wait afterwards
  Arch::sleep(0.55);
  fixture.advanceTime(0.7);
  fixture.settle();
  QVERIFY(!fixture.takeMessage(Peer::A, message));
  QVERIFY(!fixture.takeMessage(Peer::B, message));
  QCOMPARE(edgeTimers(fixture, timers), 0);
  QCOMPARE(fixture.switchCount(), 0);
  QVERIFY(fixture.primaryMode() == LocalMode::Off);
  QCOMPARE(fixture.activeComputer(), kPrimaryName);

  // a fresh hit switches: the refusal came from the stale hit, not from the
  // delay itself
  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
  waitOutDelay(fixture, 500);
  QVERIFY(receivedOnly(fixture, Peer::B, kLocalMode, message));
  QCOMPARE(message.values, std::vector<int32_t>{kModeRelay});
  QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
  QCOMPARE(edgeTimers(fixture, timers), 0);
}

void ServerEdgeHitTests2::invalidFields_areDroppedAndLeaveAnotherSlotIntact()
{
  RealServerFixture::Options options;
  options.global.emplace(kOptionComputerSwitchDelay, 100);
  RealServerFixture fixture(options);
  Message message;
  const int timers = fixture.events().timerCount();

  // A waits for its switch delay on the edge facing S
  hitEdge(fixture, Peer::A, Direction::Left, 0, 384);
  QCOMPARE(edgeTimers(fixture, timers), 1);

  // sides that do not exist and points outside the shape grown by the jump
  // zone are dropped, also when they come from the waiting computer itself
  fixture.sendUpstream(Peer::B, kMsgUEdgeHit, int16_t(9), int16_t(400), int16_t(0));
  fixture.sendUpstream(Peer::B, kMsgUEdgeHit, int16_t(-1), int16_t(400), int16_t(0));
  hitEdge(fixture, Peer::B, Direction::Top, 4000, 0);
  hitEdge(fixture, Peer::B, Direction::Top, -2, 300);
  hitEdge(fixture, Peer::B, Direction::Top, 400, 700);
  hitEdge(fixture, Peer::A, Direction::Left, 0, 5000);

  QVERIFY(!fixture.takeMessage(Peer::A, message));
  QVERIFY(!fixture.takeMessage(Peer::B, message));
  QCOMPARE(edgeTimers(fixture, timers), 1);
  QCOMPARE(fixture.switchCount(), 0);
  QVERIFY(fixture.primaryMode() == LocalMode::Off);
  QCOMPARE(fixture.pendingUpstream(Peer::A), 0u);
  QCOMPARE(fixture.pendingUpstream(Peer::B), 0u);
  QVERIFY(fixture.isConnected(Peer::A));
  QVERIFY(fixture.isConnected(Peer::B));

  // the pending slot of A is untouched and still switches
  waitOutDelay(fixture, 100);
  QVERIFY(receivedOnly(fixture, Peer::A, kLocalMode, message));
  QCOMPARE(message.values, std::vector<int32_t>{kModeRelay});
  QVERIFY(!fixture.takeMessage(Peer::B, message));
  QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
  QCOMPARE(edgeTimers(fixture, timers), 0);
}

QTEST_MAIN(ServerEdgeHitTests2)
#include "ServerEdgeHitTests2.moc"
