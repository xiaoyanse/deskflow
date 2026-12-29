/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "server/ClientProxy1_8.h"
#include "server/ClientProxy1_9.h"

#include "FakeStreams.h"

#include "deskflow/AppUtil.h"

#include "arch/Arch.h"
#include "base/Log.h"
#include "deskflow/OptionTypes.h"
#include "deskflow/ProtocolTypes.h"
#include "deskflow/ProtocolUtil.h"

#include <QTest>

#include <algorithm>
#include <cstdint>
#include <vector>

using deskflow::test::FakeEventQueue;
using deskflow::test::FakeStream;

namespace {

//! The 1.8 constructor reads the keyboard layouts through the app util.
class TestAppUtil : public AppUtil
{
public:
  int run() override
  {
    return 0;
  }

  std::vector<std::string> getKeyboardLayoutList() override
  {
    return {"en"};
  }

  std::string getCurrentLanguageCode() override
  {
    return "en";
  }
};

// The 1.4 and later constructors assert a non-null server but only store it.
Server *const kServer = reinterpret_cast<Server *>(1);

constexpr double kTodayRate = 3.0;
constexpr double kTodayAlarm = 9.0;
constexpr double kPinnedAlarm = 6.0;
constexpr double kConfiguredRate = 5.0;
constexpr double kConfiguredAlarm = 15.0;
constexpr uint32_t kConfiguredHeartbeatMs = 5000;
constexpr uint32_t kPinnedHeartbeatMs = 2000;

//! The durations handed to the timers, in the order they were created.
class TimingQueue : public FakeEventQueue
{
public:
  EventQueueTimer *newTimer(double duration, void *target) override
  {
    m_rates.push_back(duration);
    return FakeEventQueue::newTimer(duration, target);
  }

  EventQueueTimer *newOneShotTimer(double duration, void *target) override
  {
    m_alarms.push_back(duration);
    return FakeEventQueue::newOneShotTimer(duration, target);
  }

  const std::vector<double> &rates() const
  {
    return m_rates;
  }
  const std::vector<double> &alarms() const
  {
    return m_alarms;
  }

private:
  std::vector<double> m_rates;
  std::vector<double> m_alarms;
};

//! One keep alive rate and the alarm it came with.
struct TimerValue
{
  double rate = 0.0;
  double alarm = 0.0;
};
bool operator==(const TimerValue &a, const TimerValue &b)
{
  return a.rate == b.rate && a.alarm == b.alarm;
}
using TimerValues = std::vector<TimerValue>;

//! The options of the last set options message the proxy wrote.
OptionsList lastSentOptions(FakeStream &stream, IEventQueue &events)
{
  const auto written = stream.takeWritten();
  const char *code = kMsgDSetOptions;
  const auto begin = std::search(written.begin(), written.end(), code, code + 4);
  if (begin == written.end()) {
    return OptionsList();
  }

  FakeStream reader(&events);
  reader.feed(std::vector<uint8_t>(begin + 4, written.end()));
  OptionsList options;
  if (!ProtocolUtil::readf(&reader, kMsgDSetOptions + 4, &options)) {
    return OptionsList();
  }
  return options;
}

//! The heartbeat value of \p options, or zero when it has none.
uint32_t heartbeatOf(const OptionsList &options)
{
  for (size_t i = 0; i + 1 < options.size(); i += 2) {
    if (options[i] == kOptionHeartbeat) {
      return options[i + 1];
    }
  }
  return 0;
}

} // namespace

class ClientProxy1_9HeartbeatTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // Tests are run in order top to bottom
  void initTestCase();
  void proxy19_unpinned_handsProxy18ValuesToTheTimers();
  void proxy19_pinned_isFixedWhenSet();
  void proxy19_pinned_staysFixedWhenOptionsAreSet();
  void proxy19_pinned_staysFixedWhenOptionsAreReset();
  void proxy19_pinAfterOptions_replacesConfiguredRate();
  void proxy19_unpin_followsTheOptionsAgain();
  void proxy19_unpinned_sendsNoPinnedHeartbeat();
  void proxy18_getsTodaysRates();
  void proxy18_sendsTheHeartbeatItIsGiven();

private:
  Arch m_arch;
  Log m_log;
};

