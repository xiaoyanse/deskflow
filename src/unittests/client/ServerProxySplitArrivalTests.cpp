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
#include "client/ServerProxy1_10.h"
#include "deskflow/Computer.h"
#include "deskflow/ProtocolTypes.h"
#include "deskflow/ProtocolUtil.h"
#include "net/ReplayStream.h"

#include "../shared/FileMessageWire.h"

#include <QByteArray>
#include <QTest>

#include <cstdint>
#include <string>
#include <vector>

namespace {

using deskflow::test::FakeEventQueue;
using deskflow::test::FakePlatform;
using deskflow::test::FakeStream;
using deskflow::test::StubSocketFactory;
using deskflow::test::TestAppUtil;
using namespace deskflow::filetransfer;
using namespace deskflow::test;

TestAppUtil &testAppUtil()
{
  static TestAppUtil util;
  return util;
}

using Messages = RecordingMessages<ServerProxyFileMessages>;

//! Bytes of one no-op reply per parsed message.
QByteArray replies(int count)
{
  return QByteArray(kMsgCNoop, 4).repeated(count);
}

//! The queue of a client whose disconnects a test counts.
class DisconnectCountingQueue : public FakeEventQueue
{
public:
  void addEvent(Event &&event) override
  {
    using enum EventTypes;
    if (event.getType() == ClientDisconnectRequested) {
      ++m_requests;
    } else if (event.getType() == ClientDisconnected) {
      ++m_disconnects;
    }
    FakeEventQueue::addEvent(std::move(event));
  }

  int requests() const
  {
    return m_requests;
  }

  int disconnects() const
  {
    return m_disconnects;
  }

private:
  int m_requests = 0;
  int m_disconnects = 0;
};

//! Why the split arrival cases are expected to fail.
constexpr const char *kSplitMessagePending = "a message split over two arrivals must not end the connection";
//! Why a message beyond the replay limit is expected to end in nothing.
constexpr const char *kOverLimitPending = "a message beyond the replay limit must end the connection";

} // namespace

class ServerProxySplitArrivalTests : public QObject
{
  Q_OBJECT

public:
  //! A 1.10 client over a fake stream, with the server handshake completed.
  //! Nested, so it may reach the private stream and proxy setup of Client.
  struct Harness
  {
    //! Keeps the stream alive past the client, unless the client deleted it
    struct StreamHolder
    {
      FakeStream *value = new FakeStream;
      ~StreamHolder()
      {
        delete value;
      }
    };

    explicit Harness(bool enabled)
        : platform(new FakePlatform(&events)), // ~Computer deletes the platform
          computer(platform, &events),
          factory(new StubSocketFactory()), // ~Client deletes the factory it was given
          client(&events, "stub", NetworkAddress(), factory, &computer)
    {
      client.m_stream = stream;
      // the handlers of a connected client, which the proxy is created after
      client.setupConnection();
      QVERIFY(client.setupComputer(kProtocolMinorVersion));
      proxy()->setFileMessages(&received);
      proxy()->setFileTransferEnabled(enabled);

      // the server answers the hello with its options, which completes the
      // handshake and switches the proxy to the message parser
      stream->push(std::string(kMsgDSetOptions, 4) + toolMessage("%4i", 0));
      QVERIFY(events.dispatchEvent(Event(EventTypes::StreamInputReady, stream->getEventTarget())));
      stream->takeWritten();
    }

    ~Harness()
    {
      // ~Client must not delete the stream: the holder outlives the client
      if (client.m_stream == stream) {
        client.m_stream = nullptr;
      }
    }

    //! The client's proxy, cast to the 1.10 class the harness connected with.
    ServerProxy1_10 *proxy() const
    {
      return dynamic_cast<ServerProxy1_10 *>(client.m_server);
    }

    //! Feeds \p bytes as one arrival and leaves what the client wrote.
    void feed(const std::string &bytes)
    {
      stream->push(bytes);
      QVERIFY(events.dispatchEvent(Event(EventTypes::StreamInputReady, stream->getEventTarget())));
      written = stream->takeWritten();
    }

    //! The first \p at bytes of \p bytes, then the rest: one message in two
    //! arrivals, as a stream hands it over when it runs empty in between.
    void feedSplit(const std::string &bytes, size_t at)
    {
      feed(bytes.substr(0, at));
      feed(bytes.substr(at));
    }

    //! The server is gone behind whatever half message it sent: the socket
    //! shuts its input and reports it, and the client gives the stream up.
    void peerCloses()
    {
      stream->shutdownInput();
      const bool handled = events.dispatchEvent(Event(EventTypes::StreamInputShutdown, stream->getEventTarget()));
      // the client deleted the stream on the way
      holder.value = nullptr;
      QVERIFY(handled);
    }

    // declared first, so it is destroyed after everything that knows the stream
    StreamHolder holder;
    DisconnectCountingQueue events;
    FakeStream *stream = holder.value;
    FakePlatform *platform;
    deskflow::Computer computer;
    StubSocketFactory *factory;
    Client client;
    Messages received;
    QByteArray written;
  };

private Q_SLOTS:
  void initTestCase();
  void chunkHeadAndBodyArriveSeparately();
  void noopCodeArrivesInTwoPieces();
  void fileListBreaksInsideAName();
  void mouseMoveBreaksInsideTheBody();
  void cutTailAndNextMessageArriveTogether();
  void messageOverTheByteLimit_endsTheConnection();
  void peerClosesBehindHalfAMessage();

private:
  // One of each per test program: the queue needs the arch layer, and the
  // input module reads the keyboard language through the app util.  Declared
  // before the slots, so the log and arch outlive every harness.
  Arch m_arch;
  Log m_log;
};

