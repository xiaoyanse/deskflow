/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "FakeAppUtil.h"
#include "FakeStreams.h"
#include "RealServerFixture.h"

#include "arch/Arch.h"
#include "base/Log.h"
#include "deskflow/ProtocolTypes.h"
#include "deskflow/OptionTypes.h"
#include "deskflow/ProtocolUtil.h"
#include "server/ClientProxy1_0.h"
#include "server/ClientProxy1_10.h"
#include "server/ClientProxy1_8.h"
#include "server/ClientProxy1_9.h"
#include "server/ClientProxyUnknown.h"

#include "../shared/FileMessageWire.h"

#include <QTest>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace {

std::vector<uint8_t> asBytes(const std::string &text)
{
  return std::vector<uint8_t>(text.begin(), text.end());
}

using deskflow::test::FakeAppUtil;
using deskflow::test::FakeEventQueue;
using deskflow::test::FakeStream;
using deskflow::test::Kind;
using deskflow::test::RealServerFixture;
using namespace deskflow::filetransfer;
using namespace deskflow::test;

// The 1.4 and later constructors assert a non-null server but only store it.
Server *const kServer = reinterpret_cast<Server *>(1);
constexpr uint32_t kConfiguredHeartbeatMs = 5000;

using Messages = RecordingMessages<ClientProxyFileMessages>;

//! A 1.10 proxy after its handshake, on a fake stream.
struct Harness
{
  explicit Harness(bool enabled) : proxy(new ClientProxy1_10("client", stream, kServer, &events))
  {
    // the constructor asks for the shape; drop what it wrote
    static_cast<FakeStream *>(proxy->getStream())->takeWritten();
    proxy->setFileMessages(&received);
    proxy->setFileTransferEnabled(enabled);
    // the shape message completes the handshake; later messages go to
    // parseMessage, where a shape message raises an event
    feed(infoMessage());
    QCOMPARE(events.runRound(), 0);
    // the shape message raises an event when it is parsed, which tells a test
    // that the stream was where that message starts
    events.addHandler(EventTypes::ComputerShapeChanged, proxy->getEventTarget(), [this](const auto &) { ++shapes; });
  }

  // the proxy takes ownership of the stream
  ~Harness()
  {
    delete proxy;
  }

  //! Feeds \p bytes as one arrival and returns the events dispatched.
  int feed(const std::string &bytes)
  {
    const std::vector<uint8_t> raw(bytes.begin(), bytes.end());
    return feedMessage(*static_cast<FakeStream *>(proxy->getStream()), raw, events);
  }

  FakeEventQueue events;
  FakeStream *stream = new FakeStream(&events);
  Messages received;
  ClientProxy1_10 *proxy;
  int shapes = 0;
};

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

//! What \p proxy hands to the timers through the options the server sends.
template <typename Proxy> TimerValues valuesFor(Proxy &proxy, TimingQueue &queue)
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

//! A message and the shape message behind it, in one arrival.
std::string withTrailer(const std::string &bytes)
{
  return followedBy(bytes, infoMessage());
}

} // namespace

class ClientProxy1_10Tests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void initTestCase();
  void eachCode_isHandedOverWithItsFieldsAndTheNextMessageStillParses();
  void featureOff_fileMessagesAreConsumedToTheEndAndDropped();
  void featureOn_switchPauseIsHandedOver();
  void featureOff_switchPauseIsStillHandedOver();
  void badMessages_areConsumedToTheEndAndDropped();
  void withoutReceiver_fileMessagesAreConsumed();
  void badLengthBeyondTheHardLimit_endsTheConnection();
  void truncatedFileMessage_endsTheConnection();
  void keepAlivePin_isUnchangedFromThe19Proxy();
  void sends_matchTheEncoder();
  void fileList_isWhatItWasFor110_whateverTheCells();
  void offerWithATarget_isSentInFourFields();
  void helloMinor_picksTheProxyAndRecordsThePeerVersion();
  void proxyBeforeHello_reportsAnUnknownPeerVersion();

