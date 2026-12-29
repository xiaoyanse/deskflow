/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "FileReceiveEndpointFixture.h"
#include "base/Log.h"

#include <QTest>

#include <cstdint>
#include <string>
#include <vector>

using namespace deskflow::filetransfer;
using namespace deskflow::test;

namespace {

constexpr uint32_t Id = 7;
const std::string Body = "abcde";

} // namespace

class FileReceiveFailureTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void initTestCase();
  void badDigest_failsAndLeavesNoTempFile();
  void shortData_failsWithTheDigestStatus();
  void wrongChunkCount_failsWithTheDigestStatus();
  void overrun_isCancelledWithoutAResult();
  void cancel_dropsTheTempFileAndTellsThePeer();
  void peerCancel_reportsPeerCancelled();
  void stall_failsAfterThirtySecondsWithoutChunks();
  void abort_dropsTheTempFileAndSendsNothing();
  void disabling_cancelsTheTransfer();

private:
  // One per test program: the code under test logs through it.
  [[maybe_unused]] Log m_log;
};

void FileReceiveFailureTests::initTestCase()
{
}

void FileReceiveFailureTests::badDigest_failsAndLeavesNoTempFile()
{
  ReceiveFixture fixture;
  fixture.endpoint->onOffer(offerOf(Id, Body.size()));
  fixture.endpoint->onChunk({Id, 0, Body});
  fixture.events.clear();

  fixture.endpoint->onDataEnd(endOf(Id, 1, "other bytes"));

  QCOMPARE(fixture.sink.codes(), std::string("FTAR FTAK FTDN"));
  QCOMPARE((fixture.sink.at<FileResultMsg>(2).status), static_cast<uint8_t>(TransferResultDigest));
  QCOMPARE((fixture.sink.at<FileResultMsg>(2).fileName), std::string());
  QCOMPARE(fixture.file.discards(), 1u);
  QCOMPARE(fixture.file.renames(), 0u);
  QVERIFY(!fixture.endpoint->isReceiving());
  QCOMPARE(fixture.events, std::vector<std::string>{"failed 7 8 1"});
}

void FileReceiveFailureTests::shortData_failsWithTheDigestStatus()
{
  ReceiveFixture fixture;
  fixture.endpoint->onOffer(offerOf(Id, 5));

  fixture.endpoint->onChunk({Id, 0, "abc"});
  fixture.endpoint->onDataEnd(endOf(Id, 1, "abc"));

  QCOMPARE(fixture.sink.codes(), std::string("FTAR FTAK FTDN"));
  QCOMPARE((fixture.sink.at<FileResultMsg>(2).status), static_cast<uint8_t>(TransferResultDigest));
  QCOMPARE(fixture.events.back(), std::string("failed 7 8 1"));
}

void FileReceiveFailureTests::wrongChunkCount_failsWithTheDigestStatus()
{
  ReceiveFixture fixture;
  fixture.endpoint->onOffer(offerOf(Id, Body.size()));
  fixture.endpoint->onChunk({Id, 0, Body});

  fixture.endpoint->onDataEnd(endOf(Id, 3, Body));

  QCOMPARE(fixture.sink.codes(), std::string("FTAR FTAK FTDN"));
  QCOMPARE((fixture.sink.at<FileResultMsg>(2).status), static_cast<uint8_t>(TransferResultDigest));
  QCOMPARE(fixture.file.renames(), 0u);
  QCOMPARE(fixture.events.back(), std::string("failed 7 8 1"));
}

void FileReceiveFailureTests::overrun_isCancelledWithoutAResult()
{
  ReceiveFixture fixture;
  fixture.endpoint->onOffer(offerOf(Id, 5));
  fixture.endpoint->onChunk({Id, 0, Body});

  fixture.endpoint->onChunk({Id, 1, "x"});

  QCOMPARE(fixture.sink.codes(), std::string("FTAR FTAK FTCL"));
  const auto cancel = fixture.sink.at<FileCancelMsg>(2);
  QCOMPARE(cancel.transferId, Id);
  QCOMPARE(cancel.reason, static_cast<uint8_t>(CancelReason::Error));
  QCOMPARE(fixture.file.discards(), 1u);
  QVERIFY(!fixture.endpoint->isReceiving());
  QCOMPARE(fixture.events.back(), std::string("failed 7 11 1"));
}

