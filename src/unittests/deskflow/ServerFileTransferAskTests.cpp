/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "ServerFileTransferManagerFixture.h"
#include "../shared/FileDiskTestUtil.h"
#include "../shared/LogCapture.h"
#include "base/Log.h"
#include "server/ServerFilePeer.h"

#include <QDir>
#include <QString>
#include <QTest>

#include <algorithm>
#include <cstdint>
#include <string>

using namespace deskflow;
using namespace deskflow::filetransfer;
using namespace deskflow::server;
using namespace deskflow::test;

namespace {

const std::string Body = "abcde";
const QString Path = QString("c:/drop/demo.txt");
//! The minor version whose peers are told that their offer is being asked
//! about, and get a refusal of the ask flow as such.
constexpr int kAskingMinor = 11;

//! askLine is what the GUI is told of a request to take a file.
std::string askLine(uint32_t id, const std::string &name, uint64_t size, const char *source)
{
  return "ask " + std::to_string(id) + " " + name + " " + std::to_string(size) + " " + source;
}

//! settingsOf makes enabled settings that ask first and receive into \p dir.
FileSettings askingSettings(const QString &dir)
{
  FileSettings settings;
  settings.enabled = true;
  settings.receiveDir = dir;
  settings.askBeforeReceive = true;
  settings.maxSizeMb = kMaxSizeMbDefault;
  return settings;
}

} // namespace

/**
 * @brief ServerFileTransferAskTests is the primary as a computer that asks
 * before it takes a file, and as a sender that is told the peer asks.
 */
class ServerFileTransferAskTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void initTestCase();

  void askFirst_holdsTheOfferAndAsksTheGui();
  void ask_requestCarriesTheCleanedNameSizeAndSource();
  void ask_peerOf111_isToldThatItIsAsked();
  void ask_replyAccept_landsTheFile();
  void ask_replyDecline_answersDeclinedTo111_andDeniedTo110();
  void ask_timeout_answers5AndResolvesTheDialog();
  void ask_senderCancel_resolvesTheDialogCancelled();
  void ask_peerGone_resolvesTheDialogCancelled();
  void ask_moreThanFourPending_answersBusy();
  void ask_replyAfterTimeout_isDroppedWithLog();
  void ask_featureOff_stillRefusesAsBefore();
  void ask_settingChangedWhileHeld_theHeldOfferRunsItsCourse();
  void ask_relayedOffer_isNeverAskedAbout();
  void send_answerAsked_isNotTheEndAndTheGuiIsTold();
  void receiveDirChanged_sweepsTheNewFolderToo();

private:
  // One per test program: the code under test logs through it.
  [[maybe_unused]] Log m_log;
};

void ServerFileTransferAskTests::initTestCase()
{
}

void ServerFileTransferAskTests::askFirst_holdsTheOfferAndAsksTheGui()
{
  ManagerWorld world;
  world.enable(kMaxSizeMbDefault, true);
  // a peer of 1.10 cannot be told the offer is held: it gets no answer at all
  world.portA = world.connect(&world.a, QString("alpha"));
  auto &messages = *world.manager->peerMessages(&world.a);

  messages.fileOffer(offerOf(1, Body.size()));
  // the same offer again while it waits asks nothing twice
  messages.fileOffer(offerOf(1, Body.size()));

  QCOMPARE(world.portA->sink.codes(), std::string());
  QCOMPARE(world.factories, size_t(0));
  QVERIFY(world.landed.empty());
  QCOMPARE(world.gui, (std::vector<std::string>{askLine(1, "notes.txt", Body.size(), "alpha")}));
  QCOMPARE(world.asks(), size_t(1));
}

