/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "FakeStreams.h"

#include "arch/Arch.h"
#include "base/Log.h"
#include "deskflow/ProtocolTypes.h"
#include "deskflow/ProtocolUtil.h"
#include "io/IOException.h"

#include <QTest>

namespace {

using deskflow::test::FakeEventQueue;
using deskflow::test::FakeStream;
using deskflow::test::FakeStreamPair;
using deskflow::test::kMaxEventsPerRound;
using deskflow::test::kMaxPumpRounds;

using Bytes = std::vector<uint8_t>;

const Bytes kInfoAck{'C', 'I', 'A', 'K'};
const Bytes kQueryInfo{'Q', 'I', 'N', 'F'};

Bytes readBytes(deskflow::IStream &stream, uint32_t size)
{
  Bytes bytes(size);
  const uint32_t n = stream.read(bytes.data(), size);
  bytes.resize(n);
  return bytes;
}

} // namespace

class FakeStreamsTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // Tests are run in order top to bottom
  void initTestCase();
  void pair_proxyWritesReachClient();
  void pair_clientWritesReachProxy();
  void unpairedStream_capturesWrites();
  void readMessage_isConsumed();
  void emptyStream_readMessageFails();
  void closedStream_dropsReadWrite();
  void peerClose_endsInput();
  void round_dispatchesPendingEvents();
  void round_stopsAtEventLimit();
  void pump_stopsWhenQuiet();
  void pump_stopsAtRoundLimit();
  void feedMessage_dispatchesToReader();
  void timer_firesOnlyAfterTimeAdvances();
  void repeatingTimer_firesAgainAndCanBeDeleted();

private:
  Arch m_arch;
  Log m_log;
};

void FakeStreamsTests::initTestCase()
{
  m_arch.init();
}

void FakeStreamsTests::pair_proxyWritesReachClient()
{
  FakeEventQueue events;
  FakeStreamPair pair(&events);

  ProtocolUtil::writef(&pair.proxySide(), kMsgCInfoAck);

  QVERIFY(!pair.proxySide().isReady());
  QVERIFY(pair.clientSide().getSize() == 4);
  QVERIFY(readBytes(pair.clientSide(), 8) == kInfoAck);
}

void FakeStreamsTests::pair_clientWritesReachProxy()
{
  FakeEventQueue events;
  FakeStreamPair pair(&events);

  pair.clientSide().write(kQueryInfo.data(), 4);

  QVERIFY(pair.proxySide().isReady());
  QVERIFY(readBytes(pair.proxySide(), 4) == kQueryInfo);
  QCOMPARE(pair.proxySide().read(nullptr, 4), 0u);
}

void FakeStreamsTests::unpairedStream_capturesWrites()
{
  FakeEventQueue events;
  FakeStream stream(&events);

  stream.write(kInfoAck.data(), 4);

  QVERIFY(stream.isReady() == false);
  QVERIFY(stream.takeWritten() == kInfoAck);
  QVERIFY(stream.takeWritten().empty());
}

void FakeStreamsTests::readMessage_isConsumed()
{
  FakeEventQueue events;
  FakeStreamPair pair(&events);

  ProtocolUtil::writef(&pair.clientSide(), kMsgDInfo, 0, 0, 1920, 1080, 0, 960, 540);
  int16_t x = -1;
  int16_t y = -1;
  int16_t w = -1;
  int16_t h = -1;
  int16_t dummy = -1;
  int16_t mx = -1;
  int16_t my = -1;

  QVERIFY(ProtocolUtil::readf(&pair.proxySide(), kMsgDInfo, &x, &y, &w, &h, &dummy, &mx, &my));

  QVERIFY(x == 0 && y == 0);
  QVERIFY(w == 1920 && h == 1080);
  QVERIFY(dummy == 0 && mx == 960 && my == 540);
  QVERIFY(pair.proxySide().getSize() == 0);
}

void FakeStreamsTests::emptyStream_readMessageFails()
{
  FakeEventQueue events;
  FakeStream stream(&events);
  int16_t value = 0;

  // readf() catches the end-of-stream exception of the protocol reader
  QVERIFY(!ProtocolUtil::readf(&stream, kMsgDInfo + 4, &value));
  QCOMPARE(value, 0);
  QCOMPARE(stream.read(nullptr, 4), 0u);
}

void FakeStreamsTests::closedStream_dropsReadWrite()
{
  int outputErrors = 0;
  FakeEventQueue events;
  FakeStream stream(&events);
  events.addHandler(EventTypes::StreamOutputError, stream.getEventTarget(), [&outputErrors](const auto &) {
    ++outputErrors;
  });
  stream.feed(kQueryInfo);
  stream.write(kInfoAck.data(), 4);

  stream.close();
  QCOMPARE(stream.read(nullptr, 4), 0u);
  stream.write(kInfoAck.data(), 4);
  stream.flush();
  const int dispatched = events.runRound();

  QVERIFY(stream.isReady() == false);
  QVERIFY(stream.getSize() == 0);
  QVERIFY(stream.takeWritten().empty());
  QCOMPARE(dispatched, 2);
  QCOMPARE(outputErrors, 1);
  QCOMPARE(events.runRound(), 0);
}