private:
  // One of each per test program: the proxies log and read the keyboard
  // layouts through the app util.  Declared before the slots, so they outlive
  // every harness.
  Arch m_arch;
  Log m_log;
  FakeAppUtil m_appUtil;
};

void ClientProxy1_10Tests::initTestCase()
{
  m_arch.init();
}

void ClientProxy1_10Tests::eachCode_isHandedOverWithItsFieldsAndTheNextMessageStillParses()
{
  Harness harness(true);
  std::string all;
  for (const auto &sample : goodMessages()) {
    // every message is followed by a shape message, as the peer's next message
    all += withTrailer(sample.bytes);
  }
  harness.feed(all);
  QCOMPARE(harness.shapes, 11);
  checkGoodFields(harness.received);
}

void ClientProxy1_10Tests::featureOff_fileMessagesAreConsumedToTheEndAndDropped()
{
  Harness harness(false);
  std::string all;
  for (const auto &sample : goodMessages()) {
    if (sample.kind == Kind::Pause) {
      continue;
    }
    all += withTrailer(sample.bytes);
  }
  harness.feed(all);
  QCOMPARE(harness.shapes, 10);
  QCOMPARE(harness.received.received().size(), static_cast<size_t>(0));
}

void ClientProxy1_10Tests::featureOn_switchPauseIsHandedOver()
{
  Harness harness(true);
  harness.feed(withTrailer(message(SwitchPauseMsg{45})));
  QCOMPARE(harness.received.received().size(), static_cast<size_t>(1));
  QCOMPARE(harness.received.as<SwitchPauseMsg>(0).leaseSeconds, static_cast<uint16_t>(45));
}

void ClientProxy1_10Tests::featureOff_switchPauseIsStillHandedOver()
{
  Harness harness(false);
  harness.feed(withTrailer(message(SwitchPauseMsg{0})));
  QCOMPARE(harness.received.received().size(), static_cast<size_t>(1));
  QCOMPARE(harness.received.as<SwitchPauseMsg>(0).leaseSeconds, static_cast<uint16_t>(0));
}

void ClientProxy1_10Tests::badMessages_areConsumedToTheEndAndDropped()
{
  for (const auto &sample : badMessages()) {
    Harness harness(true);
    harness.feed(withTrailer(sample.bytes));
    // the message is not a protocol error, and the shape message behind it is
    // parsed, so the stream is where the next message starts
    QVERIFY2(harness.shapes == 1, sample.name);
    QVERIFY2(harness.received.received().empty(), sample.name);
  }
}

void ClientProxy1_10Tests::withoutReceiver_fileMessagesAreConsumed()
{
  // no receiver and the feature on: nothing is handed over, nothing breaks
  Harness harness(true);
  harness.proxy->setFileMessages(nullptr);
  harness.feed(withTrailer(message(FileOfferMsg{7, 1, 2, "a.txt"})));
  harness.feed(withTrailer(message(SwitchPauseMsg{5})));
  // both shape messages were parsed and nothing could be handed over
  QCOMPARE(harness.shapes, 2);
  QCOMPARE(harness.received.received().size(), static_cast<size_t>(0));
}

void ClientProxy1_10Tests::badLengthBeyondTheHardLimit_endsTheConnection()
{
  // a length the protocol tools never read is not consumed for the peer: the
  // proxy lets the protocol error through and the connection ends
  Harness harness(true);
  int disconnected = 0;
  harness.events.addHandler(
      EventTypes::ClientProxyDisconnected, harness.proxy->getEventTarget(), [&](const auto &) { ++disconnected; }
  );
  const std::string huge = toolMessage("%4i", PROTOCOL_MAX_STRING_LENGTH + 1);
  harness.feed(withTrailer(toolMessage("FTOF%4i%4i%4i", 0U, 0U, 0U) + huge));
  QVERIFY2(disconnected == 1, std::to_string(disconnected).c_str());
  QVERIFY2(harness.shapes == 0, std::to_string(harness.shapes).c_str());
  QCOMPARE(harness.received.received().size(), static_cast<size_t>(0));
}

