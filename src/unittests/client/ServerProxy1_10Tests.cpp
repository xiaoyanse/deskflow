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
#include "client/ServerProxy1_8.h"
#include "client/ServerProxy1_9.h"
#include "deskflow/Computer.h"
#include "deskflow/ProtocolTypes.h"
#include "deskflow/ProtocolUtil.h"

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
using deskflow::test::Kind;
using deskflow::test::StubSocketFactory;
using deskflow::test::TestAppUtil;
using deskflow::test::WireStream;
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

//! A message and a server no-op behind it, in one arrival.
std::string withTrailer(const std::string &bytes)
{
  return followedBy(bytes, toolMessage(kMsgCNoop));
}

} // namespace

class ServerProxy1_10Tests : public QObject
{
  Q_OBJECT

public:
  //! The client's proxy, cast to the 1.10 class the harness connected with.
  static ServerProxy1_10 *fileProxy(Client &client);

  //! A 1.10 client over a fake stream, with the server handshake completed.
  //! Nested, so it may reach the private stream and proxy setup of Client.
  struct Harness
  {
    explicit Harness(bool enabled)
        : platform(new FakePlatform(&events)), // ~Computer deletes the platform
          computer(platform, &events),
          factory(new StubSocketFactory()), // ~Client deletes the factory it was given
          client(&events, "stub", NetworkAddress(), factory, &computer)
    {
      // normally set while connecting; ~Client deletes the stream it was
      // given
      client.m_stream = stream;
      // the formats of 1.10 are tried on a proxy of 1.10: the client of the
      // current version would take the offer with its target
      QVERIFY(client.setupComputer(10));
      QVERIFY(fileProxy(client) != nullptr);
      fileProxy(client)->setFileMessages(&received);
      fileProxy(client)->setFileTransferEnabled(enabled);

      // the server answers the hello with its options, which completes the
      // handshake and switches the proxy to the message parser
      stream->push(std::string(kMsgDSetOptions, 4) + toolMessage("%4i", 0));
      QVERIFY(events.dispatchEvent(Event(EventTypes::StreamInputReady, client.m_stream->getEventTarget())));
      stream->takeWritten();
    }

    //! Feeds \p bytes as one arrival; false if the event was not handled.
    //! What the client wrote is left in written.
    bool feed(const std::string &bytes)
    {
      stream->push(bytes);
      const bool handled = events.dispatchEvent(Event(EventTypes::StreamInputReady, client.m_stream->getEventTarget()));
      written = stream->takeWritten();
      return handled;
    }

    QByteArray written;

    // the client owns it, alone or behind the replay filter
    FakeEventQueue events;
    FakeStream *stream = new FakeStream;
    FakePlatform *platform;
    deskflow::Computer computer;
    StubSocketFactory *factory;
    Client client;
    Messages received;
  };

private Q_SLOTS:
  void initTestCase();
  void eachCode_isHandedOverWithItsFieldsAndTheNextMessageStillParses();
  void featureOff_fileMessagesAreConsumedToTheEndAndDropped();
  void featureOn_switchPauseIsHandedOver();
  void featureOff_switchPauseIsStillHandedOver();
  void badMessages_areConsumedToTheEndAndDropped();
  void withoutReceiver_fileMessagesAreConsumed();
  void sends_matchTheEncoder();
  void fileList_isWhatItWasFor110_whateverTheCells();
  void sends_nothingChangesForOlderMessages();
  void offerWithATarget_isSentInFourFields();
  void helloMinor_negotiatesTheLowerVersion();

private:
  // One of each per test program: the queue needs the arch layer, and the
  // input module reads the keyboard language through the app util.  Declared
  // before the slots, so the log and arch outlive every harness.
  Arch m_arch;
  Log m_log;
};

ServerProxy1_10 *ServerProxy1_10Tests::fileProxy(Client &client)
{
  return dynamic_cast<ServerProxy1_10 *>(client.m_server);
}

void ServerProxy1_10Tests::initTestCase()
{
  m_arch.init();
  (void)testAppUtil();
}

void ServerProxy1_10Tests::eachCode_isHandedOverWithItsFieldsAndTheNextMessageStillParses()
{
  Harness harness(true);
  std::string all;
  for (const auto &sample : goodMessages()) {
    // Every message is followed by a server no-op to verify frame alignment.
    all += withTrailer(sample.bytes);
  }
  // each of the 22 messages is parsed and answered with a no-op
  QVERIFY(harness.feed(all));
  QCOMPARE(harness.written, replies(22));
  checkGoodFields(harness.received);
}

