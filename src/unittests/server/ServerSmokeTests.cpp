/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "FakeAppUtil.h"
#include "RealServerFixture.h"

#include "arch/Arch.h"
#include "base/Log.h"
#include "server/ClientProxy1_9.h"
#include "server/Server.h"

#include <QTest>

#include <string>

namespace {

using deskflow::test::kPeerCount;
using deskflow::test::kPrimaryName;
using deskflow::test::Peer;
using deskflow::test::RealServerFixture;
using Message = RealServerFixture::ReceivedMessage;

const int32_t kPrimaryWidth = 1920;
const int32_t kPrimaryHeight = 1080;
const int32_t kPeerAWidth = 1024;
const int32_t kPeerAHeight = 768;
const int32_t kPeerBWidth = 800;
const int32_t kPeerBHeight = 600;

const std::string kEnter = "CINN";
const std::string kLeave = "COUT";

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

//! Puts the cursor on A, which is right of S.
void switchToA(RealServerFixture &fixture)
{
  fixture.movePrimaryCursor(kPrimaryWidth / 2, kPrimaryHeight / 2);
  fixture.discardMessages(Peer::A);
  fixture.movePrimaryCursor(kPrimaryWidth - 1, kPrimaryHeight / 2);
}

} // namespace

class ServerSmokeTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // Tests are run in order top to bottom
  void initTestCase();
  void assembled_serverIsUpWithBothClients();
  void connectedClient_hasTheFedShape();
  void primaryCursorAtRightEdge_sendsEnterToA();
  void primaryCursorAtEdgeWithoutNeighbor_doesNotSwitch();
  void upstreamMessage_reachesServerAndLocalEventsArePosted();
  void closedClient_isDroppedAndNoLongerReachable();

private:
  // One of each per test program: the queue needs the arch layer, and the
  // proxies read the keyboard layouts through the app util.
  Arch m_arch;
  Log m_log;
  deskflow::test::FakeAppUtil m_appUtil;
};

void ServerSmokeTests::initTestCase()
{
  m_arch.init();
}

void ServerSmokeTests::assembled_serverIsUpWithBothClients()
{
  RealServerFixture fixture;

  QCOMPARE(fixture.server().getNumClients(), static_cast<uint32_t>(kPeerCount + 1));
  QVERIFY(fixture.isConnected(Peer::A));
  QVERIFY(fixture.isConnected(Peer::B));
  QVERIFY(fixture.proxy(Peer::A) != fixture.proxy(Peer::B));
  QCOMPARE(fixture.events().runRound(), 0);
}

void ServerSmokeTests::connectedClient_hasTheFedShape()
{
  RealServerFixture fixture;
  Message message;

  int32_t x = -1;
  int32_t y = -1;
  int32_t width = -1;
  int32_t height = -1;
  fixture.proxy(Peer::A)->getShape(x, y, width, height);
  QCOMPARE(x, 0);
  QCOMPARE(y, 0);
  QCOMPARE(width, kPeerAWidth);
  QCOMPARE(height, kPeerAHeight);

  fixture.proxy(Peer::B)->getShape(x, y, width, height);
  QCOMPARE(width, kPeerBWidth);
  QCOMPARE(height, kPeerBHeight);

  // the handshake replies and the options were read before the test started
  QVERIFY(!fixture.takeMessage(Peer::A, message));
  QVERIFY(!fixture.takeMessage(Peer::B, message));
}

void ServerSmokeTests::primaryCursorAtRightEdge_sendsEnterToA()
{
  RealServerFixture fixture;
  Message message;

  switchToA(fixture);

  QVERIFY(takeCode(fixture, Peer::A, kEnter, message));
  QCOMPARE(message.values.size(), 4);
  QVERIFY(message.values.at(0) >= 0 && message.values.at(0) < kPeerAWidth);
  QVERIFY(message.values.at(1) >= 0 && message.values.at(1) < kPeerAHeight);
  QVERIFY(!fixture.takeMessage(Peer::B, message));
  QCOMPARE(fixture.activeComputer(), std::string("A"));
  QCOMPARE(fixture.switchCount(), 1);
}