void ClientProxy1_10Tests::truncatedFileMessage_endsTheConnection()
{
  Harness harness(true);
  int disconnected = 0;
  harness.events.addHandler(
      EventTypes::ClientProxyDisconnected, harness.proxy->getEventTarget(), [&](const auto &) { ++disconnected; }
  );
  auto incomplete = message(FileOfferMsg{7, 1, 2, "name"});
  incomplete.pop_back();
  harness.feed(incomplete);
  QCOMPARE(disconnected, 1);
  QVERIFY(harness.received.received().empty());
}

void ClientProxy1_10Tests::keepAlivePin_isUnchangedFromThe19Proxy()
{
  for (const bool pinned : {false, true}) {
    TimerValues of19;
    TimerValues of110;
    {
      TimingQueue queue;
      // the proxies take ownership of their streams
      auto *stream = new FakeStream(&queue);
      ClientProxy1_9 proxy("client", stream, kServer, &queue);
      proxy.setKeepAlivePinned(pinned);
      of19 = valuesFor(proxy, queue);
    }
    {
      TimingQueue queue;
      auto *stream = new FakeStream(&queue);
      ClientProxy1_10 proxy("client", stream, kServer, &queue);
      proxy.setKeepAlivePinned(pinned);
      of110 = valuesFor(proxy, queue);
    }
    QCOMPARE(of19.size(), static_cast<size_t>(3));
    // the reverse control switch decides the pin; the file transfer switch
    // plays no part, on or off
    QVERIFY(of110 == of19);
  }
}

void ClientProxy1_10Tests::sends_matchTheEncoder()
{
  Harness harness(true);
  auto *stream = static_cast<FakeStream *>(harness.proxy->getStream());
  stream->takeWritten();
  for (const auto &sample : goodMessages()) {
    switch (sample.kind) {
    case Kind::Offer:
      harness.proxy->sendFileOffer(FileOfferMsg{7, 2, 0x01020304u, "notes.txt"});
      break;
    case Kind::Accept:
      harness.proxy->sendFileAccept(FileAcceptMsg{7, 1, 16});
      break;
    case Kind::Query:
      harness.proxy->sendFileQuery(FileQueryMsg{});
      break;
    case Kind::List:
      harness.proxy->sendFileList(FileListMsg{2, 0x05, {"alpha", "beta"}});
      break;
    case Kind::Pause:
      harness.proxy->sendSwitchPause(SwitchPauseMsg{30});
      break;
    case Kind::Update:
      harness.proxy->sendWindowUpdate(WindowUpdateMsg{7, 0});
      break;
    case Kind::Cancel:
      harness.proxy->sendFileCancel(FileCancelMsg{7, 2});
      break;
    case Kind::Chunk:
      harness.proxy->sendFileChunk(FileChunkMsg{7, 3, "abcde"});
      break;
    case Kind::Ack:
      harness.proxy->sendFileAck(FileAckMsg{7, 3});
      break;
    case Kind::DataEnd: {
      std::vector<uint8_t> digest(DigestBytes);
      for (size_t i = 0; i < digest.size(); ++i) {
        digest[i] = static_cast<uint8_t>(i);
      }
      harness.proxy->sendFileDataEnd(FileDataEndMsg{7, 4, digest});
      break;
    }
    case Kind::Result:
      harness.proxy->sendFileResult(FileResultMsg{7, 0, "notes (1).txt"});
      break;
    }
    const auto written = stream->takeWritten();
    const std::string sent(written.begin(), written.end());
    QVERIFY2(sent == sample.bytes, (std::string("sent bytes differ for ") + sample.name).c_str());
  }
}

