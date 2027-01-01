/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "FileTransferManagerFixture.h"

#include "base/Log.h"

#include "../shared/LogCapture.h"

#include <QTest>

#include <cstdint>
#include <string>

namespace deskflow::test {

namespace {

using client::failureReason;
using filetransfer::AnswerAccept;
using filetransfer::AnswerDenied;
using filetransfer::CancelReason;
using filetransfer::TransferResultDigest;
using filetransfer::TransferResultOk;

} // namespace

class FileTransferReceiveTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void initTestCase();

  void settingsNotArrived_offerIsRefusedAndNothingIsWritten();
  void enabledOffer_isTakenAndTheFileLandsWithAReceivedState();
  void receivedFile_reportsItsSizeToTheGuiAndTheLog();
  void receive_statesCarryThePeerTheLandingFileAndTheRole();
  void digestMismatch_failsAndLeavesNoFile();
  void askFirstSetting_holdsTheOfferAsksTheGuiAndWritesNothing();
  void askFirst_manyOffers_fourAreHeldAndTheRestAnsweredBusy();
  void receive_cancelledByTheGui_sendsCancelAndDropsTheTempFile();
  void receive_withoutChunksForTooLong_failsOnTick();
  // Settings and connection
  void settingTurnedOff_cancelsTheTransferThatRuns();
  void disconnect_endsTheTransfersAndDetachesFromTheProxy();
  void reconnect_startsOnANewConnection();
  void targets_followTheSwitchAndTheConnection();
  void switchPause_goesOutWhateverTheSwitchSays();
  void serverListAndPause_areIgnored();

private:
  // One per test program: the code under test logs through it.
  [[maybe_unused]] Log m_log;
};

void FileTransferReceiveTests::initTestCase()
{
}

void FileTransferReceiveTests::settingsNotArrived_offerIsRefusedAndNothingIsWritten()
{
  ManagerRig rig;
  rig.manager.bind(rig.proxy);

  // The gate of the proxy is open, so the offer reaches the endpoint, which
  // is off until the settings arrive: it is denied and no file is touched.
  rig.proxy.arrive(offerOf(OfferId, Body.size()));

  QVERIFY(rig.proxy.gateIsOpen());
  QCOMPARE(rig.proxy.codes(), std::string("FTAR"));
  QCOMPARE((rig.proxy.at<FileAcceptMsg>(0).result), AnswerDenied);
  QCOMPARE(rig.file.factories(), static_cast<size_t>(0));
  QCOMPARE(rig.file.opens(), 0u);
  QCOMPARE(rig.stateTexts(), statesOf(QStringLiteral("1 failed")));
  QCOMPARE(rig.lastError(), TransferReasons::Disabled);
}

void FileTransferReceiveTests::enabledOffer_isTakenAndTheFileLandsWithAReceivedState()
{
  ManagerRig rig;
  rig.connect();
  QVERIFY(rig.proxy.gateIsOpen());
  QVERIFY(rig.proxy.receiver() != nullptr);

  rig.proxy.arrive(offerOf(OfferId, Body.size()));
  QCOMPARE(rig.proxy.codes(), std::string("FTAR"));
  QCOMPARE((rig.proxy.at<FileAcceptMsg>(0).result), AnswerAccept);
  QVERIFY(rig.states.empty());

  rig.proxy.arrive(FileChunkMsg{OfferId, 0, "abc"});
  rig.proxy.arrive(FileChunkMsg{OfferId, 1, "de"});
  rig.proxy.arrive(endOf(OfferId, 2, Body));

  QCOMPARE(rig.proxy.codes(), std::string("FTAR FTAK FTAK FTDN"));
  const auto result = rig.proxy.at<FileResultMsg>(3);
  QCOMPARE(result.status, TransferResultOk);
  QCOMPARE(result.fileName, std::string("notes.txt"));
  QCOMPARE(rig.file.landed(), QStringLiteral("notes.txt"));
  QCOMPARE(rig.file.body(), Body);
  QCOMPARE(rig.file.renames(), 1u);

  QCOMPARE(rig.stateTexts(), (std::vector<QString>{"1 receiving", "1 receiving", "1 received"}));
  QCOMPARE(rig.states.at(0).transferred, qint64(3));
  QCOMPARE(rig.states.at(0).size, qint64(5));
  // While the file comes in, the GUI is told which one it is.
  QCOMPARE(rig.states.at(0).name, QStringLiteral("notes.txt"));
  QCOMPARE(rig.states.at(1).name, QStringLiteral("notes.txt"));
  QCOMPARE(rig.lastError(), QString());
  QCOMPARE(rig.states.back().name, QStringLiteral("notes.txt"));
  QCOMPARE(rig.states.back().transferred, qint64(5));
}