void ServerFileTransferAskTests::ask_requestCarriesTheCleanedNameSizeAndSource()
{
  ManagerWorld world;
  world.enable(kMaxSizeMbDefault, true);
  world.portA = world.connect(&world.a, QString("al\npha"));
  auto &messages = *world.manager->peerMessages(&world.a);

  // the name the peer offers is its own text: a newline and a terminal
  // escape in it could fake a line of the GUI, and it may be far too long
  auto offer = offerOf(1, Body.size());
  offer.fileName = "good\n\x1b[31m.txt";
  offer.fileName.append(400, 'x');
  messages.fileOffer(offer);

  QCOMPARE(world.gui.size(), size_t(1));
  const std::string line = world.gui.at(0);
  // the name fills what a name on the wire may hold; the source follows
  QVERIFY2(line.rfind("ask 1 good[31m.txt", 0) == 0, line.c_str());
  QVERIFY2(line.ends_with(" 5 alpha"), line.c_str());
  QVERIFY(line.find('\n') == std::string::npos);
  QVERIFY(line.find('\x1b') == std::string::npos);
}

void ServerFileTransferAskTests::ask_peerOf111_isToldThatItIsAsked()
{
  ManagerWorld world;
  world.enable(kMaxSizeMbDefault, true);
  world.portA = world.connect(&world.a, QString("alpha"), kAskingMinor);
  world.manager->peerMessages(&world.a)->fileOffer(offerOf(1, Body.size()));

  // a result that says "asked": not a refusal, and no transfer yet
  QCOMPARE(world.portA->sink.codes(), std::string("FTAR"));
  QCOMPARE(world.portA->sink.at<FileAcceptMsg>(0).result, static_cast<uint8_t>(AnswerAsked));
  QVERIFY(world.landed.empty());
  QCOMPARE(world.asks(), size_t(1));
}

void ServerFileTransferAskTests::ask_replyAccept_landsTheFile()
{
  ManagerWorld world;
  world.enable(kMaxSizeMbDefault, true);
  world.portA = world.connect(&world.a, QString("alpha"), kAskingMinor);
  auto &messages = *world.manager->peerMessages(&world.a);
  messages.fileOffer(offerOf(1, Body.size()));

  world.manager->replyFileReceive(1, true);

  // the offer goes to the endpoint only now, which accepts it
  QCOMPARE(world.portA->sink.codes(), std::string("FTAR FTAR"));
  QCOMPARE(world.portA->sink.at<FileAcceptMsg>(1).result, static_cast<uint8_t>(AnswerAccept));
  QCOMPARE(world.factories, size_t(1));
  QCOMPARE(
      world.gui,
      (std::vector<std::string>{askLine(1, "notes.txt", Body.size(), "alpha"), "resolved 1 accepted"})
  );

  messages.fileChunk(filetransfer::FileChunkMsg{1, 0, Body});
  messages.fileDataEnd(endOf(1, 1, Body));
  QCOMPARE(world.contents.at("notes.txt"), Body);
  QCOMPARE(world.gui.back(), std::string("2 received 5 5 notes.txt"));
}

void ServerFileTransferAskTests::ask_replyDecline_answersDeclinedTo111_andDeniedTo110()
{
  ManagerWorld world;
  world.enable(kMaxSizeMbDefault, true);
  world.portA = world.connect(&world.a, QString("alpha"), kAskingMinor);
  world.portB = world.connect(&world.b, QString("beta"));
  world.manager->peerMessages(&world.a)->fileOffer(offerOf(1, Body.size()));
  world.manager->peerMessages(&world.b)->fileOffer(offerOf(1, Body.size()));
  const size_t asked = world.gui.size();

  world.manager->replyFileReceive(1, false);
  world.manager->replyFileReceive(2, false);

  // 7 says the user declined; a peer of 1.10 knows only the old denial
  QCOMPARE(world.portA->sink.codes(), std::string("FTAR FTAR"));
  QCOMPARE(world.portA->sink.at<FileAcceptMsg>(1).result, static_cast<uint8_t>(AnswerDeclined));
  QCOMPARE(world.portB->sink.codes(), std::string("FTAR"));
  QCOMPARE(world.portB->sink.at<FileAcceptMsg>(0).result, static_cast<uint8_t>(AnswerDenied));
  // a cancel of an offer that was just refused is one of a transfer that
  // never ran: it changes nothing and is not answered
  world.manager->peerMessages(&world.a)->fileCancel(FileCancelMsg{1, static_cast<uint8_t>(CancelReason::User)});
  QCOMPARE(world.portA->sink.codes(), std::string("FTAR FTAR"));
  QCOMPARE(world.gui.size(), asked + 2);
  QCOMPARE(world.factories, size_t(0));
  QVERIFY(world.landed.empty());
  // the GUI is told how each ended, and no failed transfer of its own
  QCOMPARE(world.gui.size(), asked + 2);
  QCOMPARE(world.gui.at(asked), std::string("resolved 1 declined"));
  QCOMPARE(world.gui.back(), std::string("resolved 2 declined"));
  QCOMPARE(world.asks(), size_t(2));
}

