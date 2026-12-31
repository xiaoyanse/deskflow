/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "ClientTestFakes.h"

#include "arch/Arch.h"
#include "base/Event.h"
#include "base/Log.h"
#include "client/Client.h"
#include "deskflow/Computer.h"
#include "deskflow/ProtocolTypes.h"

#include <QByteArray>
#include <QTest>

#include <cstdint>
#include <cstdlib>
#include <string>
#include <utility>

namespace {

using deskflow::test::FakeEventQueue;
using deskflow::test::FakePlatform;
using deskflow::test::FakeStream;
using deskflow::test::StubSocketFactory;
using deskflow::test::TestAppUtil;

TestAppUtil &testAppUtil()
{
  static TestAppUtil util;
  return util;
}

QByteArray u16be(uint16_t value)
{
  QByteArray bytes;
  bytes += static_cast<char>((value >> 8) & 0xff);
  bytes += static_cast<char>(value & 0xff);
  return bytes;
}

QByteArray u32be(uint32_t value)
{
  QByteArray bytes;
  for (int shift = 24; shift >= 0; shift -= 8) {
    bytes += static_cast<char>((value >> shift) & 0xff);
  }
  return bytes;
}

QByteArray uedg(uint16_t direction, uint16_t x, uint16_t y)
{
  return QByteArray("UEDG") + u16be(direction) + u16be(x) + u16be(y);
}

} // namespace

class ClientEdgeSendTests : public QObject
{
  Q_OBJECT

public:
  //! A 1.9 client over a fake stream, with the server handshake completed.
  //! Nested so the harness may reach the private stream and proxy setup.
  struct TestHarness
  {
    TestHarness()
        : platform(new FakePlatform(&events)), // ~Computer deletes the platform
          computer(platform, &events),
          factory(new StubSocketFactory()), // ~Client deletes the factory it was given
          client(&events, "stub", NetworkAddress(), factory, &computer)
    {
      // normally set while connecting; ~Client deletes the stream it was
      // given, behind the replay filter it wraps it in
      client.m_stream = stream;
      QVERIFY(client.setupComputer(kProtocolMinorVersion));

      // the server answers the hello with its options, which completes the
      // handshake and switches the proxy to the message parser
      stream->push(std::string(kMsgDSetOptions, 4) + std::string("\x00\x00\x00\x00", 4));
      QVERIFY(events.dispatchEvent(Event(EventTypes::StreamInputReady, client.m_stream->getEventTarget())));
    }

    //! The stream the client reads: the fake one behind the replay filter.
    deskflow::IStream *connection() const
    {
      return client.m_stream;
    }

    FakeEventQueue events;
    FakeStream *stream = new FakeStream;
    FakePlatform *platform;
    deskflow::Computer computer;
    StubSocketFactory *factory;
    Client client;
  };

private Q_SLOTS:
  void initTestCase();
  void sendRule_enterStayLeaveReenter_expectedSequence();
  void sendRule_fastPhaseThenBackoff();
  void sendRule_nothingOutsideWatch();
  void d2_backToWatch_releasesAllKeysOnce();
  void relay_forwardsEachInputAsUpstreamMessage();
  void returnToWatch_placesCursorInsideRememberedHit_onEachSide();
  void returnToWatch_cinnPositionWins();
  void releaseInput_liftsAllKeysAndOnlyTheMaskedButtons();
  void releaseInput_withNoMask_liftsKeysOnly();
  void localInputActivity_inWatch_isSentUpstream();
  void localInputActivity_inRelayAndOff_isNotSent();
  void localInputActivity_isRateLimited();
  void localInputActivity_afterReturningToWatch_sendsAtOnce();

private:
  // One of each per test program: the queue needs the arch layer, and the
  // input module reads the keyboard language through the app util.  Declared
  // before the slots, so the log and arch outlive every harness.
  Arch m_arch;
  Log m_log;
};

