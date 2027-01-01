/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "FakeAppUtil.h"
#include "FakeStreams.h"
#include "RealServerFixture.h"

#include "../shared/ClipboardPasteWire.h"

#include "arch/Arch.h"
#include "base/Log.h"
#include "deskflow/ProtocolTypes.h"
#include "deskflow/clipboardpaste/PasteFeature.h"
#include "server/ClientProxy1_0.h"
#include "server/ClientProxy1_10.h"
#include "server/ClientProxy1_11.h"
#include "server/ClientProxy1_12.h"
#include "server/ClientProxyUnknown.h"

#include <QTest>

#include <cstdint>
#include <memory>
#include <utility>
#include <string>
#include <vector>

namespace {

using deskflow::test::FakeAppUtil;
using deskflow::test::FakeEventQueue;
using deskflow::test::FakeStream;
using deskflow::test::RealServerFixture;
using namespace deskflow::clipboardpaste;
namespace paste = deskflow::test::paste;

// The 1.4 and later constructors assert a non-null server but only store it.
Server *const kServer = reinterpret_cast<Server *>(1);

//! A message written with the protocol tools: \p format and its arguments.
template <typename... Args> std::string wire(const char *format, const Args &...args)
{
  deskflow::test::WireStream stream;
  ProtocolUtil::writef(&stream, format, args...);
  return stream.takeWritten();
}

std::vector<uint8_t> asBytes(const std::string &text)
{
  return std::vector<uint8_t>(text.begin(), text.end());
}

//! A proxy of the class a peer of 1.\p peerMinor gets, after its handshake.
struct Harness
{
  //! The proxy of the class a peer of 1.\p peerMinor gets, on \p queue and
  //! with \p server, which the clipboard receive path asks for its limit.
  Harness(FakeEventQueue &queue, Server *server, int peerMinor)
      : queue(queue), stream(new FakeStream(&queue)),
        proxy(peerMinor >= 12 ? new ClientProxy1_12("client", stream, server, &queue)
                              : new ClientProxy1_11("client", stream, server, &queue))
  {
    static_cast<FakeStream *>(proxy->getStream())->takeWritten();
    static_cast<ClientProxy1_0 *>(proxy)->setPeerVersion(static_cast<int16_t>(peerMinor));
    feed(deskflow::test::infoMessage());
    QCOMPARE(queue.runRound(), 0);
    queue.addHandler(EventTypes::ComputerShapeChanged, proxy->getEventTarget(), [this](const auto &) { ++shapes; });
    // the shape message was answered: what the test reads starts here
    take();
  }

  ~Harness()
  {
    delete proxy;
  }

  //! Feeds \p bytes as one arrival and returns the events dispatched.
  int feed(const std::string &bytes)
  {
    return feedMessage(*stream, asBytes(bytes), queue);
  }

  //! Everything written since the last take.
  std::string take()
  {
    const auto written = stream->takeWritten();
    return std::string(written.begin(), written.end());
  }

  //! The primary sends \p text and \p fileRef to this secondary.
  std::unique_ptr<Clipboard> send(const std::string &text, const std::string &fileRef)
  {
    proxy->setClipboardDirty(kClipboardClipboard, true);
    proxy->setClipboard(kClipboardClipboard, paste::makeClipboard(text, fileRef).get());
    queue.pump();
    const std::string written = take();
    lastWritten = written;
    return paste::receivedClipboard(written);
  }