void ServerProxy1_10Tests::featureOff_fileMessagesAreConsumedToTheEndAndDropped()
{
  Harness harness(false);
  std::string all;
  int fileMessages = 0;
  for (const auto &sample : goodMessages()) {
    if (sample.kind == Kind::Pause) {
      continue;
    }
    all += withTrailer(sample.bytes);
    ++fileMessages;
  }
  QVERIFY(harness.feed(all));
  QCOMPARE(harness.written, replies(fileMessages * 2));
  QCOMPARE(harness.received.received().size(), static_cast<size_t>(0));
}

void ServerProxy1_10Tests::featureOn_switchPauseIsHandedOver()
{
  Harness harness(true);
  QVERIFY(harness.feed(withTrailer(message(SwitchPauseMsg{45}))));
  QCOMPARE(harness.written, replies(2));
  QCOMPARE(harness.received.received().size(), static_cast<size_t>(1));
  QCOMPARE(harness.received.as<SwitchPauseMsg>(0).leaseSeconds, static_cast<uint16_t>(45));
}

void ServerProxy1_10Tests::featureOff_switchPauseIsStillHandedOver()
{
  Harness harness(false);
  QVERIFY(harness.feed(withTrailer(message(SwitchPauseMsg{0}))));
  QCOMPARE(harness.written, replies(2));
  QCOMPARE(harness.received.received().size(), static_cast<size_t>(1));
  QCOMPARE(harness.received.as<SwitchPauseMsg>(0).leaseSeconds, static_cast<uint16_t>(0));
}

void ServerProxy1_10Tests::badMessages_areConsumedToTheEndAndDropped()
{
  for (const auto &sample : badMessages()) {
    Harness harness(true);
    // a bad message is no protocol error: it is answered like any message and
    // the trailing no-op is parsed, so no refusal was queued
    QVERIFY2(harness.feed(withTrailer(sample.bytes)), sample.name);
    QVERIFY2(harness.written == replies(2), sample.name);
    QVERIFY2(harness.received.received().empty(), sample.name);
  }
}

void ServerProxy1_10Tests::withoutReceiver_fileMessagesAreConsumed()
{
  // no receiver and the feature on: nothing is handed over, nothing breaks
  Harness harness(true);
  fileProxy(harness.client)->setFileMessages(nullptr);
  for (const auto &sample : goodMessages()) {
    QVERIFY(harness.feed(withTrailer(sample.bytes)));
    QCOMPARE(harness.written, replies(2));
  }
}

void ServerProxy1_10Tests::sends_matchTheEncoder()
{
  Harness harness(true);
  ServerProxy1_10 *proxy = fileProxy(harness.client);
  for (const auto &sample : goodMessages()) {
    switch (sample.kind) {
    case Kind::Offer:
      proxy->sendFileOffer(FileOfferMsg{7, 2, 0x01020304u, "notes.txt"});
      break;
    case Kind::Accept:
      proxy->sendFileAccept(FileAcceptMsg{7, 1, 16});
      break;
    case Kind::Query:
      proxy->sendFileQuery(FileQueryMsg{});
      break;
    case Kind::List:
      proxy->sendFileList(FileListMsg{2, 0x05, {"alpha", "beta"}});
      break;
    case Kind::Pause:
      proxy->sendSwitchPause(SwitchPauseMsg{30});
      break;
    case Kind::Update:
      proxy->sendWindowUpdate(WindowUpdateMsg{7, 0});
      break;
    case Kind::Cancel:
      proxy->sendFileCancel(FileCancelMsg{7, 2});
      break;
    case Kind::Chunk:
      proxy->sendFileChunk(FileChunkMsg{7, 3, "abcde"});
      break;
    case Kind::Ack:
      proxy->sendFileAck(FileAckMsg{7, 3});
      break;
    case Kind::DataEnd: {
      std::vector<uint8_t> digest(DigestBytes);
      for (size_t i = 0; i < digest.size(); ++i) {
        digest[i] = static_cast<uint8_t>(i);
      }
      proxy->sendFileDataEnd(FileDataEndMsg{7, 4, digest});
      break;
    }
    case Kind::Result:
      proxy->sendFileResult(FileResultMsg{7, 0, "notes (1).txt"});
      break;
    }
    const QByteArray written = harness.stream->takeWritten();
    QVERIFY2(
        written == QByteArray(sample.bytes.data(), static_cast<qsizetype>(sample.bytes.size())),
        (std::string("sent bytes differ from the encoder for ") + sample.name).c_str()
    );
  }
}

