/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2027 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "FakeAppUtil.h"
#include "FakeStreams.h"
#include "RealServerFixture.h"

#include "arch/Arch.h"
#include "base/Event.h"
#include "base/Log.h"
#include "deskflow/ProtocolTypes.h"
#include "deskflow/clipboardpaste/PasteFeature.h"
#include "net/ReplayStream.h"
#include "server/ClientProxy.h"
#include "server/ClientProxy1_11.h"
#include "server/ClientProxy1_12.h"
#include "server/ClientProxyUnknown.h"

#include "../shared/FileMessageWire.h"

#include <QTest>

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace {

using deskflow::test::FakeAppUtil;
using deskflow::test::FakeEventQueue;
using deskflow::test::FakeStream;
using deskflow::test::feedMessage;
using deskflow::test::postInputReady;
using namespace deskflow::test;

std::vector<uint8_t> asBytes(const std::string &text)
{
  return {text.begin(), text.end()};
}

//! The hello back of a peer that calls itself "peer" and answers version \p minor.
std::string helloBack(int16_t minor)
{
  const std::string name = "peer";
  return toolMessage((std::string("Barrier") + kMsgHelloBackArgs).c_str(), kProtocolMajorVersion, minor, &name);
}

} // namespace

//! An unknown proxy on a fake stream, with the failures it reports counted.
struct Handshake
{
  explicit Handshake(RealServerFixture &serverFixture)
      : fixture(serverFixture),
        stream(new FakeStream(&fixture.events())),
        unknown(new ClientProxyUnknown(stream, 30.0, &fixture.server(), &fixture.events()))
  {
    fixture.events().addHandler(EventTypes::ClientProxyUnknownFailure, unknown, [this](const auto &) { ++failures; });
  }

  ~Handshake()
  {
    fixture.events().removeHandler(EventTypes::ClientProxyUnknownFailure, unknown);
    delete unknown;
  }

  Handshake(const Handshake &) = delete;
  Handshake &operator=(const Handshake &) = delete;

  //! Feeds \p bytes as one arrival and dispatches what it wakes.
  int feed(const std::string &bytes)
  {
    return feedMessage(*stream, asBytes(bytes), fixture.events());
  }

  RealServerFixture &fixture;
  FakeStream *stream = nullptr;
  ClientProxyUnknown *unknown = nullptr;
  int failures = 0;
};

class ClientProxyUnknownSplitArrivalTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void initTestCase();
  void cleanup();
  void helloBack_splitInsideTheVersionArrives_v1_11();
  void helloBack_splitInsideTheNameArrives_v1_11();
  void helloBack_splitArrival_v1_12();
  void helloBack_secondPieceArrivesOnTheSameReady_v1_11();
  void helloBack_peerHangsUpBehindHalfAReply_failsQuietly();
  void helloBack_overlongName_isRejectedAsBefore();
  void helloBack_wholeReplyArrives_v1_11();
  void helloBack_unsupportedVersion_keepsTheStreamItWasGiven();

private:
  // One of each per test program: the proxies log and read the keyboard
  // layouts through the app util.
  Arch m_arch;
  Log m_log;
  FakeAppUtil m_appUtil;
};

void ClientProxyUnknownSplitArrivalTests::initTestCase()
{
  m_arch.init();
}

void ClientProxyUnknownSplitArrivalTests::cleanup()
{
  deskflow::clipboardpaste::setEnabled(false);
}

void ClientProxyUnknownSplitArrivalTests::helloBack_splitInsideTheVersionArrives_v1_11()
{
  RealServerFixture fixture;
  deskflow::clipboardpaste::setEnabled(false);
  Handshake hs(fixture);

  // "Barrier" and half of the major version arrive; the rest comes later
  const std::string reply = helloBack(11);
  hs.feed(reply.substr(0, 8));
  QCOMPARE(hs.failures, 0);
  QVERIFY(hs.unknown->orphanClientProxy() == nullptr);
  hs.feed(reply.substr(8));

  // the reply completed and the proxy of the answered version was built
  QCOMPARE(hs.failures, 0);
  hs.feed(infoMessage());
  fixture.events().pump();
  ClientProxy *ready = hs.unknown->orphanClientProxy();
  QVERIFY(ready != nullptr);
  QVERIFY(dynamic_cast<ClientProxy1_11 *>(ready) != nullptr);
  delete ready;
}

void ClientProxyUnknownSplitArrivalTests::helloBack_splitInsideTheNameArrives_v1_11()
{
  RealServerFixture fixture;
  deskflow::clipboardpaste::setEnabled(false);
  Handshake hs(fixture);

  // the whole reply but the name arrives, then one byte of the name
  const std::string reply = helloBack(11);
  hs.feed(reply.substr(0, 16));
  QCOMPARE(hs.failures, 0);
  QVERIFY(hs.unknown->orphanClientProxy() == nullptr);
  hs.feed(reply.substr(16));

  QCOMPARE(hs.failures, 0);
  hs.feed(infoMessage());
  fixture.events().pump();
  ClientProxy *ready = hs.unknown->orphanClientProxy();
  QVERIFY(ready != nullptr);
  QVERIFY(dynamic_cast<ClientProxy1_11 *>(ready) != nullptr);
  delete ready;
}

