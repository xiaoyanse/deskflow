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

class FileReceiveEndpointTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void initTestCase();
  void disabledOffer_isDeniedAndNoFileIsTouched();
  void enabledOffer_isAcceptedAndLandsUnderItsFinalName();
  void messagesOfAnotherId_areIgnored();
  void messagesAfterTheEnd_areIgnored();
  void offerWhileReceiving_isRefusedBusy();
  void tooLarge_isRefusedWithoutAFile();
  void answeredId_isNotAnsweredAgain();
  void tempFileThatCannotBeReserved_isNoSpace();
  void credits_followThePeerAndTheDisk();
  void progress_reportsTheBytesAcknowledged();

private:
  // One per test program: the code under test logs through it.
  [[maybe_unused]] Log m_log;
};

void FileReceiveEndpointTests::initTestCase()
{
}

void FileReceiveEndpointTests::disabledOffer_isDeniedAndNoFileIsTouched()
{
  ReceiveFixture fixture(false);

  fixture.endpoint->onOffer(offerOf(Id, Body.size()));

  QCOMPARE(fixture.sink.codes(), std::string("FTAR"));
  const auto answer = fixture.sink.at<FileAcceptMsg>(0);
  QCOMPARE(answer.transferId, Id);
  QCOMPARE(answer.result, static_cast<uint8_t>(AnswerDenied));
  QCOMPARE(answer.credit, static_cast<uint16_t>(0));
  QCOMPARE(fixture.file.factories(), static_cast<size_t>(0));
  QCOMPARE(fixture.file.opens(), 0u);
  QVERIFY(!fixture.endpoint->isReceiving());
  QCOMPARE(fixture.events, std::vector<std::string>{"refused 7 2 notes.txt"});
}

void FileReceiveEndpointTests::enabledOffer_isAcceptedAndLandsUnderItsFinalName()
{
  ReceiveFixture fixture;

  fixture.endpoint->onOffer(offerOf(Id, Body.size()));
  QCOMPARE(fixture.sink.codes(), std::string("FTAR"));
  QCOMPARE((fixture.sink.at<FileAcceptMsg>(0).result), static_cast<uint8_t>(AnswerAccept));
  QCOMPARE((fixture.sink.at<FileAcceptMsg>(0).credit), static_cast<uint16_t>(DefaultCredit));
  QVERIFY(fixture.endpoint->isReceiving());
  QCOMPARE(fixture.endpoint->transferId(), Id);
  QCOMPARE(fixture.endpoint->totalBytes(), static_cast<uint64_t>(Body.size()));

  fixture.endpoint->onChunk({Id, 0, "abc"});
  fixture.endpoint->onChunk({Id, 1, "de"});
  QCOMPARE(fixture.sink.codes(), std::string("FTAR FTAK FTAK"));
  QCOMPARE((fixture.sink.at<FileAckMsg>(1).chunkIndex), 0u);
  QCOMPARE((fixture.sink.at<FileAckMsg>(2).chunkIndex), 1u);
  QCOMPARE(fixture.endpoint->receivedBytes(), static_cast<uint64_t>(Body.size()));

  fixture.endpoint->onDataEnd(endOf(Id, 2, Body));
  QCOMPARE(fixture.sink.codes(), std::string("FTAR FTAK FTAK FTDN"));
  const auto result = fixture.sink.at<FileResultMsg>(3);
  QCOMPARE(result.transferId, Id);
  QCOMPARE(result.status, static_cast<uint8_t>(TransferResultOk));
  QCOMPARE(result.fileName, std::string("notes.txt"));
  QCOMPARE(fixture.file.body(), Body);
  QCOMPARE(fixture.file.landed(), QString("notes.txt"));
  QCOMPARE(fixture.file.renames(), 1u);
  QCOMPARE(fixture.file.discards(), 0u);
  QVERIFY(!fixture.endpoint->isReceiving());
  QCOMPARE(fixture.events.back(), std::string("finished 7 notes.txt"));
}

