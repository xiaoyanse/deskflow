/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "ClientTestFakes.h"

#include "../shared/ClipboardPasteWire.h"

#include "arch/Arch.h"
#include "base/Event.h"
#include "base/Log.h"
#include "client/Client.h"
#include "client/ServerProxy1_11.h"
#include "client/ServerProxy1_12.h"
#include "deskflow/Computer.h"
#include "deskflow/ProtocolTypes.h"
#include "deskflow/clipboardpaste/PasteFeature.h"

#include <QTest>

#include <deque>
#include <memory>
#include <string>

namespace {

using deskflow::test::FakeEventQueue;
using deskflow::test::FakePlatform;
using deskflow::test::StubSocketFactory;
using deskflow::test::TestAppUtil;
using namespace deskflow::clipboardpaste;
namespace paste = deskflow::test::paste;

TestAppUtil &testAppUtil()
{
  static TestAppUtil util;
  return util;
}

//! A queue that keeps what was posted, as the base one does, and hands over
//! the chunks of a clipboard when the test asks: nothing is dispatched while a
//! message is still being parsed.
class ChunkQueue : public FakeEventQueue
{
public:
  void addEvent(Event &&event) override
  {
    m_pending.emplace_back(std::move(event));
  }

  //! Delivers what was posted with \p type; the rest stays.
  void deliver(EventTypes type)
  {
    for (auto it = m_pending.begin(); it != m_pending.end();) {
      if (it->getType() == type) {
        Event event = std::move(*it);
        it = m_pending.erase(it);
        dispatchEvent(event);
        Event::deleteData(event);
      } else {
        ++it;
      }
    }
  }

private:
  std::deque<Event> m_pending;
};

//! A platform whose clipboard is set by the test and records what is set on it.
class ClipboardPlatform : public FakePlatform
{
public:
  using FakePlatform::FakePlatform;

  bool getClipboard(ClipboardID, IClipboard *clipboard) const override
  {
    return IClipboard::copy(clipboard, &m_owned);
  }

  bool setClipboard(ClipboardID, const IClipboard *clipboard) override
  {
    // enabling the secondary makes it grab the clipboards with a null one
    if (clipboard == nullptr) {
      ++grabs;
      return true;
    }
    return IClipboard::copy(&m_lastSet, clipboard);
  }

  mutable Clipboard m_owned;
  mutable Clipboard m_lastSet;
  mutable int grabs = 0;
};

//! Whether \p bytes holds the code of a paste message anywhere.
bool holdsPasteMessage(const std::string &bytes)
{
  return bytes.find(kMsgFPasteRequest, 0, 4) != std::string::npos ||
         bytes.find(kMsgFPasteInvalid, 0, 4) != std::string::npos;
}

//! \p bytes for a failure message: the length, then each byte as two hex digits.
std::string shown(const std::string &bytes)
{
  std::string out = std::to_string(bytes.size()) + " bytes:";
  const char *digits = "0123456789abcdef";
  for (const char c : bytes) {
    out += ' ';
    out += digits[(c >> 4) & 0xf];
    out += digits[c & 0xf];
  }
  return out;
}

} // namespace

//! Reached by the private send and setup paths of Client.
class ClipboardPasteGateTests : public QObject
{
  Q_OBJECT

  //! A client over a fake stream that negotiated 1.\p minor, handshake done.
  struct Harness
  {
    explicit Harness(int minor)
        : platform(new ClipboardPlatform(&events)), // ~Computer deletes the platform
          computer(platform, &events),
          factory(new StubSocketFactory()), // ~Client deletes the factory
          client(&events, "stub", NetworkAddress(), factory, &computer)
    {
      client.m_stream = stream;
      QVERIFY(client.setupComputer(static_cast<int16_t>(minor)));
      QVERIFY(client.m_server != nullptr);
      // the connect path resets these, and it is skipped here: without that a
      // reused Client would take its first clipboard for one it already sent
      for (ClipboardID id = 0; id < kClipboardEnd; ++id) {
        client.m_timeClipboard[id] = 0;
        client.m_sentClipboard[id] = false;
      }
      stream->push(std::string(kMsgDSetOptions, 4) + deskflow::test::toolMessage("%4i", 0));
      QVERIFY(events.dispatchEvent(Event(EventTypes::StreamInputReady, client.m_stream->getEventTarget())));
      stream->takeWritten();
    }