  FakeEventQueue &queue;
  FakeStream *stream;
  ClientProxy1_10 *proxy;
  int shapes = 0;
  std::string lastWritten;
};

//! Whether the reference reached the secondary in what it was sent.
bool referenceSent(const std::unique_ptr<Clipboard> &wire, const std::string &raw)
{
  wire->open(0);
  const bool has = wire->has(IClipboard::Format::FileRef) && paste::carriesToken(raw);
  wire->close();
  return has;
}

//! Where the 1.12 proxy hands a request over.
struct Requests : ClientProxyPasteMessages
{
  void pasteRequest(const PasteRequestMsg &msg) override
  {
    got.push_back(msg);
  }
  void pasteInvalid(const PasteInvalidMsg &) override
  {
    // the cases here ask for requests only
  }
  std::vector<PasteRequestMsg> got;
};

//! Where the 1.12 proxy hands a refusal of its own request over.
struct Refusals : ClientProxyPasteMessages
{
  void pasteRequest(const PasteRequestMsg &) override
  {
    // the cases here ask for refusals only
  }
  void pasteInvalid(const PasteInvalidMsg &msg) override
  {
    got.push_back(msg);
  }
  std::vector<PasteInvalidMsg> got;
};

struct HelloResult
{
  int16_t offeredMinor = 0;
  int16_t peerMinor = 0;
  bool is12 = false;
  bool ok = false;
};

//! Runs the hello of a peer that answers 1.\p peerMinor.
HelloResult helloWith(int peerMinor)
{
  HelloResult result;
  // the unknown proxy asks the server for its protocol name, and the proxies
  // need a non-null server
  RealServerFixture fixture;
  FakeEventQueue &events = fixture.events();
  auto *stream = new FakeStream(&events);
  ClientProxyUnknown unknown(stream, 10.0, &fixture.server(), &events);

  // what the primary offered this peer
  const auto offered = stream->takeWritten();
  deskflow::test::WireStream hello;
  hello.push(std::string(offered.begin(), offered.end()));
  std::string protocol;
  int16_t major = 0;
  if (!ProtocolUtil::readf(&hello, kMsgHello, &protocol, &major, &result.offeredMinor) || major != kProtocolMajorVersion) {
    return result;
  }

  // the hello back of the peer carries its version
  const std::string name = "peer";
  const std::string helloBack = wire(
      (std::string("Barrier") + kMsgHelloBackArgs).c_str(), kProtocolMajorVersion, static_cast<int16_t>(peerMinor), &name
  );
  feedMessage(*stream, asBytes(helloBack), events);
  if (unknown.getStream() != nullptr) {
    return result;
  }
  // the proxy has asked for the shape; its answer makes it ready
  feedMessage(*stream, asBytes(deskflow::test::infoMessage()), events);
  events.pump();

  ClientProxy *ready = unknown.orphanClientProxy();
  if (ready == nullptr) {
    return result;
  }
  const auto *versioned = dynamic_cast<ClientProxy1_0 *>(ready);
  result.is12 = dynamic_cast<ClientProxy1_12 *>(ready) != nullptr;
  result.peerMinor = versioned != nullptr ? versioned->peerMinorVersion() : -1;
  result.ok = true;
  delete ready;
  return result;
}

} // namespace

class ClipboardPasteServerTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void initTestCase();
  void cleanup();

  // negotiation
  void hello_switchOn_offers12_andTakesThe12Proxy();
  void hello_switchOn_peerOn11_getsThe11ProxyAndItsVersion();
  void hello_switchOff_offers11_whateverThePeerSays();

  // G2 and G4: the primary to each secondary, each time
  void primaryToSecondary_theReferenceGoesToOneSecondaryAndNotTheOther();
  void primaryToSecondary_switchedOffMidConnection_stopsSendingTheReference();
  void secondaryToPrimary_theReferenceIsDroppedBelow12();

  // the messages of the client proxy
  void refusal_isSentOnlyToA12ConnectionWithTheSwitchOn();
  void refusal_sourceBusyTooLargeUnreadable_isWrittenAsItsDigit();
  void request_isHandedOverWhileOn();
  void request_withBadValues_isDroppedAndTheNextMessageParses();
  void request_whileOff_isConsumedAndNotHandedOver();

  // the refusal of the request this computer sent
  void refusal_ofTheSource_isHandedOverWhileOn_andTheConnectionStays();
  void refusal_ofTheSource_everyReason_isHandedOverAsItsReason();
  void refusal_ofTheSource_withBadValues_isDroppedAndTheNextMessageParses();
  void refusal_ofTheSource_withoutAReceiver_isConsumed();
  void refusal_ofTheSource_whileOff_isConsumedAndNotHandedOver();

