/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "ServerFileTransferManagerFixture.h"
#include "../shared/LogCapture.h"
#include "base/Log.h"
#include "deskflow/filetransfer/FileReceiveDir.h"
#include "server/ServerFileWords.h"
#include "server/ServerFilePeer.h"

#include <QDir>
#include <QString>
#include <QStringList>
#include <QTest>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

using namespace deskflow;
using namespace deskflow::filetransfer;
using namespace deskflow::server;
using namespace deskflow::test;

namespace {

const std::string Body = "abcde";
const QString Path = QString("c:/drop/demo.txt");

QStringList namesOf(const std::vector<std::string> &names)
{
  QStringList result;
  for (const auto &name : names) {
    result.append(QString::fromStdString(name));
  }
  return result;
}

} // namespace

class ServerFileTransferManagerTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void initTestCase();
  void withoutSettings_queryIsAnsweredEmptyAndAnOfferIsRefused();
  void enabled_queryListsThisComputerAndPeersOf110Only();
  void enabled_targetListOfTheGuiLeavesThisComputerOut();
  void offer_landsIsVerifiedAndIsReportedWithItsFinalName();
  void badDigest_failsAndLeavesNoFile();
  void askFirst_holdsTheOfferAndAsksTheGui();
  void send_offersStreamsAndReportsTheFinalName();
  void send_toUnknownOrOldPeer_failsBeforeTheWire();
  void send_rejectedOrCancelledByPeer_isReported();
  void send_overTheLimit_failsBeforeTheOffer();
  void send_oneRunIsToldWholeFromStartToEnd();
  void removedPeer_endsItsTransfersAndNoOther();
  void sameNameConnection_getsCleanStateAndTheOldOneCleansUpLate();
  void switchPause_isAppliedAndReleased();
  void guiNumbers_doNotClashAcrossPeersAndCancelReachesTheRightEnd();
  void states_carryThePeerThePathAndTheRole();
  void states_ofFailuresTellWhatTheyCan();
  void departedName_isKeptForItsOwnReportsOnly();
  void settingsTurnedOff_refuseAgain();
  void floodOfOffersRefusedByPolicy_isReportedOnceASecond();
  void peerGivenName_isShownWithoutControlBytes();
  void displayName_dropsLineParagraphAndFormatCharacters();
  void refusalReason_mapsTheNewAnswers();
  void transferStartAndEnd_areLoggedWithPeerAndReason();

private:
  // One per test program: the code under test logs through it.
  [[maybe_unused]] Log m_log;
};

void ServerFileTransferManagerTests::initTestCase()
{
}

void ServerFileTransferManagerTests::withoutSettings_queryIsAnsweredEmptyAndAnOfferIsRefused()
{
  ManagerWorld world;
  world.portA = world.connect(&world.a, QString("alpha"));
  QVERIFY(world.portA->attached);

  auto *messages = world.manager->peerMessages(&world.a);
  QVERIFY(messages != nullptr);
  messages->fileQuery(FileQueryMsg{});
  QCOMPARE(world.portA->sink.codes(), std::string("FTLI"));
  const auto list = world.portA->sink.at<FileListMsg>(0);
  QCOMPARE(list.count, static_cast<uint16_t>(0));
  QVERIFY(list.names.empty());

  messages->fileOffer(offerOf(1, Body.size()));
  QCOMPARE(world.portA->sink.codes(), std::string("FTLI FTAR"));
  QCOMPARE(world.portA->sink.at<FileAcceptMsg>(1).result, static_cast<uint8_t>(AnswerDenied));
  QCOMPARE(world.factories, size_t(0));
  QVERIFY(world.landed.empty());
  QCOMPARE(world.gui, (std::vector<std::string>{"1 failed 0 0 disabled notes.txt"}));

  QVERIFY(!world.manager->sendFile(QString("alpha"), Path));
  QCOMPARE(world.portA->sink.count(), size_t(2));
  QCOMPARE(world.gui.back(), std::string("2 failed 0 0 disabled"));
}

void ServerFileTransferManagerTests::enabled_queryListsThisComputerAndPeersOf110Only()
{
  ManagerWorld world;
  world.enable();
  world.sides = 0x14;
  world.portA = world.connect(&world.a, QString("alpha"));
  world.connect(&world.b, QString("beta"), 9);
  world.portC = world.connect(&world.c, QString("gamma"));

  QVERIFY(world.manager->peerMessages(&world.b) == nullptr);
  QCOMPARE(world.manager->peerNames(), (QStringList({"alpha", "beta", "gamma"})));

  // the peer that asks is left out; this computer comes first
  world.manager->peerMessages(&world.a)->fileQuery(FileQueryMsg{});
  const auto list = world.portA->sink.at<FileListMsg>(0);
  QCOMPARE(list.count, static_cast<uint16_t>(2));
  QCOMPARE(list.edgeMask, static_cast<uint8_t>(0x14));
  QCOMPARE(namesOf(list.names), (QStringList({"s", "gamma"})));

  world.manager->peerMessages(&world.c)->fileQuery(FileQueryMsg{});
  QCOMPARE(namesOf(world.portC->sink.at<FileListMsg>(0).names), (QStringList({"s", "alpha"})));
}