void ClientProxy1_9HeartbeatTests::initTestCase()
{
  // the proxy logs, and the log needs the architecture layer
  m_arch.init();
  // the 1.8 constructor reads the keyboard layouts through AppUtil::instance()
  static TestAppUtil appUtil;
}

//! Runs \p proxy through the options the server sends and returns what went
//! to the timers: after the first options, after a configured heartbeat and
//! after a reset.
template <typename Proxy> TimerValues valuesFor(Proxy &proxy, const TimingQueue &queue)
{
  TimerValues values;
  proxy.resetOptions();
  values.push_back({queue.rates().back(), queue.alarms().back()});
  proxy.setOptions(OptionsList{kOptionHeartbeat, kConfiguredHeartbeatMs});
  values.push_back({queue.rates().back(), queue.alarms().back()});
  proxy.resetOptions();
  values.push_back({queue.rates().back(), queue.alarms().back()});
  return values;
}

void ClientProxy1_9HeartbeatTests::proxy19_unpinned_handsProxy18ValuesToTheTimers()
{
  TimerValues proxy19;
  {
    TimingQueue queue;
    // the proxy takes ownership of the stream
    auto *stream = new FakeStream(&queue);
    ClientProxy1_9 proxy("client", stream, kServer, &queue);
    // no timer is armed until the options are sent, as with a 1.8 proxy
    QVERIFY(queue.rates().empty());
    QVERIFY(queue.alarms().empty());
    proxy19 = valuesFor(proxy, queue);
  }

  TimerValues proxy18;
  {
    TimingQueue queue;
    auto *stream = new FakeStream(&queue);
    ClientProxy1_8 proxy("client", stream, kServer, &queue);
    QVERIFY(queue.rates().empty());
    QVERIFY(queue.alarms().empty());
    proxy18 = valuesFor(proxy, queue);
  }

  // a 1.9 proxy that the server did not pin is a 1.8 proxy
  QVERIFY(proxy19 == proxy18);
  QCOMPARE(proxy19[0].rate, kTodayRate);
  QCOMPARE(proxy19[0].alarm, kTodayAlarm);
  QCOMPARE(proxy19[1].rate, kConfiguredRate);
  QCOMPARE(proxy19[1].alarm, kConfiguredAlarm);
  QCOMPARE(proxy19[2].rate, kTodayRate);
  QCOMPARE(proxy19[2].alarm, kTodayAlarm);
}

void ClientProxy1_9HeartbeatTests::proxy19_pinned_isFixedWhenSet()
{
  TimingQueue queue;
  auto *stream = new FakeStream(&queue);
  ClientProxy1_9 proxy("client", stream, kServer, &queue);

  proxy.setKeepAlivePinned(true);

  QCOMPARE(queue.rates().back(), kTodayRate);
  QCOMPARE(queue.alarms().back(), kPinnedAlarm);
}

void ClientProxy1_9HeartbeatTests::proxy19_pinned_staysFixedWhenOptionsAreSet()
{
  TimingQueue queue;
  auto *stream = new FakeStream(&queue);
  ClientProxy1_9 proxy("client", stream, kServer, &queue);
  proxy.setKeepAlivePinned(true);
  stream->takeWritten();

  proxy.setOptions(OptionsList{kOptionHeartbeat, kConfiguredHeartbeatMs});

  QCOMPARE(queue.rates().back(), kTodayRate);
  QCOMPARE(queue.alarms().back(), kPinnedAlarm);
  // the proxy hands the option on untouched; the server puts the 2 s in
  QCOMPARE(heartbeatOf(lastSentOptions(*stream, queue)), kConfiguredHeartbeatMs);
}

void ClientProxy1_9HeartbeatTests::proxy19_pinned_staysFixedWhenOptionsAreReset()
{
  TimingQueue queue;
  auto *stream = new FakeStream(&queue);
  ClientProxy1_9 proxy("client", stream, kServer, &queue);
  proxy.setKeepAlivePinned(true);
  proxy.setOptions(OptionsList{kOptionHeartbeat, kConfiguredHeartbeatMs});

  proxy.resetOptions();

  QCOMPARE(queue.rates().back(), kTodayRate);
  QCOMPARE(queue.alarms().back(), kPinnedAlarm);
}

