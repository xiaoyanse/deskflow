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
#include "deskflow/filetransfer/FileMessageRouter.h"
#include "deskflow/filetransfer/FileMessageSink.h"
#include "deskflow/filetransfer/FileReceiveEndpoint.h"
#include "deskflow/filetransfer/FileSendEndpoint.h"

#include "../deskflow/FileSessionTestFakes.h"
#include "../shared/FileMessageWire.h"

#include <QTest>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

using deskflow::test::FakeEventQueue;
using deskflow::test::FakePlatform;
using deskflow::test::FakeStream;
using deskflow::test::StubSocketFactory;
using deskflow::test::TestAppUtil;
using namespace deskflow::filetransfer;
using namespace deskflow::test;

namespace {

TestAppUtil &testAppUtil()
{
  static TestAppUtil util;
  return util;
}

constexpr uint32_t OfferId = 7;

/**
 * @brief noopReply is the reply the client's proxy writes after every message
 * it parsed. A function, not an object: the code is filled in by another
 * translation unit when the program starts.
 */
std::string noopReply()
{
  return std::string(kMsgCNoop, 4);
}

//! textOf turns the bytes a stream was written into a string.
template <typename Bytes> std::string textOf(const Bytes &bytes)
{
  return std::string(bytes.begin(), bytes.end());
}

/**
 * @brief Manager is what the owner of the endpoints writes: the router of the
 * connection, which takes the list and the switch pause itself.
 */
class Manager : public FileMessageRouter<ServerProxyFileMessages>
{
public:
  void fileQuery(const FileQueryMsg &) override
  {
    notes.push_back("query");
  }
  void fileList(const FileListMsg &msg) override
  {
    notes.push_back("list " + std::to_string(msg.count));
  }
  void switchPause(const SwitchPauseMsg &msg) override
  {
    notes.push_back("pause " + std::to_string(msg.leaseSeconds));
  }

  std::vector<std::string> notes;
};

/**
 * @brief Session is a 1.10 proxy of the client over a fake stream, with the
 * file messages of the connection routed to a receive and a send endpoint
 * whose outlet is the same proxy. The proxy is built over the stream the way
 * Client builds it, without going through the private setup of Client; the
 * stream is not wrapped for replay, as in the tests of the client.
 */
struct Session
{
  Session()
      : platform(new FakePlatform(&events)), // ~Computer deletes the platform
        computer(platform, &events),
        factory(new StubSocketFactory()), // ~Client deletes the factory it was given
        client(&events, "stub", NetworkAddress(), factory, &computer),
        proxy(&client, &stream, &events),
        out(proxy),
        receive(out, file.factory(), [this] { return now; }),
        send(out, fakeEngineFactory([this] { return now; }), [this] { return now; })
  {
    proxy.setFileMessages(&manager);
    manager.setEndpoints(&receive, &send);
    // The proxy has a gate of its own, apart from the switch of the endpoint:
    // while it is closed the proxy parses the file messages and drops them.
    proxy.setFileTransferEnabled(true);
    receive.setReports(receiveReports());
    send.setReports(sendReports());
    receive.setEnabled(true);
    send.setEnabled(true);

    // the server answers the hello with its options, which completes the
    // handshake and switches the proxy to the message parser
    stream.push(std::string(kMsgDSetOptions, 4) + toolMessage("%4i", 0));
    QVERIFY(events.dispatchEvent(Event(EventTypes::StreamInputReady, stream.getEventTarget())));
    stream.takeWritten();
  }

  std::string drain()
  {
    return textOf(stream.takeWritten());
  }
  //! Feeds \p bytes as one arrival and returns what the proxy wrote.
  std::string exchange(const std::string &bytes)
  {
    stream.push(bytes);
    // Whether the event was handled shows in what comes back, or in nothing.
    events.dispatchEvent(Event(EventTypes::StreamInputReady, stream.getEventTarget()));
    return drain();
  }

  //! Sends a file of @p body from this end and returns what went out: the
  //! offer, or nothing when the request was refused.
  std::string sendFile(const std::string &body)
  {
    send.sendFile("notes.txt", body.size(), sourceOf(body));
    return drain();
  }

  ReceiveReports receiveReports()
  {
    ReceiveReports reports;
    reports.finished = [this](uint32_t id, const QString &name) {
      notes.push_back("finished " + text(id, name.toStdString()));
    };
    reports.cancelled = [this](uint32_t id) { notes.push_back("cancelled " + text(id)); };
    reports.failed = [this](uint32_t id, FileFailure failure, uint32_t detail) {
      notes.push_back("failed " + text(id, static_cast<uint32_t>(failure), detail));
    };
    reports.offerRefused = [this](uint32_t id, uint8_t answer, const QString &) {
      notes.push_back("refused " + text(id, answer));
    };
    return reports;
  }

  SendReports sendReports()
  {
    SendReports reports;
    reports.finished = [this](uint32_t id, const QString &name) {
      notes.push_back("finished " + text(id, name.toStdString()));
    };
    reports.cancelled = [this](uint32_t id) { notes.push_back("cancelled " + text(id)); };
    reports.failed = [this](uint32_t id, FileFailure failure, uint32_t detail) {
      notes.push_back("failed " + text(id, static_cast<uint32_t>(failure), detail));
    };
    return reports;
  }

