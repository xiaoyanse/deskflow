/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "FileTransferManagerFixture.h"
#include "../shared/FileDiskTestUtil.h"
#include "../shared/LogCapture.h"
#include "base/Log.h"

#include <QDir>
#include <QString>
#include <QTest>

#include <string>

namespace deskflow::test {

namespace {

using filetransfer::AnswerAccept;
using filetransfer::AnswerAsked;
using filetransfer::AnswerDeclined;
using filetransfer::AnswerDenied;
using filetransfer::CancelReason;

} // namespace

/**
 * @brief FileTransferAskTests is the secondary as a computer that asks
 * before it takes a file, as a sender that is told the server asks, and as
 * a sender whose offers name the computer the file is for.
 */
class FileTransferAskTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void initTestCase();

  void ask_serverOf111_isToldThatItIsAsked();
  void ask_replyAccept_landsTheFile();
  void ask_replyDecline_answersDeclinedTo111_andDeniedTo110();
  void ask_timeoutBeforeReply_answers5AndResolvesTheDialog();
  void ask_senderCancel_resolvesTheDialogCancelled();
  void ask_disconnect_resolvesTheDialogCancelled();
  void ask_replyAfterTimeout_isDroppedWithLog();
  void ask_replyToUnknownRequest_isDropped();
  void ask_requestCarriesTheCleanedNameSizeAndSource();
  void ask_featureOff_stillRefusesAsBefore();
  void send_answerAsked_isNotTheEndAndTheGuiIsTold();
  void receiveDirChanged_sweepsTheNewFolderToo();

private:
  // One per test program: the code under test logs through it.
  [[maybe_unused]] Log m_log;
};

void FileTransferAskTests::initTestCase()
{
}

void FileTransferAskTests::ask_serverOf111_isToldThatItIsAsked()
{
  ManagerRig rig;
  rig.connect();
  rig.askKnowingServer();
  rig.askFirst();

  rig.proxy.arrive(offerOf(OfferId, Body.size()));

  // a result that says "asked": not a refusal, and no transfer yet
  QCOMPARE(rig.proxy.codes(), std::string("FTAR"));
  QCOMPARE((rig.proxy.at<FileAcceptMsg>(0).result), AnswerAsked);
  QCOMPARE(rig.file.factories(), static_cast<size_t>(0));
  QCOMPARE(rig.asks.size(), size_t(1));
}

void FileTransferAskTests::ask_replyAccept_landsTheFile()
{
  ManagerRig rig;
  rig.connect();
  rig.askFirst();

  rig.proxy.arrive(offerOf(OfferId, Body.size()));
  rig.manager.replyFileReceive(1, true);

  // the offer goes to the endpoint only now, which takes it
  QCOMPARE(rig.proxy.codes(), std::string("FTAR"));
  QCOMPARE((rig.proxy.at<FileAcceptMsg>(0).result), AnswerAccept);
  QCOMPARE(rig.resolved.size(), size_t(1));
  QCOMPARE(rig.resolved.at(0).id, quint32(1));
  QCOMPARE(rig.resolved.at(0).reason, payload::ReceiveResolutionReasons::Accepted);

  rig.proxy.arrive(FileChunkMsg{OfferId, 0, Body});
  rig.proxy.arrive(endOf(OfferId, 1, Body));
  QCOMPARE(rig.file.landed(), QStringLiteral("notes.txt"));
  QCOMPARE(rig.file.body(), Body);
  QCOMPARE(rig.lastState(), TransferStates::Received);
}

void FileTransferAskTests::ask_replyDecline_answersDeclinedTo111_andDeniedTo110()
{
  ManagerRig old;
  old.connect();
  old.askFirst();
  old.proxy.arrive(offerOf(OfferId, Body.size()));
  old.manager.replyFileReceive(1, false);
  // the server of 1.10 knows only the old denial
  QCOMPARE(old.proxy.codes(), std::string("FTAR"));
  QCOMPARE((old.proxy.at<FileAcceptMsg>(0).result), AnswerDenied);
  QCOMPARE(old.resolved.at(0).reason, payload::ReceiveResolutionReasons::Declined);

  ManagerRig rig;
  rig.connect();
  rig.askKnowingServer();
  rig.askFirst();
  rig.proxy.arrive(offerOf(OfferId, Body.size()));
  rig.manager.replyFileReceive(1, false);

  // 7 says the user declined; nothing was written and no failed transfer
  // is reported for a request the GUI answered itself
  QCOMPARE(rig.proxy.codes(), std::string("FTAR FTAR"));
  QCOMPARE((rig.proxy.at<FileAcceptMsg>(1).result), AnswerDeclined);
  QCOMPARE(rig.file.factories(), static_cast<size_t>(0));
  QCOMPARE(rig.file.opens(), 0u);
  QVERIFY(rig.states.empty());
  QCOMPARE(rig.resolved.size(), size_t(1));
  QCOMPARE(rig.resolved.at(0).reason, payload::ReceiveResolutionReasons::Declined);
}