void FileReceiveFailureTests::cancel_dropsTheTempFileAndTellsThePeer()
{
  ReceiveFixture fixture;
  fixture.endpoint->onOffer(offerOf(Id, Body.size()));
  fixture.endpoint->onChunk({Id, 0, Body});

  fixture.endpoint->cancel();

  QCOMPARE(fixture.sink.codes(), std::string("FTAR FTAK FTCL"));
  const auto cancel = fixture.sink.at<FileCancelMsg>(2);
  QCOMPARE(cancel.transferId, Id);
  QCOMPARE(cancel.reason, static_cast<uint8_t>(CancelReason::User));
  QCOMPARE(fixture.file.discards(), 1u);
  QCOMPARE(fixture.file.body(), std::string());
  QVERIFY(!fixture.endpoint->isReceiving());
  QCOMPARE(fixture.endpoint->transferId(), 0u);
  QCOMPARE(fixture.events.back(), std::string("cancelled 7"));

  // The cancel is over: a second one sends nothing.
  fixture.endpoint->cancel();
  QCOMPARE(fixture.sink.count(), static_cast<size_t>(3));
}

void FileReceiveFailureTests::peerCancel_reportsPeerCancelled()
{
  ReceiveFixture fixture;
  fixture.endpoint->onOffer(offerOf(Id, Body.size()));
  fixture.endpoint->onChunk({Id, 0, Body});
  fixture.events.clear();

  fixture.endpoint->onCancel({Id, static_cast<uint8_t>(CancelReason::User)});

  QCOMPARE(fixture.sink.codes(), std::string("FTAR FTAK FTDN"));
  const auto result = fixture.sink.at<FileResultMsg>(2);
  QCOMPARE(result.transferId, Id);
  QCOMPARE(result.status, static_cast<uint8_t>(TransferResultCancelled));
  QCOMPARE(fixture.file.discards(), 1u);
  QCOMPARE(fixture.file.renames(), 0u);
  QVERIFY(!fixture.endpoint->isReceiving());
  QCOMPARE(fixture.events, std::vector<std::string>{"failed 7 5 0"});
}

void FileReceiveFailureTests::stall_failsAfterThirtySecondsWithoutChunks()
{
  ReceiveFixture fixture;
  fixture.endpoint->onOffer(offerOf(Id, Body.size()));
  fixture.events.clear();

  fixture.now += 29.0;
  fixture.endpoint->tick();
  QVERIFY(fixture.endpoint->isReceiving());
  QVERIFY(fixture.events.empty());

  fixture.now += 1.0;
  fixture.endpoint->tick();

  QCOMPARE(fixture.sink.codes(), std::string("FTAR FTDN"));
  QCOMPARE((fixture.sink.at<FileResultMsg>(1).status), static_cast<uint8_t>(TransferResultStalled));
  QCOMPARE(fixture.file.discards(), 1u);
  QCOMPARE(fixture.events, std::vector<std::string>{"failed 7 6 0"});
}

void FileReceiveFailureTests::abort_dropsTheTempFileAndSendsNothing()
{
  ReceiveFixture fixture;
  fixture.endpoint->onOffer(offerOf(Id, Body.size()));
  fixture.endpoint->onChunk({Id, 0, Body});
  fixture.events.clear();

  fixture.endpoint->abort();

  QCOMPARE(fixture.sink.codes(), std::string("FTAR FTAK"));
  QCOMPARE(fixture.file.discards(), 1u);
  QVERIFY(!fixture.endpoint->isReceiving());
  QCOMPARE(fixture.events, std::vector<std::string>{"failed 7 7 0"});

  // A late chunk of the aborted transfer finds nothing to write to.
  fixture.endpoint->onChunk({Id, 1, "de"});
  QCOMPARE(fixture.sink.codes(), std::string("FTAR FTAK"));
}

void FileReceiveFailureTests::disabling_cancelsTheTransfer()
{
  ReceiveFixture fixture;
  fixture.endpoint->onOffer(offerOf(Id, Body.size()));

  fixture.endpoint->setEnabled(false);

  QVERIFY(!fixture.endpoint->isEnabled());
  QCOMPARE(fixture.sink.codes(), std::string("FTAR FTCL"));
  QCOMPARE((fixture.sink.at<FileCancelMsg>(1).reason), static_cast<uint8_t>(CancelReason::User));
  QCOMPARE(fixture.file.discards(), 1u);
  QCOMPARE(fixture.events.back(), std::string("cancelled 7"));

  // An offer that arrives now is denied.
  fixture.endpoint->onOffer(offerOf(Id + 1, 3));
  QCOMPARE((fixture.sink.at<FileAcceptMsg>(2).result), static_cast<uint8_t>(AnswerDenied));
}

QTEST_GUILESS_MAIN(FileReceiveFailureTests)
#include "FileReceiveFailureTests.moc"
