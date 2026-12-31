/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "FakeAppUtil.h"
#include "RealServerFixture.h"
#include "SecondaryControlTestHelpers.h"

#include "arch/Arch.h"
#include "base/Log.h"
#include "common/Settings.h"

using namespace deskflow::test;
using namespace deskflow::test::secondary;

class ServerSecondaryReleaseTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // Tests are run in order top to bottom
  void initTestCase();
  //! Puts the feature on before every test, whatever an earlier test left.
  void init();
  void takeover_sameTarget_releasesKeysAndButtonsOnTheSecondary();
  void takeover_otherTarget_releasesButtonsOnTheSecondaryItLeft();
  void controllerRemoved_releasesButtonsOnTheCursorSecondary();
  void hotkeyReclaim_releasesInputOnTheCursorSecondary();
  void homeMotion_fromTheServer_sendsNoRelease();
  void screenSaver_releasesButtonsOnTheCursorSecondary();
  void takeover_sameTarget_serverIsController_releasesAllButtons();
  void releaseMask_followsTheButtonsStillDown();
  void secondaryAt1_10_getsNoReleaseAndNoSessionIsTakenBack();
  void cleanupTestCase();

private:
  // One of each per test program: the queue needs the arch layer, and the
  // proxies read the keyboard layouts through the app util.
  Arch m_arch;
  Log m_log;
  deskflow::test::FakeAppUtil m_appUtil;
};

void ServerSecondaryReleaseTests::initTestCase()
{
  m_arch.init();
  Settings::setValue(Settings::Core::BidirectionalControl, true);
}

void ServerSecondaryReleaseTests::init()
{
  Settings::setValue(Settings::Core::BidirectionalControl, true);
}

void ServerSecondaryReleaseTests::cleanupTestCase()
{
  Settings::setValue(Settings::Core::BidirectionalControl);
}

void ServerSecondaryReleaseTests::takeover_sameTarget_releasesKeysAndButtonsOnTheSecondary()
{
  RealServerFixture fixture(at1_11());
  letAControlOnB(fixture);

  // A holds a key and the left mouse button on B
  sendKey(fixture, Peer::A);
  mouseButton(fixture, Peer::A, kButtonLeft, true);
  fixture.discardMessages(Peer::A);
  fixture.discardMessages(Peer::B);
  const int switches = fixture.switchCount();

  // the person at S takes over; the cursor stays on B, which is not left
  hitBottomEdgeOfServer(fixture);
  QCOMPARE(fixture.activeComputer(), std::string("B"));
  QCOMPARE(fixture.switchCount(), switches);
  QVERIFY(gotReleaseWithoutALeave(fixture, Peer::B, maskOf(kButtonLeft)));
  QVERIFY(gotOnlyMode(fixture, Peer::A, kModeWatch));
}

void ServerSecondaryReleaseTests::takeover_otherTarget_releasesButtonsOnTheSecondaryItLeft()
{
  RealServerFixture fixture(at1_11());
  letAControlOnB(fixture);

  mouseButton(fixture, Peer::A, kButtonLeft, true);
  fixture.discardMessages(Peer::B);

  // the person at S takes over and lands on A, to the right: B is left
  fixture.movePrimaryCursor(kPrimaryWidth - 1, kPrimaryHeight / 2);
  QCOMPARE(fixture.activeComputer(), std::string("A"));

  // the release comes first, the leave that lifts the keys after it
  const std::vector<std::string> codes = codesOf(takeAll(fixture, Peer::B));
  QVERIFY((codes == std::vector<std::string>{kRelease, kLeave}));
}

void ServerSecondaryReleaseTests::controllerRemoved_releasesButtonsOnTheCursorSecondary()
{
  RealServerFixture fixture(at1_11());
  letAControlOnB(fixture);

  mouseButton(fixture, Peer::A, kButtonLeft, true);
  fixture.discardMessages(Peer::B);

  // A disconnects: the cursor jumps back to S, which leaves B
  fixture.disconnectPeer(Peer::A);
  QVERIFY(!fixture.isConnected(Peer::A));
  QCOMPARE(fixture.activeComputer(), kPrimaryName);
  QVERIFY(fixture.primaryMode() == LocalMode::Watch);

  const std::vector<std::string> codes = codesOf(takeAll(fixture, Peer::B));
  QVERIFY((codes == std::vector<std::string>{kRelease, kLeave}));
}

void ServerSecondaryReleaseTests::hotkeyReclaim_releasesInputOnTheCursorSecondary()
{
  RealServerFixture fixture(at1_11());
  letAControlOnB(fixture);

  // A holds a key and the left mouse button on B
  sendKey(fixture, Peer::A);
  mouseButton(fixture, Peer::A, kButtonLeft, true);
  fixture.discardMessages(Peer::A);
  fixture.discardMessages(Peer::B);
  const int switches = fixture.switchCount();

  // a hotkey of S takes over: the session ends and the cursor stays on B
  fixture.postLockToComputer(true);
  QCOMPARE(fixture.activeComputer(), std::string("B"));
  QCOMPARE(fixture.switchCount(), switches);
  QVERIFY(gotReleaseWithoutALeave(fixture, Peer::B, maskOf(kButtonLeft)));
  QVERIFY(gotOnlyMode(fixture, Peer::A, kModeWatch));
  // no session, and the cursor on a secondary: S forwards
  QVERIFY(fixture.primaryMode() == LocalMode::Relay);
}

