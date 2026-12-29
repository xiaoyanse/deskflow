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
#include "deskflow/ProtocolTypes.h"
#include "server/Server.h"

#include <QTest>

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace {

using deskflow::test::FakeInput;
using deskflow::test::FakeInputType;
using deskflow::test::FakePlatformComputer;
using deskflow::test::kPrimaryName;
using deskflow::test::Peer;
using deskflow::test::RealServerFixture;
using Message = RealServerFixture::ReceivedMessage;

const int32_t kPrimaryWidth = 1920;
const int32_t kPrimaryHeight = 1080;

const std::string kEnter = "CINN";
const std::string kLeave = "COUT";
const std::string kLocalMode = "UCTL";
const std::string kDownMessage = "DKDL";

// Wire values of the local mode message
constexpr int32_t kModeWatch = 0;

// A letter key and its server key button
constexpr int32_t kKeyA = 97;
constexpr int32_t kKeyButton = 38;

//! Fake platform that also records the language of key input.
class LangPlatform : public FakePlatformComputer
{
public:
  using FakePlatformComputer::FakePlatformComputer;

  void fakeKeyDown(KeyID id, KeyModifierMask mask, KeyButton button, const std::string &lang) override
  {
    m_languages.push_back(lang);
    FakePlatformComputer::fakeKeyDown(id, mask, button, lang);
  }

  bool fakeKeyRepeat(KeyID id, KeyModifierMask mask, int32_t count, KeyButton button, const std::string &lang) override
  {
    m_languages.push_back(lang);
    return FakePlatformComputer::fakeKeyRepeat(id, mask, count, button, lang);
  }

  std::vector<std::string> m_languages;
};

int countInput(const RealServerFixture &fixture, FakeInputType type, int32_t mouseButton = 0)
{
  const auto &inputs = fixture.primaryInput();
  return static_cast<int>(std::count_if(inputs.begin(), inputs.end(), [type, mouseButton](const FakeInput &input) {
    return input.type == type && (type != FakeInputType::MouseUp || input.mouseButton == mouseButton);
  }));
}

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

//! The cursor of \p peer enters its jump zone on \p direction at \p x, \p y.
void hitEdge(RealServerFixture &fixture, Peer peer, Direction direction, int16_t x, int16_t y)
{
  fixture.sendUpstream(peer, kMsgUEdgeHit, static_cast<int16_t>(direction), x, y);
}

//! B takes control where the cursor is, on S: S is driven and in suppress.
//! What B got is left unread.
void letBTakeControl(RealServerFixture &fixture)
{
  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
  fixture.discardMessages(Peer::B);
  QVERIFY(fixture.activeComputer() == kPrimaryName);
  QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
}

struct Cursor
{
  int32_t x = 0;
  int32_t y = 0;
};

Cursor cursorOf(const RealServerFixture &fixture)
{
  Cursor cursor;
  fixture.primary().getCursorPos(cursor.x, cursor.y);
  return cursor;
}

void sendKeyDown(RealServerFixture &fixture, Peer peer, const std::string &lang)
{
  fixture.sendUpstream(peer, kMsgUKeyDown, int32_t(kKeyA), int32_t(0), int32_t(kKeyButton), &lang);
}

void sendKeyRepeat(RealServerFixture &fixture, Peer peer, const std::string &lang)
{
  fixture.sendUpstream(peer, kMsgUKeyRepeat, int32_t(kKeyA), int32_t(0), int32_t(3), int32_t(kKeyButton), &lang);
}

//! Every upstream message but the edge hit, from \p peer.
void sendEveryInput(RealServerFixture &fixture, Peer peer)
{
  const std::string lang = "de";
  fixture.sendUpstream(peer, kMsgUKeyDown, int32_t(kKeyA), int32_t(0), int32_t(kKeyButton), &lang);
  fixture.sendUpstream(peer, kMsgUKeyUp, int32_t(kKeyA), int32_t(0), int32_t(kKeyButton));
  fixture.sendUpstream(peer, kMsgUKeyRepeat, int32_t(kKeyA), int32_t(0), int32_t(3), int32_t(kKeyButton), &lang);
  fixture.sendUpstream(peer, kMsgUMouseDown, kButtonLeft);
  fixture.sendUpstream(peer, kMsgUMouseUp, kButtonLeft);
  fixture.sendUpstream(peer, kMsgUMouseWheel, int32_t(1), int32_t(-2));
  fixture.sendUpstream(peer, kMsgUMouseMove, int32_t(70), int32_t(-90));
}

//! True when \p peer got the local mode and nothing else.
bool gotOnlyMode(RealServerFixture &fixture, Peer peer, int32_t mode)
{
  Message message;
  return takeCode(fixture, peer, kLocalMode, message) && message.values == std::vector<int32_t>{mode} &&
         !fixture.takeMessage(peer, message);
}

LangPlatform &platformOf(const RealServerFixture &fixture)
{
  return static_cast<LangPlatform &>(fixture.primary());
}

} // namespace

class ServerInjectionTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // Tests are run in order top to bottom
  void initTestCase();
  void t11_keyWithLanguage_reachesThePlatformDownAndRepeat();
  void t11_releaseAllInput_runsWhenTheSessionEnds();
  void c8_relayedButton_isReleasedWhenTheSessionEnds();
  void c8_inputFromANonController_isIgnored();
  void c8_inputWithoutAController_isIgnored();
  void c8_withTheFeatureOff_upstreamInputChangesNothing();
  void c8_upstreamMotion_movesTheCursorOnTheServer();
  void c8_upstreamMotion_offTheHomeSide_returnsToTheController();
  void c8_upstreamMotion_toANeighbour_switchesAndRelaysThere();
  void c8_upstreamMotion_withNoNeighbour_clampsAndKeepsTheSession();
  void c8_dragOfTheController_holdsTheCursorOnTheComputer();
  void t11_injectedKey_isNotSentBackWhileBroadcasting();
  void cleanupTestCase();

private:
  // One of each per test program: the queue needs the arch layer, and the
  // proxies read the keyboard layouts through the app util.
  Arch m_arch;
  Log m_log;
  deskflow::test::FakeAppUtil m_appUtil;
};

void ServerInjectionTests::initTestCase()
{
  m_arch.init();
  Settings::setValue(Settings::Core::BidirectionalControl, true);
}

void ServerInjectionTests::cleanupTestCase()
{
  Settings::setValue(Settings::Core::BidirectionalControl);
}

void ServerInjectionTests::t11_keyWithLanguage_reachesThePlatformDownAndRepeat()
{
  RealServerFixture::Options options;
  options.primaryPlatform = new LangPlatform(nullptr);
  RealServerFixture fixture(options);
  Message message;

  letBTakeControl(fixture);
  QVERIFY(fixture.primaryInput().empty());

  // the language is passed on as it came, down and repeat alike
  sendKeyDown(fixture, Peer::B, "de");
  QCOMPARE(platformOf(fixture).m_languages, std::vector<std::string>{"de"});
  QCOMPARE(countInput(fixture, FakeInputType::KeyDown), 1);

  sendKeyRepeat(fixture, Peer::B, "fr");
  QCOMPARE(platformOf(fixture).m_languages, (std::vector<std::string>{"de", "fr"}));
  QCOMPARE(countInput(fixture, FakeInputType::KeyRepeat), 1);

  fixture.sendUpstream(Peer::B, kMsgUKeyUp, int32_t(kKeyA), int32_t(0), int32_t(kKeyButton));
  QCOMPARE(countInput(fixture, FakeInputType::KeyUp), 1);
  QCOMPARE(platformOf(fixture).m_languages, (std::vector<std::string>{"de", "fr"}));

  // wheel, and nothing else than what B sent
  fixture.sendUpstream(Peer::B, kMsgUMouseWheel, int32_t(1), int32_t(-2));
  QCOMPARE(countInput(fixture, FakeInputType::MouseWheel), 1);
  QCOMPARE(fixture.primaryInput().size(), 4u);

  // the session is untouched
  QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
  QVERIFY(!fixture.hasUnread(Peer::B));
  QVERIFY(!fixture.hasUnread(Peer::A));
}

void ServerInjectionTests::t11_releaseAllInput_runsWhenTheSessionEnds()
{
  RealServerFixture::Options options;
  options.primaryPlatform = new LangPlatform(nullptr);
  RealServerFixture fixture(options);
  Message message;

  letBTakeControl(fixture);
  sendKeyDown(fixture, Peer::B, "de");
  fixture.clearPrimaryInput();

  // physical input on S ends the session, and the key B held goes up
  fixture.postLocalInputActivity();
  QCOMPARE(countInput(fixture, FakeInputType::AllKeysUp), 1);
  QVERIFY(fixture.primaryMode() == LocalMode::Watch);
  QVERIFY(gotOnlyMode(fixture, Peer::B, kModeWatch));

  // the same when the controller goes away
  letBTakeControl(fixture);
  sendKeyDown(fixture, Peer::B, "fr");
  fixture.clearPrimaryInput();
  fixture.disconnectPeer(Peer::B);
  QCOMPARE(countInput(fixture, FakeInputType::AllKeysUp), 1);
  QVERIFY(fixture.primaryMode() == LocalMode::Watch);
}