void ServerProxySplitArrivalTests::initTestCase()
{
  m_arch.init();
  (void)testAppUtil();
}

// The split arrival cases stay expected to fail until the message framing of
// the core streams is in place: half a message is read as a broken connection.

void ServerProxySplitArrivalTests::chunkHeadAndBodyArriveSeparately()
{
  Harness harness(true);
  const std::string chunk = message(FileChunkMsg{7, 3, std::string(8000, 'b')});
  harness.feed(chunk.substr(0, 14));
  QEXPECT_FAIL("", kSplitMessagePending, Abort);
  QVERIFY2(harness.events.requests() == 0, "half a chunk is not a protocol error");
  harness.feed(chunk.substr(14));
  QCOMPARE(harness.received.received().size(), static_cast<size_t>(1));
  QCOMPARE(harness.received.as<FileChunkMsg>(0).data, std::string(8000, 'b'));
  QCOMPARE(harness.written, replies(1));
  QCOMPARE(harness.events.requests(), 0);
}

void ServerProxySplitArrivalTests::noopCodeArrivesInTwoPieces()
{
  Harness harness(true);
  harness.feed(std::string(kMsgCNoop, 1));
  QEXPECT_FAIL("", kSplitMessagePending, Abort);
  QVERIFY2(harness.events.requests() == 0, "a code byte alone is not an incomplete message");
  harness.feed(std::string(kMsgCNoop + 1, 3));
  QCOMPARE(harness.written, replies(1));
  QCOMPARE(harness.events.requests(), 0);
}

void ServerProxySplitArrivalTests::fileListBreaksInsideAName()
{
  Harness harness(true);
  const std::string list = message(FileListMsg{2, 0x05, {"alpha", "beta"}});
  harness.feedSplit(list, list.find("alpha") + 2);
  QEXPECT_FAIL("", kSplitMessagePending, Abort);
  QVERIFY2(harness.events.requests() == 0, "a file list is not a protocol error");
  QCOMPARE(harness.received.received().size(), static_cast<size_t>(1));
  QCOMPARE(harness.received.as<FileListMsg>(0).names, std::vector<std::string>({"alpha", "beta"}));
}

void ServerProxySplitArrivalTests::mouseMoveBreaksInsideTheBody()
{
  // a message of the base protocol: the reader must stop at the first field it
  // did not get instead of moving the pointer on what it happened to hold
  Harness harness(true);
  const std::string move = toolMessage(kMsgDMouseMove, static_cast<int16_t>(300), static_cast<int16_t>(400));
  harness.feedSplit(move, 5);
  QEXPECT_FAIL("", kSplitMessagePending, Abort);
  QVERIFY2(harness.events.requests() == 0, "a mouse move is not a protocol error");
  QCOMPARE(harness.platform->cursorMoves().size(), static_cast<size_t>(1));
  QCOMPARE(harness.platform->cursorMoves().back(), std::make_pair(int32_t(300), int32_t(400)));
}

void ServerProxySplitArrivalTests::cutTailAndNextMessageArriveTogether()
{
  Harness harness(true);
  const std::string chunk = message(FileChunkMsg{7, 3, "abcde"});
  harness.feed(chunk.substr(0, 12));
  // the rest of the chunk and the message behind it are one arrival
  harness.feed(chunk.substr(12) + toolMessage(kMsgCNoop));
  QEXPECT_FAIL("", kSplitMessagePending, Abort);
  QVERIFY2(harness.events.requests() == 0, "half a chunk is not a protocol error");
  QCOMPARE(harness.received.received().size(), static_cast<size_t>(1));
  QCOMPARE(harness.received.as<FileChunkMsg>(0).data, std::string("abcde"));
  QCOMPARE(harness.written, replies(2));
}

void ServerProxySplitArrivalTests::messageOverTheByteLimit_endsTheConnection()
{
  Harness harness(true);
  // an unknown code is drained to find the next message, and the drain runs
  // past what can be kept for one message
  harness.feed(std::string("ZZZZ") + std::string(ReplayStream::MaxMessageBytes + 8, 'x'));
  QEXPECT_FAIL("", kOverLimitPending, Abort);
  QVERIFY2(harness.events.requests() > 0, "a message beyond the limit is a protocol error");
}

void ServerProxySplitArrivalTests::peerClosesBehindHalfAMessage()
{
  const std::string chunk = message(FileChunkMsg{7, 3, "abcde"});
  for (const std::string &head : {chunk.substr(0, 12), std::string(kMsgCNoop, 1)}) {
    Harness harness(true);
    harness.feed(head);
    // the server is gone: the half message is never completed
    harness.peerCloses();
    QCOMPARE(harness.events.disconnects(), 1);
  }
}

QTEST_MAIN(ServerProxySplitArrivalTests)
#include "ServerProxySplitArrivalTests.moc"