namespace {

//! Feed a UCTL message to the client proxy through the fake stream.  Every
//! parsed server message is answered with a no-op by the proxy.
void pushUctl(ClientEdgeSendTests::TestHarness &harness, uint8_t mode)
{
  harness.stream->push(std::string(kMsgULocalMode, 4) + std::string(1, static_cast<char>(mode)));
  QVERIFY(harness.events.dispatchEvent(Event(EventTypes::StreamInputReady, harness.connection()->getEventTarget())));
  QCOMPARE(harness.stream->takeWritten(), QByteArray("CNOP"));
}

//! Feed a CREL message (protocol 1.11) with a button mask to the client proxy.
void pushCrel(ClientEdgeSendTests::TestHarness &harness, uint16_t buttonMask)
{
  harness.stream->push(std::string(kMsgCReleaseInput, 4) + std::string(u16be(buttonMask).constData(), 2));
  QVERIFY(harness.events.dispatchEvent(Event(EventTypes::StreamInputReady, harness.connection()->getEventTarget())));
  harness.stream->takeWritten();
}

//! Deliver a LocalInputActivity event from the platform computer.
void postLocalActivity(ClientEdgeSendTests::TestHarness &harness)
{
  Event event(EventTypes::LocalInputActivity, harness.client.getEventTarget());
  QVERIFY(harness.events.dispatchEvent(event));
}

//! Deliver a LocalEdgeHit event from the platform computer.
void postEdgeHit(ClientEdgeSendTests::TestHarness &harness, Direction direction, int32_t x, int32_t y)
{
  auto *info = static_cast<deskflow::EdgeHitInfo *>(malloc(sizeof(deskflow::EdgeHitInfo)));
  info->direction = direction;
  info->x = x;
  info->y = y;
  Event event(EventTypes::LocalEdgeHit, harness.client.getEventTarget(), info);
  QVERIFY(harness.events.dispatchEvent(event));
  Event::deleteData(event);
}

//! Deliver a key event (down, up or repeat) from the platform computer.
void postKeyEvent(
    ClientEdgeSendTests::TestHarness &harness, EventTypes type, KeyID key, KeyModifierMask mask, KeyButton button,
    int32_t count
)
{
  auto *info = IKeyState::KeyInfo::alloc(key, mask, button, count);
  Event event(type, harness.client.getEventTarget(), info);
  QVERIFY(harness.events.dispatchEvent(event));
  delete info;
}

//! Deliver a mouse button event from the platform computer.
void postButtonEvent(ClientEdgeSendTests::TestHarness &harness, EventTypes type, ButtonID button)
{
  auto *info = IPrimaryComputer::ButtonInfo::alloc(button, 0);
  Event event(type, harness.client.getEventTarget(), info);
  QVERIFY(harness.events.dispatchEvent(event));
  free(info);
}

//! Deliver a relative motion event from the platform computer.
void postMotionEvent(ClientEdgeSendTests::TestHarness &harness, int32_t dx, int32_t dy)
{
  auto *info = IPrimaryComputer::MotionInfo::alloc(dx, dy);
  Event event(EventTypes::PrimaryComputerMotionOnSecondary, harness.client.getEventTarget(), info);
  QVERIFY(harness.events.dispatchEvent(event));
  free(info);
}

//! Deliver a wheel event from the platform computer.
void postWheelEvent(ClientEdgeSendTests::TestHarness &harness, int32_t xDelta, int32_t yDelta)
{
  auto *info = IPrimaryComputer::WheelInfo::alloc(xDelta, yDelta);
  Event event(EventTypes::PrimaryComputerWheel, harness.client.getEventTarget(), info);
  QVERIFY(harness.events.dispatchEvent(event));
  free(info);
}

} // namespace

void ClientEdgeSendTests::initTestCase()
{
  m_arch.init();
  (void)testAppUtil();
}

void ClientEdgeSendTests::sendRule_enterStayLeaveReenter_expectedSequence()
{
  TestHarness harness;
  pushUctl(harness, 0); // watch

  // entering the zone sends one hit
  postEdgeHit(harness, Direction::Left, 0, 300);
  QCOMPARE(harness.stream->takeWritten(), uedg(1, 0, 300));

  // staying inside sends nothing (until the resend timer fires)
  postEdgeHit(harness, Direction::Left, 0, 310);
  QVERIFY(harness.stream->takeWritten().isEmpty());

  // leaving sends one hit without a side
  postEdgeHit(harness, Direction::NoDirection, 5, 300);
  QCOMPARE(harness.stream->takeWritten(), uedg(0, 5, 300));

  // nothing further is sent after the leave
  harness.events.advance(2.0);
  QVERIFY(harness.stream->takeWritten().isEmpty());

  // re-entering after the leave reports a new hit at once
  postEdgeHit(harness, Direction::Left, 0, 320);
  QCOMPARE(harness.stream->takeWritten(), uedg(1, 0, 320));

  // and still suppresses repeated hits while inside
  postEdgeHit(harness, Direction::Left, 0, 330);
  QVERIFY(harness.stream->takeWritten().isEmpty());
  harness.events.advance(0.1);
  QCOMPARE(harness.stream->takeWritten(), uedg(1, 0, 330));
}