void ServerInjectionTests::c8_relayedButton_isReleasedWhenTheSessionEnds()
{
  RealServerFixture fixture;
  Message message;

  letBTakeControl(fixture);
  fixture.sendUpstream(Peer::B, kMsgUMouseDown, kButtonLeft);
  QCOMPARE(countInput(fixture, FakeInputType::MouseDown), 1);
  uint32_t button = 0;
  QVERIFY(fixture.primary().isAnyMouseButtonDown(button));

  // B lets go before the session ends: nothing is left to release
  fixture.sendUpstream(Peer::B, kMsgUMouseUp, kButtonLeft);
  QCOMPARE(countInput(fixture, FakeInputType::MouseUp, kButtonLeft), 1);
  QVERIFY(!fixture.primary().isAnyMouseButtonDown(button));

  // B holds the button across the end of the session
  fixture.sendUpstream(Peer::B, kMsgUMouseDown, kButtonLeft);
  QVERIFY(fixture.primary().isAnyMouseButtonDown(button));
  fixture.postLocalInputActivity();
  QCOMPARE(countInput(fixture, FakeInputType::MouseUp, kButtonLeft), 2);
  QVERIFY(!fixture.primary().isAnyMouseButtonDown(button));
  QVERIFY(fixture.primaryMode() == LocalMode::Watch);
}

void ServerInjectionTests::c8_inputFromANonController_isIgnored()
{
  RealServerFixture::Options options;
  options.primaryPlatform = new LangPlatform(nullptr);
  RealServerFixture fixture(options);
  Message message;

  // B controls S: A is not the controller, whatever it sends
  letBTakeControl(fixture);
  const Cursor before = cursorOf(fixture);
  sendEveryInput(fixture, Peer::A);
  QVERIFY(fixture.primaryInput().empty());
  QVERIFY(platformOf(fixture).m_languages.empty());
  QVERIFY(cursorOf(fixture).x == before.x && cursorOf(fixture).y == before.y);
  QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
  QVERIFY(fixture.activeComputer() == kPrimaryName);
  QCOMPARE(fixture.switchCount(), 0);
  QVERIFY(!fixture.hasUnread(Peer::B));
  QVERIFY(!fixture.hasUnread(Peer::A));

  // the controller is still served
  sendKeyDown(fixture, Peer::B, "de");
  QCOMPARE(platformOf(fixture).m_languages, std::vector<std::string>{"de"});
}

void ServerInjectionTests::c8_inputWithoutAController_isIgnored()
{
  RealServerFixture fixture;
  Message message;

  // the cursor is on S and the server operates it, as in forward control
  const LocalMode mode = fixture.primaryMode();
  const Cursor before = cursorOf(fixture);
  sendEveryInput(fixture, Peer::B);
  QVERIFY(fixture.primaryInput().empty());
  QVERIFY(cursorOf(fixture).x == before.x && cursorOf(fixture).y == before.y);
  QVERIFY(fixture.primaryMode() == mode);
  QCOMPARE(fixture.switchCount(), 0);
  QVERIFY(!fixture.hasUnread(Peer::B));

  // ... and once the server forwards control to A
  fixture.movePrimaryCursor(kPrimaryWidth / 2, kPrimaryHeight / 2);
  fixture.discardMessages(Peer::A);
  fixture.movePrimaryCursor(kPrimaryWidth - 1, kPrimaryHeight / 2);
  QVERIFY(fixture.activeComputer() == std::string("A"));
  fixture.discardMessages(Peer::A);
  fixture.clearPrimaryInput();
  sendEveryInput(fixture, Peer::B);
  QVERIFY(fixture.primaryInput().empty());
  QVERIFY(fixture.activeComputer() == std::string("A"));
  QVERIFY(!fixture.hasUnread(Peer::A));
  QVERIFY(!fixture.hasUnread(Peer::B));
}

