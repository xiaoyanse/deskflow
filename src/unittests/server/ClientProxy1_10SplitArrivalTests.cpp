/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "FakeAppUtil.h"
#include "FakeStreams.h"

#include "arch/Arch.h"
#include "base/Event.h"
#include "base/Log.h"
#include "deskflow/ProtocolTypes.h"
#include "net/ReplayStream.h"
#include "server/ClientProxy1_10.h"

#include "../shared/FileMessageWire.h"

#include <QTest>

#include <cstdint>
#include <string>
#include <vector>

namespace {

using deskflow::test::FakeAppUtil;
using deskflow::test::FakeEventQueue;
using deskflow::test::FakeStream;
using deskflow::test::feedMessage;
using namespace deskflow::filetransfer;
using namespace deskflow::test;

// The proxies assert a non-null server but only store it until a message of
// the base protocol is parsed, which these cases do not send.
Server *const kServer = reinterpret_cast<Server *>(1);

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
    events.addHandler(EventTypes::ComputerShapeChanged, proxy->getEventTarget(), [this](const auto &) { ++shapes; });
    // the proxy takes ownership of the stream
    events.addHandler(EventTypes::ClientProxyDisconnected, proxy->getEventTarget(), [this](const auto &) {
      ++disconnected;
    });
  }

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

  //! The first \p at bytes of \p bytes, then the rest: one message in two
  //! arrivals, as a stream hands it over when it runs empty in between.
  void feedSplit(const std::string &bytes, size_t at)
  {
    feed(bytes.substr(0, at));
    feed(bytes.substr(at));
  }

  FakeEventQueue events;
  FakeStream *stream = new FakeStream(&events);
  Messages received;
  ClientProxy1_10 *proxy;
  int shapes = 0;
  int disconnected = 0;
};

//! Why the split arrival cases are expected to fail.
constexpr const char *kSplitMessagePending = "a message split over two arrivals must not end the connection";

} // namespace

class ClientProxy1_10SplitArrivalTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void initTestCase();
  void splitArrival_chunkHeadAndBodyArriveSeparately();
  void splitArrival_noopCodeArrivesInTwoPieces();
  void splitArrival_fileListBreaksInsideAName();
  void splitArrival_clipboardGrabBreaksAfterTheCode();
  void splitArrival_peerClosesBehindHalfAMessage();
  void splitArrival_cutTailAndNextMessageArriveTogether();
  void splitArrival_messageOverTheTimeLimit_endsTheConnection();
  void splitArrival_messageOverTheByteLimit_endsTheConnection();

private:
  // One of each per test program: the proxies log and read the keyboard
  // layouts through the app util.  Declared before the slots, so they outlive
  // every harness.
  Arch m_arch;
  Log m_log;
  FakeAppUtil m_appUtil;
};

void ClientProxy1_10SplitArrivalTests::initTestCase()
{
  m_arch.init();
}

// The split arrival cases stay expected to fail until the message framing of
// the core streams is in place: half a message is read as a broken connection.

void ClientProxy1_10SplitArrivalTests::splitArrival_chunkHeadAndBodyArriveSeparately()
{
  Harness harness(true);
  const std::string chunk = message(FileChunkMsg{7, 3, std::string(8000, 'b')});
  QEXPECT_FAIL("", kSplitMessagePending, Abort);
  harness.feedSplit(chunk, 14);
  QCOMPARE(harness.disconnected, 0);
  QCOMPARE(harness.received.received().size(), static_cast<size_t>(1));
  QCOMPARE(harness.received.as<FileChunkMsg>(0).data, std::string(8000, 'b'));
  // the message behind it shows where the stream continues
  harness.feed(infoMessage());
  QCOMPARE(harness.shapes, 1);
  QCOMPARE(harness.disconnected, 0);
}

void ClientProxy1_10SplitArrivalTests::splitArrival_noopCodeArrivesInTwoPieces()
{
  Harness harness(true);
  QEXPECT_FAIL("", kSplitMessagePending, Abort);
  harness.feedSplit(kMsgCNoop, 1);
  QCOMPARE(harness.disconnected, 0);
  harness.feed(infoMessage());
  QCOMPARE(harness.shapes, 1);
  QCOMPARE(harness.disconnected, 0);
}

