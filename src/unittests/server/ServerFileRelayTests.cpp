/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "FakeAppUtil.h"
#include "ServerFileRelayEnds.h"
#include "ServerFileRelayFixture.h"

#include "arch/Arch.h"
#include "base/Log.h"

#include <QString>
#include <QTest>

#include <cstdint>
#include <string>
#include <vector>

using namespace deskflow;
using namespace deskflow::filetransfer;
using namespace deskflow::server;
using namespace deskflow::test;
using namespace deskflow::test::relay;


class ServerFileRelayTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void initTestCase();
  void offerWithTarget_isRelayedAndLandsOnTheReceiverWithItsDigest();
  void featureOff_offerIsStillRelayed();
  void unknownTarget_answersNoTarget();
  void destinationBusy_answersBusy();
  void receiverRemoved_senderIsToldPeerGone();
  void senderRemoved_receiverDropsTheTempFile();
  void localSendToAPeerOfARelay_isRefusedAsBusy();
  void relayAndLocalSend_neverShareAWireNumber();
  void creditFlowsEndToEnd();
  void overTheInFlightLimit_cancelsBothEnds();
  void realProxy_toA110PeerTheOfferIsTheFourFieldFormat();
  void realProxy_toA111PeerTheOfferCarriesAnEmptyTarget();

private:
  // One per test program: the code under test logs through it.
  [[maybe_unused]] Arch m_arch;
  [[maybe_unused]] Log m_log;
  // the server asks the app util for what the fixture has none of
  [[maybe_unused]] FakeAppUtil m_appUtil;
};

void ServerFileRelayTests::initTestCase()
{
  m_arch.init();
}

void ServerFileRelayTests::offerWithTarget_isRelayedAndLandsOnTheReceiverWithItsDigest()
{
  RelayWorld relay;
  relay.world.enable();
  const std::string body = chunks(3);

  relay.sender->send(QString("beta"), body);
  QCOMPARE(relay.portB->sink.codes(), std::string("FTOF"));
  const auto offer = at<FileOfferMsg>(relay.portB->sink, 0);
  QCOMPARE(offer.transferId, 1u);
  QCOMPARE(joinFileSize(offer.sizeHigh, offer.sizeLow), uint64_t(body.size()));
  QCOMPARE(offer.fileName, std::string("demo.txt"));
  // the target is off the offer: the receiver gets it as a plain offer
  QVERIFY(offer.targetName.empty());
  QVERIFY(relay.receiver->take(*relay.portB));
  QCOMPARE(at<FileOfferMsg>(relay.receiver->seen, 0).targetName, std::string());

  relay.accept();
  QCOMPARE(relay.sender->seen.codes(), std::string("FTAR"));
  const auto answer = at<FileAcceptMsg>(relay.sender->seen, 0);
  QCOMPARE(answer.transferId, 1u);
  QCOMPARE(answer.result, AnswerAccept);

  relay.settle();
  // every chunk went through, with the number of the sending end
  QCOMPARE(relay.sender->seen.codes(), std::string("FTAR FTAK FTAK FTAK FTDN"));
  QCOMPARE(relay.receiver->seen.codes(), std::string("FTOF FTCH FTCH FTCH FTEN"));
  QCOMPARE(chunkBodies(relay.receiver->seen), body);
  QCOMPARE(at<FileAckMsg>(relay.sender->seen, 2).transferId, 1u);
  const auto result = at<FileResultMsg>(relay.sender->seen, 4);
  QCOMPARE(result.transferId, 1u);
  QCOMPARE(result.status, TransferResultOk);
  QCOMPARE(result.fileName, std::string("demo.txt"));
  // the digest was checked by the receiver and the file landed there
  QCOMPARE(bodyIn(relay.world, "demo.txt"), body);
  QCOMPARE(relay.sender->outcome, std::string("finished demo.txt"));
  QCOMPARE(relay.world.manager->relayedCount(), size_t(0));
  // the primary has no transfer of its own and tells its GUI nothing
  QVERIFY(relay.world.gui.empty());
}

void ServerFileRelayTests::featureOff_offerIsStillRelayed()
{
  // a relay writes nothing here, so the switch of this computer plays no part
  RelayWorld relay;
  relay.offer(Body);
  relay.settle();
  QCOMPARE(bodyIn(relay.world, "demo.txt"), Body);
  QCOMPARE(relay.sender->outcome, std::string("finished demo.txt"));
}