void ServerProxy1_10Tests::offerWithATarget_isSentInFourFields()
{
  // the target is a field of 1.11 only: a 1.10 proxy leaves it out, whoever
  // set it, and never reads one
  Harness harness(true);
  fileProxy(harness.client)->sendFileOffer(FileOfferMsg{7, 2, 0x01020304u, "notes.txt", "gamma"});
  QCOMPARE(
      harness.stream->takeWritten(),
      QByteArray::fromStdString(message(FileOfferMsg{7, 2, 0x01020304u, "notes.txt"}))
  );
}

void ServerProxy1_10Tests::sends_nothingChangesForOlderMessages()
{
  // a 1.9 sender still writes what it wrote before the 1.10 proxy existed
  Harness harness(true);
  QVERIFY(harness.feed(toolMessage(kMsgULocalMode, static_cast<uint32_t>(0))));
  QCOMPARE(harness.written, replies(1));
  fileProxy(harness.client)->sendMouseDown(1);
  QCOMPARE(harness.stream->takeWritten(), QByteArray(toolMessage(kMsgUMouseDown, static_cast<uint32_t>(1)).data(), 5));
}

void ServerProxy1_10Tests::helloMinor_negotiatesTheLowerVersion()
{
  for (const int serverMinor : {8, 9, 10}) {
    // the negotiated version is the lower of the two
    const int negotiated = std::min(serverMinor, static_cast<int>(kProtocolMinorVersion));

    FakeEventQueue events;
    auto *stream = new FakeStream;
    // ~Computer deletes the platform
    auto *platform = new FakePlatform(&events);
    deskflow::Computer computer(platform, &events);
    // ~Client deletes the factory it was given
    auto *factory = new StubSocketFactory();
    Client client(&events, "stub", NetworkAddress(), factory, &computer);
    client.m_stream = stream;
    client.setupConnection();

    // the server greets with its version
    // "Barrier" is the default protocol name of the hello
    const std::string hello = toolMessage(
        (std::string("Barrier") + kMsgHelloArgs).c_str(), kProtocolMajorVersion, static_cast<int16_t>(serverMinor)
    );
    stream->push(hello);
    QVERIFY(events.dispatchEvent(Event(EventTypes::StreamInputReady, client.m_stream->getEventTarget())));

    // 1.8 and 1.9 keep the classes they had; only 1.10 is the new one
    QVERIFY((dynamic_cast<ServerProxy1_10 *>(client.m_server) != nullptr) == (negotiated == 10));
    QVERIFY((dynamic_cast<ServerProxy1_9 *>(client.m_server) != nullptr) == (negotiated >= 9));

    // and the hello back reports that version
    WireStream back;
    const QByteArray written = stream->takeWritten();
    back.push(std::string(written.constData(), static_cast<size_t>(written.size())));
    std::string protocol;
    int16_t major = 0;
    int16_t minor = 0;
    std::string name;
    QVERIFY(ProtocolUtil::readf(&back, kMsgHelloBack, &protocol, &major, &minor, &name));
    QCOMPARE(major, kProtocolMajorVersion);
    QCOMPARE(minor, static_cast<int16_t>(negotiated));
    QCOMPARE(name, std::string("stub"));
  }
}
void ServerProxy1_10Tests::fileList_isWhatItWasFor110_whateverTheCells()
{
  Harness harness(true);
  ServerProxy1_10 *proxy = fileProxy(harness.client);
  harness.stream->takeWritten();

  // the bytes are written out here as they have been since 1.10
  proxy->sendFileList(FileListMsg{2, 0x05, {"alpha", "beta"}});
  QCOMPARE(harness.stream->takeWritten(), QByteArray::fromStdString(plainListBytes()));

  // cells are for a server of 1.11: one of 1.10 is sent the list it always read
  proxy->sendFileList(FileListMsg{2, 0x05, {"alpha", "beta"}, {{}, {1, -1, true}}, {0, 2, true}});
  QCOMPARE(harness.stream->takeWritten(), QByteArray::fromStdString(plainListBytes()));
}

QTEST_MAIN(ServerProxy1_10Tests)
#include "ServerProxy1_10Tests.moc"