void ServerFileTransferAskTests::ask_timeout_answers5AndResolvesTheDialog()
{
  ManagerWorld world;
  world.enable(kMaxSizeMbDefault, true);
  world.portA = world.connect(&world.a, QString("alpha"), kAskingMinor);
  world.portB = world.connect(&world.b, QString("beta"));
  world.manager->peerMessages(&world.a)->fileOffer(offerOf(1, Body.size()));
  world.manager->peerMessages(&world.b)->fileOffer(offerOf(1, Body.size()));
  const size_t asked = world.gui.size();

  // not yet, a second before the deadline
  world.now += payload::ReceiveAskTimeoutSeconds - 1.0;
  world.manager->tick();
  QCOMPARE(world.portA->sink.codes(), std::string("FTAR"));

  world.now += 2.0;
  world.manager->tick();

  QCOMPARE(world.portA->sink.codes(), std::string("FTAR FTAR"));
  QCOMPARE(world.portA->sink.at<FileAcceptMsg>(1).result, static_cast<uint8_t>(AnswerAskTimedOut));
  QCOMPARE(world.portB->sink.codes(), std::string("FTAR"));
  QCOMPARE(world.portB->sink.at<FileAcceptMsg>(0).result, static_cast<uint8_t>(AnswerDenied));
  QCOMPARE(world.gui.size(), asked + 2);
  QCOMPARE(world.gui.at(asked), std::string("resolved 1 timeout"));
  QCOMPARE(world.gui.back(), std::string("resolved 2 timeout"));
  QCOMPARE(world.factories, size_t(0));
  QVERIFY(world.landed.empty());
}

void ServerFileTransferAskTests::ask_senderCancel_resolvesTheDialogCancelled()
{
  ManagerWorld world;
  world.enable(kMaxSizeMbDefault, true);
  world.portA = world.connect(&world.a, QString("alpha"), kAskingMinor);
  auto &messages = *world.manager->peerMessages(&world.a);
  messages.fileOffer(offerOf(1, Body.size()));

  messages.fileCancel(FileCancelMsg{1, static_cast<uint8_t>(CancelReason::User)});

  // nothing ran here, so nothing is answered and the endpoint is not told
  QCOMPARE(world.portA->sink.codes(), std::string("FTAR"));
  QCOMPARE(world.gui.back(), std::string("resolved 1 cancelled"));
  QCOMPARE(world.factories, size_t(0));
  QVERIFY(std::find(world.gui.begin(), world.gui.end(), std::string("ask 1 notes.txt 5 alpha")) != world.gui.end());

  // a request that ended is gone: an answer to it does nothing
  world.manager->replyFileReceive(1, true);
  QCOMPARE(world.portA->sink.codes(), std::string("FTAR"));
  QCOMPARE(world.gui.size(), size_t(2));
}