void ServerFileTransferManagerTests::enabled_targetListOfTheGuiLeavesThisComputerOut()
{
  ManagerWorld world;
  world.sides = 0x04;

  // off: the list is empty, and the edges are still told
  world.manager->requestTargets();
  QCOMPARE(world.gui.back(), std::string("targets 4"));

  world.enable();
  world.connect(&world.a, QString("alpha"));
  world.connect(&world.b, QString("beta"), 8);
  world.manager->requestTargets();
  QCOMPARE(world.gui.back(), std::string("targets alpha 4"));
}

void ServerFileTransferManagerTests::offer_landsIsVerifiedAndIsReportedWithItsFinalName()
{
  ManagerWorld world;
  world.enable();
  world.portA = world.connect(&world.a, QString("alpha"));
  auto &messages = *world.manager->peerMessages(&world.a);

  receiveAll(messages, 7, Body);

  QCOMPARE(world.portA->sink.codes(), std::string("FTAR FTAK FTAK FTDN"));
  QCOMPARE(world.portA->sink.at<FileResultMsg>(3).status, static_cast<uint8_t>(TransferResultOk));
  QCOMPARE(world.contents.at("notes.txt"), Body);
  QCOMPARE(world.discards, size_t(0));
  QCOMPARE(world.gui, (std::vector<std::string>{"1 receiving 2 5", "1 receiving 5 5", "1 received 5 5 notes.txt"}));
}

void ServerFileTransferManagerTests::badDigest_failsAndLeavesNoFile()
{
  ManagerWorld world;
  world.enable();
  world.portA = world.connect(&world.a, QString("alpha"));
  auto &messages = *world.manager->peerMessages(&world.a);

  messages.fileOffer(offerOf(7, Body.size()));
  messages.fileChunk(filetransfer::FileChunkMsg{7, 0, Body});
  messages.fileDataEnd(endOf(7, 1, "other"));

  QCOMPARE(world.portA->sink.codes(), std::string("FTAR FTAK FTDN"));
  QCOMPARE(world.portA->sink.at<FileResultMsg>(2).status, static_cast<uint8_t>(TransferResultDigest));
  QVERIFY(world.landed.empty());
  QCOMPARE(world.discards, size_t(1));
  QCOMPARE(world.gui.back(), std::string("1 failed 0 5 digest"));
}

void ServerFileTransferManagerTests::askFirst_holdsTheOfferAndAsksTheGui()
{
  ManagerWorld world;
  world.enable(filetransfer::kMaxSizeMbDefault, true);
  world.portA = world.connect(&world.a, QString("alpha"));
  auto &messages = *world.manager->peerMessages(&world.a);

  messages.fileOffer(offerOf(1, Body.size()));
  // the offer waits here, so a repeat of it asks nothing twice
  messages.fileOffer(offerOf(1, Body.size()));

  // nothing is answered and nothing is written until the user says yes
  QCOMPARE(world.portA->sink.codes(), std::string());
  QCOMPARE(world.factories, size_t(0));
  QVERIFY(world.landed.empty());
  QCOMPARE(world.gui, (std::vector<std::string>{"ask 1 notes.txt 5 alpha"}));
}

void ServerFileTransferManagerTests::send_offersStreamsAndReportsTheFinalName()
{
  ManagerWorld world;
  world.enable();
  world.files[Path] = Body;
  world.portA = world.connect(&world.a, QString("alpha"));
  auto &messages = *world.manager->peerMessages(&world.a);

  QVERIFY(world.manager->sendFile(QString("alpha"), Path));
  QCOMPARE(world.portA->sink.codes(), std::string("FTOF"));
  const auto offer = world.portA->sink.at<FileOfferMsg>(0);
  QCOMPARE(offer.transferId, kPrimaryFirstWireId);
  QCOMPARE(joinFileSize(offer.sizeHigh, offer.sizeLow), uint64_t(5));
  QCOMPARE(offer.fileName, std::string("demo.txt"));
  QCOMPARE(world.gui, (std::vector<std::string>{"1 sending 0 5"}));

  messages.fileAccept(FileAcceptMsg{kPrimaryFirstWireId, AnswerAccept, DefaultCredit});
  // a small file comes back from the source in one read
  QCOMPARE(world.portA->sink.codes(), std::string("FTOF FTCH FTEN"));
  QCOMPARE(world.portA->sink.at<filetransfer::FileChunkMsg>(1).data, Body);

  messages.fileAck(FileAckMsg{kPrimaryFirstWireId, 0});
  messages.fileResult(FileResultMsg{kPrimaryFirstWireId, TransferResultOk, "demo (1).txt"});
  QCOMPARE(world.gui.back(), std::string("1 finished 5 5 demo (1).txt"));

  QVERIFY(world.manager->sendFile(QString("ALPHA"), Path));
  QCOMPARE(world.portA->sink.at<FileOfferMsg>(3).transferId, kPrimaryFirstWireId + 1);
  QCOMPARE(world.gui.back(), std::string("2 sending 0 5"));
}

