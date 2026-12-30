/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "FakeAppUtil.h"
#include "RealServerFixture.h"

#include "../deskflow/ServerFileTransferManagerFixture.h"
#include "../shared/FileMessageWire.h"
#include "arch/Arch.h"
#include "base/Log.h"
#include "deskflow/filetransfer/FileEncodedMessages.h"
#include "server/ClientProxy1_10.h"
#include "server/Server.h"
#include "server/ServerFileTransferGlue.h"

#include <QString>
#include <QStringList>
#include <QTest>

#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

using namespace deskflow;
using namespace deskflow::filetransfer;
using namespace deskflow::server;
using namespace deskflow::test;

namespace {

const std::string Body = "abcde";
const QString Path = QString("c:/drop/demo.txt");
//! The secondary computers of the fixture are named A and B.
const QString PeerA = QString("A");
const QString PeerB = QString("B");

//! A whole file as the peer writes it: the offer, two chunks and the end.
std::string fileOffered(uint32_t id, const std::string &body)
{
  std::string bytes = message(offerOf(id, body.size()));
  const auto half = static_cast<uint32_t>(body.size() / 2);
  bytes += message(FileChunkMsg{id, 0, body.substr(0, half)});
  bytes += message(FileChunkMsg{id, 1, body.substr(half)});
  bytes += message(endOf(id, 2, body));
  return bytes;
}

/**
 * @brief takeMessage takes the message at the start of \p bytes when it has
 * the code \p code, and leaves the rest. It throws when another message came
 * first or none did, which fails the test.
 */
template <typename Msg> Msg takeMessage(std::string &bytes, const char *code)
{
  if (!isMessage(code, bytes)) {
    throw std::runtime_error(std::string("expected a message with the code ") + code);
  }
  MessageBytes stream(bytes);
  stream.read(nullptr, 4);
  Msg msg;
  decode(stream, msg);
  bytes.erase(0, bytes.size() - stream.getSize());
  return msg;
}

//! names turns a list message into what a test compares.
QStringList namesOf(const FileListMsg &list)
{
  QStringList names;
  for (const auto &name : list.names) {
    names.append(QString::fromStdString(name));
  }
  return names;
}

/**
 * @brief WiredServer is a real server on 1.10 proxies with the glue behind
 * it. The glue takes its files and its reports from a ManagerWorld, which is
 * otherwise unused: its own manager gets nothing.
 */
struct WiredServer
{
  explicit WiredServer(int minorVersion = 10)
  {
    RealServerFixture::Options options;
    options.peerMinorVersion = minorVersion;
    fixture = std::make_unique<RealServerFixture>(options);
    // the switch pause and the sides belong to the real server here, not to
    // the world that records them: left out, the glue binds them to the server
    auto environment = world.environment();
    environment.setSwitchPaused = nullptr;
    environment.neighbourSides = nullptr;
    glue = std::make_unique<ServerFileTransferGlue>(fixture->events(), QString("s"), environment);
    glue->attach(fixture->server());
  }

  //! enable turns the feature on with a receive folder.
  void enable()
  {
    filetransfer::FileSettings settings;
    settings.enabled = true;
    settings.receiveDir = QString("receive");
    glue->applySettings(settings);
  }

  ManagerWorld world;
  std::unique_ptr<RealServerFixture> fixture;
  std::unique_ptr<ServerFileTransferGlue> glue;
};

} // namespace

class ServerFileTransferTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void initTestCase();
  void realProxy_answersAQueryOnTheStream();
  void realProxy_landsAFileThePeerSends();
  void realProxy_sendsALocalFile();
  void switchPauseMessage_pausesTheServer();
  void disconnectedPeer_leavesNothingBehind();
  void peerBelow110_isNotBound();
  void postedCommand_runsOnTheEventThread();

private:
  // One per test program: the code under test logs through it.
  [[maybe_unused]] Arch m_arch;
  [[maybe_unused]] Log m_log;
  // the server asks the app util for what the fixture has none of
  [[maybe_unused]] deskflow::test::FakeAppUtil m_appUtil;
};

void ServerFileTransferTests::initTestCase()
{
  m_arch.init();
}

