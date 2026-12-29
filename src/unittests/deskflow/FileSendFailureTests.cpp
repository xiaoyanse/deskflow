/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "FileSendEndpointFixture.h"
#include "base/Log.h"

#include <QTest>

#include <cstdint>
#include <string>
#include <vector>

using namespace deskflow::filetransfer;
using namespace deskflow::test;

namespace {

using deskflow::test::Long;
using deskflow::test::TwoChunks;

} // namespace

class FileSendFailureTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void initTestCase();
  void declinedOffer_reportsTheAnswerOfThePeer();
  void cancel_sendsTheCancelAndNoChunkFollows();
  void peerCancel_reportsTheReasonOfThePeer();
  void unreadableSource_failsAsDiskAndTellsThePeer();
  void badResult_reportsTheStatusOfThePeer();
  void missingResult_givesUpAfterThirtySeconds();
  void silentPeer_isReportedAsStalled();
  void abort_sendsNothingAndFreesTheEndpoint();
  void disabling_cancelsTheTransfer();

private:
  // One per test program: the code under test logs through it.
  [[maybe_unused]] Log m_log;
};

void FileSendFailureTests::initTestCase()
{
}

void FileSendFailureTests::declinedOffer_reportsTheAnswerOfThePeer()
{
  SendFixture fixture;
  QVERIFY(fixture.send("abcde"));

  fixture.endpoint->onAccept({FirstId, AnswerBusy, 0});

  QCOMPARE(fixture.sink.codes(), std::string("FTOF"));
  QVERIFY(!fixture.endpoint->isActive());
  QCOMPARE(fixture.events, std::vector<std::string>{"failed 1 3 1"});

  // A refusal with the denied answer, the one a peer with the feature off
  // sends, reports the same way.
  QVERIFY(fixture.send("abcde"));
  fixture.endpoint->onAccept({FirstId + 1, AnswerDenied, 0});
  QCOMPARE(fixture.events.back(), std::string("failed 2 3 2"));
}

void FileSendFailureTests::cancel_sendsTheCancelAndNoChunkFollows()
{
  SendFixture fixture;
  QVERIFY(fixture.send(Long, 1));
  fixture.accept(TwoChunks);
  QCOMPARE(fixture.sink.codes(), std::string("FTOF FTCH FTCH"));

  fixture.endpoint->cancel();

  QCOMPARE(fixture.sink.codes(), std::string("FTOF FTCH FTCH FTCL"));
  const auto cancel = fixture.sink.at<FileCancelMsg>(3);
  QCOMPARE(cancel.transferId, FirstId);
  QCOMPARE(cancel.reason, static_cast<uint8_t>(CancelReason::User));
  QVERIFY(!fixture.endpoint->isActive());
  QCOMPARE(fixture.events, std::vector<std::string>{"cancelled 1"});

  fixture.endpoint->onAck({FirstId, 0});
  fixture.endpoint->onWindowUpdate({FirstId, 100});
  fixture.endpoint->tick();
  QCOMPARE(fixture.sink.codes(), std::string("FTOF FTCH FTCH FTCL"));
  QCOMPARE(fixture.events, std::vector<std::string>{"cancelled 1"});
}

void FileSendFailureTests::peerCancel_reportsTheReasonOfThePeer()
{
  SendFixture fixture;
  QVERIFY(fixture.send(Long, 1));
  fixture.accept(TwoChunks);

  fixture.endpoint->onCancel({FirstId, static_cast<uint8_t>(CancelReason::Error)});

  QCOMPARE(fixture.sink.codes(), std::string("FTOF FTCH FTCH"));
  QVERIFY(!fixture.endpoint->isActive());
  QCOMPARE(fixture.events, std::vector<std::string>{"failed 1 5 1"});
}

void FileSendFailureTests::unreadableSource_failsAsDiskAndTellsThePeer()
{
  SendFixture fixture;

  QVERIFY(fixture.endpoint->sendFile("gone.txt", 5, failingSource()));
  fixture.accept();

  QCOMPARE(fixture.sink.codes(), std::string("FTOF FTCL"));
  QCOMPARE((fixture.sink.at<FileCancelMsg>(1).reason), static_cast<uint8_t>(CancelReason::Error));
  QVERIFY(!fixture.endpoint->isActive());
  QCOMPARE(fixture.events, std::vector<std::string>{"failed 1 9 0"});
}