void ServerInjectionTests::c8_withTheFeatureOff_upstreamInputChangesNothing()
{
  Settings::setValue(Settings::Core::BidirectionalControl, false);
  RealServerFixture fixture;
  Message message;
  const LocalMode mode = fixture.primaryMode();
  const Cursor before = cursorOf(fixture);

  // no hit, no session: every upstream message is dropped
  hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
  sendEveryInput(fixture, Peer::B);
  sendEveryInput(fixture, Peer::A);
  QVERIFY(fixture.primaryInput().empty());
  QVERIFY(cursorOf(fixture).x == before.x && cursorOf(fixture).y == before.y);
  QVERIFY(fixture.primaryMode() == mode);
  QCOMPARE(fixture.switchCount(), 0);
  QVERIFY(!fixture.hasUnread(Peer::A));
  QVERIFY(!fixture.hasUnread(Peer::B));

  // forward control works as before
  fixture.movePrimaryCursor(kPrimaryWidth / 2, kPrimaryHeight / 2);
  fixture.discardMessages(Peer::A);
  fixture.movePrimaryCursor(kPrimaryWidth - 1, kPrimaryHeight / 2);
  QCOMPARE(fixture.activeComputer(), std::string("A"));
  fixture.clearPrimaryInput();
  sendEveryInput(fixture, Peer::B);
  QCOMPARE(fixture.switchCount(), 1);
  QVERIFY(fixture.primaryInput().empty());

  Settings::setValue(Settings::Core::BidirectionalControl, true);
}

void ServerInjectionTests::c8_upstreamMotion_movesTheCursorOnTheServer()
{
  RealServerFixture fixture;
  Message message;

  letBTakeControl(fixture);
  fixture.clearPrimaryInput();

  // motion moves the cursor from wherever the hit left it
  const Cursor before = cursorOf(fixture);
  fixture.sendUpstream(Peer::B, kMsgUMouseMove, int32_t(30), int32_t(-120));
  const Cursor after = cursorOf(fixture);
  QCOMPARE(after.x - before.x, 30);
  QCOMPARE(after.y - before.y, -120);

  // no edge, no switch: the session stays as it is
  QCOMPARE(fixture.switchCount(), 0);
  QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
  QVERIFY(!fixture.hasUnread(Peer::B));

  // a step that lands where the cursor is sends nothing
  fixture.clearPrimaryInput();
  fixture.sendUpstream(Peer::B, kMsgUMouseMove, int32_t(0), int32_t(0));
  QVERIFY(fixture.primaryInput().empty());
}

void ServerInjectionTests::c8_upstreamMotion_offTheHomeSide_returnsToTheController()
{
  RealServerFixture fixture;
  Message message;

  // B came in through its top edge, so the bottom of S is the way home
  letBTakeControl(fixture);
  fixture.sendUpstream(Peer::B, kMsgUMouseMove, int32_t(0), int32_t(600));
  QCOMPARE(fixture.activeComputer(), std::string("B"));
  QCOMPARE(fixture.switchCount(), 1);
  QVERIFY(fixture.primaryMode() == LocalMode::Relay);

  // first watch mode (Server::endControl), then the enter of the cursor
  // (Server::sendControllerHome, then Server::switchComputer): in that order
  QVERIFY(fixture.takeMessage(Peer::B, message));
  QCOMPARE(message.code, kLocalMode);
  QCOMPARE(message.values, std::vector<int32_t>{kModeWatch});
  QVERIFY(fixture.takeMessage(Peer::B, message));
  QCOMPARE(message.code, kEnter);

  // B is entered, not left, and what follows is nothing but the clipboard
  // chunks that follow every enter (Server::switchComputer, ClientProxy1_6::
  // setClipboard): the way home changes nothing there
  int chunks = 0;
  while (fixture.takeMessage(Peer::B, message)) {
    QCOMPARE(message.code, std::string("DCLP"));
    ++chunks;
  }
  QVERIFY(chunks > 0);
  QVERIFY(!takeCode(fixture, Peer::B, kLeave, message));

  // B no longer controls: its input is ignored
  fixture.clearPrimaryInput();
  sendKeyDown(fixture, Peer::B, "de");
  QVERIFY(fixture.primaryInput().empty());
}

void ServerInjectionTests::c8_upstreamMotion_toANeighbour_switchesAndRelaysThere()
{
  RealServerFixture::Options options;
  options.primaryPlatform = new LangPlatform(nullptr);
  RealServerFixture fixture(options);
  Message message;

  // B drives S and moves the cursor off the right edge of S, to A
  letBTakeControl(fixture);
  fixture.sendUpstream(Peer::B, kMsgUMouseMove, int32_t(2000), int32_t(0));
  QCOMPARE(fixture.activeComputer(), std::string("A"));
  QVERIFY(fixture.primaryMode() == LocalMode::Watch);
  QVERIFY(takeCode(fixture, Peer::A, kEnter, message));
  QVERIFY(!fixture.hasUnread(Peer::B));

  // the session lives on: the keys of B go to A, with the language, and not
  // to the platform of S
  fixture.clearPrimaryInput();
  sendKeyDown(fixture, Peer::B, "es");
  QVERIFY(fixture.primaryInput().empty());
  QVERIFY(platformOf(fixture).m_languages.empty());
  QVERIFY(takeCode(fixture, Peer::A, kDownMessage, message));
  QCOMPARE(message.text, std::string("es"));
}