void ServerSecondaryReleaseTests::homeMotion_fromTheServer_sendsNoRelease()
{
  RealServerFixture fixture(at1_11());

  // A controls S itself; the way home for A is the right edge of S
  hitEdge(fixture, Peer::A, Direction::Left, 0, 384);
  fixture.discardMessages(Peer::A);
  fixture.discardMessages(Peer::B);
  QVERIFY(fixture.activeComputer() == kPrimaryName);
  mouseButton(fixture, Peer::A, kButtonLeft, true);

  // A pushes the cursor home: S releases what was relayed on it by a call, so
  // no computer is sent the release message
  fixture.sendUpstream(Peer::A, kMsgUMouseMove, int32_t(2000), int32_t(0));
  QCOMPARE(fixture.activeComputer(), std::string("A"));
  // no session, and the cursor on a secondary: S forwards
  QVERIFY(fixture.primaryMode() == LocalMode::Relay);

  QVERIFY(!contains(codesOf(takeAll(fixture, Peer::A)), kRelease));
  QVERIFY(!contains(codesOf(takeAll(fixture, Peer::B)), kRelease));
}

void ServerSecondaryReleaseTests::screenSaver_releasesButtonsOnTheCursorSecondary()
{
  RealServerFixture fixture(at1_11());
  letAControlOnB(fixture);

  mouseButton(fixture, Peer::A, kButtonLeft, true);
  fixture.discardMessages(Peer::B);

  // the screen saver of S starts: the session ends before the cursor leaves B
  fixture.postScreensaver(true);
  QCOMPARE(fixture.activeComputer(), kPrimaryName);
  QVERIFY(fixture.primaryMode() == LocalMode::Watch);

  const std::vector<std::string> codes = codesOf(takeAll(fixture, Peer::B));
  const int release = indexOf(codes, kRelease);
  const int leave = indexOf(codes, kLeave);
  QVERIFY(release >= 0);
  QVERIFY(leave > release);
}

void ServerSecondaryReleaseTests::takeover_sameTarget_serverIsController_releasesAllButtons()
{
  RealServerFixture fixture(at1_11());

  // no session: S forwards control to B
  letServerForwardToB(fixture);
  QVERIFY(fixture.primaryMode() == LocalMode::Relay);
  const int switches = fixture.switchCount();

  // the cursor of S enters the bottom edge of S again: the target is still B
  reenterBottomEdgeOfServer(fixture);
  QCOMPARE(fixture.activeComputer(), std::string("B"));
  QCOMPARE(fixture.switchCount(), switches);

  // the operator of S takes over from the forward control: every mouse
  // button on B is lifted, and B is neither left nor entered
  const std::vector<Message> messages = takeAll(fixture, Peer::B);
  const std::vector<std::string> codes = codesOf(messages);
  QVERIFY(contains(codes, kRelease));
  QVERIFY(!contains(codes, kLeave));
  QVERIFY(!contains(codes, kEnter));
  // and that release names every mouse button
  bool everyButton = false;
  for (const auto &message : messages) {
    everyButton = everyButton || (message.code == kRelease && message.values == std::vector<int32_t>{kWireAllButtons});
  }
  QVERIFY(everyButton);
}

void ServerSecondaryReleaseTests::releaseMask_followsTheButtonsStillDown()
{
  RealServerFixture fixture(at1_11());
  letAControlOnB(fixture);

  // both buttons go down, the left one comes up again
  mouseButton(fixture, Peer::A, kButtonLeft, true);
  mouseButton(fixture, Peer::A, kButtonRight, true);
  mouseButton(fixture, Peer::A, kButtonLeft, false);
  fixture.discardMessages(Peer::B);

  hitBottomEdgeOfServer(fixture);
  QVERIFY(gotReleaseWithoutALeave(fixture, Peer::B, maskOf(kButtonRight)));
}

void ServerSecondaryReleaseTests::secondaryAt1_10_getsNoReleaseAndNoSessionIsTakenBack()
{
  // a secondary that speaks 1.10 knows neither message: the server sends it
  // nothing new, and a notice from it is dropped as an unknown message
  RealServerFixture::Options options;
  options.peerMinorVersion = 10;
  RealServerFixture fixture(options);
  letAControlOnB(fixture);
  mouseButton(fixture, Peer::A, kButtonLeft, true);
  fixture.discardMessages(Peer::A);
  fixture.discardMessages(Peer::B);

  // the session ends as before, only without the release
  hitBottomEdgeOfServer(fixture);
  QCOMPARE(fixture.activeComputer(), std::string("B"));
  QVERIFY(gotOnlyMode(fixture, Peer::A, kModeWatch));
  QVERIFY(!contains(codesOf(takeAll(fixture, Peer::B)), kRelease));
  QVERIFY(fixture.isConnected(Peer::B));
}

QTEST_MAIN(ServerSecondaryReleaseTests)
#include "ServerSecondaryReleaseTests.moc"
