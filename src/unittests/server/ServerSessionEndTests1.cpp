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

const std::string kEnter = "CINN";
const std::string kLeave = "COUT";
const std::string kLocalMode = "UCTL";
const std::string kScreensaver = "CSEC";
const std::string kOptions = "DSOP";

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

//! B takes control of S, where the cursor is: S is driven and in suppress.
//! What B got is left unread.
void letBTakeControl(RealServerFixture &fixture)
{
  fixture.sendUpstream(Peer::B, kMsgUEdgeHit, int16_t(Direction::Top), int16_t(400), int16_t(0));
  fixture.discardMessages(Peer::B);
  QVERIFY(fixture.activeComputer() == kPrimaryName);
  QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
}

int countInput(const RealServerFixture &fixture, FakeInputType type)
{
  return static_cast<int>(
      std::count_if(fixture.primaryInput().begin(), fixture.primaryInput().end(), [type](const FakeInput &input) {
        return input.type == type;
      })
  );
}

//! S forwards control to A.  What A got is left unread.
void switchToA(RealServerFixture &fixture)
{
  fixture.movePrimaryCursor(kPrimaryWidth / 2, kPrimaryHeight / 2);
  fixture.movePrimaryCursor(kPrimaryWidth - 1, kPrimaryHeight / 2);
  fixture.discardMessages(Peer::A);
  QVERIFY(fixture.activeComputer() == std::string("A"));
}

//! The delay timers of the server: the proxies keep timers of their own.
int edgeTimers(const RealServerFixture &fixture, int baseline)
{
  return fixture.events().timerCount() - baseline;
}

} // namespace

class ServerSessionEndTests1 : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // Tests are run in order top to bottom
  void initTestCase();
  void t4_localInputOnServer_endsTheSessionAndReleasesWhatWasRelayed();
  void t4_localMotionOnServer_isDroppedAndSWorksAgain();
  void t6_hotkey_takesOverAndKeepsSInTheMatchingMode();
  void t7_screenSaver_endsTheSessionOfASecondary();
  void t7_screenSaver_withTheServerInControl_jumpsBackAsBefore();
  void t5_controllerRemoved_endsTheSession();
  void t5_cursorComputerRemoved_jumpsToTheServerAndEndsTheSession();
  void t5_controllerRemoved_clearsItsSlot();
  void c6_keepAlive_isPinnedOnlyWithTheFeatureOn();
  void cleanupTestCase();

private:
  // One of each per test program: the queue needs the arch layer, and the
  // proxies read the keyboard layouts through the app util.
  Arch m_arch;
  Log m_log;
  deskflow::test::FakeAppUtil m_appUtil;
};

void ServerSessionEndTests1::initTestCase()
{
  m_arch.init();
  Settings::setValue(Settings::Core::BidirectionalControl, true);
}

void ServerSessionEndTests1::cleanupTestCase()
{
  Settings::setValue(Settings::Core::BidirectionalControl);
}

void ServerSessionEndTests1::t4_localInputOnServer_endsTheSessionAndReleasesWhatWasRelayed()
{
  RealServerFixture fixture;
  Message message;

  // B controls S; the button B holds is down on S
  letBTakeControl(fixture);
  fixture.server().onMouseDown(kButtonLeft);
  uint32_t button = 0;
  QVERIFY(fixture.primary().isAnyMouseButtonDown(button));
  fixture.clearPrimaryInput();

  // someone touches the keyboard or mouse of S
  fixture.postLocalInputActivity();

  // the session is over before anything else: B is back in watch mode and
  // got nothing else, and S works its own input again
  QVERIFY(receivedOnly(fixture, Peer::B, kLocalMode, message));
  QCOMPARE(message.values, std::vector<int32_t>{kModeWatch});
  QVERIFY(!fixture.takeMessage(Peer::A, message));
  QVERIFY(fixture.primaryMode() == LocalMode::Watch);
  QCOMPARE(fixture.activeComputer(), kPrimaryName);

  // what the session left down is released
  QVERIFY(!fixture.primary().isAnyMouseButtonDown(button));
  QCOMPARE(countInput(fixture, FakeInputType::MouseUp), 1);
  QCOMPARE(countInput(fixture, FakeInputType::AllKeysUp), 1);
  QCOMPARE(countInput(fixture, FakeInputType::MouseDown), 0);

  // a second report changes nothing: there is no session to end
  fixture.postLocalInputActivity();
  QVERIFY(!fixture.takeMessage(Peer::B, message));
  QVERIFY(fixture.primaryMode() == LocalMode::Watch);
}