void ServerFileTransferManagerTests::send_toUnknownOrOldPeer_failsBeforeTheWire()
{
  ManagerWorld world;
  world.enable();
  world.files[Path] = Body;
  world.portA = world.connect(&world.a, QString("alpha"));
  world.connect(&world.b, QString("beta"), 9);

  QVERIFY(!world.manager->sendFile(QString("delta"), Path));
  QCOMPARE(world.gui.back(), std::string("1 failed 0 0 no-target"));
  QVERIFY(!world.manager->sendFile(QString("beta"), Path));
  QCOMPARE(world.gui.back(), std::string("2 failed 0 0 old-version"));
  // no file that cannot be read is offered either
  QVERIFY(!world.manager->sendFile(QString("alpha"), QString("c:/missing.txt")));
  QCOMPARE(world.gui.back(), std::string("3 failed 0 0 disk"));

  QCOMPARE(world.portA->sink.count(), size_t(0));
  QCOMPARE(world.engines, size_t(0));
}

void ServerFileTransferManagerTests::send_rejectedOrCancelledByPeer_isReported()
{
  ManagerWorld world;
  world.enable();
  world.files[Path] = Body;
  world.portA = world.connect(&world.a, QString("alpha"));
  auto &messages = *world.manager->peerMessages(&world.a);

  QVERIFY(world.manager->sendFile(QString("alpha"), Path));
  messages.fileAccept(FileAcceptMsg{kPrimaryFirstWireId, AnswerDenied, 0});
  QCOMPARE(world.gui.back(), std::string("1 failed 0 5 peer-rejected (2)"));

  // a file of three chunks, taken one chunk at a time, is cancelled halfway
  world.files[Path] = std::string(2 * MaxChunkBytes + 5, 'x');
  QVERIFY(world.manager->sendFile(QString("alpha"), Path));
  messages.fileAccept(FileAcceptMsg{kPrimaryFirstWireId + 1, AnswerAccept, 1});
  messages.fileCancel(FileCancelMsg{kPrimaryFirstWireId + 1, static_cast<uint8_t>(CancelReason::Error)});
  QCOMPARE(world.gui.back(), std::string("2 failed 0 16389 peer-cancelled (1)"));
  // the sender ends the transfer here and says nothing to the peer
  QCOMPARE(world.portA->sink.codes(), std::string("FTOF FTOF FTCH"));
}

void ServerFileTransferManagerTests::send_overTheLimit_failsBeforeTheOffer()
{
  ManagerWorld world;
  world.enable(filetransfer::kMaxSizeMbMin);
  world.files[Path] = std::string(1024 * 1024 + 1, 'x');
  world.portA = world.connect(&world.a, QString("alpha"));

  QVERIFY(!world.manager->sendFile(QString("alpha"), Path));
  QCOMPARE(world.portA->sink.count(), size_t(0));
  QCOMPARE(world.engines, size_t(0));
  QCOMPARE(world.gui, (std::vector<std::string>{"1 failed 0 0 too-large"}));
}

void ServerFileTransferManagerTests::send_oneRunIsToldWholeFromStartToEnd()
{
  ManagerWorld world;
  world.enable();
  world.files[Path] = Body;
  world.portA = world.connect(&world.a, QString("alpha"));

  // the whole run of one send, as the GUI is told it: the line of the file
  // is known from the first report on, and the number never changes
  QVERIFY(world.manager->sendFile(QString("alpha"), Path));
  auto &messages = *world.manager->peerMessages(&world.a);
  messages.fileAccept(FileAcceptMsg{kPrimaryFirstWireId, AnswerAccept, DefaultCredit});
  messages.fileAck(FileAckMsg{kPrimaryFirstWireId, 0});
  messages.fileResult(FileResultMsg{kPrimaryFirstWireId, TransferResultOk, "demo (1).txt"});

  QCOMPARE(world.guiStates.size(), size_t(3));
  const QStringList states{
      payload::TransferStates::Sending, payload::TransferStates::Sending, payload::TransferStates::Finished
  };
  const QList<qint64> done{0, 5, 5};
  for (size_t i = 0; i < world.guiStates.size(); ++i) {
    const auto &state = world.guiStates.at(i);
    QCOMPARE(state.id, quint32(1));
    QCOMPARE(state.state, states.at(static_cast<qsizetype>(i)));
    QCOMPARE(state.transferred, done.at(static_cast<qsizetype>(i)));
    QCOMPARE(state.size, qint64(5));
    QVERIFY(state.error.isEmpty());
    QCOMPARE(state.peer, QString("alpha"));
    QCOMPARE(state.path, Path);
    QCOMPARE(state.role, payload::TransferStates::Sending);
  }
  QVERIFY(world.guiStates.front().name.isEmpty());
  QCOMPARE(world.guiStates.back().name, QString("demo (1).txt"));

  // the next send is a transfer of its own, under the next wire number
  QVERIFY(world.manager->sendFile(QString("alpha"), Path));
  QCOMPARE(world.portA->sink.at<FileOfferMsg>(3).transferId, kPrimaryFirstWireId + 1);
  QCOMPARE(world.gui.back(), std::string("2 sending 0 5"));
}