    //! What the stream holds, as a clipboard; it must be DCLP messages.
    std::unique_ptr<Clipboard> sent()
    {
      const std::string written = paste::bytes(stream->takeWritten());
      lastWritten = written;
      return paste::receivedClipboard(written);
    }

    //! Feeds \p bytes as one arrival.
    void feed(const std::string &bytes)
    {
      stream->push(bytes);
      QVERIFY(events.dispatchEvent(Event(EventTypes::StreamInputReady, client.m_stream->getEventTarget())));
    }

    //! Feeds \p bytes and the grab of a clipboard behind it; the grab is what
    //! shows the proxy found where the next message starts. Returns how many
    //! grabs the platform got on top of those it had.
    int feedWithGrab(const std::string &bytes)
    {
      // enabling the secondary grabs each of its clipboards once
      const int before = platform->grabs;
      feed(bytes + deskflow::test::toolMessage(kMsgCClipboard, static_cast<uint32_t>(kClipboardClipboard), 0u));
      return platform->grabs - before;
    }

    //! Puts \p text and \p fileRef on the platform clipboard and makes the client send it.
    std::unique_ptr<Clipboard> sendFrom(
        const std::string &text, const std::string &fileRef, IClipboard::Time time = 3
    )
    {
      platform->m_owned.unmarshall(paste::marshalled(text, fileRef), time);
      client.sendClipboard(kClipboardClipboard);
      events.deliver(EventTypes::ClipboardSending);
      return sent();
    }

    ChunkQueue events;
    deskflow::test::FakeStream *stream = new deskflow::test::FakeStream;
    ClipboardPlatform *platform;
    deskflow::Computer computer;
    StubSocketFactory *factory;
    Client client;
    std::string lastWritten;
  };

  //! Runs the hello of a server that speaks 1.\p serverMinor; fills the hello
  //! back minor and tells whether the proxy is the 1.12 one.
  static bool hello(int serverMinor, int16_t &minor, bool &is12)
  {
    FakeEventQueue events;
    auto *stream = new deskflow::test::FakeStream;
    auto *platform = new FakePlatform(&events);
    deskflow::Computer computer(platform, &events);
    auto *factory = new StubSocketFactory();
    Client client(&events, "stub", NetworkAddress(), factory, &computer);
    client.m_stream = stream;
    client.setupConnection();
    stream->push(deskflow::test::toolMessage(
        (std::string("Barrier") + kMsgHelloArgs).c_str(), kProtocolMajorVersion, static_cast<int16_t>(serverMinor)));
    if (!events.dispatchEvent(Event(EventTypes::StreamInputReady, client.m_stream->getEventTarget())) ||
        client.m_server == nullptr) {
      return false;
    }
    is12 = dynamic_cast<ServerProxy1_12 *>(client.m_server) != nullptr;
    deskflow::test::WireStream back;
    back.push(paste::bytes(stream->takeWritten()));
    std::string protocol;
    int16_t major = 0;
    std::string name;
    return ProtocolUtil::readf(&back, kMsgHelloBack, &protocol, &major, &minor, &name) && major == kProtocolMajorVersion;
  }

  //! Where the 1.12 proxy hands a refusal over.
  struct Refusals : ServerProxyPasteMessages
  {
    void pasteInvalid(const PasteInvalidMsg &msg) override
    {
      got.push_back(msg);
    }
    std::vector<PasteInvalidMsg> got;
  };

private Q_SLOTS:
  void initTestCase();
  void cleanup();

