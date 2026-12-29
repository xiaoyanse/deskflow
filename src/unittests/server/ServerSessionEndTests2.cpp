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

using deskflow::test::FakeInput;
using deskflow::test::FakeInputType;
using deskflow::test::kPrimaryName;
using deskflow::test::Layout;
using deskflow::test::Peer;
using deskflow::test::RealServerFixture;
using Message = RealServerFixture::ReceivedMessage;

const int32_t kPrimaryWidth = 1920;
const int32_t kPrimaryHeight = 1080;

const std::string kLocalMode = "UCTL";

// Wire values of the local mode message
constexpr int32_t kModeWatch = 0;
constexpr int32_t kModeRelay = 1;

// A key and its button, as a controller sends them
constexpr int32_t kKeyA = 97;
constexpr int32_t kKeyButton = 38;

//! Seconds the server waits for a client to close before it drops it.
constexpr double kCloseTimeout = 5.0;

class InjectionHoldPlatform : public deskflow::test::FakePlatformComputer
{
public:
  InjectionHoldPlatform() : FakePlatformComputer(nullptr)
  {
  }

  void holdInjectedKeys(bool hold) override
  {
    holding = hold;
  }

  bool holding = false;
};

//! A switch delay short enough to wait out on the real clock.
constexpr int kShortSwitchDelayMs = 40;

//! Takes messages of \p peer until one has the code \p code. Messages the
//! fixture cannot read are skipped.
bool findCode(RealServerFixture &fixture, Peer peer, const std::string &code, Message &message)
{
  while (fixture.hasUnread(peer)) {
    if (fixture.takeMessage(peer, message) && message.code == code) {
      return true;
    }
  }
  return false;
}

bool receivedOnly(RealServerFixture &fixture, Peer peer, const std::string &code, Message &message)
{
  return findCode(fixture, peer, code, message) && !fixture.hasUnread(peer);
}

//! The codes of every message \p peer got that the fixture can read. The
//! keep-alives of a proxy cannot be read and are dropped.
std::vector<std::string> codesOf(RealServerFixture &fixture, Peer peer)
{
  std::vector<std::string> codes;
  Message message;
  while (fixture.hasUnread(peer)) {
    if (fixture.takeMessage(peer, message)) {
      codes.push_back(message.code);
    }
  }
  return codes;
}

bool contains(const std::vector<std::string> &codes, const std::string &code)
{
  return std::find(codes.begin(), codes.end(), code) != codes.end();
}

int countInput(const RealServerFixture &fixture, FakeInputType type)
{
  return static_cast<int>(
      std::count_if(fixture.primaryInput().begin(), fixture.primaryInput().end(), [type](const FakeInput &input) {
        return input.type == type;
      })
  );
}

//! \p peer holds a key down on S.
void sendKeyDown(RealServerFixture &fixture, Peer peer)
{
  const std::string lang = "de";
  fixture.sendUpstream(peer, kMsgUKeyDown, int32_t(kKeyA), int32_t(0), int32_t(kKeyButton), &lang);
}

//! The cursor of \p peer enters its jump zone on \p direction at \p x, \p y.
void hitEdge(RealServerFixture &fixture, Peer peer, Direction direction, int16_t x, int16_t y)
{
  fixture.sendUpstream(peer, kMsgUEdgeHit, static_cast<int16_t>(direction), x, y);
}

//! The cursor of \p peer left its jump zone.
void leaveEdge(RealServerFixture &fixture, Peer peer)
{
  fixture.sendUpstream(peer, kMsgUEdgeHit, int16_t(Direction::NoDirection), int16_t(0), int16_t(0));
}

//! B takes control of S, where the cursor is: S is driven and in suppress.
//! What B got is left unread.
void letBTakeControl(RealServerFixture &fixture)
{
  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
  fixture.discardMessages(Peer::B);
  QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
}

//! B takes control of the cursor on A of Layout::Chain. What the computers
//! got is left unread.
void letBControlCursorOnA(RealServerFixture &fixture)
{
  hitEdge(fixture, Peer::B, Direction::Left, 0, 300);
  fixture.discardMessages(Peer::A);
  fixture.discardMessages(Peer::B);
  QVERIFY(fixture.primaryMode() == LocalMode::Watch);
}