void ServerFileTransferManagerTests::removedPeer_endsItsTransfersAndNoOther()
{
  ManagerWorld world;
  world.enable();
  world.files[Path] = Body;
  world.portA = world.connect(&world.a, QString("alpha"));
  world.portB = world.connect(&world.b, QString("beta"));

  // alpha sends a file that is half way in; beta is being sent one
  auto &alpha = *world.manager->peerMessages(&world.a);
  alpha.fileOffer(offerOf(1, Body.size()));
  alpha.fileChunk(filetransfer::FileChunkMsg{1, 0, "ab"});
  QVERIFY(world.manager->sendFile(QString("beta"), Path));
  world.manager->peerMessages(&world.b)->fileAccept(FileAcceptMsg{kPrimaryFirstWireId, AnswerAccept, DefaultCredit});

  world.manager->removePeer(&world.a);

  QVERIFY(!world.portA->attached);
  QVERIFY(world.manager->peerMessages(&world.a) == nullptr);
  QCOMPARE(world.discards, size_t(1));
  QVERIFY(world.landed.empty());
  QCOMPARE(world.gui.back(), std::string("1 failed 0 5 peer-gone"));
  // nothing was said to the peer that is gone
  QCOMPARE(world.portA->sink.codes(), std::string("FTAR FTAK"));

  // the other connection goes on as if nothing happened
  auto &beta = *world.manager->peerMessages(&world.b);
  beta.fileAck(FileAckMsg{kPrimaryFirstWireId, 0});
  beta.fileResult(FileResultMsg{kPrimaryFirstWireId, TransferResultOk, "demo.txt"});
  QCOMPARE(world.gui.back(), std::string("2 finished 5 5 demo.txt"));

  world.manager->removePeer(&world.b);
  QVERIFY(!world.portB->attached);
  QVERIFY(world.manager->peerNames().empty());
}

void ServerFileTransferManagerTests::sameNameConnection_getsCleanStateAndTheOldOneCleansUpLate()
{
  ManagerWorld world;
  world.enable();
  world.files[Path] = Body;
  auto *old = world.connect(&world.a, QString("alpha"));
  old->router->fileOffer(offerOf(1, Body.size()));
  old->router->fileChunk(filetransfer::FileChunkMsg{1, 0, "ab"});

  // the server closes the old connection: its name is free from here on and
  // its transfer ends, while the old proxy lives on until it is gone
  world.manager->removePeer(&world.a);
  QVERIFY(!old->attached);
  QCOMPARE(world.discards, size_t(1));
  QCOMPARE(world.gui.back(), std::string("1 failed 0 5 peer-gone"));

  // the new connection under the same name starts with nothing carried over
  auto *fresh = world.connect(&world.c, QString("alpha"));
  QCOMPARE(world.manager->peerNames(), (QStringList({QString("alpha")})));
  QVERIFY(world.manager->sendFile(QString("alpha"), Path));
  QCOMPARE(fresh->sink.codes(), std::string("FTOF"));
  QCOMPARE(world.gui.back(), std::string("2 sending 0 5"));

  // the old proxy reports its disconnect only now: the new one is untouched
  world.manager->removePeer(&world.a);
  QVERIFY(fresh->attached);
  QVERIFY(world.manager->peerMessages(&world.c) != nullptr);
  QCOMPARE(world.discards, size_t(1));
  QCOMPARE(world.gui.back(), std::string("2 sending 0 5"));

  // the new connection answers the first number of the primary as a number never seen
  fresh->router->fileAccept(FileAcceptMsg{kPrimaryFirstWireId, AnswerAccept, DefaultCredit});
  fresh->router->fileAck(FileAckMsg{kPrimaryFirstWireId, 0});
  fresh->router->fileResult(FileResultMsg{kPrimaryFirstWireId, TransferResultOk, "demo.txt"});
  QCOMPARE(world.gui.back(), std::string("2 finished 5 5 demo.txt"));
  fresh->router->fileOffer(offerOf(1, Body.size()));
  QCOMPARE(fresh->sink.codes(), std::string("FTOF FTCH FTEN FTAR"));
  QCOMPARE(fresh->sink.at<FileAcceptMsg>(3).result, static_cast<uint8_t>(AnswerAccept));
}

