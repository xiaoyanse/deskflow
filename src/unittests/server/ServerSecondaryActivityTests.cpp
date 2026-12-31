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

class ServerSecondaryActivityTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // Tests are run in order top to bottom
  void initTestCase();
  //! Puts the feature on before every test, whatever an earlier test left.
  void init();
  void controlledSecondaryLocalInput_endsTheSessionAndKeepsTheCursorThere();
  void controlledSecondaryLocalInput_secondNoticeIsIgnored();
  void localInputActivity_fromTheController_isIgnored();
  void localInputActivity_fromAnIdleSecondary_isIgnored();
  void localInputActivity_withTheFeatureOff_isIgnored();
  void localInputActivity_withoutASession_isIgnored();
  void cleanupTestCase();

private:
  // One of each per test program: the queue needs the arch layer, and the
  // proxies read the keyboard layouts through the app util.
  Arch m_arch;
  Log m_log;
  deskflow::test::FakeAppUtil m_appUtil;
};

void ServerSecondaryActivityTests::initTestCase()
{
  m_arch.init();
  Settings::setValue(Settings::Core::BidirectionalControl, true);
}

void ServerSecondaryActivityTests::init()
{
  Settings::setValue(Settings::Core::BidirectionalControl, true);
}

void ServerSecondaryActivityTests::cleanupTestCase()
{
  Settings::setValue(Settings::Core::BidirectionalControl);
}

void ServerSecondaryActivityTests::controlledSecondaryLocalInput_endsTheSessionAndKeepsTheCursorThere()
{
  RealServerFixture fixture(at1_11());
  letAControlOnB(fixture);
  mouseButton(fixture, Peer::A, kButtonLeft, true);
  fixture.discardMessages(Peer::A);
  fixture.discardMessages(Peer::B);
  const int switches = fixture.switchCount();
  // another computer is driven: S is not capturing its own input
  QVERIFY(fixture.primaryMode() == LocalMode::Watch);

  // the person at B uses the keyboard or mouse
  sendActivity(fixture, Peer::B);

  // the session of A ends: A gives its input back, B is released and not left
  QVERIFY(gotOnlyMode(fixture, Peer::A, kModeWatch));
  QVERIFY(gotOnlyRelease(fixture, Peer::B, maskOf(kButtonLeft)));
  QCOMPARE(fixture.activeComputer(), std::string("B"));
  QCOMPARE(fixture.switchCount(), switches);
  // no session, and the cursor on a secondary: S forwards its input there
  QVERIFY(fixture.primaryMode() == LocalMode::Relay);
}

void ServerSecondaryActivityTests::controlledSecondaryLocalInput_secondNoticeIsIgnored()
{
  RealServerFixture fixture(at1_11());
  letAControlOnB(fixture);
  sendActivity(fixture, Peer::B);
  fixture.discardMessages(Peer::A);
  fixture.discardMessages(Peer::B);

  // the session is over: a second notice changes nothing and reaches nobody
  sendActivity(fixture, Peer::B);
  QVERIFY(gotNothing(fixture, Peer::A));
  QVERIFY(gotNothing(fixture, Peer::B));
  QCOMPARE(fixture.activeComputer(), std::string("B"));
}

void ServerSecondaryActivityTests::localInputActivity_fromTheController_isIgnored()
{
  RealServerFixture fixture(at1_11());

  // A controls S, where the cursor is
  hitEdge(fixture, Peer::A, Direction::Left, 0, 384);
  fixture.discardMessages(Peer::A);
  fixture.discardMessages(Peer::B);
  QVERIFY(fixture.primaryMode() == LocalMode::Suppress);

  // the controller is not a controlled computer: its notice is dropped
  sendActivity(fixture, Peer::A);
  QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
  QVERIFY(gotNothing(fixture, Peer::A));
  QVERIFY(gotNothing(fixture, Peer::B));
}

void ServerSecondaryActivityTests::localInputActivity_fromAnIdleSecondary_isIgnored()
{
  {
    RealServerFixture fixture(at1_11());

    // A controls S; B is idle
    hitEdge(fixture, Peer::A, Direction::Left, 0, 384);
    fixture.discardMessages(Peer::A);
    fixture.discardMessages(Peer::B);
    QVERIFY(fixture.primaryMode() == LocalMode::Suppress);

    sendActivity(fixture, Peer::B);
    QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
    QVERIFY(gotNothing(fixture, Peer::A));
    QVERIFY(gotNothing(fixture, Peer::B));
  }
  {
    // the other way round: B controls S and A is idle
    RealServerFixture fixture(at1_11());
    hitEdge(fixture, Peer::B, Direction::Top, 400, 0);
    fixture.discardMessages(Peer::A);
    fixture.discardMessages(Peer::B);
    QVERIFY(fixture.primaryMode() == LocalMode::Suppress);

    sendActivity(fixture, Peer::A);
    QVERIFY(fixture.primaryMode() == LocalMode::Suppress);
    QVERIFY(gotNothing(fixture, Peer::A));
    QVERIFY(gotNothing(fixture, Peer::B));
  }
}

void ServerSecondaryActivityTests::localInputActivity_withTheFeatureOff_isIgnored()
{
  Settings::setValue(Settings::Core::BidirectionalControl, false);
  RealServerFixture fixture(at1_11());

  // forward control: S's cursor is on B
  letServerForwardToB(fixture);
  QVERIFY(fixture.primaryMode() == LocalMode::Off);
  const int switches = fixture.switchCount();

  sendActivity(fixture, Peer::B);
  QCOMPARE(fixture.activeComputer(), std::string("B"));
  QCOMPARE(fixture.switchCount(), switches);
  QVERIFY(fixture.primaryMode() == LocalMode::Off);
  QVERIFY(!contains(codesOf(takeAll(fixture, Peer::B)), kRelease));
  QVERIFY(!contains(codesOf(takeAll(fixture, Peer::B)), kLocalMode));
  QVERIFY(!contains(codesOf(takeAll(fixture, Peer::A)), kLocalMode));

  Settings::setValue(Settings::Core::BidirectionalControl, true);
}

void ServerSecondaryActivityTests::localInputActivity_withoutASession_isIgnored()
{
  RealServerFixture fixture(at1_11());

  // S forwards control to B: there is no session to end
  letServerForwardToB(fixture);
  QVERIFY(fixture.primaryMode() == LocalMode::Relay);
  const int switches = fixture.switchCount();

  sendActivity(fixture, Peer::B);
  QCOMPARE(fixture.activeComputer(), std::string("B"));
  QCOMPARE(fixture.switchCount(), switches);
  QVERIFY(fixture.primaryMode() == LocalMode::Relay);
  QVERIFY(!contains(codesOf(takeAll(fixture, Peer::B)), kRelease));
  QVERIFY(!contains(codesOf(takeAll(fixture, Peer::B)), kLocalMode));
  QVERIFY(!contains(codesOf(takeAll(fixture, Peer::A)), kLocalMode));
}

QTEST_MAIN(ServerSecondaryActivityTests)
#include "ServerSecondaryActivityTests.moc"