//! S forwards control to A. What A got is left unread.
void switchToA(RealServerFixture &fixture)
{
  fixture.movePrimaryCursor(kPrimaryWidth / 2, kPrimaryHeight / 2);
  fixture.movePrimaryCursor(kPrimaryWidth - 1, kPrimaryHeight / 2);
  fixture.discardMessages(Peer::A);
  QVERIFY(fixture.primaryMode() == LocalMode::Relay);
}

//! S operates the cursor and can forward control to its remaining neighbour.
void verifySSwitchesAgain(RealServerFixture &fixture, Peer peer)
{
  const int switches = fixture.switchCount();
  QVERIFY(fixture.primaryMode() == LocalMode::Watch);
  fixture.movePrimaryCursor(kPrimaryWidth / 2, kPrimaryHeight / 2);
  if (peer == Peer::A) {
    fixture.movePrimaryCursor(kPrimaryWidth - 1, kPrimaryHeight / 2);
  } else {
    fixture.movePrimaryCursor(kPrimaryWidth / 2, kPrimaryHeight - 1);
  }
  QCOMPARE(fixture.switchCount(), switches + 1);
  QVERIFY(fixture.primaryMode() == LocalMode::Relay);
}

//! The delay timers of the server: the proxies keep timers of their own.
int edgeTimers(const RealServerFixture &fixture, int baseline)
{
  return fixture.events().timerCount() - baseline;
}

//! The pending hit of B, started with the short switch delay, fires: the
//! real clock moved on since, and the hit is still fresh.
void pendingHitOfB_takesControl(RealServerFixture &fixture, int timers)
{
  Message message;

  Arch::sleep(0.08);
  fixture.advanceTime(0.1);
  fixture.settle();
  QVERIFY(receivedOnly(fixture, Peer::B, kLocalMode, message));
  QCOMPARE(message.values, std::vector<int32_t>{kModeRelay});
  QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
  QCOMPARE(edgeTimers(fixture, timers), 0);
}

//! B's hit waits for the short switch delay.
void hitOfB_waitsForTheDelay(RealServerFixture &fixture, int timers)
{
  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
  QVERIFY(!fixture.hasUnread(Peer::B));
  QCOMPARE(edgeTimers(fixture, timers), 1);
  QVERIFY(fixture.primaryMode() == LocalMode::Off);
}

} // namespace

class ServerSessionEndTests2 : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // Tests are run in order top to bottom
  void initTestCase();
  void t5_closeTimeout_theSessionIsOverWhenTheServerDropsTheClient();
  void t5_layoutChange_controllerRemoved_cursorOnTheServer();
  void t5_layoutChange_cursorComputerRemoved_jumpsToTheServer();
  void t5_layoutChange_cursorComputerRemoved_underAController();
  void t5_layoutChange_controllerRemoved_cursorOnASecondary();
  void t5_totalDisconnect_endsTheSession();
  void t5_reconnect_startsWithAnEmptySlot();
  void t5_reconnect_beforeTheOldClientIsDropped_keepsTheNewClientsTap();
  void cleanupTestCase();

private:
  // One of each per test program: the queue needs the arch layer, and the
  // proxies read the keyboard layouts through the app util.
  Arch m_arch;
  Log m_log;
  deskflow::test::FakeAppUtil m_appUtil;
};

void ServerSessionEndTests2::initTestCase()
{
  m_arch.init();
  Settings::setValue(Settings::Core::BidirectionalControl, true);
}

void ServerSessionEndTests2::cleanupTestCase()
{
  Settings::setValue(Settings::Core::BidirectionalControl);
}