void ServerSmokeTests::primaryCursorAtEdgeWithoutNeighbor_doesNotSwitch()
{
  RealServerFixture fixture;
  Message message;

  switchToA(fixture);
  QVERIFY(takeCode(fixture, Peer::A, kEnter, message));
  QCOMPARE(fixture.activeComputer(), std::string("A"));

  // walk back over the left edge of A: S takes the cursor back
  QVERIFY(fixture.moveRelativeInSteps(-kPeerAWidth, 0));
  QVERIFY(takeCode(fixture, Peer::A, kLeave, message));
  QCOMPARE(fixture.activeComputer(), kPrimaryName);
  const int switches = fixture.switchCount();

  fixture.movePrimaryCursor(kPrimaryWidth / 2, kPrimaryHeight / 2);
  fixture.discardMessages(Peer::A);
  fixture.discardMessages(Peer::B);

  // nothing is above or left of S
  fixture.movePrimaryCursor(kPrimaryWidth / 2, 0);
  fixture.movePrimaryCursor(kPrimaryWidth / 2, kPrimaryHeight / 2);
  fixture.movePrimaryCursor(0, kPrimaryHeight / 2);

  QVERIFY(!fixture.takeMessage(Peer::A, message));
  QVERIFY(!fixture.takeMessage(Peer::B, message));
  QCOMPARE(fixture.switchCount(), switches);

  // the cursor is still on S: the edge with a neighbour still switches
  fixture.movePrimaryCursor(kPrimaryWidth / 2, kPrimaryHeight / 2);
  fixture.movePrimaryCursor(kPrimaryWidth - 1, kPrimaryHeight / 2);
  QVERIFY(receivedOnly(fixture, Peer::A, kEnter, message));
  QCOMPARE(fixture.switchCount(), switches + 1);
}

void ServerSmokeTests::upstreamMessage_reachesServerAndLocalEventsArePosted()
{
  RealServerFixture fixture;
  Message message;

  fixture.sendUpstream(Peer::B, kMsgUEdgeHit, static_cast<uint16_t>(Direction::Top), int16_t(400), int16_t(0));
  fixture.sendUpstream(Peer::A, kMsgUMouseMove, int16_t(-3), int16_t(2));

  // both messages were consumed whole: an unread byte would end the handshake
  QCOMPARE(fixture.pendingUpstream(Peer::A), 0u);
  QCOMPARE(fixture.pendingUpstream(Peer::B), 0u);
  QVERIFY(fixture.isConnected(Peer::A));
  QVERIFY(fixture.isConnected(Peer::B));
  QCOMPARE(fixture.server().getNumClients(), 3u);
  QCOMPARE(fixture.events().runRound(), 0);

  fixture.postLocalEdgeHit(Direction::Left, 0, kPrimaryHeight / 2);
  fixture.postLocalInputActivity();

  QCOMPARE(fixture.switchCount(), 0);
  QCOMPARE(fixture.activeComputer(), kPrimaryName);
  QCOMPARE(fixture.primaryMode(), LocalMode::Off);
}

void ServerSmokeTests::closedClient_isDroppedAndNoLongerReachable()
{
  RealServerFixture fixture;

  fixture.disconnectPeer(Peer::A);

  QVERIFY(!fixture.isConnected(Peer::A));
  QVERIFY(fixture.proxy(Peer::A) == nullptr);
  QCOMPARE(fixture.server().getNumClients(), 2u);
  QVERIFY(fixture.isConnected(Peer::B));

  // writing to a dropped client is harmless
  QCOMPARE(fixture.sendUpstream(Peer::A, kMsgUMouseMove, int16_t(1), int16_t(1)), 0);
  fixture.disconnectPeer(Peer::A);
  QCOMPARE(fixture.events().runRound(), 0);
}

QTEST_MAIN(ServerSmokeTests)
#include "ServerSmokeTests.moc"