void FileTransferReceiveTests::receivedFile_reportsItsSizeToTheGuiAndTheLog()
{
  ManagerRig rig;
  rig.connect();
  rig.receive(Body);

  LogCapture capture(QStringLiteral("finished:"));
  Log::getInstance()->insert(&capture);
  rig.proxy.arrive(endOf(OfferId, 1, Body));
  Log::getInstance()->remove(&capture);

  QCOMPARE(rig.lastState(), TransferStates::Received);
  QCOMPARE(rig.states.back().size, qint64(Body.size()));
  QCOMPARE(rig.states.back().transferred, qint64(Body.size()));
  QCOMPARE(capture.count(), 1);
  const auto bytes = QStringLiteral("(%1/%2 bytes)")
                          .arg(QString::number(Body.size()))
                          .arg(QString::number(Body.size()));
  QVERIFY2(capture.lines().back().contains(bytes), qPrintable(capture.lines().back()));
}

void FileTransferReceiveTests::receive_statesCarryThePeerTheLandingFileAndTheRole()
{
  const QString landing = enabledSettings().receiveDir + "/notes.txt";

  // A refusal before the settings arrived: it names the peer, and no file of
  // it ever landed here, so it carries no path. The proxy is bound: until it
  // is, the offer reaches nothing and no report exists at all.
  ManagerRig rig;
  rig.manager.bind(rig.proxy);
  rig.proxy.arrive(offerOf(OfferId, Body.size()));
  QCOMPARE(rig.states.back().state, TransferStates::Failed);
  QCOMPARE(rig.states.back().peer, QStringLiteral("server"));
  QCOMPARE(rig.states.back().role, TransferStates::Receiving);
  QVERIFY(rig.states.back().path.isEmpty());

  // A transfer that runs: the peer and the file that is expected to land go
  // with every report, the ended one included.
  rig.connect();
  rig.proxy.arrive(offerOf(OfferId, Body.size()));
  rig.proxy.arrive(FileChunkMsg{OfferId, 0, "abc"});
  rig.proxy.arrive(FileChunkMsg{OfferId, 1, "de"});
  rig.proxy.arrive(endOf(OfferId, 2, Body));
  QCOMPARE(rig.states.size(), static_cast<size_t>(4));
  for (const auto &state : rig.states) {
    if (state.state == TransferStates::Failed) {
      continue;
    }
    QCOMPARE(state.peer, QStringLiteral("server"));
    QCOMPARE(state.path, landing);
    QCOMPARE(state.role, TransferStates::Receiving);
  }
  QCOMPARE(rig.states.back().state, TransferStates::Received);
}

void FileTransferReceiveTests::digestMismatch_failsAndLeavesNoFile()
{
  ManagerRig rig;
  rig.connect();
  rig.receive(Body);

  rig.proxy.arrive(endOf(OfferId, 1, "other bytes"));

  QCOMPARE(rig.proxy.codes(), std::string("FTAR FTAK FTDN"));
  QCOMPARE((rig.proxy.at<FileResultMsg>(2).status), TransferResultDigest);
  QVERIFY(rig.file.landed().isEmpty());
  QVERIFY(rig.file.body().empty());
  QCOMPARE(rig.file.renames(), 0u);
  QCOMPARE(rig.lastState(), TransferStates::Failed);
  QCOMPARE(rig.lastError(), TransferReasons::Digest);
  // What arrived before the failure is still what the GUI shows.
  QCOMPARE(rig.states.back().name, QStringLiteral("notes.txt"));
  QCOMPARE(rig.states.back().transferred, qint64(5));
}

void FileTransferReceiveTests::askFirstSetting_holdsTheOfferAsksTheGuiAndWritesNothing()
{
  ManagerRig rig;
  rig.connect();
  rig.askFirst();

  rig.proxy.arrive(offerOf(OfferId, Body.size()));

  // The server is taken for a 1.10 one: it gets no answer while the offer
  // waits, and nothing is written before the user says yes.
  QCOMPARE(rig.proxy.codes(), std::string());
  QCOMPARE(rig.file.factories(), static_cast<size_t>(0));
  QCOMPARE(rig.file.opens(), 0u);
  QVERIFY(rig.states.empty());
  QCOMPARE(rig.asks.size(), size_t(1));
  QCOMPARE(rig.asks.at(0).id, quint32(1));
  QCOMPARE(rig.asks.at(0).name, QStringLiteral("notes.txt"));
  QCOMPARE(rig.asks.at(0).size, qint64(Body.size()));
  QCOMPARE(rig.asks.at(0).source, QStringLiteral("server"));
}