void ServerSessionEndTests2::t5_closeTimeout_theSessionIsOverWhenTheServerDropsTheClient()
{
  RealServerFixture::Options options;
  auto *platform = new InjectionHoldPlatform;
  options.primaryPlatform = platform;
  RealServerFixture fixture(options);
  Message message;

  // B drives S with a key down when the layout loses B
  letBTakeControl(fixture);
  QVERIFY(platform->holding);
  sendKeyDown(fixture, Peer::B);
  QVERIFY(platform->isKeyDown(kKeyButton));
  fixture.clearPrimaryInput();
  fixture.discardMessages(Peer::A);
  fixture.discardMessages(Peer::B);

  fixture.dropPeerFromLayout(Peer::B);

  // the session ended: S takes its own input again and the key B held is up.
  // B is a client the server is closing: it is told to close and nothing else
  QVERIFY(findCode(fixture, Peer::B, kMsgCClose, message));
  QVERIFY(!contains(codesOf(fixture, Peer::B), kLocalMode));
  QVERIFY(!contains(codesOf(fixture, Peer::A), kLocalMode));
  QVERIFY(fixture.primaryMode() == LocalMode::Watch);
  QCOMPARE(countInput(fixture, FakeInputType::AllKeysUp), 1);

  // B has not closed its end: the server still waits for it
  QVERIFY(fixture.isConnected(Peer::B));
  const int timers = fixture.events().timerCount();
  QVERIFY(timers > 0);

  // the close timeout drops what is left of B, and nothing else changes
  fixture.advanceTime(kCloseTimeout);
  fixture.settle();
  QVERIFY(!fixture.isConnected(Peer::B));
  QVERIFY(fixture.events().timerCount() < timers);
  QVERIFY(fixture.primaryMode() == LocalMode::Watch);
  QVERIFY(!platform->holding);
  QVERIFY(!platform->isKeyDown(kKeyButton));
  QVERIFY(!contains(codesOf(fixture, Peer::A), kLocalMode));

  QCOMPARE(countInput(fixture, FakeInputType::AllKeysUp), 1);
  QCOMPARE(fixture.switchCount(), 0);
}

void ServerSessionEndTests2::t5_layoutChange_controllerRemoved_cursorOnTheServer()
{
  RealServerFixture fixture;
  Message message;

  // B controls S and the layout loses B
  letBTakeControl(fixture);
  sendKeyDown(fixture, Peer::B);
  fixture.clearPrimaryInput();
  fixture.discardMessages(Peer::A);
  fixture.discardMessages(Peer::B);

  fixture.dropPeerFromLayout(Peer::B);

  QVERIFY(findCode(fixture, Peer::B, kMsgCClose, message));
  QVERIFY(!contains(codesOf(fixture, Peer::B), kLocalMode));
  QVERIFY(!contains(codesOf(fixture, Peer::A), kLocalMode));
  QVERIFY(fixture.primaryMode() == LocalMode::Watch);
  QCOMPARE(countInput(fixture, FakeInputType::AllKeysUp), 1);

  // what B sends from here on reaches nothing
  fixture.clearPrimaryInput();
  sendKeyDown(fixture, Peer::B);
  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
  QVERIFY(fixture.primaryInput().empty());
  QCOMPARE(fixture.switchCount(), 0);

  // S works again: its bottom edge has no neighbour now
  const int timers = fixture.events().timerCount();
  fixture.movePrimaryCursor(kPrimaryWidth / 2, kPrimaryHeight - 1);
  QCOMPARE(fixture.switchCount(), 0);
  QCOMPARE(edgeTimers(fixture, timers), 0);
  QVERIFY(fixture.primaryMode() == LocalMode::Watch);

  verifySSwitchesAgain(fixture, Peer::A);

  // and a new session on S ends as before
  hitEdge(fixture, Peer::A, Direction::Left, 0, 384);
  fixture.discardMessages(Peer::A);
  QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
  fixture.movePrimaryCursor(kPrimaryWidth / 2, kPrimaryHeight / 2);
  QVERIFY(fixture.primaryMode() == LocalMode::Watch);
  QVERIFY(receivedOnly(fixture, Peer::A, kLocalMode, message));
  QCOMPARE(message.values, std::vector<int32_t>{kModeWatch});
}