void FileSendFailureTests::badResult_reportsTheStatusOfThePeer()
{
  SendFixture fixture;
  QVERIFY(fixture.send("abcde"));
  fixture.accept();
  QVERIFY(fixture.endpoint->isAwaitingResult());

  fixture.endpoint->onResult({FirstId, TransferResultDigest, ""});

  QVERIFY(!fixture.endpoint->isActive());
  QCOMPARE(fixture.events, std::vector<std::string>{"failed 1 8 1"});

  // The outcome was reported once: a repeated result finds no transfer.
  fixture.endpoint->onResult({FirstId, TransferResultDigest, ""});
  QCOMPARE(fixture.events.back(), std::string("failed 1 8 1"));
  QVERIFY(fixture.events.size() == 1);
}

void FileSendFailureTests::missingResult_givesUpAfterThirtySeconds()
{
  SendFixture fixture;
  QVERIFY(fixture.send("abcde"));
  fixture.accept();

  fixture.now += 29.0;
  fixture.endpoint->tick();
  QVERIFY(fixture.endpoint->isAwaitingResult());
  QVERIFY(fixture.events.empty());

  fixture.now += 1.0;
  fixture.endpoint->tick();

  QVERIFY(!fixture.endpoint->isActive());
  QCOMPARE(fixture.sink.codes(), std::string("FTOF FTCH FTEN"));
  QCOMPARE(fixture.events, std::vector<std::string>{"failed 1 10 0"});

  // The endpoint is free: the next file goes out with the next id.
  QVERIFY(fixture.send("xy"));
  QCOMPARE((fixture.sink.at<FileOfferMsg>(3).transferId), FirstId + 1);
}

void FileSendFailureTests::silentPeer_isReportedAsStalled()
{
  SendFixture fixture;
  QVERIFY(fixture.send("abcde"));

  fixture.now += 30.0;
  // A late answer counts as activity of the peer and is dropped as too late.
  fixture.endpoint->onAccept({FirstId, AnswerAccept, DefaultCredit});

  QCOMPARE(fixture.sink.codes(), std::string("FTOF FTCL"));
  QCOMPARE((fixture.sink.at<FileCancelMsg>(1).reason), static_cast<uint8_t>(CancelReason::Stalled));
  QVERIFY(!fixture.endpoint->isActive());
  QCOMPARE(fixture.events, std::vector<std::string>{"failed 1 6 0"});
}

void FileSendFailureTests::abort_sendsNothingAndFreesTheEndpoint()
{
  SendFixture fixture;
  QVERIFY(fixture.send("abcde"));
  fixture.accept();

  fixture.endpoint->abort();

  QVERIFY(!fixture.endpoint->isActive());
  QVERIFY(!fixture.endpoint->isAwaitingResult());
  QCOMPARE(fixture.sink.codes(), std::string("FTOF FTCH FTEN"));
  QCOMPARE(fixture.events, std::vector<std::string>{"failed 1 7 0"});
}

void FileSendFailureTests::disabling_cancelsTheTransfer()
{
  SendFixture fixture;
  QVERIFY(fixture.send(Long, 1));
  fixture.accept(TwoChunks);

  fixture.endpoint->setEnabled(false);

  QVERIFY(!fixture.endpoint->isEnabled());
  QCOMPARE(fixture.sink.codes(), std::string("FTOF FTCH FTCH FTCL"));
  QCOMPARE((fixture.sink.at<FileCancelMsg>(3).reason), static_cast<uint8_t>(CancelReason::User));
  QVERIFY(!fixture.endpoint->isActive());
  QCOMPARE(fixture.events, std::vector<std::string>{"cancelled 1"});
}

QTEST_GUILESS_MAIN(FileSendFailureTests)
#include "FileSendFailureTests.moc"