void ServerSessionEndTests1::t4_localMotionOnServer_isDroppedAndSWorksAgain()
{
  RealServerFixture fixture;
  Message message;

  // B controls S; the physical cursor of S moves
  letBTakeControl(fixture);
  fixture.movePrimaryCursor(kPrimaryWidth / 2, kPrimaryHeight / 2);

  // the move ended the session and was dropped: S is where B left it, in
  // the middle, and is not at its right edge
  QVERIFY(receivedOnly(fixture, Peer::B, kLocalMode, message));
  QVERIFY(fixture.primaryMode() == LocalMode::Watch);
  QCOMPARE(fixture.switchCount(), 0);

  // S works again: its next move to the edge forwards control
  fixture.movePrimaryCursor(kPrimaryWidth - 1, kPrimaryHeight / 2);
  QVERIFY(fixture.activeComputer() == std::string("A"));
  QVERIFY(fixture.primaryMode() == LocalMode::Relay);
  QVERIFY(!fixture.takeMessage(Peer::B, message));
}

void ServerSessionEndTests1::t6_hotkey_takesOverAndKeepsSInTheMatchingMode()
{
  Message message;
  {
    RealServerFixture fixture;

    // B controls S; the person at S switches to the computer on the right
    letBTakeControl(fixture);
    fixture.postSwitchInDirection(Direction::Right);

    QVERIFY(receivedOnly(fixture, Peer::B, kLocalMode, message));
    QCOMPARE(message.values, std::vector<int32_t>{kModeWatch});
    QVERIFY(contains(codesOf(fixture, Peer::A), kEnter));
    QCOMPARE(fixture.activeComputer(), std::string("A"));
    QVERIFY(fixture.primaryMode() == LocalMode::Relay);

    // S still controls: a hotkey moves the cursor as before and brings S
    // back to watch mode when the cursor returns
    fixture.discardMessages(Peer::A);
    fixture.postSwitchInDirection(Direction::Left);
    QCOMPARE(fixture.activeComputer(), kPrimaryName);
    QVERIFY(fixture.primaryMode() == LocalMode::Watch);
    QVERIFY(!fixture.takeMessage(Peer::B, message));
  }
  {
    // the hotkey keeps the cursor on S: lock, then unlock
    RealServerFixture fixture;
    letBTakeControl(fixture);
    fixture.postLockToComputer(true);

    QVERIFY(receivedOnly(fixture, Peer::B, kLocalMode, message));
    QCOMPARE(fixture.activeComputer(), kPrimaryName);
    QVERIFY(fixture.primaryMode() == LocalMode::Watch);

    fixture.postLockToComputer(false);
    QVERIFY(!fixture.takeMessage(Peer::B, message));
    QVERIFY(fixture.primaryMode() == LocalMode::Watch);
  }
  {
    // toggle to the next computer, which is A
    RealServerFixture fixture;
    letBTakeControl(fixture);
    fixture.postToggleComputer();

    QVERIFY(receivedOnly(fixture, Peer::B, kLocalMode, message));
    QCOMPARE(fixture.activeComputer(), std::string("A"));
    QVERIFY(fixture.primaryMode() == LocalMode::Relay);
  }
}

void ServerSessionEndTests1::t7_screenSaver_endsTheSessionOfASecondary()
{
  RealServerFixture fixture;
  Message message;

  // B controls S; the screen saver of S starts
  letBTakeControl(fixture);
  fixture.postScreensaver(true);

  // the session ends and every computer hears of the screen saver
  const std::vector<Message> messages = takeUntil(fixture, Peer::B, kScreensaver);
  QCOMPARE(messages.size(), 2u);
  QCOMPARE(messages.at(0).code, kLocalMode);
  QCOMPARE(messages.at(1).code, kScreensaver);
  QVERIFY(receivedOnly(fixture, Peer::A, kScreensaver, message));
  QVERIFY(fixture.primaryMode() == LocalMode::Watch);
  QCOMPARE(fixture.activeComputer(), kPrimaryName);

  // the end of the screen saver does not jump anywhere
  fixture.postScreensaver(false);
  QVERIFY(receivedOnly(fixture, Peer::A, kScreensaver, message));
  QVERIFY(receivedOnly(fixture, Peer::B, kScreensaver, message));
  QCOMPARE(fixture.activeComputer(), kPrimaryName);
  QCOMPARE(fixture.switchCount(), 0);
}

void ServerSessionEndTests1::t7_screenSaver_withTheServerInControl_jumpsBackAsBefore()
{
  RealServerFixture fixture;
  Message message;

  // S forwards control to A; the screen saver starts and ends
  switchToA(fixture);
  QVERIFY(fixture.primaryMode() == LocalMode::Relay);
  fixture.postScreensaver(true);
  QVERIFY(contains(codesOf(fixture, Peer::A), kLeave));
  QCOMPARE(fixture.activeComputer(), kPrimaryName);
  QVERIFY(fixture.primaryMode() == LocalMode::Watch);

  // as before, the cursor goes back to where it was
  fixture.postScreensaver(false);
  QVERIFY(contains(codesOf(fixture, Peer::A), kEnter));
  QCOMPARE(fixture.activeComputer(), std::string("A"));
  QVERIFY(fixture.primaryMode() == LocalMode::Relay);
}