private:
  Arch m_arch;
  Log m_log;
  FakeAppUtil m_appUtil;
};

void ClipboardPasteServerTests::initTestCase()
{
  m_arch.init();
  setEnabled(false);
}

void ClipboardPasteServerTests::cleanup()
{
  setEnabled(false);
}

void ClipboardPasteServerTests::hello_switchOn_offers12_andTakesThe12Proxy()
{
  setEnabled(true);
  const HelloResult result = helloWith(12);
  QVERIFY(result.ok);
  QCOMPARE(result.offeredMinor, static_cast<int16_t>(12));
  QCOMPARE(result.peerMinor, static_cast<int16_t>(12));
  QVERIFY(result.is12);
}

void ClipboardPasteServerTests::hello_switchOn_peerOn11_getsThe11ProxyAndItsVersion()
{
  setEnabled(true);
  const HelloResult result = helloWith(11);
  QVERIFY(result.ok);
  QCOMPARE(result.offeredMinor, static_cast<int16_t>(12));
  QCOMPARE(result.peerMinor, static_cast<int16_t>(11));
  QVERIFY(!result.is12);
}

void ClipboardPasteServerTests::hello_switchOff_offers11_whateverThePeerSays()
{
  setEnabled(false);
  for (const int peerMinor : {12, 11, 10}) {
    const HelloResult result = helloWith(peerMinor);
    QVERIFY2(result.ok, std::to_string(peerMinor).c_str());
    QCOMPARE(result.offeredMinor, static_cast<int16_t>(11));
    // an answer above the offered version is met as the offered one
    QCOMPARE(result.peerMinor, static_cast<int16_t>(peerMinor < 11 ? peerMinor : 11));
    QVERIFY(!result.is12);
  }
}

void ClipboardPasteServerTests::primaryToSecondary_theReferenceGoesToOneSecondaryAndNotTheOther()
{
  setEnabled(true);
  // two secondaries are up: one on 1.12, and an older one that joined later
  FakeEventQueue events;
  Harness latest(events, kServer, 12);
  Harness lateOld(events, kServer, 11);
  QVERIFY(referenceSent(latest.send("hello", paste::sampleBody()), latest.lastWritten));
  // the same cached clipboard reaches the old one without the reference
  const auto oldWire = lateOld.send("hello", paste::sampleBody());
  oldWire->open(0);
  QVERIFY(oldWire->has(IClipboard::Format::Text));
  QVERIFY(!referenceSent(oldWire, lateOld.lastWritten));
  oldWire->close();

  // the switch off: the 1.12 secondary gets nothing either, on the same connection
  setEnabled(false);
  QVERIFY(!referenceSent(latest.send("hello", paste::sampleBody()), latest.lastWritten));
}

void ClipboardPasteServerTests::primaryToSecondary_switchedOffMidConnection_stopsSendingTheReference()
{
  setEnabled(true);
  FakeEventQueue events;
  Harness h(events, kServer, 12);
  QVERIFY(referenceSent(h.send("hello", paste::sampleBody()), h.lastWritten));

  // the connection stays on 1.12; the switch is read again at each send
  setEnabled(false);
  QVERIFY(!referenceSent(h.send("hello", paste::sampleBody()), h.lastWritten));
}

void ClipboardPasteServerTests::secondaryToPrimary_theReferenceIsDroppedBelow12()
{
  const std::string wire = paste::clipboardWire(kClipboardClipboard, paste::marshalled("hello", paste::sampleBody()));
  // a real server: the receive path asks it for the clipboard size limit
  const auto received = [&](int peerMinor) {
    RealServerFixture fixture;
    Harness h(fixture.events(), &fixture.server(), peerMinor);
    h.feed(wire);
    Clipboard held;
    h.proxy->getClipboard(kClipboardClipboard, &held);
    held.open(0);
    const bool text = held.has(IClipboard::Format::Text);
    const bool reference = held.has(IClipboard::Format::FileRef);
    held.close();
    return std::pair<bool, bool>{text, reference};
  };
  setEnabled(true);
  QCOMPARE(received(12), (std::pair<bool, bool>{true, true}));
  // below 1.12 the format is unknown here, whatever the switch says
  QCOMPARE(received(11), (std::pair<bool, bool>{true, false}));
  QCOMPARE(received(10), (std::pair<bool, bool>{true, false}));
  setEnabled(false);
  QCOMPARE(received(12), (std::pair<bool, bool>{true, false}));
}