void FileTransferReceiveTests::askFirst_manyOffers_fourAreHeldAndTheRestAnsweredBusy()
{
  ManagerRig rig;
  rig.connect();
  rig.askFirst();

  // A peer that keeps offering: four requests wait for the user; every
  // offer after them is answered busy on the wire and told as a failure,
  // one per offer, as a refusal of a computer that takes unasked is.
  for (uint32_t id = 1; id <= 100; id++) {
    rig.proxy.arrive(offerOf(id, Body.size()));
  }
  std::string busy;
  for (uint32_t id = 5; id <= 100; id++) {
    busy += (id > 5 ? " " : "") + std::string("FTAR");
  }
  QCOMPARE(rig.proxy.codes(), busy);
  for (size_t i = 0; i < 96; i++) {
    QCOMPARE((rig.proxy.at<FileAcceptMsg>(i).result), filetransfer::AnswerBusy);
  }
  QCOMPARE(rig.asks.size(), size_t(4));
  QCOMPARE(rig.states.size(), size_t(96));
  QCOMPARE(rig.lastError(), TransferReasons::Busy);

  // When the four requests time out they are refused and the GUI is told
  // how each ended; no failed transfer is reported for them.
  const auto statesBefore = rig.states.size();
  rig.now += payload::ReceiveAskTimeoutSeconds + 1.0;
  rig.manager.tick();
  QCOMPARE(rig.proxy.codes(), busy + " FTAR FTAR FTAR FTAR");
  for (size_t i = 96; i < 100; i++) {
    QCOMPARE((rig.proxy.at<FileAcceptMsg>(i).result), AnswerDenied);
  }
  QCOMPARE(rig.states.size(), statesBefore);
  QCOMPARE(rig.resolved.size(), size_t(4));
  QCOMPARE(rig.resolved.at(0).id, quint32(1));
  QCOMPARE(rig.resolved.at(0).reason, payload::ReceiveResolutionReasons::TimedOut);
}

void FileTransferReceiveTests::receive_cancelledByTheGui_sendsCancelAndDropsTheTempFile()
{
  ManagerRig rig;
  rig.connect();
  rig.receive(Body);
  QCOMPARE(rig.states.back().id, quint32(1));

  rig.manager.cancel(1);

  QCOMPARE(rig.proxy.codes(), std::string("FTAR FTAK FTCL"));
  const auto cancel = rig.proxy.at<FileCancelMsg>(2);
  QCOMPARE(cancel.transferId, OfferId);
  QCOMPARE(cancel.reason, static_cast<uint8_t>(CancelReason::User));
  QCOMPARE(rig.lastState(), TransferStates::Cancelled);
  // A cancel by the user carries no reason and keeps the bytes that arrived.
  QCOMPARE(rig.lastError(), QString());
  QCOMPARE(rig.states.back().name, QStringLiteral("notes.txt"));
  QCOMPARE(rig.states.back().transferred, qint64(5));
  QVERIFY(rig.file.body().empty());
  QVERIFY(rig.file.landed().isEmpty());
}

void FileTransferReceiveTests::receive_withoutChunksForTooLong_failsOnTick()
{
  ManagerRig rig;
  rig.connect();
  rig.proxy.arrive(offerOf(OfferId, Body.size()));

  rig.now += filetransfer::ChunkIdleTimeoutSeconds + 1.0;
  rig.manager.tick();

  QCOMPARE(rig.proxy.codes(), std::string("FTAR FTDN"));
  QCOMPARE(rig.lastState(), TransferStates::Failed);
  QCOMPARE(rig.lastError(), failureReason(filetransfer::FileFailure::Stalled, 0));
  QCOMPARE(rig.states.back().name, QStringLiteral("notes.txt"));
}

// Settings and connection

void FileTransferReceiveTests::settingTurnedOff_cancelsTheTransferThatRuns()
{
  ManagerRig rig;
  rig.connect();
  rig.receive(Body);
  QCOMPARE(rig.proxy.codes(), std::string("FTAR FTAK"));

  FileSettings off;
  rig.manager.applySettings(off);

  QCOMPARE(rig.proxy.codes(), std::string("FTAR FTAK FTCL"));
  QCOMPARE((rig.proxy.at<FileCancelMsg>(2).reason), static_cast<uint8_t>(CancelReason::User));
  QCOMPARE(rig.lastState(), TransferStates::Cancelled);
  // The transfer was ended by the switch going off, not by the user.
  QCOMPARE(rig.lastError(), TransferReasons::Disabled);
  QCOMPARE(rig.states.back().transferred, qint64(5));
  QVERIFY(rig.file.body().empty());
  QVERIFY(rig.file.landed().isEmpty());
  // The gate stays open, so an offer is still answered, with a denial.
  QVERIFY(rig.proxy.gateIsOpen());
  rig.proxy.arrive(offerOf(OfferId + 1, Body.size()));
  QCOMPARE((rig.proxy.at<FileAcceptMsg>(3).result), AnswerDenied);
}