void ServerFileTransferAskTests::ask_peerGone_resolvesTheDialogCancelled()
{
  ManagerWorld world;
  world.enable(kMaxSizeMbDefault, true);
  world.portA = world.connect(&world.a, QString("alpha"), kAskingMinor);
  world.portB = world.connect(&world.b, QString("beta"), kAskingMinor);
  world.manager->peerMessages(&world.a)->fileOffer(offerOf(1, Body.size()));
  world.manager->peerMessages(&world.b)->fileOffer(offerOf(1, Body.size()));

  world.manager->removePeer(&world.a);

  // nothing is sent to a peer that is gone, and the other request waits on
  QVERIFY(!world.portA->attached);
  QCOMPARE(world.portA->sink.codes(), std::string("FTAR"));
  QCOMPARE(world.gui.back(), std::string("resolved 1 cancelled"));
  world.manager->replyFileReceive(2, true);
  QCOMPARE(world.portB->sink.at<FileAcceptMsg>(1).result, static_cast<uint8_t>(AnswerAccept));
}

void ServerFileTransferAskTests::ask_moreThanFourPending_answersBusy()
{
  ManagerWorld world;
  world.enable(kMaxSizeMbDefault, true);
  world.portA = world.connect(&world.a, QString("alpha"), kAskingMinor);
  world.manager->peerMessages(&world.a)->fileOffer(offerOf(1, Body.size()));
  // three other peers, and this one, hold the four places
  int b = 0;
  int c = 0;
  int d = 0;
  TestFilePeerPort *ports[3] = {nullptr, nullptr, nullptr};
  const int *keys[3] = {&b, &c, &d};
  const char *names[3] = {"beta", "gamma", "delta"};
  for (size_t i = 0; i < 3; i++) {
    ports[i] = world.connect(keys[i], QString(names[i]), kAskingMinor);
    world.manager->peerMessages(keys[i])->fileOffer(offerOf(1, Body.size()));
  }
  QCOMPARE(world.asks(), size_t(4));
  QCOMPARE(world.portA->sink.codes(), std::string("FTAR"));

  // the fifth offer gets no request: it is answered busy, here and on the wire
  world.manager->peerMessages(&world.a)->fileOffer(offerOf(2, Body.size()));
  QCOMPARE(world.portA->sink.codes(), std::string("FTAR FTAR"));
  QCOMPARE(world.portA->sink.at<FileAcceptMsg>(1).result, static_cast<uint8_t>(AnswerBusy));
  QCOMPARE(world.asks(), size_t(4));
  QCOMPARE(world.gui.back(), std::string("5 failed 0 0 busy notes.txt"));
  // the number of the request that was not made is not spent: the next one is 5
  world.manager->replyFileReceive(2, true);
  QCOMPARE(ports[0]->sink.at<FileAcceptMsg>(1).result, static_cast<uint8_t>(AnswerAccept));
  QCOMPARE(world.gui.back(), std::string("resolved 2 accepted"));

  // except the one whose sender made a newer offer meanwhile: its number
  // counts as answered, so the user's yes cannot take it any more
  world.manager->replyFileReceive(1, true);
  QCOMPARE(world.portA->sink.codes(), std::string("FTAR FTAR FTAR"));
  QCOMPARE(world.portA->sink.at<FileAcceptMsg>(2).result, static_cast<uint8_t>(AnswerBusy));
  QCOMPARE(world.gui.back(), std::string("resolved 1 declined"));
  QCOMPARE(world.factories, size_t(1));

  // and a place is free again
  world.manager->peerMessages(&world.a)->fileOffer(offerOf(3, Body.size()));
  QCOMPARE(world.portA->sink.codes(), std::string("FTAR FTAR FTAR FTAR"));
  QCOMPARE(world.portA->sink.at<FileAcceptMsg>(3).result, static_cast<uint8_t>(AnswerAsked));
  QCOMPARE(world.asks(), size_t(5));
  QCOMPARE(world.gui.back(), std::string("ask 6 notes.txt 5 alpha"));
}