  // negotiation
  void hello_bothOn_negotiates12AndBuildsThe12Proxy();
  void hello_clientOff_negotiates11WhateverTheServerSays();
  void hello_oldServer_keepsItsVersion();
  void hello_serverOff_negotiates11AndBuildsThe11Proxy();

  // G1: a secondary to the primary
  void secondaryToPrimary_sendsTheReferenceOnlyOnA12ConnectionWithTheSwitchOn();
  void secondaryToPrimary_switchedOffMidConnection_stopsSendingTheReference();

  // the client receiving
  void primaryToSecondary_theReferenceIsDroppedBelow12AndKeptOn12();

  // the messages of the client proxy
  void pasteRequest_isSentOnlyWhileOn_andCarriesItsFields();
  void refusal_isHandedOverWhileOn();
  void refusal_withBadValues_isDroppedAndTheNextMessageParses();
  void refusal_withSourceBusyTooLargeUnreadable_isHandedOverWithItsReason();
  void refusal_withReason8_isDroppedAndTheNextMessageParses();
  void refusal_whileOff_isConsumedAndNotHandedOver();

private:
  Arch m_arch;
  Log m_log;
};

void ClipboardPasteGateTests::initTestCase()
{
  m_arch.init();
  (void)testAppUtil();
  setEnabled(false);
}

void ClipboardPasteGateTests::cleanup()
{
  setEnabled(false);
}

void ClipboardPasteGateTests::hello_bothOn_negotiates12AndBuildsThe12Proxy()
{
  setEnabled(true);
  int16_t minor = 0;
  bool is12 = false;
  QVERIFY(hello(12, minor, is12));
  QCOMPARE(minor, static_cast<int16_t>(12));
  QVERIFY(is12);
}

void ClipboardPasteGateTests::hello_clientOff_negotiates11WhateverTheServerSays()
{
  setEnabled(false);
  for (const int serverMinor : {12, 11}) {
    int16_t minor = 99;
    bool is12 = true;
    QVERIFY2(hello(serverMinor, minor, is12), std::to_string(serverMinor).c_str());
    QCOMPARE(minor, static_cast<int16_t>(11));
    QVERIFY(!is12);
  }
}

void ClipboardPasteGateTests::hello_oldServer_keepsItsVersion()
{
  setEnabled(true);
  for (const int serverMinor : {11, 10}) {
    int16_t minor = 0;
    bool is12 = true;
    QVERIFY(hello(serverMinor, minor, is12));
    QCOMPARE(minor, static_cast<int16_t>(serverMinor));
    QVERIFY(!is12);
  }
}

void ClipboardPasteGateTests::hello_serverOff_negotiates11AndBuildsThe11Proxy()
{
  // a switched-off server says 1.11, whatever the switch of the client is
  for (const bool on : {true, false}) {
    setEnabled(on);
    int16_t minor = 0;
    bool is12 = true;
    QVERIFY(hello(11, minor, is12));
    QCOMPARE(minor, static_cast<int16_t>(11));
    QVERIFY(!is12);
  }
}

void ClipboardPasteGateTests::secondaryToPrimary_sendsTheReferenceOnlyOnA12ConnectionWithTheSwitchOn()
{
  // the negotiated version does not move with the switch: only the bytes do
  const auto check = [](std::unique_ptr<Harness> owned, int negotiated, bool expectReference) {
    Harness &h = *owned;
    QCOMPARE(h.client.negotiatedMinorVersion(), static_cast<int16_t>(negotiated));
    const auto wire = h.sendFrom("hello", paste::sampleBody());
    wire->open(0);
    QVERIFY(wire->has(IClipboard::Format::Text));
    QCOMPARE(wire->get(IClipboard::Format::Text), std::string("hello"));
    QCOMPARE(wire->has(IClipboard::Format::FileRef), expectReference);
    QCOMPARE(paste::carriesToken(h.lastWritten), expectReference);
    wire->close();
    // 90 bytes of clipboard with the reference, 17 without; the chunks add 44
    QCOMPARE(h.lastWritten.size(), expectReference ? size_t{134} : size_t{61});
  };
  setEnabled(true);
  check(std::make_unique<Harness>(12), 12, true);
  check(std::make_unique<Harness>(11), 11, false);
  setEnabled(false);
  check(std::make_unique<Harness>(12), 12, false);
  check(std::make_unique<Harness>(11), 11, false);
}