void ClientProxy1_10SplitArrivalTests::splitArrival_fileListBreaksInsideAName()
{
  Harness harness(true);
  const std::string list = message(FileListMsg{2, 0x05, {"alpha", "beta"}});
  QEXPECT_FAIL("", kSplitMessagePending, Abort);
  harness.feedSplit(list, list.find("alpha") + 2);
  QCOMPARE(harness.disconnected, 0);
  QCOMPARE(harness.received.received().size(), static_cast<size_t>(1));
  QCOMPARE(harness.received.as<FileListMsg>(0).names, std::vector<std::string>({"alpha", "beta"}));
}

void ClientProxy1_10SplitArrivalTests::splitArrival_clipboardGrabBreaksAfterTheCode()
{
  Harness harness(true);
  // a message of the base protocol: the reader gets no whole message out of a
  // part of it
  ClipboardID grabbedId = kClipboardEnd;
  uint32_t grabbedSequence = 0;
  harness.events.addHandler(EventTypes::ClipboardGrabbed, harness.proxy->getEventTarget(), [&](const Event &event) {
    const auto *info = static_cast<const IComputer::ClipboardInfo *>(event.getData());
    grabbedId = info->m_id;
    grabbedSequence = info->m_sequenceNumber;
  });
  const std::string grab = toolMessage(kMsgCClipboard, static_cast<uint32_t>(1), static_cast<uint32_t>(2));
  QEXPECT_FAIL("", kSplitMessagePending, Abort);
  harness.feedSplit(grab, 4);
  QCOMPARE(harness.disconnected, 0);
  QCOMPARE(grabbedId, static_cast<ClipboardID>(1));
  QCOMPARE(grabbedSequence, static_cast<uint32_t>(2));
}

void ClientProxy1_10SplitArrivalTests::splitArrival_peerClosesBehindHalfAMessage()
{
  const std::string chunk = message(FileChunkMsg{7, 3, "abcde"});
  for (const std::string &head : {chunk.substr(0, 12), std::string(kMsgCNoop, 1)}) {
    Harness harness(true);
    harness.feed(head);
    // the peer is gone: the half message is never completed
    static_cast<FakeStream *>(harness.proxy->getStream())->shutdownInput();
    harness.events.runRound();
    QCOMPARE(harness.disconnected, 1);
  }
}

void ClientProxy1_10SplitArrivalTests::splitArrival_cutTailAndNextMessageArriveTogether()
{
  Harness harness(true);
  const std::string chunk = message(FileChunkMsg{7, 3, "abcde"});
  harness.feed(chunk.substr(0, 12));
  // the rest of the chunk and the message behind it are one arrival
  harness.feed(chunk.substr(12) + infoMessage());
  QEXPECT_FAIL("", kSplitMessagePending, Abort);
  QCOMPARE(harness.disconnected, 0);
  QCOMPARE(harness.received.received().size(), static_cast<size_t>(1));
  QCOMPARE(harness.received.as<FileChunkMsg>(0).data, std::string("abcde"));
  QCOMPARE(harness.shapes, 1);
}

void ClientProxy1_10SplitArrivalTests::splitArrival_messageOverTheTimeLimit_endsTheConnection()
{
  Harness harness(true);
  const std::string chunk = message(FileChunkMsg{7, 3, "abcde"});
  harness.feed(chunk.substr(0, 12));
  QEXPECT_FAIL("", kSplitMessagePending, Abort);
  QCOMPARE(harness.disconnected, 0);
  // the limit counts from the first byte and is not extended by progress
  m_arch.sleep(ReplayStream::MessageTimeout + 0.5);
  harness.feed(chunk.substr(12, 1));
  QCOMPARE(harness.disconnected, 1);
  QVERIFY(harness.received.received().empty());
}

void ClientProxy1_10SplitArrivalTests::splitArrival_messageOverTheByteLimit_endsTheConnection()
{
  Harness harness(true);
  // an unknown code is drained to find the next message, and the drain runs
  // past what can be kept for one message
  harness.feed(std::string("ZZZZ") + std::string(ReplayStream::MaxMessageBytes + 8, 'x'));
  QEXPECT_FAIL("", "a message beyond the replay limit must end the connection", Abort);
  QCOMPARE(harness.disconnected, 1);
}

QTEST_MAIN(ClientProxy1_10SplitArrivalTests)
#include "ClientProxy1_10SplitArrivalTests.moc"