void FakeStreamsTests::peerClose_endsInput()
{
  int inputShutdowns = 0;
  FakeEventQueue events;
  FakeStreamPair pair(&events);
  events.addHandler(
      EventTypes::StreamInputShutdown, pair.clientSide().getEventTarget(),
      [&inputShutdowns](const auto &) { ++inputShutdowns; }
  );
  pair.clientSide().write(kQueryInfo.data(), 4);

  pair.proxySide().close();
  events.runRound();

  QVERIFY(pair.clientSide().isReady() == false);
  QCOMPARE(pair.clientSide().read(nullptr, 4), 0u);
  QCOMPARE(inputShutdowns, 1);
}

void FakeStreamsTests::round_dispatchesPendingEvents()
{
  int calls = 0;
  FakeEventQueue events;
  events.addHandler(EventTypes::ClientDisconnected, this, [&calls, &events](const auto &) {
    ++calls;
    events.addEvent(Event(EventTypes::ClientDisconnected, nullptr));
  });
  events.addHandler(EventTypes::ClientDisconnected, nullptr, [&calls](const auto &) { ++calls; });
  events.addEvent(Event(EventTypes::ClientDisconnected, this));

  QCOMPARE(events.runRound(), 2);
  QCOMPARE(calls, 2);
  QCOMPARE(events.runRound(), 0);
  QCOMPARE(calls, 2);
}

void FakeStreamsTests::round_stopsAtEventLimit()
{
  int calls = 0;
  FakeEventQueue events;
  events.addHandler(EventTypes::ClientDisconnected, this, [this, &calls, &events](const auto &) {
    ++calls;
    events.addEvent(Event(EventTypes::ClientDisconnected, this));
  });
  events.addEvent(Event(EventTypes::ClientDisconnected, this));

  QCOMPARE(events.runRound(), kMaxEventsPerRound);
  QCOMPARE(calls, kMaxEventsPerRound);
  QCOMPARE(events.runRound(), kMaxEventsPerRound);

  events.removeHandler(EventTypes::ClientDisconnected, this);
  QCOMPARE(events.pump(), 1);
}

void FakeStreamsTests::pump_stopsWhenQuiet()
{
  int calls = 0;
  FakeEventQueue events;
  events.addHandler(EventTypes::ClientDisconnected, this, [this, &calls, &events](const auto &) {
    if (++calls < 5) {
      events.addEvent(Event(EventTypes::ClientDisconnected, this));
    }
  });

  QCOMPARE(events.pump(), 0);
  events.addEvent(Event(EventTypes::ClientDisconnected, this));
  QCOMPARE(events.pump(), 5);
  QCOMPARE(calls, 5);
  QCOMPARE(events.runRound(), 0);
}

void FakeStreamsTests::pump_stopsAtRoundLimit()
{
  // each round is cut short and leaves one event for the next
  int calls = 0;
  FakeEventQueue events;
  events.addHandler(EventTypes::ClientDisconnected, this, [this, &calls, &events](const auto &) {
    ++calls;
    events.addEvent(Event(EventTypes::ClientDisconnected, this));
  });
  events.addEvent(Event(EventTypes::ClientDisconnected, this));

  QCOMPARE(events.pump(), kMaxEventsPerRound * kMaxPumpRounds);

  events.removeHandler(EventTypes::ClientDisconnected, this);
  QCOMPARE(events.pump(), 1);
}

void FakeStreamsTests::feedMessage_dispatchesToReader()
{
  int ready = 0;
  Bytes received;
  FakeEventQueue events;
  FakeStream stream(&events);
  events.addHandler(EventTypes::StreamInputReady, stream.getEventTarget(), [&ready, &received, &stream](const auto &) {
    ++ready;
    uint8_t code[4] = {};
    const uint32_t n = stream.read(code, 4);
    received.insert(received.end(), code, code + n);
  });

  QCOMPARE(deskflow::test::feedMessage(stream, kQueryInfo, events), 1);

  QCOMPARE(ready, 1);
  QVERIFY(received == kQueryInfo);
  QVERIFY(stream.getSize() == 0);
}

void FakeStreamsTests::timer_firesOnlyAfterTimeAdvances()
{
  int calls = 0;
  FakeEventQueue events;
  events.addHandler(EventTypes::Timer, this, [&calls](const auto &) { ++calls; });
  EventQueueTimer *timer = events.newOneShotTimer(3.0, this);

  QCOMPARE(events.runRound(), 0);
  events.advanceTime(2.9);
  QCOMPARE(events.runRound(), 0);
  QCOMPARE(calls, 0);

  events.advanceTime(0.2);
  QCOMPARE(events.runRound(), 1);
  QCOMPARE(calls, 1);
  QCOMPARE(events.timerCount(), 0);

  // the timer is gone, so this must not throw or fire
  events.deleteTimer(timer);
  events.advanceTime(10.0);
  QCOMPARE(events.runRound(), 0);
}

void FakeStreamsTests::repeatingTimer_firesAgainAndCanBeDeleted()
{
  int calls = 0;
  FakeEventQueue events;
  events.addHandler(EventTypes::Timer, this, [&calls](const auto &) { ++calls; });
  EventQueueTimer *timer = events.newTimer(1.0, this);
  QCOMPARE(events.timerCount(), 1);

  events.advanceTime(1.0);
  QCOMPARE(events.runRound(), 1);
  events.advanceTime(0.5);
  QCOMPARE(events.runRound(), 0);
  events.advanceTime(0.6);
  QCOMPARE(events.runRound(), 1);
  QCOMPARE(calls, 2);

  events.deleteTimer(timer);
  QCOMPARE(events.timerCount(), 0);
  events.advanceTime(10.0);
  QCOMPARE(events.runRound(), 0);
}

QTEST_MAIN(FakeStreamsTests)
#include "FakeStreamsTests.moc"