void ClipboardPasteGateTests::secondaryToPrimary_switchedOffMidConnection_stopsSendingTheReference()
{
  setEnabled(true);
  Harness h(12);
  const auto first = h.sendFrom("hello", paste::sampleBody());
  first->open(0);
  QVERIFY(first->has(IClipboard::Format::FileRef));
  first->close();

  setEnabled(false);
  // a new timestamp: the client drops a repeat of what it sent by time, which
  // is its existing behaviour
  const auto second = h.sendFrom("hello", paste::sampleBody(), 4);
  second->open(0);
  QVERIFY(second->has(IClipboard::Format::Text));
  QVERIFY(!second->has(IClipboard::Format::FileRef));
  second->close();
  QVERIFY(!paste::carriesToken(h.lastWritten));
}

void ClipboardPasteGateTests::primaryToSecondary_theReferenceIsDroppedBelow12AndKeptOn12()
{
  const std::string wire = paste::clipboardWire(kClipboardClipboard, paste::marshalled("hello", paste::sampleBody()));
  setEnabled(true);
  {
    Harness h(12);
    h.feed(wire);
    h.platform->m_lastSet.open(0);
    QVERIFY(h.platform->m_lastSet.has(IClipboard::Format::FileRef));
    h.platform->m_lastSet.close();
  }
  for (const bool on : {true, false}) {
    setEnabled(on);
    Harness h(11);
    h.feed(wire);
    h.platform->m_lastSet.open(0);
    QVERIFY(h.platform->m_lastSet.has(IClipboard::Format::Text));
    QVERIFY(!h.platform->m_lastSet.has(IClipboard::Format::FileRef));
    h.platform->m_lastSet.close();
  }
  {
    setEnabled(false);
    Harness h(12);
    h.feed(wire);
    h.platform->m_lastSet.open(0);
    QVERIFY(!h.platform->m_lastSet.has(IClipboard::Format::FileRef));
    h.platform->m_lastSet.close();
  }
}

void ClipboardPasteGateTests::pasteRequest_isSentOnlyWhileOn_andCarriesItsFields()
{
  Harness h(12);
  auto *proxy = dynamic_cast<ServerProxy1_12 *>(h.client.m_server);
  QVERIFY(proxy != nullptr);
  const PasteRequestMsg request{77, 2, {{1, 2, 3, 4}}};

  setEnabled(false);
  proxy->sendPasteRequest(request);
  QVERIFY(paste::bytes(h.stream->takeWritten()).empty());

  setEnabled(true);
  proxy->sendPasteRequest(request);
  QCOMPARE(paste::bytes(h.stream->takeWritten()), std::string("FPRQ", 4) + deskflow::test::toolMessage(
      "%4i%4i%4i%4i%4i%4i", 77u, 2u, 1u, 2u, 3u, 4u));
}

void ClipboardPasteGateTests::refusal_isHandedOverWhileOn()
{
  Harness h(12);
  auto *proxy = dynamic_cast<ServerProxy1_12 *>(h.client.m_server);
  QVERIFY(proxy != nullptr);
  Refusals refusals;
  proxy->setPasteMessages(&refusals);

  setEnabled(true);
  QCOMPARE(h.feedWithGrab(deskflow::test::toolMessage(kMsgFPasteInvalid, 77u, 2u)), 1);
  QCOMPARE(refusals.got.size(), static_cast<size_t>(1));
  QCOMPARE(refusals.got[0], (PasteInvalidMsg{77, PasteRefusal::Used}));
}