void ServerFileTransferManagerTests::switchPause_isAppliedAndReleased()
{
  ManagerWorld world;
  // the pause works with the feature off: no settings in this test
  world.portA = world.connect(&world.a, QString("alpha"));
  world.portB = world.connect(&world.b, QString("beta"));
  auto &alpha = *world.manager->peerMessages(&world.a);

  alpha.switchPause(SwitchPauseMsg{20});
  QCOMPARE(world.pauses, std::vector<double>{20.0});
  QVERIFY(world.manager->switchPauseState().paused);
  QCOMPARE(world.gui.back(), std::string("pause 1 20"));

  alpha.switchPause(SwitchPauseMsg{0});
  QCOMPARE(world.pauses, std::vector<double>({20.0, 0.0}));
  QVERIFY(!world.manager->switchPauseState().paused);

  // a peer that asked for a pause and left releases it
  alpha.switchPause(SwitchPauseMsg{600});
  QCOMPARE(world.gui.back(), std::string("pause 1 30"));
  world.manager->removePeer(&world.a);
  QCOMPARE(world.pauses.back(), 0.0);

  // the pause of the GUI is its own: a peer cannot release it, time does
  world.manager->setSwitchPause(30);
  world.manager->peerMessages(&world.b)->switchPause(SwitchPauseMsg{0});
  QVERIFY(world.manager->switchPauseState().paused);

  // while the GUI holds the pause, a peer can neither shorten it, release it,
  // nor replace it with a lease of its own
  const auto pausesSoFar = world.pauses.size();
  world.manager->peerMessages(&world.b)->switchPause(SwitchPauseMsg{5});
  world.manager->peerMessages(&world.b)->switchPause(SwitchPauseMsg{600});
  world.manager->peerMessages(&world.b)->switchPause(SwitchPauseMsg{0});
  QCOMPARE(world.pauses.size(), pausesSoFar);
  QVERIFY(world.manager->switchPauseState().paused);
  QVERIFY(world.manager->switchPauseState().secondsLeft > 25);
  // and a peer that leaves does not end it either
  world.manager->removePeer(&world.b);
  QVERIFY(world.manager->switchPauseState().paused);
  world.now += 31.0;
  world.manager->tick();
  QVERIFY(!world.manager->switchPauseState().paused);
  QCOMPARE(world.gui.back(), std::string("pause 0 0"));
}

void ServerFileTransferManagerTests::guiNumbers_doNotClashAcrossPeersAndCancelReachesTheRightEnd()
{
  ManagerWorld world;
  world.enable();
  world.files[Path] = Body;
  world.portA = world.connect(&world.a, QString("alpha"));
  world.portB = world.connect(&world.b, QString("beta"));
  world.manager->peerMessages(&world.a)->fileOffer(offerOf(1, Body.size()));
  world.manager->peerMessages(&world.b)->fileOffer(offerOf(1, Body.size()));
  world.manager->peerMessages(&world.a)->fileChunk(filetransfer::FileChunkMsg{1, 0, "ab"});
  world.manager->peerMessages(&world.b)->fileChunk(filetransfer::FileChunkMsg{1, 0, "ab"});
  QVERIFY(world.manager->sendFile(QString("beta"), Path));
  QCOMPARE(world.gui, (std::vector<std::string>{"1 receiving 2 5", "2 receiving 2 5", "3 sending 0 5"}));

  // cancelling the file alpha sends ends that transfer only
  world.manager->cancel(1);
  QCOMPARE(world.portA->sink.codes(), std::string("FTAR FTAK FTCL"));
  QCOMPARE(world.portA->sink.at<FileCancelMsg>(1).reason, static_cast<uint8_t>(CancelReason::User));
  QCOMPARE(world.discards, size_t(1));
  QCOMPARE(world.gui.back(), std::string("1 cancelled 0 5"));
  QVERIFY(world.manager->peerMessages(&world.b) != nullptr);
  QCOMPARE(world.portB->sink.codes(), std::string("FTAR FTAK FTOF"));

  // a number the GUI was never told, or one that is over, cancels nothing
  world.manager->cancel(999);
  world.manager->cancel(1);
  QCOMPARE(world.portA->sink.count(), size_t(3));
}

void ServerFileTransferManagerTests::floodOfOffersRefusedByPolicy_isReportedOnceASecond()
{
  ManagerWorld world;
  // the feature is off, as it is by default: every offer is refused
  world.portA = world.connect(&world.a, QString("alpha"));
  auto &messages = *world.manager->peerMessages(&world.a);

  for (uint32_t id = 1; id <= 100; ++id) {
    messages.fileOffer(offerOf(id, Body.size()));
  }

  // every offer got its refusal on the wire
  QCOMPARE(world.portA->sink.count(), size_t(100));
  for (size_t i = 0; i < 100; ++i) {
    QCOMPARE((world.portA->sink.at<FileAcceptMsg>(i).result), static_cast<uint8_t>(AnswerDenied));
  }
  // the GUI heard of it once, under one number
  QCOMPARE(world.gui, (std::vector<std::string>{"1 failed 0 0 disabled notes.txt"}));

  // a second later the next refusal is news again
  world.now += 2.0;
  messages.fileOffer(offerOf(101, Body.size()));
  QCOMPARE(world.gui.size(), size_t(2));

  // two numbers were spent in all: the next transfer takes the third
  world.enable();
  world.files[Path] = Body;
  QVERIFY(world.manager->sendFile(QString("alpha"), Path));
  QCOMPARE(world.gui.back(), std::string("3 sending 0 5"));

  // with the feature on and asking first, every offer is one the user is
  // asked about: no refusal, so no report to hold back
  world.enable(filetransfer::kMaxSizeMbDefault, true);
  world.portB = world.connect(&world.b, QString("beta"));
  auto &beta = *world.manager->peerMessages(&world.b);
  beta.fileOffer(offerOf(1, Body.size()));
  beta.fileOffer(offerOf(2, Body.size()));
  beta.fileOffer(offerOf(3, Body.size()));
  QCOMPARE(world.portB->sink.count(), size_t(0));
  QCOMPARE(world.gui.back(), std::string("ask 6 notes.txt 5 beta"));
  QCOMPARE(world.gui.size(), size_t(6));
}