void ServerFileRelayTests::unknownTarget_answersNoTarget()
{
  RelayWorld relay;
  relay.world.enable();
  relay.sender->send(QString("delta"), Body);
  relay.sender->deliver();

  QCOMPARE(relay.sender->seen.codes(), std::string("FTAR"));
  const auto answer = at<FileAcceptMsg>(relay.sender->seen, 0);
  QCOMPARE(answer.transferId, 1u);
  QCOMPARE(answer.result, AnswerNoTarget);
  // nothing went to any peer and nothing is kept
  QCOMPARE(relay.portB->sink.count(), size_t(0));
  QCOMPARE(relay.world.manager->relayedCount(), size_t(0));
  QCOMPARE(relay.sender->outcome, std::string("failed 3 6"));
  QVERIFY(relay.world.gui.empty());
}

void ServerFileRelayTests::destinationBusy_answersBusy()
{
  RelayWorld relay;
  relay.world.enable();
  relay.world.files[Path] = Body;
  QVERIFY(relay.world.manager->sendFile(QString("beta"), Path));

  relay.sender->send(QString("beta"), Body);
  relay.sender->deliver();
  QCOMPARE(relay.sender->seen.codes(), std::string("FTAR"));
  QCOMPARE(at<FileAcceptMsg>(relay.sender->seen, 0).result, AnswerBusy);
  // the offer of this computer is the only thing beta was sent
  QCOMPARE(relay.portB->sink.codes(), std::string("FTOF"));
  QCOMPARE(relay.world.manager->relayedCount(), size_t(0));
}

void ServerFileRelayTests::receiverRemoved_senderIsToldPeerGone()
{
  RelayWorld relay;
  relay.world.enable();
  // a file larger than the window: the sender is still sending when beta goes
  relay.offer(chunks(20));
  relay.accept();
  relay.sender->deliver();

  relay.world.manager->removePeer(&relay.world.b);

  QCOMPARE(relay.portA->sink.codes(), std::string("FTCL"));
  const auto cancel = at<FileCancelMsg>(relay.portA->sink, 0);
  QCOMPARE(cancel.transferId, 1u);
  QCOMPARE(cancel.reason, static_cast<uint8_t>(CancelReason::PeerGone));
  relay.sender->deliver();
  QCOMPARE(relay.sender->outcome, std::string("failed 7 0"));
  QCOMPARE(relay.world.manager->relayedCount(), size_t(0));
}

void ServerFileRelayTests::senderRemoved_receiverDropsTheTempFile()
{
  RelayWorld relay;
  relay.world.enable();
  relay.offer(chunks(20));
  relay.accept();
  // sixteen chunks are written on the receiver's side, and no end of data
  QVERIFY(relay.receiver->take(*relay.portB));
  QCOMPARE(relay.world.discards, size_t(0));

  relay.world.manager->removePeer(&relay.world.a);

  QCOMPARE(relay.portB->sink.codes(), std::string("FTCL"));
  const auto cancel = at<FileCancelMsg>(relay.portB->sink, 0);
  QCOMPARE(cancel.transferId, 1u);
  QCOMPARE(cancel.reason, static_cast<uint8_t>(CancelReason::PeerGone));
  QVERIFY(relay.receiver->take(*relay.portB));
  QCOMPARE(relay.world.discards, size_t(1));
  QVERIFY(relay.world.landed.empty());
  // the result of the receiver has no relay left to go through
  const size_t told = relay.portA->sink.count();
  relay.receiver->reply(*relay.portB->router);
  QCOMPARE(relay.portA->sink.count(), told);
  QCOMPARE(relay.sender->outcome, std::string());
}

void ServerFileRelayTests::localSendToAPeerOfARelay_isRefusedAsBusy()
{
  RelayWorld relay;
  relay.world.enable();
  relay.world.files[Path] = Body;
  relay.sender->send(QString("beta"), Body);

  QVERIFY(!relay.world.manager->sendFile(QString("beta"), Path));
  QCOMPARE(relay.world.gui, (std::vector<std::string>{"1 failed 0 0 busy"}));
  // the offer of the relay is all beta was sent
  QCOMPARE(relay.portB->sink.codes(), std::string("FTOF"));
}

void ServerFileRelayTests::relayAndLocalSend_neverShareAWireNumber()
{
  RelayWorld relay;
  relay.world.enable();
  relay.world.files[Path] = Body;
  relay.world.files[OtherPath] = "other";

  // a local send comes first: it takes the number 1 on the way to beta
  QVERIFY(relay.world.manager->sendFile(QString("beta"), Path));
  relay.receiver->take(*relay.portB);
  relay.settle();
  QCOMPARE(bodyIn(relay.world, "demo.txt"), Body);

  // the relay takes the next number, not the one the local send used
  relay.sender->send(QString("beta"), Body);
  QCOMPARE(at<FileOfferMsg>(relay.portB->sink, 0).transferId, 2u);
  relay.receiver->take(*relay.portB);
  relay.settle();
  QCOMPARE(relay.world.manager->relayedCount(), size_t(0));

  // and the local send after it starts above both: beta takes the offer
  QVERIFY(relay.world.manager->sendFile(QString("beta"), OtherPath));
  QCOMPARE(at<FileOfferMsg>(relay.portB->sink, 0).transferId, 3u);
  relay.receiver->take(*relay.portB);
  QCOMPARE(relay.receiver->out.codes(), std::string("FTAR"));
  QCOMPARE(at<FileAcceptMsg>(relay.receiver->out, 0).result, AnswerAccept);
  relay.settle();
  QCOMPARE(relay.world.gui.back(), std::string("2 finished 5 5 other.txt"));
  // demo.txt, demo (1).txt and other.txt
  QCOMPARE(relay.world.contents.size(), size_t(3));
}

