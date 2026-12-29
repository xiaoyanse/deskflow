/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "FakeAppUtil.h"
#include "FakeStreams.h"

#include "arch/Arch.h"
#include "base/Log.h"
#include "deskflow/filetransfer/FileMessageRouter.h"
#include "deskflow/filetransfer/FileMessageSink.h"
#include "deskflow/filetransfer/FileReceiveEndpoint.h"
#include "deskflow/filetransfer/FileSendEndpoint.h"
#include "server/ClientProxy1_10.h"

#include "../deskflow/FileSessionTestFakes.h"
#include "../shared/FileMessageWire.h"

#include <QTest>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

using deskflow::test::FakeAppUtil;
using deskflow::test::FakeEventQueue;
using deskflow::test::FakeStream;
using namespace deskflow::filetransfer;
using namespace deskflow::test;

namespace {

// The 1.4 and later constructors assert a non-null server but only store it.
Server *const kServer = reinterpret_cast<Server *>(1);

constexpr uint32_t OfferId = 7;

std::string textOf(const std::vector<uint8_t> &bytes)
{
  return std::string(bytes.begin(), bytes.end());
}

/**
 * @brief Manager is what the owner of the endpoints writes: the router of the
 * connection, which takes the list and the switch pause itself.
 */
class Manager : public FileMessageRouter<ClientProxyFileMessages>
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
 * @brief Session is a 1.10 proxy on a fake stream with the file messages of
 * the connection routed to a receive and a send endpoint, whose outlet is
 * the same proxy.
 */
struct Session
{
  Session()
      : proxy(new ClientProxy1_10("client", stream, kServer, &events)),
        out(*proxy),
        receive(out, file.factory(), [this] { return now; }),
        send(out, fakeEngineFactory([this] { return now; }), [this] { return now; })
  {
    // the constructor asks for the shape; drop what it wrote
    stream->takeWritten();
    // The proxy has a gate of its own, apart from the switch of the endpoint:
    // while it is closed the proxy parses the file messages and drops them.
    proxy->setFileTransferEnabled(true);
    proxy->setFileMessages(&manager);
    manager.setEndpoints(&receive, &send);
    receive.setReports(receiveReports());
    send.setReports(sendReports());
    receive.setEnabled(true);
    send.setEnabled(true);
    // the shape message completes the handshake; later messages go to
    // parseMessage
    exchange(infoMessage());
  }

  // the proxy takes ownership of the stream and goes first, while everything
  // it refers to is still there
  ~Session()
  {
    delete proxy;
  }

  //! Feeds \p bytes as one arrival and returns what the proxy wrote.
  std::string exchange(const std::string &bytes)
  {
    const std::vector<uint8_t> raw(bytes.begin(), bytes.end());
    feedMessage(*stream, raw, events);
    return textOf(stream->takeWritten());
  }

  //! Sends a file of @p body from this end and returns what went out: the
  //! offer, or nothing when the request was refused.
  std::string sendFile(const std::string &body)
  {
    send.sendFile("notes.txt", body.size(), sourceOf(body));
    return textOf(stream->takeWritten());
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

  FakeEventQueue events;
  FakeStream *stream = new FakeStream(&events);
  ClientProxy1_10 *proxy;
  ProxyFileMessageSink<ClientProxy1_10> out;
  Manager manager;
  MemoryFile file;
  double now = 100.0;
  FileReceiveEndpoint receive;
  FileSendEndpoint send;
  //! notes are the reports of the endpoints and the hooks of the manager.
  std::vector<std::string> notes;
};

} // namespace

class ClientProxyFileSinkTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void initTestCase();
  void everyMessage_sentThroughTheSink_reachesTheStreamAsTheEncoderWrites();
  void parsedMessages_driveTheEndpoints_andTheirAnswersGoOut();
  void queryListAndPause_goToTheManagerAndNoEndpointAnswers();

private:
  // One of each per test program: the proxies log and read the keyboard
  // layouts through the app util.  Declared before the slots, so they outlive
  // every harness.
  Arch m_arch;
  Log m_log;
  FakeAppUtil m_appUtil;
};

void ClientProxyFileSinkTests::initTestCase()
{
  m_arch.init();
}

/**
 * @brief Given a ClientProxy1_10, when each of its eleven messages is sent
 * through a ProxyFileMessageSink, then the stream holds what the encoder
 * writes for it.
 */