void FileTransferAskTests::ask_timeoutBeforeReply_answers5AndResolvesTheDialog()
{
  ManagerRig rig;
  rig.connect();
  rig.askKnowingServer();
  rig.askFirst();
  rig.proxy.arrive(offerOf(OfferId, Body.size()));

  // not yet, a second before the deadline
  rig.now += payload::ReceiveAskTimeoutSeconds - 1.0;
  rig.manager.tick();
  QCOMPARE(rig.proxy.codes(), std::string("FTAR"));

  rig.now += 2.0;
  rig.manager.tick();

  QCOMPARE(rig.proxy.codes(), std::string("FTAR FTAR"));
  QCOMPARE((rig.proxy.at<FileAcceptMsg>(1).result), filetransfer::AnswerAskTimedOut);
  QCOMPARE(rig.file.factories(), static_cast<size_t>(0));
  QVERIFY(rig.states.empty());
  QCOMPARE(rig.resolved.size(), size_t(1));
  QCOMPARE(rig.resolved.at(0).reason, payload::ReceiveResolutionReasons::TimedOut);
}

void FileTransferAskTests::ask_senderCancel_resolvesTheDialogCancelled()
{
  ManagerRig rig;
  rig.connect();
  rig.askFirst();
  rig.proxy.arrive(offerOf(OfferId, Body.size()));

  rig.proxy.arrive(FileCancelMsg{OfferId, static_cast<uint8_t>(CancelReason::User)});

  // nothing ran here: no answer, no cancel of this computer, nothing written
  QCOMPARE(rig.proxy.codes(), std::string());
  QCOMPARE(rig.file.opens(), 0u);
  QVERIFY(rig.states.empty());
  QCOMPARE(rig.resolved.size(), size_t(1));
  QCOMPARE(rig.resolved.at(0).reason, payload::ReceiveResolutionReasons::Cancelled);
}

void FileTransferAskTests::ask_disconnect_resolvesTheDialogCancelled()
{
  ManagerRig rig;
  rig.connect();
  rig.askFirst();
  rig.proxy.arrive(offerOf(OfferId, Body.size()));

  rig.manager.unbind();

  QCOMPARE(rig.resolved.size(), size_t(1));
  QCOMPARE(rig.resolved.at(0).reason, payload::ReceiveResolutionReasons::Cancelled);
  QCOMPARE(rig.proxy.codes(), std::string());
}

void FileTransferAskTests::ask_replyAfterTimeout_isDroppedWithLog()
{
  ManagerRig rig;
  rig.connect();
  rig.askFirst();
  rig.proxy.arrive(offerOf(OfferId, Body.size()));
  rig.now += payload::ReceiveAskTimeoutSeconds + 1.0;
  rig.manager.tick();

  LogCapture capture(QStringLiteral("file receive reply"));
  Log::getInstance()->insert(&capture);
  rig.manager.replyFileReceive(1, true);
  Log::getInstance()->remove(&capture);

  // the offer was refused on the deadline: a late yes changes nothing
#ifndef NDEBUG
  // the debug line is written; a release build drops debug lines in the log
  QCOMPARE(capture.count(), 1);
#endif
  QCOMPARE(rig.proxy.codes(), std::string("FTAR"));
  QCOMPARE(rig.file.factories(), static_cast<size_t>(0));
  QVERIFY(rig.states.empty());
  QCOMPARE(rig.resolved.size(), size_t(1));
}

void FileTransferAskTests::ask_replyToUnknownRequest_isDropped()
{
  ManagerRig rig;
  rig.connect();
  rig.askFirst();
  rig.proxy.arrive(offerOf(OfferId, Body.size()));

  // the number of a request that never was: the offer that waits is not touched
  rig.manager.replyFileReceive(9, true);
  QCOMPARE(rig.proxy.codes(), std::string());
  QVERIFY(rig.resolved.empty());
  QCOMPARE(rig.file.factories(), static_cast<size_t>(0));
  rig.manager.replyFileReceive(1, true);
  QCOMPARE((rig.proxy.at<FileAcceptMsg>(0).result), AnswerAccept);
}