void FileReceiveEndpointTests::messagesOfAnotherId_areIgnored()
{
  ReceiveFixture fixture;
  fixture.endpoint->onOffer(offerOf(Id, Body.size()));
  fixture.events.clear();

  const uint32_t other = Id + 1;
  fixture.endpoint->onChunk({other, 0, Body});
  fixture.endpoint->onDataEnd(endOf(other, 1, Body));
  fixture.endpoint->onCancel({other, static_cast<uint8_t>(CancelReason::User)});
  fixture.endpoint->onWindowUpdate({other, 1});

  QCOMPARE(fixture.sink.codes(), std::string("FTAR"));
  QVERIFY(fixture.endpoint->isReceiving());
  QCOMPARE(fixture.endpoint->receivedBytes(), static_cast<uint64_t>(0));
  QCOMPARE(fixture.file.discards(), 0u);
  QVERIFY(fixture.events.empty());
}

void FileReceiveEndpointTests::messagesAfterTheEnd_areIgnored()
{
  ReceiveFixture fixture;
  fixture.endpoint->onOffer(offerOf(Id, Body.size()));
  fixture.endpoint->onChunk({Id, 0, Body});
  fixture.endpoint->onDataEnd(endOf(Id, 1, Body));
  const auto before = fixture.events;
  QCOMPARE(before.back(), std::string("finished 7 notes.txt"));

  fixture.endpoint->onChunk({Id, 0, Body});
  fixture.endpoint->onDataEnd(endOf(Id, 1, Body));
  fixture.endpoint->onCancel({Id, static_cast<uint8_t>(CancelReason::User)});

  QCOMPARE(fixture.sink.codes(), std::string("FTAR FTAK FTDN"));
  QCOMPARE(fixture.events, before);
  QCOMPARE(fixture.file.renames(), 1u);
  QCOMPARE(fixture.file.body(), Body);
}

void FileReceiveEndpointTests::offerWhileReceiving_isRefusedBusy()
{
  ReceiveFixture fixture;
  fixture.endpoint->onOffer(offerOf(Id, Body.size()));
  fixture.events.clear();

  fixture.endpoint->onOffer(offerOf(Id + 1, 3));

  QCOMPARE(fixture.sink.codes(), std::string("FTAR FTAR"));
  const auto answer = fixture.sink.at<FileAcceptMsg>(1);
  QCOMPARE(answer.transferId, Id + 1);
  QCOMPARE(answer.result, static_cast<uint8_t>(AnswerBusy));
  QCOMPARE(answer.credit, static_cast<uint16_t>(0));
  QVERIFY(fixture.endpoint->isReceiving());
  QCOMPARE(fixture.endpoint->transferId(), Id);
  QCOMPARE(fixture.events, std::vector<std::string>{"refused 8 1 notes.txt"});

  // The refused offer is not taken up later: its id stays answered.
  fixture.endpoint->onChunk({Id, 0, Body});
  fixture.endpoint->onDataEnd(endOf(Id, 1, Body));
  fixture.endpoint->onOffer(offerOf(Id + 1, 3));
  QCOMPARE(fixture.sink.codes(), std::string("FTAR FTAR FTAK FTDN"));
  QCOMPARE(fixture.events.back(), std::string("finished 7 notes.txt"));
}

void FileReceiveEndpointTests::tooLarge_isRefusedWithoutAFile()
{
  ReceiveFixture fixture;
  fixture.endpoint->setMaxSizeBytes(Body.size());
  fixture.endpoint->onOffer(offerOf(Id, Body.size()));
  QCOMPARE((fixture.sink.at<FileAcceptMsg>(0).result), static_cast<uint8_t>(AnswerAccept));
  fixture.endpoint->cancel();
  fixture.events.clear();

  fixture.endpoint->onOffer(offerOf(Id + 1, Body.size() + 1));

  QCOMPARE(fixture.sink.codes(), std::string("FTAR FTCL FTAR"));
  const auto answer = fixture.sink.at<FileAcceptMsg>(2);
  QCOMPARE(answer.transferId, Id + 1);
  QCOMPARE(answer.result, static_cast<uint8_t>(AnswerTooLarge));
  QCOMPARE(fixture.file.factories(), static_cast<size_t>(1));
  QCOMPARE(fixture.events, std::vector<std::string>{"refused 8 3 notes.txt"});
}

void FileReceiveEndpointTests::answeredId_isNotAnsweredAgain()
{
  ReceiveFixture fixture(false);
  fixture.endpoint->onOffer(offerOf(Id, Body.size()));
  QCOMPARE(fixture.sink.count(), static_cast<size_t>(1));
  fixture.endpoint->setEnabled(true);
  fixture.events.clear();

  fixture.endpoint->onOffer(offerOf(Id, Body.size()));

  QCOMPARE(fixture.sink.count(), static_cast<size_t>(1));
  QVERIFY(!fixture.endpoint->isReceiving());
  QCOMPARE(fixture.file.factories(), static_cast<size_t>(0));
  QVERIFY(fixture.events.empty());
}