void ServerFileTransferAskTests::ask_replyAfterTimeout_isDroppedWithLog()
{
  ManagerWorld world;
  world.enable(kMaxSizeMbDefault, true);
  world.portA = world.connect(&world.a, QString("alpha"), kAskingMinor);
  world.manager->peerMessages(&world.a)->fileOffer(offerOf(1, Body.size()));
  world.now += payload::ReceiveAskTimeoutSeconds + 1.0;
  world.manager->tick();
  const size_t told = world.gui.size();

  LogCapture capture(QStringLiteral("file receive reply"));
  Log::getInstance()->insert(&capture);
  world.manager->replyFileReceive(1, true);
  Log::getInstance()->remove(&capture);

  // the offer was refused on the deadline: a late yes changes nothing
#ifndef NDEBUG
  // the debug line is written; a release build drops debug lines in the log
  QCOMPARE(capture.count(), 1);
#endif
  QCOMPARE(world.portA->sink.codes(), std::string("FTAR FTAR"));
  QCOMPARE(world.portA->sink.at<FileAcceptMsg>(1).result, static_cast<uint8_t>(AnswerAskTimedOut));
  QCOMPARE(world.factories, size_t(0));
  QCOMPARE(world.gui.size(), told);
  QCOMPARE(world.gui.back(), std::string("resolved 1 timeout"));
}

void ServerFileTransferAskTests::ask_featureOff_stillRefusesAsBefore()
{
  ManagerWorld world;
  // asking first means nothing while the feature is off: that is the refusal
  auto settings = askingSettings(QString("receive"));
  settings.enabled = false;
  world.manager->applySettings(settings);
  world.portA = world.connect(&world.a, QString("alpha"), kAskingMinor);
  world.manager->peerMessages(&world.a)->fileOffer(offerOf(1, Body.size()));

  QCOMPARE(world.portA->sink.codes(), std::string("FTAR"));
  QCOMPARE(world.portA->sink.at<FileAcceptMsg>(0).result, static_cast<uint8_t>(AnswerDenied));
  QCOMPARE(world.factories, size_t(0));
  QCOMPARE(world.gui, (std::vector<std::string>{"1 failed 0 0 disabled notes.txt"}));
  QCOMPARE(world.asks(), size_t(0));
}

void ServerFileTransferAskTests::ask_settingChangedWhileHeld_theHeldOfferRunsItsCourse()
{
  ManagerWorld world;
  world.enable(kMaxSizeMbDefault, true);
  world.portA = world.connect(&world.a, QString("alpha"), kAskingMinor);
  world.portB = world.connect(&world.b, QString("beta"), kAskingMinor);
  world.manager->peerMessages(&world.a)->fileOffer(offerOf(1, Body.size()));

  // the setting now takes files unasked: the offer that came before is
  // still asked about, and the next one is taken at once
  world.enable(kMaxSizeMbDefault, false);
  world.manager->peerMessages(&world.b)->fileOffer(offerOf(1, Body.size()));
  QCOMPARE(world.portB->sink.codes(), std::string("FTAR"));
  QCOMPARE(world.portB->sink.at<FileAcceptMsg>(0).result, static_cast<uint8_t>(AnswerAccept));
  QCOMPARE(world.asks(), size_t(1));

  world.manager->replyFileReceive(1, false);
  QCOMPARE(world.portA->sink.codes(), std::string("FTAR FTAR"));
  QCOMPARE(world.portA->sink.at<FileAcceptMsg>(1).result, static_cast<uint8_t>(AnswerDeclined));
  QCOMPARE(world.gui.back(), std::string("resolved 1 declined"));
}