void ServerSessionEndTests1::t5_controllerRemoved_endsTheSession()
{
  RealServerFixture fixture;
  Message message;

  // B controls S and disconnects: no message can reach it
  letBTakeControl(fixture);
  fixture.disconnectPeer(Peer::B);
  QVERIFY(!fixture.isConnected(Peer::B));
  QVERIFY(fixture.primaryMode() == LocalMode::Watch);
  QVERIFY(!fixture.takeMessage(Peer::A, message));

  // S works again
  fixture.movePrimaryCursor(kPrimaryWidth - 1, kPrimaryHeight / 2);
  QCOMPARE(fixture.activeComputer(), std::string("A"));
  QVERIFY(fixture.primaryMode() == LocalMode::Relay);
}

void ServerSessionEndTests1::t5_cursorComputerRemoved_jumpsToTheServerAndEndsTheSession()
{
  // S forwards control to A and A disconnects: the cursor jumps to S
  {
    RealServerFixture fixture;
    switchToA(fixture);
    fixture.disconnectPeer(Peer::A);
    QVERIFY(!fixture.isConnected(Peer::A));

    // the cursor is on S again, in watch mode, and S takes its own motion
    QVERIFY(fixture.primaryMode() == LocalMode::Watch);
    fixture.movePrimaryCursor(kPrimaryWidth / 2, kPrimaryHeight / 2);
    QVERIFY(fixture.primaryMode() == LocalMode::Watch);
  }
  // B controls the cursor on A and A disconnects: the cursor jumps to S and
  // the session ends
  {
    RealServerFixture fixture(RealServerFixture::Options(), Layout::Chain);
    Message message;
    fixture.sendUpstream(Peer::B, kMsgUEdgeHit, int16_t(Direction::Left), int16_t(0), int16_t(300));
    fixture.discardMessages(Peer::B);
    QCOMPARE(fixture.activeComputer(), std::string("A"));

    fixture.disconnectPeer(Peer::A);
    QVERIFY(receivedOnly(fixture, Peer::B, kLocalMode, message));
    QVERIFY(fixture.primaryMode() == LocalMode::Watch);

    // the cursor is on S: B's next hit skips the missing A and takes
    // control right there
    QVERIFY(fixture.primaryMode() == LocalMode::Watch);
    fixture.sendUpstream(Peer::B, kMsgUEdgeHit, int16_t(Direction::Left), int16_t(0), int16_t(300));
    QVERIFY(receivedOnly(fixture, Peer::B, kLocalMode, message));
    QCOMPARE(message.values, std::vector<int32_t>{kModeRelay});
    QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
    QCOMPARE(fixture.switchCount(), 1);
  }
}

void ServerSessionEndTests1::t5_controllerRemoved_clearsItsSlot()
{
  RealServerFixture::Options options;
  options.global.emplace(kOptionComputerSwitchDelay, 500);
  RealServerFixture fixture(options);
  Message message;
  const int timers = fixture.events().timerCount();

  // B's hit waits for its delay
  fixture.sendUpstream(Peer::B, kMsgUEdgeHit, int16_t(Direction::Top), int16_t(400), int16_t(0));
  QCOMPARE(edgeTimers(fixture, timers), 1);

  // B disconnects: its delay is gone, along with the timers of its proxy,
  // and nothing fires later
  fixture.disconnectPeer(Peer::B);
  QVERIFY(fixture.events().timerCount() < timers + 1);
  fixture.advanceTime(2.0);
  fixture.settle();
  QCOMPARE(fixture.switchCount(), 0);
  QVERIFY(!fixture.takeMessage(Peer::A, message));
  QVERIFY(fixture.primaryMode() == LocalMode::Off);
}

void ServerSessionEndTests1::c6_keepAlive_isPinnedOnlyWithTheFeatureOn()
{
  for (const bool on : {true, false}) {
    Settings::setValue(Settings::Core::BidirectionalControl, on);
    RealServerFixture fixture;
    Message message;

    fixture.resendOptions();

    // the options of each secondary carry the keep-alive rate of the client
    for (const Peer peer : {Peer::A, Peer::B}) {
      QVERIFY(takeCode(fixture, peer, kOptions, message));
      bool pinned = false;
      for (size_t i = 0; i + 1 < message.values.size(); i += 2) {
        pinned = pinned || (message.values.at(i) == kOptionHeartbeat && message.values.at(i + 1) == 2000);
      }
      QCOMPARE(pinned, on);
    }
  }
  Settings::setValue(Settings::Core::BidirectionalControl, true);
}

QTEST_MAIN(ServerSessionEndTests1)
#include "ServerSessionEndTests1.moc"