void ServerInjectionTests::c8_upstreamMotion_withNoNeighbour_clampsAndKeepsTheSession()
{
  RealServerFixture fixture;
  Message message;

  // nothing is connected to the left of S
  letBTakeControl(fixture);
  fixture.sendUpstream(Peer::B, kMsgUMouseMove, int32_t(-5000), int32_t(-500));
  QCOMPARE(fixture.activeComputer(), kPrimaryName);
  QCOMPARE(fixture.switchCount(), 0);
  QVERIFY(fixture.primaryMode() == LocalMode::Suppress);

  // the cursor sits on the left edge: more motion to the left moves nothing
  const Cursor edge = cursorOf(fixture);
  QVERIFY(edge.x <= 1);
  fixture.clearPrimaryInput();
  fixture.sendUpstream(Peer::B, kMsgUMouseMove, int32_t(-100), int32_t(0));
  QVERIFY(fixture.primaryInput().empty());
  QVERIFY(!fixture.hasUnread(Peer::B));
}

void ServerInjectionTests::c8_dragOfTheController_holdsTheCursorOnTheComputer()
{
  RealServerFixture fixture;
  Message message;

  // A takes control of S, then drives the cursor down to B
  hitEdge(fixture, Peer::A, Direction::Left, 0, 384);
  fixture.discardMessages(Peer::A);
  QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
  fixture.sendUpstream(Peer::A, kMsgUMouseMove, int32_t(-500), int32_t(900));
  QCOMPARE(fixture.activeComputer(), std::string("B"));
  QVERIFY(fixture.primaryMode() == LocalMode::Watch);
  fixture.discardMessages(Peer::A);

  // A drags on B and pushes over the top edge of B, which leads to S: held
  const int switches = fixture.switchCount();
  fixture.sendUpstream(Peer::A, kMsgUMouseDown, kButtonLeft);
  fixture.sendUpstream(Peer::A, kMsgUMouseMove, int32_t(0), int32_t(-500));
  QCOMPARE(fixture.switchCount(), switches);
  QCOMPARE(fixture.activeComputer(), std::string("B"));
  QVERIFY(!fixture.hasUnread(Peer::A));

  // the button is released: the same push switches
  fixture.sendUpstream(Peer::A, kMsgUMouseUp, kButtonLeft);
  fixture.sendUpstream(Peer::A, kMsgUMouseMove, int32_t(0), int32_t(-500));
  QCOMPARE(fixture.switchCount(), switches + 1);
  QCOMPARE(fixture.activeComputer(), kPrimaryName);
  QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
}

void ServerInjectionTests::t11_injectedKey_isNotSentBackWhileBroadcasting()
{
  RealServerFixture::Options options;
  options.primaryPlatform = new LangPlatform(nullptr);
  RealServerFixture fixture(options);
  Message message;

  // no echo in the plain case: the key is injected on S and sent nowhere
  letBTakeControl(fixture);
  sendKeyDown(fixture, Peer::B, "de");
  QCOMPARE(countInput(fixture, FakeInputType::KeyDown), 1);
  QVERIFY(!fixture.hasUnread(Peer::B));
  QVERIFY(!fixture.hasUnread(Peer::A));

  // with keys broadcasting, the controller still does not get its own key back
  Server::KeyboardBroadcastInfo broadcast(Server::KeyboardBroadcastInfo::State::kOn);
  fixture.postHotkey(EventTypes::ServerKeyboardBroadcast, &broadcast);
  letBTakeControl(fixture);
  fixture.clearPrimaryInput();
  sendKeyRepeat(fixture, Peer::B, "fr");
  QCOMPARE(countInput(fixture, FakeInputType::KeyRepeat), 1);
  QVERIFY(!fixture.hasUnread(Peer::B));
  QVERIFY(!fixture.hasUnread(Peer::A));
}

QTEST_MAIN(ServerInjectionTests)
#include "ServerInjectionTests.moc"