void ClientProxy1_10Tests::helloMinor_picksTheProxyAndRecordsThePeerVersion()
{
  for (const int minor : {8, 9, 10}) {
    // the unknown proxy asks the server for its protocol name, and the proxies
    // need a non-null server
    RealServerFixture fixture;
    FakeEventQueue &events = fixture.events();
    auto *stream = new FakeStream(&events);
    ClientProxyUnknown unknown(stream, 10.0, &fixture.server(), &events);

    // the hello back of the peer carries its version
    const std::string name = "peer";
    // "Barrier" is the default protocol name of the hello
    const std::string hello = toolMessage(
        (std::string("Barrier") + kMsgHelloBackArgs).c_str(), kProtocolMajorVersion, static_cast<int16_t>(minor), &name
    );
    feedMessage(*stream, asBytes(hello), events);
    // the hello was read: the proxy owns the stream now
    QVERIFY2(unknown.getStream() == nullptr, std::to_string(minor).c_str());
    // the proxy has asked for the shape; its answer makes it ready
    feedMessage(*stream, asBytes(infoMessage()), events);
    events.pump();

    ClientProxy *ready = unknown.orphanClientProxy();
    QVERIFY(ready != nullptr);
    auto *versioned = dynamic_cast<ClientProxy1_0 *>(ready);
    QVERIFY(versioned != nullptr);
    QCOMPARE(versioned->peerMinorVersion(), static_cast<int16_t>(minor));

    // 1.8 and 1.9 keep the classes they had; only 1.10 is the new one
    const bool isNew = dynamic_cast<ClientProxy1_10 *>(ready) != nullptr;
    QVERIFY(isNew == (minor == 10));
    QVERIFY((dynamic_cast<ClientProxy1_9 *>(ready) != nullptr) == (minor >= 9));
    delete ready;
  }
}

void ClientProxy1_10Tests::proxyBeforeHello_reportsAnUnknownPeerVersion()
{
  FakeEventQueue events;
  // the proxy takes ownership of the stream
  auto *stream = new FakeStream(&events);
  ClientProxy1_10 proxy("client", stream, kServer, &events);
  QCOMPARE(proxy.peerMinorVersion(), ClientProxy1_0::kPeerVersionUnknown);
}

void ClientProxy1_10Tests::offerWithATarget_isSentInFourFields()
{
  // the target is a field of 1.11 only: a 1.10 proxy leaves it out, whoever
  // set it, and never reads one
  Harness harness(true);
  static_cast<FakeStream *>(harness.proxy->getStream())->takeWritten();
  harness.proxy->sendFileOffer(FileOfferMsg{7, 2, 0x01020304u, "notes.txt", "gamma"});
  QCOMPARE(
      static_cast<FakeStream *>(harness.proxy->getStream())->takeWritten(),
      asBytes(message(FileOfferMsg{7, 2, 0x01020304u, "notes.txt"}))
  );
}

void ClientProxy1_10Tests::fileList_isWhatItWasFor110_whateverTheCells()
{
  Harness harness(true);
  auto *stream = static_cast<FakeStream *>(harness.proxy->getStream());
  stream->takeWritten();

  // the bytes are written out here as they have been since 1.10
  harness.proxy->sendFileList(FileListMsg{2, 0x05, {"alpha", "beta"}});
  QCOMPARE(stream->takeWritten(), asBytes(plainListBytes()));

  // cells are for a peer of 1.11: a peer of 1.10 is sent the list it always
  // read, and none of what it would read past
  harness.proxy->sendFileList(FileListMsg{2, 0x05, {"alpha", "beta"}, {{}, {1, -1, true}}, {0, 2, true}});
  QCOMPARE(stream->takeWritten(), asBytes(plainListBytes()));
}

QTEST_MAIN(ClientProxy1_10Tests)
#include "ClientProxy1_10Tests.moc"