  // The stream is a member before the proxy, so it outlives it: the proxy
  // takes its target out of the event queue when it goes away. The client
  // deletes the platform and the factory it was given.
  FakeEventQueue events;
  FakeStream stream;
  FakePlatform *platform;
  deskflow::Computer computer;
  StubSocketFactory *factory;
  Client client;
  ServerProxy1_10 proxy;
  ProxyFileMessageSink<ServerProxy1_10> out;
  Manager manager;
  MemoryFile file;
  double now = 100.0;
  FileReceiveEndpoint receive;
  FileSendEndpoint send;
  //! notes are the reports of the endpoints and the hooks of the manager.
  std::vector<std::string> notes;
};

} // namespace

class ServerProxyFileSinkTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void initTestCase();
  void everyMessage_sentThroughTheSink_reachesTheStreamAsTheEncoderWrites();
  void parsedMessages_driveTheEndpoints_andTheirAnswersGoOut();

private:
  // One of each per test program: the queue needs the arch layer, and the
  // input module reads the keyboard language through the app util.  Declared
  // before the slots, so the log and arch outlive every harness.
  Arch m_arch;
  Log m_log;
};

void ServerProxyFileSinkTests::initTestCase()
{
  m_arch.init();
  (void)testAppUtil();
}

/**
 * @brief Given a ServerProxy1_10, when each of its eleven messages is sent
 * through a ProxyFileMessageSink, then the stream holds what the encoder
 * writes for it.
 */
void ServerProxyFileSinkTests::everyMessage_sentThroughTheSink_reachesTheStreamAsTheEncoderWrites()
{
  Session session;

  const FileOfferMsg offer{7, 2, 0x01020304u, "notes.txt"};
  session.out.sendFileOffer(offer);
  QCOMPARE(session.drain(), message(offer));

  const FileAcceptMsg accept{7, 1, 16};
  session.out.sendFileAccept(accept);
  QCOMPARE(session.drain(), message(accept));

  const FileQueryMsg query;
  session.out.sendFileQuery(query);
  QCOMPARE(session.drain(), message(query));

  const FileListMsg list{2, 0x05, {"alpha", "beta"}};
  session.out.sendFileList(list);
  QCOMPARE(session.drain(), message(list));

  const SwitchPauseMsg pause{30};
  session.out.sendSwitchPause(pause);
  QCOMPARE(session.drain(), message(pause));

  const WindowUpdateMsg update{7, 0};
  session.out.sendWindowUpdate(update);
  QCOMPARE(session.drain(), message(update));

  const FileCancelMsg cancel{7, 2};
  session.out.sendFileCancel(cancel);
  QCOMPARE(session.drain(), message(cancel));

  const FileChunkMsg chunk{7, 3, "abcde"};
  session.out.sendFileChunk(chunk);
  QCOMPARE(session.drain(), message(chunk));

  const FileAckMsg ack{7, 3};
  session.out.sendFileAck(ack);
  QCOMPARE(session.drain(), message(ack));

  const FileDataEndMsg end{7, 4, digestBytesOf("abcde")};
  session.out.sendFileDataEnd(end);
  QCOMPARE(session.drain(), message(end));

  const FileResultMsg result{7, 0, "notes (1).txt"};
  session.out.sendFileResult(result);
  QCOMPARE(session.drain(), message(result));
}

/**
 * @brief Given the messages of a connection are routed to the endpoints over
 * a ServerProxy1_10, when a file arrives and a file is sent, then each answer
 * the endpoint makes is on the stream before the reply of the proxy, and the
 * owner hears the outcomes.
 */
void ServerProxyFileSinkTests::parsedMessages_driveTheEndpoints_andTheirAnswersGoOut()
{
  Session session;
  const std::string body = "abcde";

  // The peer offers a file: the endpoint accepts it.
  QCOMPARE(
      session.exchange(message(offerOf(OfferId, body.size()))),
      message(FileAcceptMsg{OfferId, AnswerAccept, DefaultCredit}) + noopReply()
  );

  // The data and its end arrive together: each chunk is acknowledged and the
  // file lands. The proxy replies after each message it parsed.
  QCOMPARE(
      session.exchange(
          message(FileChunkMsg{OfferId, 0, body}) + message(FileDataEndMsg{OfferId, 1, digestBytesOf(body)})
      ),
      message(FileAckMsg{OfferId, 0}) + noopReply() + message(FileResultMsg{OfferId, TransferResultOk, "notes.txt"}) +
          noopReply()
  );
  QCOMPARE(session.file.body(), body);

  // This end sends a file: the offer is on the stream, and the endpoint
  // streams the data once the peer accepts.
  QCOMPARE(session.sendFile("fghij"), message(offerOf(1, 5)));
  QCOMPARE(
      session.exchange(message(FileAcceptMsg{1, AnswerAccept, DefaultCredit})),
      message(FileChunkMsg{1, 0, "fghij"}) + message(FileDataEndMsg{1, 1, digestBytesOf("fghij")}) + noopReply()
  );

  // The peer reports the final name; only the reply of the proxy goes back.
  QCOMPARE(session.exchange(message(FileResultMsg{1, TransferResultOk, "notes (1).txt"})), noopReply());

  const std::vector<std::string> expected{"finished 7 notes.txt", "finished 1 notes (1).txt"};
  QCOMPARE(session.notes, expected);
  QVERIFY(!session.receive.isReceiving());
  QVERIFY(!session.send.isActive());
}

QTEST_GUILESS_MAIN(ServerProxyFileSinkTests)
#include "ServerProxyFileSinkTests.moc"