void ClientProxyFileSinkTests::everyMessage_sentThroughTheSink_reachesTheStreamAsTheEncoderWrites()
{
  Session session;
  auto *stream = static_cast<FakeStream *>(session.proxy->getStream());

  const FileOfferMsg offer{7, 2, 0x01020304u, "notes.txt"};
  session.out.sendFileOffer(offer);
  QCOMPARE(textOf(stream->takeWritten()), message(offer));

  const FileAcceptMsg accept{7, 1, 16};
  session.out.sendFileAccept(accept);
  QCOMPARE(textOf(stream->takeWritten()), message(accept));

  const FileQueryMsg query;
  session.out.sendFileQuery(query);
  QCOMPARE(textOf(stream->takeWritten()), message(query));

  const FileListMsg list{2, 0x05, {"alpha", "beta"}};
  session.out.sendFileList(list);
  QCOMPARE(textOf(stream->takeWritten()), message(list));

  const SwitchPauseMsg pause{30};
  session.out.sendSwitchPause(pause);
  QCOMPARE(textOf(stream->takeWritten()), message(pause));

  const WindowUpdateMsg update{7, 0};
  session.out.sendWindowUpdate(update);
  QCOMPARE(textOf(stream->takeWritten()), message(update));

  const FileCancelMsg cancel{7, 2};
  session.out.sendFileCancel(cancel);
  QCOMPARE(textOf(stream->takeWritten()), message(cancel));

  const FileChunkMsg chunk{7, 3, "abcde"};
  session.out.sendFileChunk(chunk);
  QCOMPARE(textOf(stream->takeWritten()), message(chunk));

  const FileAckMsg ack{7, 3};
  session.out.sendFileAck(ack);
  QCOMPARE(textOf(stream->takeWritten()), message(ack));

  const FileDataEndMsg end{7, 4, digestBytesOf("abcde")};
  session.out.sendFileDataEnd(end);
  QCOMPARE(textOf(stream->takeWritten()), message(end));

  const FileResultMsg result{7, 0, "notes (1).txt"};
  session.out.sendFileResult(result);
  QCOMPARE(textOf(stream->takeWritten()), message(result));
}

/**
 * @brief Given the messages of a connection are routed to the endpoints over
 * a ClientProxy1_10, when a file arrives and a file is sent, then each answer
 * the endpoint makes is on the stream as the encoder writes it, and the
 * owner hears the outcomes.
 */
void ClientProxyFileSinkTests::parsedMessages_driveTheEndpoints_andTheirAnswersGoOut()
{
  Session session;
  const std::string body = "abcde";

  // The peer offers a file: the endpoint accepts it.
  QCOMPARE(
      session.exchange(message(offerOf(OfferId, body.size()))),
      message(FileAcceptMsg{OfferId, AnswerAccept, DefaultCredit})
  );

  // The data and its end arrive together: each chunk is acknowledged and the
  // file lands.
  QCOMPARE(
      session.exchange(
          message(FileChunkMsg{OfferId, 0, body}) + message(FileDataEndMsg{OfferId, 1, digestBytesOf(body)})
      ),
      message(FileAckMsg{OfferId, 0}) + message(FileResultMsg{OfferId, TransferResultOk, "notes.txt"})
  );
  QCOMPARE(session.file.body(), body);

  // This end sends a file: the offer is on the stream, and the endpoint
  // streams the data once the peer accepts.
  QCOMPARE(session.sendFile("fghij"), message(offerOf(1, 5)));
  QCOMPARE(
      session.exchange(message(FileAcceptMsg{1, AnswerAccept, DefaultCredit})),
      message(FileChunkMsg{1, 0, "fghij"}) + message(FileDataEndMsg{1, 1, digestBytesOf("fghij")})
  );

  // The peer reports the final name; nothing goes back on the stream.
  QCOMPARE(session.exchange(message(FileResultMsg{1, TransferResultOk, "notes (1).txt"})), std::string());

  const std::vector<std::string> expected{"finished 7 notes.txt", "finished 1 notes (1).txt"};
  QCOMPARE(session.notes, expected);
  QVERIFY(!session.receive.isReceiving());
  QVERIFY(!session.send.isActive());
}

/**
 * @brief Given the messages are routed, when a query, a list and a switch
 * pause arrive, then they reach the manager and the endpoints answer none of
 * them.
 */
void ClientProxyFileSinkTests::queryListAndPause_goToTheManagerAndNoEndpointAnswers()
{
  Session session;

  QCOMPARE(
      session.exchange(
          message(FileQueryMsg{}) + message(FileListMsg{2, 0x05, {"alpha", "beta"}}) + message(SwitchPauseMsg{30})
      ),
      std::string()
  );

  const std::vector<std::string> expected{"query", "list 2", "pause 30"};
  QCOMPARE(session.manager.notes, expected);
  QVERIFY(session.notes.empty());
}

QTEST_GUILESS_MAIN(ClientProxyFileSinkTests)
#include "ClientProxyFileSinkTests.moc"