void ServerFileRelayTests::creditFlowsEndToEnd()
{
  // the test stands where the receiver of beta is and sets its window, so
  // that the real sender of alpha is held by it through the relay
  RelayWorld relay;
  relay.world.enable();
  const std::string body = chunks(6);
  auto &fromBeta = *relay.portB->router;
  const auto countOf = [](const RecordingSink &sink) { return occurrences(sink.codes(), "FTCH"); };
  const auto endsSent = [](const RecordingSink &sink) { return occurrences(sink.codes(), "FTEN"); };

  relay.sender->send(QString("beta"), body);
  QCOMPARE(relay.portB->sink.codes(), std::string("FTOF"));
  // beta takes it and allows two chunks
  fromBeta.fileAccept(FileAcceptMsg{1, AnswerAccept, 2});
  relay.sender->deliver();
  QCOMPARE(countOf(relay.portB->sink), size_t(2));
  QCOMPARE(endsSent(relay.portB->sink), size_t(0));
  QCOMPARE(relay.sender->outcome, std::string());

  // the window is shut: two acknowledgements free nothing
  fromBeta.windowUpdate(WindowUpdateMsg{1, 0});
  relay.sender->deliver();
  relay.portB->sink.takeBytes();
  fromBeta.fileAck(FileAckMsg{1, 0});
  fromBeta.fileAck(FileAckMsg{1, 1});
  relay.sender->deliver();
  QCOMPARE(countOf(relay.portB->sink), size_t(0));
  QCOMPARE(occurrences(relay.sender->seen.codes(), "FTAK"), size_t(2));
  QCOMPARE(occurrences(relay.sender->seen.codes(), "FTEN"), size_t(0));

  // one chunk at a time
  fromBeta.windowUpdate(WindowUpdateMsg{1, 1});
  relay.sender->deliver();
  QCOMPARE(countOf(relay.portB->sink), size_t(1));
  relay.portB->sink.takeBytes();
  fromBeta.fileAck(FileAckMsg{1, 2});
  relay.sender->deliver();
  QCOMPARE(countOf(relay.portB->sink), size_t(1));

  // opened wide, the rest of the file follows and ends
  fromBeta.windowUpdate(WindowUpdateMsg{1, DefaultCredit});
  relay.sender->deliver();
  QCOMPARE(countOf(relay.portB->sink), size_t(3));
  QCOMPARE(endsSent(relay.portB->sink), size_t(1));
  QVERIFY(relay.world.gui.empty());
}

void ServerFileRelayTests::overTheInFlightLimit_cancelsBothEnds()
{
  RelayWorld relay;
  relay.world.enable();
  auto offer = offerOf(1, Body.size());
  offer.targetName = "beta";
  relay.portA->router->fileOffer(offer);
  QVERIFY(relay.receiver->take(*relay.portB));
  QVERIFY(relay.receiver->reply(*relay.portB->router));
  QCOMPARE(relay.world.manager->relayedCount(), size_t(1));

  // more than twice the window in flight, before a single acknowledgement
  relay.portA->router->fileChunk(FileChunkMsg{1, 0, std::string(2ULL * DefaultCredit * MaxChunkBytes + 1, 'x')});

  QCOMPARE(relay.portA->sink.codes(), std::string("FTAR FTCL"));
  QCOMPARE(at<FileCancelMsg>(relay.portA->sink, 1).reason, static_cast<uint8_t>(CancelReason::Error));
  QCOMPARE(relay.portB->sink.codes(), std::string("FTCL"));
  QCOMPARE(at<FileCancelMsg>(relay.portB->sink, 0).transferId, 1u);
  QCOMPARE(relay.world.manager->relayedCount(), size_t(0));
  // the receiver drops its temp file and its result has no relay to go by
  QVERIFY(relay.receiver->take(*relay.portB));
  relay.receiver->reply(*relay.portB->router);
  QCOMPARE(relay.world.discards, size_t(1));
  QVERIFY(relay.world.landed.empty());
  QCOMPARE(relay.portA->sink.count(), size_t(2));
}