void FileReceiveEndpointTests::tempFileThatCannotBeReserved_isNoSpace()
{
  ReceiveFixture fixture;
  fixture.file.failOpen(true);

  fixture.endpoint->onOffer(offerOf(Id, Body.size()));

  QCOMPARE(fixture.sink.codes(), std::string("FTAR"));
  const auto answer = fixture.sink.at<FileAcceptMsg>(0);
  QCOMPARE(answer.transferId, Id);
  QCOMPARE(answer.result, static_cast<uint8_t>(AnswerNoSpace));
  QVERIFY(!fixture.endpoint->isReceiving());
  QCOMPARE(fixture.events, std::vector<std::string>{"refused 7 4 notes.txt"});
}

void FileReceiveEndpointTests::credits_followThePeerAndTheDisk()
{
  ReceiveFixture fixture;
  fixture.endpoint->onOffer(offerOf(Id, 5, "wide.bin"));
  // The peer shuts the window and opens it one chunk wide: with the first
  // chunk acknowledged the second is inside that window, but a jump past the
  // arrived chunks gets no acknowledgement.
  fixture.endpoint->onWindowUpdate({Id, 0});
  fixture.endpoint->onWindowUpdate({Id, 1});
  fixture.endpoint->onChunk({Id, 0, "ab"});
  fixture.endpoint->onChunk({Id, 1, "cd"});
  QCOMPARE(fixture.sink.codes(), std::string("FTAR FTAK FTAK"));
  QCOMPARE(fixture.endpoint->receivedBytes(), static_cast<uint64_t>(4));
  fixture.endpoint->onChunk({Id, 3, "!"});
  QCOMPARE(fixture.sink.codes(), std::string("FTAR FTAK FTAK"));

  // Raising the credit again reopens the window from what has arrived; a
  // chunk that repeats what already arrived stays unanswered.
  fixture.endpoint->onWindowUpdate({Id, DefaultCredit});
  fixture.endpoint->onChunk({Id, 1, "cd"});
  QCOMPARE(fixture.sink.codes(), std::string("FTAR FTAK FTAK"));

  // This computer shuts the window: the peer is told, the update is repeated
  // on the tick, and the clock runs past the chunk idle time without failing
  // the transfer.
  fixture.endpoint->setCredit(0);
  QCOMPARE(fixture.sink.codes(), std::string("FTAR FTAK FTAK FTAU"));
  const auto shut = fixture.sink.at<WindowUpdateMsg>(3);
  QCOMPARE(shut.credit, static_cast<uint16_t>(0));
  fixture.now += 60.0;
  fixture.endpoint->tick();
  QVERIFY(fixture.endpoint->isReceiving());
  QCOMPARE(fixture.sink.codes(), std::string("FTAR FTAK FTAK FTAU FTAU"));

  fixture.endpoint->setCredit(DefaultCredit);
  QCOMPARE(fixture.sink.codes(), std::string("FTAR FTAK FTAK FTAU FTAU FTAU"));
  const auto reopened = fixture.sink.at<WindowUpdateMsg>(5);
  QCOMPARE(reopened.credit, static_cast<uint16_t>(DefaultCredit));
  fixture.endpoint->onChunk({Id, 2, "e"});
  fixture.endpoint->onDataEnd(endOf(Id, 3, "abcde"));
  QCOMPARE(fixture.sink.codes(), std::string("FTAR FTAK FTAK FTAU FTAU FTAU FTAK FTDN"));
  QCOMPARE(fixture.events.back(), std::string("finished 7 wide.bin"));
}

void FileReceiveEndpointTests::progress_reportsTheBytesAcknowledged()
{
  ReceiveFixture fixture;
  fixture.endpoint->onOffer(offerOf(Id, Body.size()));
  fixture.events.clear();

  fixture.endpoint->onChunk({Id, 0, "abc"});
  fixture.endpoint->onChunk({Id, 1, "de"});

  const std::vector<std::string> expected{"progress 7 3 5", "progress 7 5 5"};
  QCOMPARE(fixture.events, expected);
}

QTEST_GUILESS_MAIN(FileReceiveEndpointTests)
#include "FileReceiveEndpointTests.moc"