void ClientProxy1_9HeartbeatTests::proxy19_pinAfterOptions_replacesConfiguredRate()
{
  TimingQueue queue;
  auto *stream = new FakeStream(&queue);
  ClientProxy1_9 proxy("client", stream, kServer, &queue);
  proxy.setOptions(OptionsList{kOptionHeartbeat, kConfiguredHeartbeatMs});

  // pinning after the options were sent replaces the configured rate at once
  proxy.setKeepAlivePinned(true);
  QCOMPARE(queue.rates().back(), kTodayRate);
  QCOMPARE(queue.alarms().back(), kPinnedAlarm);

  // a repeated call changes nothing
  const auto rates = queue.rates();
  proxy.setKeepAlivePinned(true);
  QCOMPARE(queue.rates().size(), rates.size());
}

void ClientProxy1_9HeartbeatTests::proxy19_unpin_followsTheOptionsAgain()
{
  TimingQueue queue;
  auto *stream = new FakeStream(&queue);
  ClientProxy1_9 proxy("client", stream, kServer, &queue);
  proxy.setKeepAlivePinned(true);

  proxy.setKeepAlivePinned(false);
  stream->takeWritten();

  // the options sent after that set the rate, as for a proxy never pinned
  proxy.setOptions(OptionsList{kOptionHeartbeat, kConfiguredHeartbeatMs});
  QCOMPARE(queue.rates().back(), kConfiguredRate);
  QCOMPARE(queue.alarms().back(), kConfiguredAlarm);

  proxy.resetOptions();
  QCOMPARE(queue.rates().back(), kTodayRate);
  QCOMPARE(queue.alarms().back(), kTodayAlarm);
}

void ClientProxy1_9HeartbeatTests::proxy19_unpinned_sendsNoPinnedHeartbeat()
{
  TimingQueue queue;
  auto *stream = new FakeStream(&queue);
  ClientProxy1_9 proxy("client", stream, kServer, &queue);
  stream->takeWritten();

  // only the server puts the pinned rate into the options, and only when the
  // setting is on: an unpinned proxy never adds it by itself
  proxy.setOptions(OptionsList{kOptionHeartbeat, kConfiguredHeartbeatMs});
  OptionsList options = lastSentOptions(*stream, queue);
  QCOMPARE(options.size(), static_cast<size_t>(2));
  QCOMPARE(heartbeatOf(options), kConfiguredHeartbeatMs);
  QVERIFY(std::find(options.begin(), options.end(), kPinnedHeartbeatMs) == options.end());
}

void ClientProxy1_9HeartbeatTests::proxy18_getsTodaysRates()
{
  TimingQueue queue;
  auto *stream = new FakeStream(&queue);
  ClientProxy1_8 proxy("client", stream, kServer, &queue);

  // a 1.8 proxy arms no timer until the server sends its options; the first
  // options carry no heartbeat, the configured one comes as a later change
  proxy.resetOptions();

  QCOMPARE(queue.rates().back(), kTodayRate);
  QCOMPARE(queue.alarms().back(), kTodayAlarm);

  proxy.setOptions(OptionsList{kOptionHeartbeat, kConfiguredHeartbeatMs});

  QCOMPARE(queue.rates().back(), kConfiguredRate);
  QCOMPARE(queue.alarms().back(), kConfiguredAlarm);

  proxy.resetOptions();

  QCOMPARE(queue.rates().back(), kTodayRate);
  QCOMPARE(queue.alarms().back(), kTodayAlarm);
}

void ClientProxy1_9HeartbeatTests::proxy18_sendsTheHeartbeatItIsGiven()
{
  TimingQueue queue;
  auto *stream = new FakeStream(&queue);
  ClientProxy1_8 proxy("client", stream, kServer, &queue);
  stream->takeWritten();

  // the server hands a 1.8 proxy the configured heartbeat, unchanged
  proxy.setOptions(OptionsList{kOptionHeartbeat, kConfiguredHeartbeatMs});

  QCOMPARE(heartbeatOf(lastSentOptions(*stream, queue)), kConfiguredHeartbeatMs);
}

QTEST_MAIN(ClientProxy1_9HeartbeatTests)

#include "ClientProxy1_9HeartbeatTests.moc"