void ServerFileRelayTests::realProxy_toA110PeerTheOfferIsTheFourFieldFormat()
{
  WiredServer wired;
  wired.enable();
  RealServerFixture &fixture = *wired.fixture;
  // a third peer behind a 1.10 proxy, bound by hand
  auto *stream = new FakeStream(&fixture.events());
  ClientProxy1_10 old("gamma", stream, &fixture.server(), &fixture.events());
  const void *key = &old;
  // the peer is forgotten while its proxy lives, however the test ends
  struct Remove
  {
    ~Remove()
    {
      manager->removePeer(key);
    }
    ServerFileTransferManager *manager;
    const void *key;
  } remove{&wired.glue->manager(), key};
  stream->takeWritten();
  feedMessage(*stream, asBytes(infoMessage()), fixture.events());
  // the shape message is answered too
  stream->takeWritten();
  wired.glue->manager().addPeer(key, QString("gamma"), 10, makeProxyFilePeerPort(old));

  wired.fixture->sendUpstreamBytes(Peer::A, message(offerTo(1, Body.size(), "gamma")));
  QCOMPARE(stream->takeWritten(), asBytes(message(offerOf(1, Body.size()))));

  // gamma takes it and answers in the formats it knows
  feedMessage(*stream, asBytes(message(FileAcceptMsg{1, AnswerAccept, DefaultCredit})), fixture.events());
  std::string toAlpha = wired.fixture->takeWritten(Peer::A);
  QCOMPARE(takeMessage<FileAcceptMsg>(toAlpha, kMsgFFileAccept).transferId, 1u);
  QVERIFY(toAlpha.empty());

  const std::string file = message(FileChunkMsg{1, 0, Body}) + message(endOf(1, 1, Body));
  wired.fixture->sendUpstreamBytes(Peer::A, file);
  QCOMPARE(stream->takeWritten(), asBytes(file));
  feedMessage(
      *stream, asBytes(message(FileAckMsg{1, 0}) + message(FileResultMsg{1, TransferResultOk, "notes.txt"})),
      fixture.events()
  );
  toAlpha = wired.fixture->takeWritten(Peer::A);
  QCOMPARE(takeMessage<FileAckMsg>(toAlpha, kMsgFFileAck).transferId, 1u);
  QCOMPARE(takeMessage<FileResultMsg>(toAlpha, kMsgFFileResult).status, TransferResultOk);
  QVERIFY(toAlpha.empty());
  // nothing is written here: gamma is the receiver, and it lands where it is
  QVERIFY(wired.world.landed.empty());
  QVERIFY(wired.world.gui.empty());
}

void ServerFileRelayTests::realProxy_toA111PeerTheOfferCarriesAnEmptyTarget()
{
  WiredServer wired;
  wired.enable();
  auto &fixture = *wired.fixture;

  fixture.sendUpstreamBytes(Peer::A, message(offerTo(5, Body.size(), "B")));
  QVERIFY(fixture.takeWritten(Peer::B) == message(offerTo(1, Body.size(), "")));

  fixture.sendUpstreamBytes(Peer::B, message(FileAcceptMsg{1, AnswerAccept, DefaultCredit}));
  std::string toAlpha = fixture.takeWritten(Peer::A);
  const auto answer = takeMessage<FileAcceptMsg>(toAlpha, kMsgFFileAccept);
  QCOMPARE(answer.transferId, 5u);
  QCOMPARE(answer.result, AnswerAccept);
  QVERIFY(toAlpha.empty());

  fixture.sendUpstreamBytes(Peer::A, message(FileChunkMsg{5, 0, Body}) + message(endOf(5, 1, Body)));
  QVERIFY(fixture.takeWritten(Peer::B) == message(FileChunkMsg{1, 0, Body}) + message(endOf(1, 1, Body)));

  fixture.sendUpstreamBytes(
      Peer::B, message(FileAckMsg{1, 0}) + message(FileResultMsg{1, TransferResultOk, "notes.txt"})
  );
  toAlpha = fixture.takeWritten(Peer::A);
  QCOMPARE(takeMessage<FileAckMsg>(toAlpha, kMsgFFileAck).transferId, 5u);
  QCOMPARE(takeMessage<FileResultMsg>(toAlpha, kMsgFFileResult).transferId, 5u);
  QVERIFY(toAlpha.empty());
  // nothing is written here: beta is the receiver, and it lands where it is
  QVERIFY(wired.world.landed.empty());
  QVERIFY(wired.world.gui.empty());
}

QTEST_GUILESS_MAIN(ServerFileRelayTests)
#include "ServerFileRelayTests.moc"