void ServerSessionEndTests2::t5_layoutChange_cursorComputerRemoved_jumpsToTheServer()
{
  RealServerFixture fixture;
  Message message;

  // S forwards control to A and the layout loses A: the cursor jumps to S
  switchToA(fixture);
  fixture.discardMessages(Peer::B);

  fixture.dropPeerFromLayout(Peer::A);

  // forward control has no session to tell: A is only closed
  QVERIFY(receivedOnly(fixture, Peer::A, kMsgCClose, message));
  QVERIFY(!contains(codesOf(fixture, Peer::B), kLocalMode));
  QVERIFY(fixture.primaryMode() == LocalMode::Watch);

  // S operates the cursor: its right edge has no neighbour any more, and the
  // bottom edge leads to B, which proves the cursor is on S
  const int switches = fixture.switchCount();
  const int timers = fixture.events().timerCount();
  fixture.movePrimaryCursor(kPrimaryWidth / 2, kPrimaryHeight / 2);
  fixture.movePrimaryCursor(kPrimaryWidth - 1, kPrimaryHeight / 2);
  QCOMPARE(fixture.switchCount(), switches);
  QCOMPARE(edgeTimers(fixture, timers), 0);
  QVERIFY(!contains(codesOf(fixture, Peer::A), kLocalMode));
  verifySSwitchesAgain(fixture, Peer::B);
}

void ServerSessionEndTests2::t5_layoutChange_cursorComputerRemoved_underAController()
{
  RealServerFixture fixture(RealServerFixture::Options(), Layout::Chain);
  Message message;

  // B controls the cursor on A and the layout loses A
  letBControlCursorOnA(fixture);

  fixture.dropPeerFromLayout(Peer::A);

  // the session ends with the jump back to S: B is told to watch, A is closed
  QVERIFY(findCode(fixture, Peer::B, kLocalMode, message));
  QCOMPARE(message.values, std::vector<int32_t>{kModeWatch});
  QVERIFY(!contains(codesOf(fixture, Peer::B), kLocalMode));
  QVERIFY(findCode(fixture, Peer::A, kMsgCClose, message));
  fixture.advanceTime(kCloseTimeout);
  fixture.settle();
  QVERIFY(!fixture.isConnected(Peer::A));
  QVERIFY(fixture.isConnected(Peer::B));
  QVERIFY(fixture.primaryMode() == LocalMode::Watch);
  fixture.discardMessages(Peer::B);

  QVERIFY(!contains(codesOf(fixture, Peer::B), kLocalMode));
}

void ServerSessionEndTests2::t5_layoutChange_controllerRemoved_cursorOnASecondary()
{
  RealServerFixture fixture(RealServerFixture::Options(), Layout::Chain);
  Message message;

  // B controls the cursor on A and the layout loses B
  letBControlCursorOnA(fixture);

  fixture.dropPeerFromLayout(Peer::B);

  // B's stream is closing, so it gets no message. The controller is gone
  // with the cursor on a secondary: the cursor jumps to S, which operates it
  QVERIFY(findCode(fixture, Peer::B, kMsgCClose, message));
  QVERIFY(!contains(codesOf(fixture, Peer::B), kLocalMode));
  QVERIFY(!contains(codesOf(fixture, Peer::A), kLocalMode));
  QVERIFY(fixture.primaryMode() == LocalMode::Watch);

  // S works again: its own edge forwards control to A
  const int switches = fixture.switchCount();
  fixture.discardMessages(Peer::A);
  fixture.movePrimaryCursor(kPrimaryWidth / 2, kPrimaryHeight / 2);
  fixture.movePrimaryCursor(kPrimaryWidth - 1, kPrimaryHeight / 2);
  QCOMPARE(fixture.switchCount(), switches + 1);
  QVERIFY(fixture.primaryMode() == LocalMode::Relay);
}

void ServerSessionEndTests2::t5_totalDisconnect_endsTheSession()
{
  Message message;
  // the server closes its clients while B controls S
  {
    RealServerFixture fixture;

    letBTakeControl(fixture);
    fixture.discardMessages(Peer::A);
    fixture.discardMessages(Peer::B);

    fixture.server().disconnect();

    QVERIFY(findCode(fixture, Peer::B, kMsgCClose, message));
    QVERIFY(!contains(codesOf(fixture, Peer::B), kLocalMode));
    QVERIFY(findCode(fixture, Peer::A, kMsgCClose, message));
    QVERIFY(!contains(codesOf(fixture, Peer::A), kLocalMode));
    QVERIFY(fixture.primaryMode() == LocalMode::Watch);
    QCOMPARE(countInput(fixture, FakeInputType::AllKeysUp), 1);
  }
  // ... and while S forwards control to A
  {
    RealServerFixture fixture;

    switchToA(fixture);

    fixture.server().disconnect();

    QVERIFY(findCode(fixture, Peer::A, kMsgCClose, message));
    QVERIFY(findCode(fixture, Peer::B, kMsgCClose, message));
    QVERIFY(!contains(codesOf(fixture, Peer::B), kLocalMode));
    QVERIFY(fixture.primaryMode() == LocalMode::Watch);

    // no computer is left to switch to
    const int switches = fixture.switchCount();
    const int timers = fixture.events().timerCount();
    fixture.movePrimaryCursor(kPrimaryWidth / 2, kPrimaryHeight / 2);
    fixture.movePrimaryCursor(kPrimaryWidth - 1, kPrimaryHeight / 2);
    QCOMPARE(fixture.switchCount(), switches);
    QCOMPARE(edgeTimers(fixture, timers), 0);
  }
}