void ClientEdgeSendTests::sendRule_fastPhaseThenBackoff()
{
  TestHarness harness;
  pushUctl(harness, 0); // watch

  postEdgeHit(harness, Direction::Right, 1919, 500);
  QCOMPARE(harness.stream->takeWritten(), uedg(2, 1919, 500));

  // every 100 ms for the first second
  for (int i = 1; i <= 10; ++i) {
    harness.events.advance(0.1);
    QCOMPARE(harness.stream->takeWritten(), uedg(2, 1919, 500));
  }

  // then back off: 200, 400, 800, 1600, 2000 ms and stay at 2000
  harness.events.advance(0.1); // nothing before the next interval ends
  QVERIFY(harness.stream->takeWritten().isEmpty());
  harness.events.advance(0.1);
  QCOMPARE(harness.stream->takeWritten(), uedg(2, 1919, 500));
  harness.events.advance(0.4);
  QCOMPARE(harness.stream->takeWritten(), uedg(2, 1919, 500));
  harness.events.advance(0.8);
  QCOMPARE(harness.stream->takeWritten(), uedg(2, 1919, 500));
  harness.events.advance(1.6);
  QCOMPARE(harness.stream->takeWritten(), uedg(2, 1919, 500));
  harness.events.advance(2.0);
  QCOMPARE(harness.stream->takeWritten(), uedg(2, 1919, 500));
  harness.events.advance(2.0);
  QCOMPARE(harness.stream->takeWritten(), uedg(2, 1919, 500));

  // no interval has elapsed fully since the last resend
  harness.events.advance(1.9);
  QVERIFY(harness.stream->takeWritten().isEmpty());
}

void ClientEdgeSendTests::sendRule_nothingOutsideWatch()
{
  TestHarness harness;

  // the mode is Off after the handshake until the first UCTL arrives
  QVERIFY(harness.platform->localMode() == LocalMode::Off);
  postEdgeHit(harness, Direction::Left, 0, 300);
  postEdgeHit(harness, Direction::NoDirection, 0, 300);
  harness.events.advance(1.0);
  QVERIFY(harness.stream->takeWritten().isEmpty());

  // relay mode does not report hits either
  pushUctl(harness, 1);
  postEdgeHit(harness, Direction::Left, 0, 300);
  postEdgeHit(harness, Direction::NoDirection, 0, 300);
  harness.events.advance(1.0);
  QVERIFY(harness.stream->takeWritten().isEmpty());

  // back to watch: a leave without a hit is not reported
  pushUctl(harness, 0);
  postEdgeHit(harness, Direction::NoDirection, 0, 300);
  QVERIFY(harness.stream->takeWritten().isEmpty());

  // but a hit is
  postEdgeHit(harness, Direction::Left, 0, 300);
  QCOMPARE(harness.stream->takeWritten(), uedg(1, 0, 300));
}

void ClientEdgeSendTests::d2_backToWatch_releasesAllKeysOnce()
{
  TestHarness harness;
  pushUctl(harness, 0); // watch
  const int before = harness.platform->allKeysUpCount();

  // entering relay releases nothing
  pushUctl(harness, 1);
  QCOMPARE(harness.platform->allKeysUpCount(), before);

  // nor does a mode that stays as it is
  pushUctl(harness, 1);
  QCOMPARE(harness.platform->allKeysUpCount(), before);

  // back to watch: the keys are released, once
  pushUctl(harness, 0);
  QCOMPARE(harness.platform->allKeysUpCount(), before + 1);
  QVERIFY(harness.platform->localMode() == LocalMode::Watch);

  // a repeated watch mode releases nothing more
  pushUctl(harness, 0);
  QCOMPARE(harness.platform->allKeysUpCount(), before + 1);

  // the next round of relay ends the same way
  pushUctl(harness, 1);
  pushUctl(harness, 0);
  QCOMPARE(harness.platform->allKeysUpCount(), before + 2);
}