void ServerFileTransferTests::realProxy_answersAQueryOnTheStream()
{
  WiredServer wired;
  QCOMPARE(wired.glue->manager().peerNames(), (QStringList({PeerA, PeerB})));

  // off until the settings arrive: answered at once, with an empty list
  wired.fixture->sendUpstreamBytes(Peer::A, message(FileQueryMsg{}));
  std::string bytes = wired.fixture->takeWritten(Peer::A);
  const auto empty = takeMessage<FileListMsg>(bytes, kMsgFFileList);
  QCOMPARE(empty.count, static_cast<uint16_t>(0));
  QVERIFY(bytes.empty());

  wired.enable();
  // A is right of S and B is below it; the computer that asked is left out
  wired.fixture->sendUpstreamBytes(Peer::A, message(FileQueryMsg{}));
  bytes = wired.fixture->takeWritten(Peer::A);
  const auto list = takeMessage<FileListMsg>(bytes, kMsgFFileList);
  QCOMPARE(namesOf(list), (QStringList({QString("s"), PeerB})));
  QCOMPARE(list.edgeMask, static_cast<uint8_t>(0x14));
  QVERIFY(bytes.empty());

  // the GUI of this computer is answered without this computer in the list
  wired.glue->requestTargets();
  QCOMPARE(wired.world.gui.back(), std::string("targets A B 20"));
}

void ServerFileTransferTests::realProxy_landsAFileThePeerSends()
{
  WiredServer wired;
  wired.enable();

  wired.fixture->sendUpstreamBytes(Peer::A, fileOffered(5, Body));
  std::string bytes = wired.fixture->takeWritten(Peer::A);
  const auto answer = takeMessage<FileAcceptMsg>(bytes, kMsgFFileAccept);
  QCOMPARE(answer.transferId, 5u);
  QCOMPARE(answer.result, static_cast<uint8_t>(AnswerAccept));
  takeMessage<FileAckMsg>(bytes, kMsgFFileAck);
  takeMessage<FileAckMsg>(bytes, kMsgFFileAck);
  const auto result = takeMessage<FileResultMsg>(bytes, kMsgFFileResult);
  QCOMPARE(result.status, static_cast<uint8_t>(TransferResultOk));
  QVERIFY(bytes.empty());

  QCOMPARE(wired.world.contents.at("notes.txt"), Body);
  QCOMPARE(wired.world.gui.back(), std::string("1 received 5 5 notes.txt"));

  // the number was answered: the same offer again gets nothing
  wired.fixture->sendUpstreamBytes(Peer::A, message(offerOf(5, Body.size())));
  QVERIFY(wired.fixture->takeWritten(Peer::A).empty());
}

void ServerFileTransferTests::realProxy_sendsALocalFile()
{
  WiredServer wired;
  wired.enable();
  wired.world.files[Path] = Body;

  QVERIFY(wired.glue->manager().sendFile(PeerA, Path));
  std::string bytes = wired.fixture->takeWritten(Peer::A);
  const auto offer = takeMessage<FileOfferMsg>(bytes, kMsgFFileOffer);
  QCOMPARE(offer.transferId, 1u);
  QCOMPARE(offer.fileName, std::string("demo.txt"));
  QVERIFY(bytes.empty());
  QCOMPARE(wired.world.gui, (std::vector<std::string>{"1 sending 0 5"}));

  // the peer takes it and acknowledges it
  wired.fixture->sendUpstreamBytes(Peer::A, message(FileAcceptMsg{1, AnswerAccept, DefaultCredit}));
  bytes = wired.fixture->takeWritten(Peer::A);
  const auto chunk = takeMessage<FileChunkMsg>(bytes, kMsgFFileChunk);
  QCOMPARE(chunk.data, Body);
  takeMessage<FileDataEndMsg>(bytes, kMsgFFileDataEnd);
  QVERIFY(bytes.empty());
  wired.fixture->sendUpstreamBytes(
      Peer::A, message(FileAckMsg{1, 0}) + message(FileResultMsg{1, TransferResultOk, "demo (1).txt"})
  );
  QVERIFY(wired.fixture->takeWritten(Peer::A).empty());
  QCOMPARE(wired.world.gui.back(), std::string("1 finished 5 5 demo (1).txt"));

  // a name that is not connected fails before the wire
  QVERIFY(!wired.glue->manager().sendFile(QString("C"), Path));
  QCOMPARE(wired.world.gui.back(), std::string("2 failed 0 0 no-target"));
  QVERIFY(wired.fixture->takeWritten(Peer::B).empty());
}