void ClipboardPasteServerTests::refusal_isSentOnlyToA12ConnectionWithTheSwitchOn()
{
  const PasteInvalidMsg refusal{77, PasteRefusal::Expired};
  const std::string expected = std::string("FPIV", 4) + wire("%4i%1i", 77u, 1u);

  setEnabled(false);
  FakeEventQueue events;
  Harness off(events, kServer, 12);
  static_cast<ClientProxy1_12 *>(off.proxy)->sendPasteInvalid(refusal);
  QVERIFY(off.take().empty());

  setEnabled(true);
  Harness on(events, kServer, 12);
  static_cast<ClientProxy1_12 *>(on.proxy)->sendPasteInvalid(refusal);
  QCOMPARE(on.take(), expected);

  // an 1.11 peer has no proxy that knows the message; the gate closes too
  Harness old(events, kServer, 11);
  QVERIFY(!wireCarriesPaste(static_cast<ClientProxy1_0 *>(old.proxy)->peerMinorVersion()));
  QVERIFY(wireCarriesPaste(static_cast<ClientProxy1_0 *>(on.proxy)->peerMinorVersion()));
}

void ClipboardPasteServerTests::refusal_sourceBusyTooLargeUnreadable_isWrittenAsItsDigit()
{
  const struct
  {
    PasteRefusal reason;
    uint32_t digit;
  } cases[] = {{PasteRefusal::Busy, 5}, {PasteRefusal::TooLarge, 6}, {PasteRefusal::Unreadable, 7}};
  setEnabled(true);
  for (const auto &c : cases) {
    FakeEventQueue events;
    Harness h(events, kServer, 12);
    static_cast<ClientProxy1_12 *>(h.proxy)->sendPasteInvalid(PasteInvalidMsg{77, c.reason});
    QCOMPARE(h.take(), std::string("FPIV", 4) + wire("%4i%1i", 77u, c.digit));
  }
}

void ClipboardPasteServerTests::request_isHandedOverWhileOn()
{
  FakeEventQueue events;
  Harness h(events, kServer, 12);
  Requests requests;
  static_cast<ClientProxy1_12 *>(h.proxy)->setPasteMessages(&requests);

  setEnabled(true);
  h.feed(wire(kMsgFPasteRequest, 77u, 2u, 1u, 2u, 3u, 4u) + deskflow::test::infoMessage());
  QCOMPARE(requests.got.size(), static_cast<size_t>(1));
  QCOMPARE(requests.got[0], (PasteRequestMsg{77, 2, {{1, 2, 3, 4}}}));
  QCOMPARE(h.shapes, 1);
}

void ClipboardPasteServerTests::request_withBadValues_isDroppedAndTheNextMessageParses()
{
  FakeEventQueue events;
  Harness h(events, kServer, 12);
  Requests requests;
  static_cast<ClientProxy1_12 *>(h.proxy)->setPasteMessages(&requests);

  setEnabled(true);
  // a zero token, then a zero transfer id: each is read to its end
  h.feed(wire(kMsgFPasteRequest, 7u, 1u, 0u, 0u, 0u, 0u) + deskflow::test::infoMessage());
  h.feed(wire(kMsgFPasteRequest, 0u, 1u, 1u, 1u, 1u, 1u) + deskflow::test::infoMessage());
  QVERIFY(requests.got.empty());
  QCOMPARE(h.shapes, 2);
}