void ServerFileTransferManagerTests::peerGivenName_isShownWithoutControlBytes()
{
  ManagerWorld world;
  world.enable();
  world.files[Path] = Body;
  world.portA = world.connect(&world.a, QString("alpha"));
  auto &messages = *world.manager->peerMessages(&world.a);

  QVERIFY(world.manager->sendFile(QString("alpha"), Path));
  // the name the peer reports is its own text: a newline and a terminal
  // escape in it could fake a log line, and it may be far too long
  std::string name = "good\n\x1b[31m.txt";
  name.append(400, 'x');
  messages.fileAccept(FileAcceptMsg{kPrimaryFirstWireId, AnswerAccept, DefaultCredit});
  messages.fileAck(FileAckMsg{kPrimaryFirstWireId, 0});
  messages.fileResult(FileResultMsg{kPrimaryFirstWireId, TransferResultOk, name});

  const std::string line = world.gui.back();
  QVERIFY(line.rfind("1 finished 5 5 ", 0) == 0);
  const std::string shown = line.substr(std::string("1 finished 5 5 ").size());
  QVERIFY(shown.rfind("good[31m.txt", 0) == 0);
  QVERIFY(shown.find('\n') == std::string::npos);
  QVERIFY(shown.find('\x1b') == std::string::npos);
  QVERIFY(QString::fromStdString(shown).toUtf8().size() <= 255);
  // the file offered keeps its own name
  QCOMPARE(world.portA->sink.at<FileOfferMsg>(0).fileName, std::string("demo.txt"));
}

void ServerFileTransferManagerTests::displayName_dropsLineParagraphAndFormatCharacters()
{
  using fileWords::displayName;

  // the same characters the ask prompt replaces: line and paragraph
  // separators, format characters and control characters
  QCOMPARE(displayName(QStringLiteral("a\u2028b\u2029c\u202Ed\te")), QStringLiteral("abcde"));
  QCOMPARE(displayName(QStringLiteral("\u2028\u2029\u200B\u2066")), QString());

  // readable text stays, also outside the basic plane
  QCOMPARE(displayName(QStringLiteral(" \u540D\u79F0\U0001F4C4.txt")), QStringLiteral(" \u540D\u79F0\U0001F4C4.txt"));

  // the cut to the length limit is before a multi-byte character, not inside
  // one, and separators no longer take room of it
  const QString longName = QString(10, QChar(0x2028)) + QString(100, QChar(0x4E2D));
  QCOMPARE(displayName(longName), QString(85, QChar(0x4E2D)));
  QCOMPARE(displayName(longName).toUtf8().size(), 255);
}

void ServerFileTransferManagerTests::states_carryThePeerThePathAndTheRole()
{
  ManagerWorld world;
  world.enable();
  filetransfer::FileSettings settings;
  settings.enabled = true;
  settings.receiveDir = QDir::tempPath() + "/downloads";
  settings.maxSizeMb = filetransfer::kMaxSizeMbDefault;
  world.manager->applySettings(settings);
  world.files[Path] = Body;
  world.portA = world.connect(&world.a, QString("alpha"));
  auto &messages = *world.manager->peerMessages(&world.a);

  // sending: the source file and the target go with every report
  QVERIFY(world.manager->sendFile(QString("alpha"), Path));
  const auto sending = world.guiStates.back();
  QCOMPARE(sending.peer, QStringLiteral("alpha"));
  QCOMPARE(sending.path, Path);
  QCOMPARE(sending.role, ipc::TransferStates::Sending);
  QCOMPARE(sending.state, ipc::TransferStates::Sending);

  // the number is the one the offer went out with, read from the wire
  const auto id = world.portA->sink.at<FileOfferMsg>(0).transferId;
  messages.fileAccept(FileAcceptMsg{id, AnswerAccept, DefaultCredit});
  messages.fileAck(FileAckMsg{id, 0});
  QCOMPARE(world.guiStates.back().peer, QStringLiteral("alpha"));
  QCOMPARE(world.guiStates.back().path, Path);
  QCOMPARE(world.guiStates.back().role, ipc::TransferStates::Sending);

  messages.fileResult(FileResultMsg{id, TransferResultOk, "demo (1).txt"});
  QCOMPARE(world.guiStates.back().state, ipc::TransferStates::Finished);
  QCOMPARE(world.guiStates.back().role, ipc::TransferStates::Sending);
  QCOMPARE(world.guiStates.back().path, Path);

  // receiving: the file that is expected to land and the peer go with every
  // report, and the ended report keeps them
  receiveAll(messages, 7, Body);
  QCOMPARE(world.guiStates.size(), size_t(6));
  const QString landed = filetransfer::landingPath(QDir::tempPath() + "/downloads", QStringLiteral("notes.txt"));
  for (size_t i = 3; i < world.guiStates.size(); ++i) {
    QCOMPARE(world.guiStates.at(i).peer, QStringLiteral("alpha"));
    QCOMPARE(world.guiStates.at(i).path, landed);
    QCOMPARE(world.guiStates.at(i).role, ipc::TransferStates::Receiving);
  }
  QCOMPARE(world.guiStates.back().state, ipc::TransferStates::Received);
}