void FileTransferReceiveTests::disconnect_endsTheTransfersAndDetachesFromTheProxy()
{
  ManagerRig rig;
  rig.connect();
  rig.receive(Body);
  rig.manager.sendFile(QStringLiteral("C:/tmp/notes.txt"));
  const auto before = rig.states.size();

  rig.manager.unbind();

  QVERIFY(!rig.manager.isBound());
  QVERIFY(rig.proxy.receiver() == nullptr);
  QVERIFY(!rig.proxy.gateIsOpen());
  // Nothing was said to the peer about the end.
  QCOMPARE(rig.proxy.codes(), std::string("FTAR FTAK FTOF"));
  QCOMPARE(rig.states.size(), before + 2);
  QCOMPARE(rig.lastError(), failureReason(filetransfer::FileFailure::PeerGone, 0));
  QVERIFY(rig.file.body().empty());

  // Nothing that arrives now reaches an endpoint.
  rig.proxy.arrive(FileChunkMsg{OfferId, 1, "de"});
  rig.manager.cancel(1);
  QCOMPARE(rig.proxy.count(), static_cast<size_t>(3));
  QCOMPARE(rig.states.size(), before + 2);
}

void FileTransferReceiveTests::reconnect_startsOnANewConnection()
{
  ManagerRig rig;
  rig.connect();
  rig.proxy.arrive(offerOf(5, Body.size()));
  rig.manager.unbind();
  FakeProxy next;
  rig.states.clear();

  // The server counts its ids from 1 again on the new connection.
  rig.manager.bind(next);
  rig.manager.applySettings(enabledSettings());
  next.arrive(offerOf(1, Body.size()));

  QCOMPARE(next.codes(), std::string("FTAR"));
  QCOMPARE((next.at<FileAcceptMsg>(0).result), AnswerAccept);
  QCOMPARE(rig.stateTexts(), std::vector<QString>{});
  QVERIFY(rig.proxy.receiver() == nullptr);
}

void FileTransferReceiveTests::targets_followTheSwitchAndTheConnection()
{
  ManagerRig rig;
  rig.manager.bind(rig.proxy);
  QVERIFY(!rig.targetLists.empty());
  QVERIFY(rig.targetLists.back().isEmpty());

  rig.manager.applySettings(enabledSettings());
  QCOMPARE(rig.targetLists.back(), QStringList{QStringLiteral("server")});

  rig.manager.unbind();
  QVERIFY(rig.targetLists.back().isEmpty());
}

void FileTransferReceiveTests::switchPause_goesOutWhateverTheSwitchSays()
{
  ManagerRig rig;
  rig.manager.setSwitchPause(30);
  QCOMPARE(rig.proxy.count(), static_cast<size_t>(0));

  rig.manager.bind(rig.proxy);
  rig.manager.setSwitchPause(30);
  rig.manager.setSwitchPause(0);
  // More than the core grants is cut, and a negative pause is no pause.
  rig.manager.setSwitchPause(payload::MaxPauseSeconds + 40);
  rig.manager.setSwitchPause(-5);

  QCOMPARE(rig.proxy.codes(), std::string("FSWP FSWP FSWP FSWP"));
  QCOMPARE((rig.proxy.at<SwitchPauseMsg>(0).leaseSeconds), uint16_t(30));
  QCOMPARE((rig.proxy.at<SwitchPauseMsg>(1).leaseSeconds), uint16_t(0));
  QCOMPARE((rig.proxy.at<SwitchPauseMsg>(2).leaseSeconds), uint16_t(payload::MaxPauseSeconds));
  QCOMPARE((rig.proxy.at<SwitchPauseMsg>(3).leaseSeconds), uint16_t(0));
}

void FileTransferReceiveTests::serverListAndPause_areIgnored()
{
  ManagerRig rig;
  rig.connect();

  rig.proxy.arrive(FileQueryMsg{});
  rig.proxy.arrive(FileListMsg{1, 0, {"server"}});
  // A pause is handed over whether or not the gate is open, as in the proxy.
  rig.manager.switchPause(SwitchPauseMsg{12});

  QCOMPARE(rig.proxy.count(), static_cast<size_t>(0));
  QVERIFY(rig.states.empty());
}

} // namespace deskflow::test

QTEST_GUILESS_MAIN(deskflow::test::FileTransferReceiveTests)

#include "FileTransferReceiveTests.moc"