void ServerFileTransferAskTests::ask_relayedOffer_isNeverAskedAbout()
{
  ManagerWorld world;
  world.enable(kMaxSizeMbDefault, true);
  world.portA = world.connect(&world.a, QString("alpha"), kAskingMinor);
  world.portB = world.connect(&world.b, QString("beta"), kAskingMinor);
  auto &alpha = *world.manager->peerMessages(&world.a);

  // for another computer: this computer is only in between, ask or no ask
  auto relayed = offerOf(1, Body.size());
  relayed.targetName = "beta";
  alpha.fileOffer(relayed);
  QCOMPARE(world.portB->sink.codes(), std::string("FTOF"));
  QCOMPARE(world.portA->sink.codes(), std::string());
  QCOMPARE(world.asks(), size_t(0));
  // beta takes it, and alpha gets its answer through
  world.manager->peerMessages(&world.b)->fileAccept(FileAcceptMsg{kPrimaryFirstWireId, AnswerAccept, DefaultCredit});
  QCOMPARE(world.portA->sink.codes(), std::string("FTAR"));
  QCOMPARE(world.portA->sink.at<FileAcceptMsg>(0).result, static_cast<uint8_t>(AnswerAccept));

  // this computer's own name, apart from the case, is this computer
  auto own = offerOf(5, Body.size());
  own.targetName = "S";
  alpha.fileOffer(own);
  QCOMPARE(world.asks(), size_t(1));
}

void ServerFileTransferAskTests::send_answerAsked_isNotTheEndAndTheGuiIsTold()
{
  ManagerWorld world;
  world.enable();
  world.files[Path] = Body;
  world.portA = world.connect(&world.a, QString("alpha"), kAskingMinor);
  auto &messages = *world.manager->peerMessages(&world.a);

  QVERIFY(world.manager->sendFile(QString("alpha"), Path));
  messages.fileAccept(FileAcceptMsg{kPrimaryFirstWireId, AnswerAsked, 0});

  // the sender waits on: nothing is streamed and nothing ended
  QCOMPARE(world.portA->sink.codes(), std::string("FTOF"));
  QCOMPARE(world.gui.back(), std::string("1 sending 0 5 asked"));
  QCOMPARE(world.gui.size(), size_t(2));
  QVERIFY(world.manager->sendFile(QString("alpha"), Path) == false);
  QCOMPARE(world.gui.back(), std::string("2 failed 0 0 busy"));

  // the final answer ends the wait, and the transfer goes on as after any
  // acceptance
  messages.fileAccept(FileAcceptMsg{kPrimaryFirstWireId, AnswerAccept, DefaultCredit});
  QCOMPARE(world.portA->sink.codes(), std::string("FTOF FTCH FTEN"));
  QCOMPARE(world.gui.size(), size_t(3));
  messages.fileAck(FileAckMsg{kPrimaryFirstWireId, 0});
  messages.fileResult(FileResultMsg{kPrimaryFirstWireId, TransferResultOk, "demo.txt"});
  QCOMPARE(world.gui.back(), std::string("1 finished 5 5 demo.txt"));
}

void ServerFileTransferAskTests::receiveDirChanged_sweepsTheNewFolderToo()
{
  ManagerWorld world;
  TestTempDir root{QStringLiteral("ServerFileTransferAskTests")};
  QVERIFY(root.isValid());
  const QString first = root.filePath(QStringLiteral("first"));
  const QString second = root.filePath(QStringLiteral("second"));
  QVERIFY(QDir().mkpath(first));
  QVERIFY(QDir().mkpath(second));
  const QString remains = QStringLiteral(".deskflow-transfer-orphan.part");
  QVERIFY(writeFile(QDir(first).filePath(remains), QByteArray("half")));
  QVERIFY(writeFile(QDir(first).filePath(QStringLiteral("notes.txt")), QByteArray("landed")));
  QVERIFY(writeFile(QDir(second).filePath(remains), QByteArray("half")));

  world.manager->applySettings(askingSettings(first));
  QCOMPARE(entries(first), (QStringList{QStringLiteral("notes.txt")}));
  QVERIFY(entries(second).contains(remains));

  // the user names another folder: its remains go too, and only those
  world.manager->applySettings(askingSettings(second));
  QVERIFY(entries(second).isEmpty());
  QCOMPARE(entries(first), (QStringList{QStringLiteral("notes.txt")}));
}

QTEST_GUILESS_MAIN(ServerFileTransferAskTests)
#include "ServerFileTransferAskTests.moc"