void ServerFileTransferManagerTests::states_ofFailuresTellWhatTheyCan()
{
  ManagerWorld world;
  world.enable();
  world.files[Path] = Body;
  world.portA = world.connect(&world.a, QString("alpha"));
  world.connect(&world.b, QString("beta"), 9);

  // a send that never starts still says for whom and which file it was
  QVERIFY(!world.manager->sendFile(QString("delta"), Path));
  QCOMPARE(world.guiStates.back().error, QStringLiteral("no-target"));
  QCOMPARE(world.guiStates.back().peer, QStringLiteral("delta"));
  QCOMPARE(world.guiStates.back().path, Path);
  QCOMPARE(world.guiStates.back().role, ipc::TransferStates::Sending);

  QVERIFY(!world.manager->sendFile(QString("beta"), Path));
  QCOMPARE(world.guiStates.back().peer, QStringLiteral("beta"));
  QCOMPARE(world.guiStates.back().path, Path);

  QVERIFY(!world.manager->sendFile(QString("alpha"), QString("c:/missing.txt")));
  QCOMPARE(world.guiStates.back().error, QStringLiteral("disk"));
  QCOMPARE(world.guiStates.back().peer, QStringLiteral("alpha"));
  QCOMPARE(world.guiStates.back().path, QString("c:/missing.txt"));

  // a peer that vanishes mid-send is named in the report of the end
  world.files[Path] = std::string(2 * MaxChunkBytes + 5, 'x');
  world.connect(&world.c, QString("gamma"), 11);
  QVERIFY(world.manager->sendFile(QString("gamma"), Path));
  world.manager->peerMessages(&world.c)->fileAccept(FileAcceptMsg{kPrimaryFirstWireId, AnswerAccept, 1});
  world.manager->removePeer(&world.c);
  QCOMPARE(world.guiStates.back().state, ipc::TransferStates::Failed);
  QCOMPARE(world.guiStates.back().error, QStringLiteral("peer-gone"));
  QCOMPARE(world.guiStates.back().peer, QStringLiteral("gamma"));
  QCOMPARE(world.guiStates.back().path, Path);
  QCOMPARE(world.guiStates.back().role, ipc::TransferStates::Sending);

  // an offer refused here never landed a file: the peer is named, no path
  ManagerWorld closed;
  closed.portA = closed.connect(&closed.a, QString("alpha"));
  closed.manager->peerMessages(&closed.a)->fileOffer(offerOf(1, Body.size()));
  QCOMPARE(closed.guiStates.back().state, ipc::TransferStates::Failed);
  QCOMPARE(closed.guiStates.back().error, ipc::TransferReasons::Disabled);
  QCOMPARE(closed.guiStates.back().peer, QStringLiteral("alpha"));
  QCOMPARE(closed.guiStates.back().role, ipc::TransferStates::Receiving);
  QVERIFY(closed.guiStates.back().path.isEmpty());

  // a send the user of the peer is asked about goes on and says its file
  ManagerWorld asked;
  asked.enable();
  asked.files[Path] = Body;
  asked.connect(&asked.a, QString("alpha"), 11);
  QVERIFY(asked.manager->sendFile(QString("alpha"), Path));
  asked.manager->peerMessages(&asked.a)->fileAccept(FileAcceptMsg{kPrimaryFirstWireId, AnswerAsked, 0});
  QCOMPARE(asked.guiStates.back().state, ipc::TransferStates::Sending);
  QCOMPARE(asked.guiStates.back().error, ipc::TransferReasons::Asked);
  QCOMPARE(asked.guiStates.back().peer, QStringLiteral("alpha"));
  QCOMPARE(asked.guiStates.back().path, Path);
  QCOMPARE(asked.guiStates.back().role, ipc::TransferStates::Sending);
}