void ClipboardPasteGateTests::refusal_withBadValues_isDroppedAndTheNextMessageParses()
{
  Harness h(12);
  auto *proxy = dynamic_cast<ServerProxy1_12 *>(h.client.m_server);
  QVERIFY(proxy != nullptr);
  Refusals refusals;
  proxy->setPasteMessages(&refusals);

  setEnabled(true);
  // id 0, then a reason outside the enumeration: both read to their end
  // each bad refusal is read to its end: the grab behind each one still arrives
  QCOMPARE(h.feedWithGrab(deskflow::test::toolMessage(kMsgFPasteInvalid, 0u, 2u)), 1);
  QCOMPARE(h.feedWithGrab(deskflow::test::toolMessage(kMsgFPasteInvalid, 7u, 9u)), 1);
  QVERIFY(refusals.got.empty());
  QVERIFY(h.client.isConnected());
}

void ClipboardPasteGateTests::refusal_withSourceBusyTooLargeUnreadable_isHandedOverWithItsReason()
{
  Harness h(12);
  auto *proxy = dynamic_cast<ServerProxy1_12 *>(h.client.m_server);
  QVERIFY(proxy != nullptr);
  Refusals refusals;
  proxy->setPasteMessages(&refusals);

  // what a source writes for busy, too large and unreadable: the digit on the wire
  const struct
  {
    uint32_t digit;
    PasteRefusal reason;
  } cases[] = {{5, PasteRefusal::Busy}, {6, PasteRefusal::TooLarge}, {7, PasteRefusal::Unreadable}};
  setEnabled(true);
  for (const auto &c : cases) {
    // the refusal alone: read to its end, and no paste message is answered. What
    // else the client writes on an arrival is the business of the older protocol
    // and is not judged here; a failure shows the bytes.
    h.feed(deskflow::test::toolMessage(kMsgFPasteInvalid, 91u, c.digit));
    const std::string answered = paste::bytes(h.stream->takeWritten());
    QVERIFY2(!holdsPasteMessage(answered), shown(answered).c_str());
    QCOMPARE(refusals.got.size(), static_cast<size_t>(1));
    QCOMPARE(refusals.got[0], (PasteInvalidMsg{91, c.reason}));
    // the grab behind it shows the proxy found where the next message starts
    QCOMPARE(h.feedWithGrab(std::string()), 1);
    refusals.got.clear();
  }
  QVERIFY(h.client.isConnected());
}

void ClipboardPasteGateTests::refusal_withReason8_isDroppedAndTheNextMessageParses()
{
  Harness h(12);
  auto *proxy = dynamic_cast<ServerProxy1_12 *>(h.client.m_server);
  QVERIFY(proxy != nullptr);
  Refusals refusals;
  proxy->setPasteMessages(&refusals);

  setEnabled(true);
  // the refusal alone is read to its end without a paste message in answer; the
  // grab behind it shows the proxy found where the next message starts
  h.feed(deskflow::test::toolMessage(kMsgFPasteInvalid, 91u, 8u));
  const std::string answered = paste::bytes(h.stream->takeWritten());
  QVERIFY2(!holdsPasteMessage(answered), shown(answered).c_str());
  QVERIFY(refusals.got.empty());
  QCOMPARE(h.feedWithGrab(std::string()), 1);
  QVERIFY(refusals.got.empty());
  QVERIFY(h.client.isConnected());
}

void ClipboardPasteGateTests::refusal_whileOff_isConsumedAndNotHandedOver()
{
  Harness h(12);
  auto *proxy = dynamic_cast<ServerProxy1_12 *>(h.client.m_server);
  QVERIFY(proxy != nullptr);
  Refusals refusals;
  proxy->setPasteMessages(&refusals);

  setEnabled(false);
  QCOMPARE(h.feedWithGrab(deskflow::test::toolMessage(kMsgFPasteInvalid, 77u, 1u)), 1);
  QVERIFY(refusals.got.empty());
}

QTEST_MAIN(ClipboardPasteGateTests)

#include "ClipboardPasteClientTests.moc"