void ClientProxyUnknownSplitArrivalTests::helloBack_splitArrival_v1_12()
{
  RealServerFixture fixture;
  // with paste-to-send-files on, this hello offers 1.12 and a 1.12 peer answers
  deskflow::clipboardpaste::setEnabled(true);
  Handshake hs(fixture);

  const std::string reply = helloBack(12);
  hs.feed(reply.substr(0, 8));
  QCOMPARE(hs.failures, 0);
  QVERIFY(hs.unknown->orphanClientProxy() == nullptr);
  hs.feed(reply.substr(8));

  QCOMPARE(hs.failures, 0);
  hs.feed(infoMessage());
  fixture.events().pump();
  ClientProxy *ready = hs.unknown->orphanClientProxy();
  QVERIFY(ready != nullptr);
  QVERIFY(dynamic_cast<ClientProxy1_12 *>(ready) != nullptr);
  delete ready;
}

void ClientProxyUnknownSplitArrivalTests::helloBack_secondPieceArrivesOnTheSameReady_v1_11()
{
  RealServerFixture fixture;
  deskflow::clipboardpaste::setEnabled(false);
  Handshake hs(fixture);

  // both pieces land in the socket buffer before it reports ready again
  const std::string reply = helloBack(11);
  hs.stream->feed(asBytes(reply.substr(0, 8)));
  postInputReady(*hs.stream, fixture.events());
  hs.stream->feed(asBytes(reply.substr(8)));
  fixture.events().runRound();

  QCOMPARE(hs.failures, 0);
  hs.feed(infoMessage());
  fixture.events().pump();
  ClientProxy *ready = hs.unknown->orphanClientProxy();
  QVERIFY(ready != nullptr);
  QVERIFY(dynamic_cast<ClientProxy1_11 *>(ready) != nullptr);
  delete ready;
}

void ClientProxyUnknownSplitArrivalTests::helloBack_peerHangsUpBehindHalfAReply_failsQuietly()
{
  RealServerFixture fixture;
  deskflow::clipboardpaste::setEnabled(false);
  Handshake hs(fixture);

  const std::string reply = helloBack(11);
  hs.feed(reply.substr(0, 8));
  QCOMPARE(hs.failures, 0);

  // the peer is gone behind half a reply: the handshake ends like a hangup
  hs.stream->shutdownInput();
  fixture.events().runRound();
  QCOMPARE(hs.failures, 1);
  QVERIFY(hs.unknown->orphanClientProxy() == nullptr);

  // the peer was not told off for a broken protocol: it simply left
  const std::vector<uint8_t> written = hs.stream->takeWritten();
  const std::vector<uint8_t> bad = asBytes(kMsgEBad);
  QVERIFY(std::search(written.begin(), written.end(), bad.begin(), bad.end()) == written.end());
}

void ClientProxyUnknownSplitArrivalTests::helloBack_overlongName_isRejectedAsBefore()
{
  RealServerFixture fixture;
  deskflow::clipboardpaste::setEnabled(false);
  Handshake hs(fixture);

  // a claimed name past the protocol limit, as a broken peer sends it; the
  // name bytes behind the claim never come
  const uint32_t tooLong = PROTOCOL_MAX_STRING_LENGTH + 1;
  std::string reply = "Barrier";
  reply += std::string("\x00\x01\x00\x0B", 4);
  for (int shift = 24; shift >= 0; shift -= 8) {
    reply.push_back(static_cast<char>((tooLong >> shift) & 0xff));
  }
  hs.feed(reply);
  QCOMPARE(hs.failures, 0);
  QVERIFY(hs.unknown->orphanClientProxy() == nullptr);

  // the handshake ends at the unresponsive timeout, and the peer is dropped
  // rather than told off for a broken protocol
  fixture.events().advanceTime(31.0);
  fixture.events().pump();
  QCOMPARE(hs.failures, 1);
  QVERIFY(hs.unknown->orphanClientProxy() == nullptr);
  const std::vector<uint8_t> written = hs.stream->takeWritten();
  const std::vector<uint8_t> bad = asBytes(kMsgEBad);
  QVERIFY(std::search(written.begin(), written.end(), bad.begin(), bad.end()) == written.end());
}

void ClientProxyUnknownSplitArrivalTests::helloBack_wholeReplyArrives_v1_11()
{
  RealServerFixture fixture;
  deskflow::clipboardpaste::setEnabled(false);
  Handshake hs(fixture);

  hs.feed(helloBack(11));
  hs.feed(infoMessage());
  fixture.events().pump();

  QCOMPARE(hs.failures, 0);
  ClientProxy *ready = hs.unknown->orphanClientProxy();
  QVERIFY(ready != nullptr);
  QVERIFY(dynamic_cast<ClientProxy1_11 *>(ready) != nullptr);
  delete ready;
}

void ClientProxyUnknownSplitArrivalTests::helloBack_unsupportedVersion_keepsTheStreamItWasGiven()
{
  RealServerFixture fixture;
  deskflow::clipboardpaste::setEnabled(false);
  Handshake hs(fixture);

  // the peer speaks a version this server has no proxy for
  hs.feed(helloBack(99));
  fixture.events().pump();

  QCOMPARE(hs.failures, 1);
  // the listener looks for its socket through the stream it handed over
  QVERIFY(hs.unknown->getStream() == static_cast<deskflow::IStream *>(hs.stream));
  const std::vector<uint8_t> written = hs.stream->takeWritten();
  const std::vector<uint8_t> refused = asBytes(kMsgEIncompatible);
  QVERIFY(std::search(written.begin(), written.end(), refused.begin(), refused.end()) != refused.end());
}

QTEST_MAIN(ClientProxyUnknownSplitArrivalTests)
#include "ClientProxyUnknownSplitArrivalTests.moc"