void ServerSessionEndTests2::t5_reconnect_startsWithAnEmptySlot()
{
  Message message;
  // with the short switch delay and the double tap on
  {
    RealServerFixture::Options options;
    options.global.emplace(kOptionComputerSwitchDelay, kShortSwitchDelayMs);
    options.global.emplace(kOptionComputerSwitchTwoTap, 10000);
    RealServerFixture fixture(options);

    // B's hit waits for its delay, then B leaves the edge: the next hit would
    // be the second tap and switch at once. B disconnects instead.
    hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
    leaveEdge(fixture, Peer::B);
    fixture.disconnectPeer(Peer::B);

    // the same B connects again. Nothing of the old delay fires.
    fixture.reconnectPeer(Peer::B);
    fixture.advanceTime(2.0);
    fixture.settle();
    QCOMPARE(fixture.switchCount(), 0);
    QVERIFY(!fixture.hasUnread(Peer::B));

    // its first hit is a first hit: it waits the delay out
    const int timers = fixture.events().timerCount();
    hitOfB_waitsForTheDelay(fixture, timers);
    pendingHitOfB_takesControl(fixture, timers);
  }
  // with the double tap alone: a second tap switches at once
  {
    RealServerFixture::Options options;
    options.global.emplace(kOptionComputerSwitchTwoTap, 10000);
    RealServerFixture fixture(options);

    hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
    leaveEdge(fixture, Peer::B);
    QVERIFY(!fixture.hasUnread(Peer::B));
    fixture.disconnectPeer(Peer::B);

    fixture.reconnectPeer(Peer::B);
    hitEdge(fixture, Peer::B, Direction::Top, 400, 0);

    // the old arming did not come back with the name: a first tap only
    QVERIFY(!fixture.hasUnread(Peer::B));
    QVERIFY(fixture.primaryMode() == LocalMode::Off);
    QCOMPARE(fixture.switchCount(), 0);

    // a second tap of the new client still switches
    leaveEdge(fixture, Peer::B);
    hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
    QVERIFY(receivedOnly(fixture, Peer::B, kLocalMode, message));
    QCOMPARE(message.values, std::vector<int32_t>{kModeRelay});
    QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
  }
}

void ServerSessionEndTests2::t5_reconnect_beforeTheOldClientIsDropped_keepsTheNewClientsTap()
{
  RealServerFixture::Options options;
  options.global.emplace(kOptionComputerSwitchTwoTap, 10000);
  RealServerFixture fixture(options);
  Message message;

  fixture.dropPeerFromLayout(Peer::B);
  fixture.restoreLayout();
  QVERIFY(fixture.isConnected(Peer::B));
  fixture.reconnectPeer(Peer::B);

  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
  leaveEdge(fixture, Peer::B);
  QVERIFY(!fixture.hasUnread(Peer::B));

  // The old connection's close timeout must not clear the new one's tap.
  fixture.advanceTime(kCloseTimeout);
  fixture.settle();
  QVERIFY(fixture.isConnected(Peer::B));
  fixture.discardMessages(Peer::B);
  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
  QVERIFY(findCode(fixture, Peer::B, kLocalMode, message));
  QCOMPARE(message.values, std::vector<int32_t>{kModeRelay});
  QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
}

QTEST_MAIN(ServerSessionEndTests2)
#include "ServerSessionEndTests2.moc"