void ClipboardPasteServerTests::request_whileOff_isConsumedAndNotHandedOver()
{
  FakeEventQueue events;
  Harness h(events, kServer, 12);
  Requests requests;
  static_cast<ClientProxy1_12 *>(h.proxy)->setPasteMessages(&requests);

  setEnabled(false);
  h.feed(wire(kMsgFPasteRequest, 77u, 2u, 1u, 2u, 3u, 4u) + deskflow::test::infoMessage());
  QVERIFY(requests.got.empty());
  QCOMPARE(h.shapes, 1);
}

void ClipboardPasteServerTests::refusal_ofTheSource_isHandedOverWhileOn_andTheConnectionStays()
{
  FakeEventQueue events;
  Harness h(events, kServer, 12);
  Refusals refusals;
  static_cast<ClientProxy1_12 *>(h.proxy)->setPasteMessages(&refusals);

  setEnabled(true);
  h.feed(wire(kMsgFPasteInvalid, 77u, 2u) + deskflow::test::infoMessage());
  QCOMPARE(refusals.got.size(), static_cast<size_t>(1));
  QCOMPARE(refusals.got[0], (PasteInvalidMsg{77, PasteRefusal::Used}));
  // the ordinary message behind the refusal still parses: the connection lives
  QCOMPARE(h.shapes, 1);
}

void ClipboardPasteServerTests::refusal_ofTheSource_everyReason_isHandedOverAsItsReason()
{
  const struct
  {
    uint32_t digit;
    PasteRefusal reason;
  } cases[] = {
      {1, PasteRefusal::Expired},
      {2, PasteRefusal::Used},
      {3, PasteRefusal::Changed},
      {4, PasteRefusal::SourceOff},
      {5, PasteRefusal::Busy},
      {6, PasteRefusal::TooLarge},
      {7, PasteRefusal::Unreadable}
  };
  for (const auto &c : cases) {
    FakeEventQueue events;
    Harness h(events, kServer, 12);
    Refusals refusals;
    static_cast<ClientProxy1_12 *>(h.proxy)->setPasteMessages(&refusals);

    setEnabled(true);
    h.feed(wire(kMsgFPasteInvalid, 91u, c.digit) + deskflow::test::infoMessage());
    QCOMPARE(refusals.got.size(), static_cast<size_t>(1));
    QCOMPARE(refusals.got[0], (PasteInvalidMsg{91, c.reason}));
    QCOMPARE(h.shapes, 1);
  }
}

void ClipboardPasteServerTests::refusal_ofTheSource_withBadValues_isDroppedAndTheNextMessageParses()
{
  FakeEventQueue events;
  Harness h(events, kServer, 12);
  Refusals refusals;
  static_cast<ClientProxy1_12 *>(h.proxy)->setPasteMessages(&refusals);

  setEnabled(true);
  // a zero transfer id, then a reason outside the enumeration: each is read
  // to its end, and the ordinary message behind each one still parses
  h.feed(wire(kMsgFPasteInvalid, 0u, 2u) + deskflow::test::infoMessage());
  h.feed(wire(kMsgFPasteInvalid, 7u, 8u) + deskflow::test::infoMessage());
  QVERIFY(refusals.got.empty());
  QCOMPARE(h.shapes, 2);
}

void ClipboardPasteServerTests::refusal_ofTheSource_withoutAReceiver_isConsumed()
{
  FakeEventQueue events;
  Harness h(events, kServer, 12);

  setEnabled(true);
  h.feed(wire(kMsgFPasteInvalid, 77u, 2u) + deskflow::test::infoMessage());
  QCOMPARE(h.shapes, 1);
}

void ClipboardPasteServerTests::refusal_ofTheSource_whileOff_isConsumedAndNotHandedOver()
{
  FakeEventQueue events;
  Harness h(events, kServer, 12);
  Refusals refusals;
  static_cast<ClientProxy1_12 *>(h.proxy)->setPasteMessages(&refusals);

  setEnabled(false);
  h.feed(wire(kMsgFPasteInvalid, 77u, 2u) + deskflow::test::infoMessage());
  QVERIFY(refusals.got.empty());
  QCOMPARE(h.shapes, 1);
}

QTEST_MAIN(ClipboardPasteServerTests)

#include "ClipboardPasteServerTests.moc"