void ClientEdgeSendTests::relay_forwardsEachInputAsUpstreamMessage()
{
  TestHarness harness;

  // outside relay mode nothing is forwarded
  postKeyEvent(harness, EventTypes::KeyStateKeyDown, 0x61, 0x04, 0x1e, 1);
  postButtonEvent(harness, EventTypes::PrimaryComputerButtonDown, 4);
  postMotionEvent(harness, 1, 2);
  QVERIFY(harness.stream->takeWritten().isEmpty());

  pushUctl(harness, 0); // watch: hits only, no input forwarding
  postKeyEvent(harness, EventTypes::KeyStateKeyDown, 0x61, 0x04, 0x1e, 1);
  postButtonEvent(harness, EventTypes::PrimaryComputerButtonDown, 4);
  postMotionEvent(harness, 1, 2);
  postWheelEvent(harness, 1, 2);
  QVERIFY(harness.stream->takeWritten().isEmpty());

  pushUctl(harness, 1); // relay: every input event becomes one message
  postKeyEvent(harness, EventTypes::KeyStateKeyDown, 0x61, 0x04, 0x1e, 1);
  postKeyEvent(harness, EventTypes::KeyStateKeyUp, 0x61, 0x04, 0x1e, 1);
  postKeyEvent(harness, EventTypes::KeyStateKeyRepeat, 0x61, 0x04, 0x1e, 3);
  postButtonEvent(harness, EventTypes::PrimaryComputerButtonDown, 4);
  postButtonEvent(harness, EventTypes::PrimaryComputerButtonUp, 4);
  postMotionEvent(harness, 0x0102, 0x0304);
  postWheelEvent(harness, 0x0102, 0x0304);

  const QByteArray expected =
      QByteArray("UKEY") + u16be(0x61) + u16be(0x04) + u16be(0x1e) + u32be(2) + "en" +            // key down
      QByteArray("UKUP") + u16be(0x61) + u16be(0x04) + u16be(0x1e) +                              // key up
      QByteArray("UKRP") + u16be(0x61) + u16be(0x04) + u16be(3) + u16be(0x1e) + u32be(2) + "en" + // key repeat
      QByteArray("UMBD") + QByteArray(1, '\x04') +                                                // button down
      QByteArray("UMBU") + QByteArray(1, '\x04') +                                                // button up
      QByteArray("UMVR") + u16be(0x0102) + u16be(0x0304) +                                        // relative move
      QByteArray("UMWL") + u16be(0x0102) + u16be(0x0304);                                         // wheel
  QCOMPARE(harness.stream->takeWritten(), expected);

  // leaving relay mode stops the forwarding again
  pushUctl(harness, 0);
  postKeyEvent(harness, EventTypes::KeyStateKeyDown, 0x61, 0x04, 0x1e, 1);
  QVERIFY(harness.stream->takeWritten().isEmpty());
}

void ClientEdgeSendTests::returnToWatch_placesCursorInsideRememberedHit_onEachSide()
{
  const struct
  {
    Direction direction;
    int32_t hitX;
    int32_t hitY;
    int32_t expectedX;
    int32_t expectedY;
  } sides[] = {
      {Direction::Left, 0, 500, 1, 500},
      {Direction::Right, 1919, 500, 1918, 500},
      {Direction::Top, 800, 0, 800, 1},
      {Direction::Bottom, 800, 1079, 800, 1078},
  };

  for (const auto &side : sides) {
    TestHarness harness;
    pushUctl(harness, 0); // watch
    postEdgeHit(harness, side.direction, side.hitX, side.hitY);
    QVERIFY(!harness.stream->takeWritten().isEmpty());
    pushUctl(harness, 1); // relay: the cursor leaves this computer
    pushUctl(harness, 0); // back to watch: the cursor goes to the last hit

    QCOMPARE(harness.platform->cursorMoves().size(), static_cast<size_t>(1));
    const auto &move = harness.platform->cursorMoves().back();
    QCOMPARE(move.first, side.expectedX);
    QCOMPARE(move.second, side.expectedY);

    // the placed point lies inside the screen and outside the jump zone
    QVERIFY(move.first >= 0 && move.first < 1920);
    QVERIFY(move.second >= 0 && move.second < 1080);
    QVERIFY(move.first >= 1 && move.first <= 1918);
    QVERIFY(move.second >= 1 && move.second <= 1078);
  }
}

