/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "FileSessionTestFakes.h"
#include "base/Log.h"

#include "deskflow/filetransfer/FileMessageRouter.h"

#include <QTest>

#include <cstdint>
#include <string>
#include <vector>

using namespace deskflow::filetransfer;
using namespace deskflow::test;

namespace {

constexpr uint32_t Incoming = 7;
constexpr uint32_t Outgoing = 1;

/**
 * @brief PeerMessages is the shape of the receiver interface of a proxy,
 * without a proxy: the eleven methods a 1.10 proxy calls.
 */
class PeerMessages
{
public:
  virtual ~PeerMessages() = default;
  virtual void fileOffer(const FileOfferMsg &) = 0;
  virtual void fileAccept(const FileAcceptMsg &) = 0;
  virtual void fileQuery(const FileQueryMsg &) = 0;
  virtual void fileList(const FileListMsg &) = 0;
  virtual void switchPause(const SwitchPauseMsg &) = 0;
  virtual void windowUpdate(const WindowUpdateMsg &) = 0;
  virtual void fileCancel(const FileCancelMsg &) = 0;
  virtual void fileChunk(const FileChunkMsg &) = 0;
  virtual void fileAck(const FileAckMsg &) = 0;
  virtual void fileDataEnd(const FileDataEndMsg &) = 0;
  virtual void fileResult(const FileResultMsg &) = 0;
};

/**
 * @brief Manager is the router of a connection with the three messages that
 * belong to the owner, which only records them here.
 */
class Manager : public FileMessageRouter<PeerMessages>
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
 * @brief Fixture is a manager over a receive and a send endpoint on one
 * recording sink, both enabled.
 */
struct Fixture
{
  Fixture()
      : receive(sink, file.factory(), [this] { return now; }),
        send(sink, fakeEngineFactory([this] { return now; }, &engines), [this] { return now; })
  {
    manager.setEndpoints(&receive, &send);
    ReceiveReports incoming;
    incoming.cancelled = [this](uint32_t id) { notes.push_back("receive cancelled " + text(id)); };
    incoming.failed = [this](uint32_t id, FileFailure failure, uint32_t detail) {
      notes.push_back("receive failed " + text(id, static_cast<uint32_t>(failure), detail));
    };
    receive.setReports(incoming);
    SendReports outgoing;
    outgoing.finished = [this](uint32_t id, const QString &name) {
      notes.push_back("send finished " + text(id, name.toStdString()));
    };
    outgoing.failed = [this](uint32_t id, FileFailure failure, uint32_t detail) {
      notes.push_back("send failed " + text(id, static_cast<uint32_t>(failure), detail));
    };
    send.setReports(outgoing);
    receive.setEnabled(true);
    send.setEnabled(true);
  }

  RecordingSink sink;
  MemoryFile file;
  Manager manager;
  size_t engines = 0;
  double now = 100.0;
  FileReceiveEndpoint receive;
  FileSendEndpoint send;
  std::vector<std::string> notes;
};

} // namespace

class FileMessageRouterTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void initTestCase();
  void eachMessage_reachesItsOwnEndpoint();
  void cancel_reachesTheEndpointOfItsIdOnly();
  void listQueryAndPause_belongToTheManager();
  void withoutEndpoints_messagesAreDropped();

private:
  // One per test program: the code under test logs through it.
  [[maybe_unused]] Log m_log;
};

void FileMessageRouterTests::initTestCase()
{
}

/**
 * @brief Given both endpoints are set, when the messages of a transfer in
 * each direction arrive, then each one drives the endpoint of its direction.
 */
void FileMessageRouterTests::eachMessage_reachesItsOwnEndpoint()
{
  Fixture fixture;
  const std::string body = "abcde";

  // The messages of the peer's file go to the receive endpoint.
  fixture.manager.fileOffer(offerOf(Incoming, body.size()));
  fixture.manager.fileChunk({Incoming, 0, body});
  fixture.manager.fileDataEnd(endOf(Incoming, 1, body));
  QVERIFY(!fixture.receive.isReceiving());

  // The answers to our file go to the send endpoint.
  QVERIFY(fixture.send.sendFile("notes.txt", body.size(), sourceOf(body)));
  fixture.manager.fileAccept({Outgoing, AnswerAccept, DefaultCredit});
  fixture.manager.fileAck({Outgoing, 0});
  fixture.manager.fileResult({Outgoing, TransferResultOk, "notes.txt"});

  QCOMPARE(fixture.sink.codes(), std::string("FTAR FTAK FTDN FTOF FTCH FTEN"));
  const std::vector<std::string> expected{"send finished 1 notes.txt"};
  QCOMPARE(fixture.notes, expected);
  QVERIFY(!fixture.send.isActive());
}

/**
 * @brief Given a transfer runs in each direction, when a cancel arrives, then
 * it ends the transfer of its id and leaves the other alone.
 */
void FileMessageRouterTests::cancel_reachesTheEndpointOfItsIdOnly()
{
  Fixture fixture;
  const std::string body = "abcde";
  fixture.manager.fileOffer(offerOf(Incoming, body.size()));
  QVERIFY(fixture.send.sendFile("notes.txt", body.size(), sourceOf(body)));
  QVERIFY(fixture.receive.isReceiving());
  QVERIFY(fixture.send.isActive());

  // The peer cancels the file it is sending us; our own file goes on.
  fixture.manager.fileCancel({Incoming, static_cast<uint8_t>(CancelReason::User)});
  QVERIFY(!fixture.receive.isReceiving());
  QVERIFY(fixture.send.isActive());

  // The peer cancels the file we are sending; nothing is received now.
  fixture.manager.fileCancel({Outgoing, static_cast<uint8_t>(CancelReason::Error)});
  QVERIFY(!fixture.send.isActive());

  QCOMPARE(fixture.sink.codes(), std::string("FTAR FTOF FTDN"));
  const std::vector<std::string> expected{"receive failed 7 5 0", "send failed 1 5 1"};
  QCOMPARE(fixture.notes, expected);
}

/**
 * @brief Given a manager, when a query, a list and a switch pause arrive, then
 * they are handled by the manager and neither endpoint answers.
 */
void FileMessageRouterTests::listQueryAndPause_belongToTheManager()
{
  Fixture fixture;

  fixture.manager.fileQuery({});
  fixture.manager.fileList({2, 0x05, {"alpha", "beta"}});
  fixture.manager.switchPause({30});

  QCOMPARE(fixture.sink.count(), static_cast<size_t>(0));
  const std::vector<std::string> expected{"query", "list 2", "pause 30"};
  QCOMPARE(fixture.manager.notes, expected);
  QVERIFY(fixture.notes.empty());
}

/**
 * @brief Given no endpoint is set, when file messages arrive, then nothing
 * happens and nothing breaks.
 */
void FileMessageRouterTests::withoutEndpoints_messagesAreDropped()
{
  Manager manager;
  manager.setEndpoints(nullptr, nullptr);

  manager.fileOffer(offerOf(Incoming, 5));
  manager.fileAccept({Outgoing, AnswerAccept, DefaultCredit});
  manager.windowUpdate({Outgoing, 1});
  manager.fileCancel({Incoming, static_cast<uint8_t>(CancelReason::User)});
  manager.fileChunk({Incoming, 0, "abcde"});
  manager.fileAck({Outgoing, 0});
  manager.fileDataEnd(endOf(Incoming, 1, "abcde"));
  manager.fileResult({Outgoing, TransferResultOk, "notes.txt"});

  QVERIFY(manager.notes.empty());
}

QTEST_GUILESS_MAIN(FileMessageRouterTests)
#include "FileMessageRouterTests.moc"