void ServerFileTransferManagerTests::departedName_isKeptForItsOwnReportsOnly()
{
  ManagerWorld world;
  world.enable();
  const QString other = QString("c:/drop/other.bin");
  world.files[Path] = Body;
  world.files[other] = std::string(2 * MaxChunkBytes + 5, 'x');
  world.portA = world.connect(&world.a, QString("alpha"));
  world.portB = world.connect(&world.b, QString("beta"));

  // alpha vanishes mid-send: the report of its end still says alpha
  QVERIFY(world.manager->sendFile(QString("alpha"), other));
  // the number is the one the offer went out with, read from the wire
  const auto id = world.portA->sink.at<FileOfferMsg>(0).transferId;
  world.manager->peerMessages(&world.a)->fileAccept(FileAcceptMsg{id, AnswerAccept, 1});
  world.manager->removePeer(&world.a);
  QCOMPARE(world.guiStates.back().error, QStringLiteral("peer-gone"));
  QCOMPARE(world.guiStates.back().peer, QStringLiteral("alpha"));
  QCOMPARE(world.guiStates.back().path, other);
  QCOMPARE(world.guiStates.back().role, ipc::TransferStates::Sending);

  // a transfer of another peer that starts afterwards says beta, and none of
  // its reports carries the name of the computer that is gone
  QVERIFY(world.manager->sendFile(QString("beta"), Path));
  const size_t start = world.guiStates.size() - 1;
  QCOMPARE(world.guiStates.back().peer, QStringLiteral("beta"));
  QCOMPARE(world.guiStates.back().path, Path);
  // the number is the one the offer went out with, read from the wire
  const auto betaId = world.portB->sink.at<FileOfferMsg>(0).transferId;
  world.manager->peerMessages(&world.b)->fileAccept(FileAcceptMsg{betaId, AnswerAccept, DefaultCredit});
  world.manager->peerMessages(&world.b)->fileAck(FileAckMsg{betaId, 0});
  world.manager->peerMessages(&world.b)->fileResult(FileResultMsg{betaId, TransferResultOk, "demo.txt"});
  for (size_t i = start; i < world.guiStates.size(); ++i) {
    QVERIFY2(world.guiStates.at(i).peer != QStringLiteral("alpha"), world.guiStates.at(i).peer.toStdString().c_str());
  }
  QCOMPARE(world.guiStates.back().state, ipc::TransferStates::Finished);
  QCOMPARE(world.guiStates.back().peer, QStringLiteral("beta"));
  QCOMPARE(world.guiStates.back().path, Path);
}

void ServerFileTransferManagerTests::settingsTurnedOff_refuseAgain()
{
  ManagerWorld world;
  world.enable();
  world.portA = world.connect(&world.a, QString("alpha"));
  // a peer that connects after the settings got them too
  world.portB = world.connect(&world.b, QString("beta"));
  world.files[Path] = Body;
  QVERIFY(world.manager->sendFile(QString("beta"), Path));
  QVERIFY(world.manager->isEnabled());

  filetransfer::FileSettings off;
  world.manager->applySettings(off);

  QVERIFY(!world.manager->isEnabled());
  // the transfer that was on is cancelled, and the peer is told
  QCOMPARE(world.portB->sink.codes(), std::string("FTOF FTCL"));
  const auto sent = world.portB->sink.codes();
  world.manager->peerMessages(&world.a)->fileQuery(FileQueryMsg{});
  QCOMPARE(world.portA->sink.at<FileListMsg>(0).count, static_cast<uint16_t>(0));
  world.manager->peerMessages(&world.a)->fileOffer(offerOf(1, Body.size()));
  QCOMPARE(world.portA->sink.at<FileAcceptMsg>(1).result, static_cast<uint8_t>(AnswerDenied));
  QVERIFY(!world.manager->sendFile(QString("beta"), Path));
  QCOMPARE(world.portB->sink.codes(), sent);
  QVERIFY(world.landed.empty());
}

void ServerFileTransferManagerTests::refusalReason_mapsTheNewAnswers()
{
  using fileWords::refusalReason;
  // the wire values of the new answers of the protocol: 6 the relay found no
  // target, 7 the peer declined, 8 the peer is asking its user
  QCOMPARE(refusalReason(6, false), payload::TransferReasons::NoTarget);
  QCOMPARE(refusalReason(7, false), payload::TransferReasons::PeerRejected);
  QCOMPARE(refusalReason(8, false), payload::TransferReasons::Asked);
  // 5 is the ask timeout: the peer never answered, not a refusal of the offer
  QCOMPARE(refusalReason(5, false), payload::TransferReasons::Unanswered);
}

void ServerFileTransferManagerTests::transferStartAndEnd_areLoggedWithPeerAndReason()
{
  ManagerWorld world;
  world.enable();
  world.files[Path] = Body;
  world.portA = world.connect(&world.a, QString("alpha"));
  auto &messages = *world.manager->peerMessages(&world.a);

  LogCapture capture(QStringLiteral("file transfer with"));
  Log::getInstance()->insert(&capture);

  // a send that the peer refuses: the start and the failure with its reason
  QVERIFY(world.manager->sendFile(QString("alpha"), Path));
  messages.fileAccept(FileAcceptMsg{kPrimaryFirstWireId, AnswerDenied, 0});

  // a receive that lands: the start and the end with the final name
  receiveAll(messages, 1, Body);

  Log::getInstance()->remove(&capture);
  QCOMPARE(capture.count(), 4);
  QVERIFY(capture.lines().at(0).contains(QStringLiteral("sending")));
  QVERIFY(capture.lines().at(0).contains(QStringLiteral("alpha")));
  QVERIFY(capture.lines().at(0).contains(QStringLiteral("demo.txt")));
  QVERIFY(capture.lines().at(1).contains(QStringLiteral("failed")));
  QVERIFY(capture.lines().at(1).contains(QStringLiteral("peer-rejected")));
  QVERIFY(capture.lines().at(2).contains(QStringLiteral("receiving")));
  QVERIFY(capture.lines().at(2).contains(QStringLiteral("notes.txt")));
  QVERIFY(capture.lines().at(3).contains(QStringLiteral("finished")));
}

QTEST_GUILESS_MAIN(ServerFileTransferManagerTests)
#include "ServerFileTransferManagerTests.moc"