void FileTransferAskTests::ask_requestCarriesTheCleanedNameSizeAndSource()
{
  ManagerRig rig;
  rig.connect();
  rig.askFirst();

  // the name the server offers is its own text: a newline and a terminal
  // escape in it could fake a line of the GUI, and it may be far too long
  auto offer = offerOf(OfferId, Body.size());
  offer.fileName = "good\n\x1b[31m.txt";
  offer.fileName.append(400, 'x');
  rig.proxy.arrive(offer);

  QCOMPARE(rig.asks.size(), size_t(1));
  const QString name = rig.asks.at(0).name;
  QVERIFY2(name.startsWith(QStringLiteral("good[31m.txt")), qPrintable(name));
  QVERIFY(!name.contains(QLatin1Char('\n')));
  QVERIFY(!name.contains(QChar(u'\x1b')));
  QVERIFY(name.toUtf8().size() <= 255);
  QCOMPARE(rig.asks.at(0).size, qint64(Body.size()));
  QCOMPARE(rig.asks.at(0).source, QStringLiteral("server"));
}

void FileTransferAskTests::ask_featureOff_stillRefusesAsBefore()
{
  ManagerRig rig;
  rig.connect();
  // asking first means nothing while the feature is off: that is the refusal
  auto asking = enabledSettings();
  asking.askBeforeReceive = true;
  asking.enabled = false;
  rig.manager.applySettings(asking);
  rig.askKnowingServer();

  rig.proxy.arrive(offerOf(OfferId, Body.size()));

  QCOMPARE(rig.proxy.codes(), std::string("FTAR"));
  QCOMPARE((rig.proxy.at<FileAcceptMsg>(0).result), AnswerDenied);
  QCOMPARE(rig.file.factories(), static_cast<size_t>(0));
  QCOMPARE(rig.stateTexts(), statesOf(QStringLiteral("1 failed")));
  QCOMPARE(rig.lastError(), TransferReasons::Disabled);
  QVERIFY(rig.asks.empty());
}

void FileTransferAskTests::send_answerAsked_isNotTheEndAndTheGuiIsTold()
{
  ManagerRig rig;
  rig.connect();

  rig.manager.sendFile(QStringLiteral("C:/tmp/notes.txt"));
  rig.proxy.arrive(FileAcceptMsg{1, AnswerAsked, 0});

  // the sender waits on: nothing is streamed and nothing ended, and the
  // GUI is told what the server is doing by the word in the error
  QCOMPARE(rig.proxy.codes(), std::string("FTOF"));
  QCOMPARE(rig.stateTexts(), statesOf(QStringLiteral("1 sending")));
  QCOMPARE(rig.lastError(), payload::TransferReasons::Asked);
  rig.manager.sendFile(QStringLiteral("C:/tmp/long.bin"));
  QCOMPARE(rig.lastState(), TransferStates::Failed);
  QCOMPARE(rig.lastError(), TransferReasons::Busy);

  // the final answer ends the wait, and the transfer goes on as after any
  // acceptance
  rig.proxy.arrive(FileAcceptMsg{1, AnswerAccept, filetransfer::DefaultCredit});
  QCOMPARE(rig.proxy.codes(), std::string("FTOF FTCH FTEN"));
  rig.proxy.arrive(FileAckMsg{1, 0});
  rig.proxy.arrive(FileResultMsg{1, filetransfer::TransferResultOk, "notes.txt"});
  QCOMPARE(rig.lastState(), TransferStates::Finished);
  QCOMPARE(rig.lastError(), QString());
}

void FileTransferAskTests::receiveDirChanged_sweepsTheNewFolderToo()
{
  ManagerRig rig;
  rig.connect();
  TestTempDir root{QStringLiteral("FileTransferAskTests")};
  QVERIFY(root.isValid());
  const QString first = root.filePath(QStringLiteral("first"));
  const QString second = root.filePath(QStringLiteral("second"));
  QVERIFY(QDir().mkpath(first));
  QVERIFY(QDir().mkpath(second));
  const QString remains = QStringLiteral(".deskflow-transfer-orphan.part");
  QVERIFY(writeFile(QDir(first).filePath(remains), QByteArray("half")));
  QVERIFY(writeFile(QDir(first).filePath(QStringLiteral("notes.txt")), QByteArray("landed")));
  QVERIFY(writeFile(QDir(second).filePath(remains), QByteArray("half")));

  auto settings = enabledSettings();
  settings.receiveDir = first;
  rig.manager.applySettings(settings);
  QCOMPARE(entries(first), (QStringList{QStringLiteral("notes.txt")}));
  QVERIFY(entries(second).contains(remains));

  // the user names another folder: its remains go too, and only those
  settings.receiveDir = second;
  rig.manager.applySettings(settings);
  QVERIFY(entries(second).isEmpty());
  QCOMPARE(entries(first), (QStringList{QStringLiteral("notes.txt")}));
}

} // namespace deskflow::test

QTEST_GUILESS_MAIN(deskflow::test::FileTransferAskTests)
#include "FileTransferAskTests.moc"