void ClientEdgeSendTests::returnToWatch_cinnPositionWins()
{
  TestHarness harness;
  pushUctl(harness, 0); // watch
  postEdgeHit(harness, Direction::Top, 800, 0);
  QVERIFY(!harness.stream->takeWritten().isEmpty());
  pushUctl(harness, 1); // relay
  pushUctl(harness, 0); // back to watch: placed one pixel inside the hit
  QCOMPARE(harness.platform->cursorMoves().size(), static_cast<size_t>(1));
  QCOMPARE(harness.platform->cursorMoves().back(), std::make_pair(800, 1));

  // an enter moves the cursor again to its own position, overriding the
  // placement
  harness.client.enter(300, 400, 0, 0, false);
  QCOMPARE(harness.platform->cursorMoves().size(), static_cast<size_t>(2));
  QCOMPARE(harness.platform->cursorMoves().back(), std::make_pair(300, 400));
}

void ClientEdgeSendTests::releaseInput_liftsAllKeysAndOnlyTheMaskedButtons()
{
  TestHarness harness;
  pushUctl(harness, 0); // watch
  const int before = harness.platform->allKeysUpCount();

  // bit 1 of the mask is the left mouse button
  pushCrel(harness, 0x0002);

  QCOMPARE(harness.platform->allKeysUpCount(), before + 1);
  QCOMPARE(harness.platform->buttonEvents().size(), static_cast<size_t>(1));
  QCOMPARE(harness.platform->buttonEvents().front(), std::make_pair(ButtonID(1), false));
  QVERIFY(harness.platform->localMode() == LocalMode::Watch);
}

void ClientEdgeSendTests::releaseInput_withNoMask_liftsKeysOnly()
{
  TestHarness harness;
  pushUctl(harness, 0); // watch
  const int before = harness.platform->allKeysUpCount();

  pushCrel(harness, 0x0000);

  QCOMPARE(harness.platform->allKeysUpCount(), before + 1);
  QVERIFY(harness.platform->buttonEvents().empty());
}

void ClientEdgeSendTests::localInputActivity_inWatch_isSentUpstream()
{
  TestHarness harness;
  pushUctl(harness, 0); // watch

  postLocalActivity(harness);
  QCOMPARE(harness.stream->takeWritten(), QByteArray("UACT"));
}

void ClientEdgeSendTests::localInputActivity_inRelayAndOff_isNotSent()
{
  TestHarness harness;

  // the mode is Off after the handshake until the first UCTL arrives
  postLocalActivity(harness);
  QVERIFY(harness.stream->takeWritten().isEmpty());

  // relay forwards each input event instead
  pushUctl(harness, 1);
  postLocalActivity(harness);
  QVERIFY(harness.stream->takeWritten().isEmpty());

  // only watch reports it
  pushUctl(harness, 0);
  postLocalActivity(harness);
  QCOMPARE(harness.stream->takeWritten(), QByteArray("UACT"));
}

void ClientEdgeSendTests::localInputActivity_isRateLimited()
{
  TestHarness harness;
  harness.client.m_upstreamInput.setClock([&harness]() { return harness.events.now(); });
  pushUctl(harness, 0); // watch

  // the first is sent at once, the second is held back inside the interval
  postLocalActivity(harness);
  QCOMPARE(harness.stream->takeWritten(), QByteArray("UACT"));
  harness.events.advance(0.03);
  postLocalActivity(harness);
  QVERIFY(harness.stream->takeWritten().isEmpty());

  // past the interval (50 ms) the next one goes out
  harness.events.advance(0.03);
  postLocalActivity(harness);
  QCOMPARE(harness.stream->takeWritten(), QByteArray("UACT"));
}

void ClientEdgeSendTests::localInputActivity_afterReturningToWatch_sendsAtOnce()
{
  TestHarness harness;
  harness.client.m_upstreamInput.setClock([&harness]() { return harness.events.now(); });
  pushUctl(harness, 0); // watch
  postLocalActivity(harness);
  QCOMPARE(harness.stream->takeWritten(), QByteArray("UACT"));

  // through relay and back: no time has passed, yet the report goes out
  pushUctl(harness, 1);
  postLocalActivity(harness);
  QVERIFY(harness.stream->takeWritten().isEmpty());
  pushUctl(harness, 0);
  postLocalActivity(harness);
  QCOMPARE(harness.stream->takeWritten(), QByteArray("UACT"));
}

QTEST_GUILESS_MAIN(ClientEdgeSendTests)
#include "ClientEdgeSendTests.moc"