void ServerFileTransferTests::switchPauseMessage_pausesTheServer()
{
  WiredServer wired;
  QVERIFY(!wired.fixture->server().isSwitchPaused());

  // honoured with the feature off, on the event thread of the server
  wired.fixture->sendUpstreamBytes(Peer::A, message(SwitchPauseMsg{20}));
  QVERIFY(wired.fixture->server().isSwitchPaused());
  QCOMPARE(wired.world.gui.back(), std::string("pause 1 20"));

  wired.fixture->sendUpstreamBytes(Peer::A, message(SwitchPauseMsg{0}));
  QVERIFY(!wired.fixture->server().isSwitchPaused());
  QCOMPARE(wired.world.gui.back(), std::string("pause 0 0"));

  // the pause the GUI asks for reaches the same state
  wired.glue->setSwitchPause(30);
  QVERIFY(wired.fixture->server().isSwitchPaused());
  wired.glue->setSwitchPause(0);
  QVERIFY(!wired.fixture->server().isSwitchPaused());
}

void ServerFileTransferTests::disconnectedPeer_leavesNothingBehind()
{
  WiredServer wired;
  wired.enable();
  auto *proxy = wired.fixture->proxy(Peer::A);
  QVERIFY(proxy != nullptr);
  QVERIFY(wired.glue->manager().peerMessages(proxy) != nullptr);
  // a file half way in, and a pause this peer asked for
  std::string partial = message(offerOf(1, Body.size()));
  partial += message(FileChunkMsg{1, 0, "ab"});
  wired.fixture->sendUpstreamBytes(Peer::A, partial + message(SwitchPauseMsg{20}));
  wired.fixture->discardMessages(Peer::A);
  QVERIFY(wired.fixture->server().isSwitchPaused());

  wired.fixture->disconnectPeer(Peer::A);

  QVERIFY(wired.glue->manager().peerMessages(proxy) == nullptr);
  QCOMPARE(wired.glue->manager().peerNames(), (QStringList({PeerB})));
  QCOMPARE(wired.world.discards, size_t(1));
  QVERIFY(wired.world.landed.empty());
  // the pause it asked for was released before its transfer was reported
  const auto count = wired.world.gui.size();
  QCOMPARE(wired.world.gui.at(count - 2), std::string("pause 0 0"));
  QCOMPARE(wired.world.gui.back(), std::string("1 failed 0 5 peer-gone"));
  QVERIFY(!wired.fixture->server().isSwitchPaused());

  // the other connection is untouched: its gate is open and it can land a file
  wired.fixture->sendUpstreamBytes(Peer::B, fileOffered(1, Body));
  const std::string bytes = wired.fixture->takeWritten(Peer::B);
  std::string rest = bytes;
  QCOMPARE(takeMessage<FileAcceptMsg>(rest, kMsgFFileAccept).result, static_cast<uint8_t>(AnswerAccept));
  QCOMPARE(wired.world.contents.at("notes.txt"), Body);

  QVERIFY(!wired.glue->manager().sendFile(PeerA, Path));
  QCOMPARE(wired.world.gui.back(), std::string("3 failed 0 0 no-target"));
}

void ServerFileTransferTests::postedCommand_runsOnTheEventThread()
{
  // The fixture pumps its queue with settle() rather than running loop(): what
  // this shows is that a posted command waits for the event queue and runs
  // once there, which is how the commands of the GUI reach the manager.
  WiredServer wired;
  int runs = 0;
  const auto *proxy = wired.fixture->proxy(Peer::A);

  wired.glue->post([&runs, proxy, &wired] {
    ++runs;
    // on the event thread the proxies may be used
    QVERIFY(wired.glue->manager().peerMessages(proxy) != nullptr);
  });

  QCOMPARE(runs, 0);
  wired.fixture->settle();
  QCOMPARE(runs, 1);
}

void ServerFileTransferTests::peerBelow110_isNotBound()
{
  // the proxy is of 1.10, but the peer at its end speaks 1.9
  WiredServer wired(9);
  wired.enable();
  QCOMPARE(wired.glue->manager().peerNames(), (QStringList({PeerA, PeerB})));
  QVERIFY(wired.glue->manager().peerMessages(wired.fixture->proxy(Peer::A)) == nullptr);

  // nothing is sent: a 1.9 peer cannot be talked to about files
  QVERIFY(wired.fixture->takeWritten(Peer::A).empty());
  QVERIFY(!wired.glue->manager().sendFile(PeerA, Path));
  QCOMPARE(wired.world.gui.back(), std::string("1 failed 0 0 old-version"));
  wired.glue->requestTargets();
  QCOMPARE(wired.world.gui.back(), std::string("targets 20"));
}

QTEST_GUILESS_MAIN(ServerFileTransferTests)
#include "ServerFileTransferTests.moc"
