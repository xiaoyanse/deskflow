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

//! The first number the primary offers under, as a caller of sendFileAs gives it.
constexpr uint32_t CallerId = 0x8000'0000u;

} // namespace

class FileSendEndpointTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void initTestCase();
  void disabledRequest_failsAtOnceAndPutsNothingOnTheWire();
  void enabledSend_offersStreamsAndLandsUnderTheFinalNameOfThePeer();
  void ids_growWithEveryTransfer();
  void lastWireId_survivesTheEndOfATransfer();
  void dataGoesOutInPiecesInsideTheWindow();
  void tooLarge_failsBeforeTheOffer();
  void secondRequest_isRefusedBusyWhileOneRuns();
  void messagesOfAnotherId_areIgnored();
  void sizeTravelsAsBothWords();
  void sendAs_offersUnderTheIdOfTheCaller_andNoLaterOfferRepeatsIt();
  void sendAs_refused_tellsWhyAndReportsNothing();
  void sendAs_withALowerNumber_movesNoLaterOfferBack();

private:
  // One per test program: the code under test logs through it.
  [[maybe_unused]] Log m_log;
};

void FileSendEndpointTests::initTestCase()
{
}

void FileSendEndpointTests::disabledRequest_failsAtOnceAndPutsNothingOnTheWire()
{
  SendFixture fixture;
  fixture.endpoint->setEnabled(false);

  QVERIFY(!fixture.send("abcde"));

  QCOMPARE(fixture.sink.count(), static_cast<size_t>(0));
  QCOMPARE(fixture.engines, static_cast<size_t>(0));
  QVERIFY(!fixture.endpoint->isActive());
  QCOMPARE(fixture.events, std::vector<std::string>{"failed 0 1 0"});
}

void FileSendEndpointTests::enabledSend_offersStreamsAndLandsUnderTheFinalNameOfThePeer()
{
  SendFixture fixture;

  QVERIFY(fixture.send("abcde", 3, "C:\\dir\\notes.txt"));

  QCOMPARE(fixture.sink.codes(), std::string("FTOF"));
  const auto offer = fixture.sink.at<FileOfferMsg>(0);
  QCOMPARE(offer.transferId, FirstId);
  QCOMPARE(joinFileSize(offer.sizeHigh, offer.sizeLow), static_cast<uint64_t>(5));
  QCOMPARE(offer.fileName, std::string("notes.txt"));
  QVERIFY(fixture.endpoint->isActive());
  QCOMPARE(fixture.endpoint->transferId(), FirstId);
  QVERIFY(!fixture.endpoint->isAwaitingResult());
  QVERIFY(fixture.events.empty());

  fixture.accept();

  QCOMPARE(fixture.sink.codes(), std::string("FTOF FTCH FTCH FTEN"));
  const auto first = fixture.sink.at<FileChunkMsg>(1);
  QCOMPARE(first.transferId, FirstId);
  QCOMPARE(first.chunkIndex, 0u);
  QCOMPARE(first.data, std::string("abc"));
  const auto last = fixture.sink.at<FileChunkMsg>(2);
  QCOMPARE(last.chunkIndex, 1u);
  QCOMPARE(last.data, std::string("de"));
  const auto end = fixture.sink.at<FileDataEndMsg>(3);
  QCOMPARE(end.transferId, FirstId);
  QCOMPARE(end.chunkCount, 2u);
  QVERIFY(end.digest == digestBytesOf("abcde"));
  QVERIFY(fixture.endpoint->isAwaitingResult());
  QVERIFY(fixture.endpoint->isActive());

  // The acknowledgements come after the end of the data was sent; they still
  // count, so the owner sees the whole file acknowledged.
  fixture.endpoint->onAck({FirstId, 0});
  fixture.endpoint->onAck({FirstId, 1});
  QCOMPARE(fixture.endpoint->bytesAcked(), static_cast<uint64_t>(5));

  fixture.endpoint->onResult({FirstId, TransferResultOk, "notes (1).txt"});

  QCOMPARE(fixture.sink.codes(), std::string("FTOF FTCH FTCH FTEN"));
  QVERIFY(!fixture.endpoint->isActive());
  QCOMPARE(fixture.endpoint->transferId(), 0u);
  const std::vector<std::string> expected{"progress 1 3 5", "progress 1 5 5", "finished 1 notes (1).txt"};
  QCOMPARE(fixture.events, expected);
}

void FileSendEndpointTests::ids_growWithEveryTransfer()
{
  SendFixture fixture;
  QVERIFY(fixture.send("abcde"));
  fixture.accept();
  fixture.endpoint->onResult({FirstId, TransferResultOk, "a.txt"});

  QVERIFY(fixture.send("f"));

  QCOMPARE(fixture.sink.count(), static_cast<size_t>(4));
  QCOMPARE((fixture.sink.at<FileOfferMsg>(3).transferId), FirstId + 1);
}

void FileSendEndpointTests::lastWireId_survivesTheEndOfATransfer()
{
  SendFixture fixture;
  QCOMPARE(fixture.endpoint->lastWireId(), 0U);

  QVERIFY(fixture.send("abcde"));
  QCOMPARE(fixture.endpoint->lastWireId(), FirstId);

  // the id the offer used is still known after the transfer ended, so an
  // owner that numbers offers of its own never reuses it
  fixture.accept();
  fixture.endpoint->onResult({FirstId, TransferResultOk, "a.txt"});
  QVERIFY(!fixture.endpoint->isActive());
  QCOMPARE(fixture.endpoint->lastWireId(), FirstId);

  QVERIFY(fixture.send("f"));
  QCOMPARE(fixture.endpoint->lastWireId(), FirstId + 1);
}

void FileSendEndpointTests::dataGoesOutInPiecesInsideTheWindow()
{
  SendFixture fixture;
  QVERIFY(fixture.send(Long, 1, "long.bin"));
  fixture.events.clear();

  // Two chunks of credit: two bytes leave, the third is read ahead and waits.
  fixture.accept(TwoChunks);
  QCOMPARE(fixture.sink.codes(), std::string("FTOF FTCH FTCH"));

  // Lowering the credit to one retracts nothing: the two sent stay in flight.
  fixture.endpoint->onWindowUpdate({FirstId, 1});
  QCOMPARE(fixture.sink.codes(), std::string("FTOF FTCH FTCH"));

  // The first acknowledgement frees nothing: one chunk is still in flight.
  fixture.endpoint->onAck({FirstId, 0});
  QCOMPARE(fixture.sink.codes(), std::string("FTOF FTCH FTCH"));
  // The second one opens room for one more chunk.
  fixture.endpoint->onAck({FirstId, 1});
  QCOMPARE(fixture.sink.codes(), std::string("FTOF FTCH FTCH FTCH"));
  QCOMPARE(fixture.endpoint->bytesAcked(), static_cast<uint64_t>(2));

  // Raising the credit to four sends up to the new window.
  fixture.endpoint->onWindowUpdate({FirstId, 4});
  QCOMPARE(fixture.sink.count(), static_cast<size_t>(7));
  // An acknowledgement moves the window on by one chunk.
  fixture.endpoint->onAck({FirstId, 2});
  QCOMPARE(fixture.sink.count(), static_cast<size_t>(8));
  const std::vector<std::string> progress{"progress 1 1 40", "progress 1 2 40", "progress 1 3 40"};
  QCOMPARE(fixture.events, progress);

  // An acknowledgement out of order is passed on but frees nothing.
  fixture.endpoint->onAck({FirstId, 2});
  QCOMPARE(fixture.sink.count(), static_cast<size_t>(8));
  QCOMPARE(fixture.endpoint->bytesAcked(), static_cast<uint64_t>(3));

  // A wide credit lets the rest of the file and the end of the data out.
  fixture.endpoint->onWindowUpdate({FirstId, 100});
  QCOMPARE(fixture.sink.count(), static_cast<size_t>(42));
  QCOMPARE(fixture.sink.codes().substr(fixture.sink.codes().size() - 4), std::string("FTEN"));
  const auto end = fixture.sink.at<FileDataEndMsg>(41);
  QCOMPARE(end.chunkCount, 40u);
  QVERIFY(end.digest == digestBytesOf(Long));
  for (size_t i = 1; i <= 40; ++i) {
    QCOMPARE((fixture.sink.at<FileChunkMsg>(i).chunkIndex), static_cast<uint32_t>(i - 1));
  }

  fixture.endpoint->onResult({FirstId, TransferResultOk, "long.bin"});
  QCOMPARE(fixture.events.back(), std::string("finished 1 long.bin"));
}

void FileSendEndpointTests::tooLarge_failsBeforeTheOffer()
{
  SendFixture fixture;
  fixture.endpoint->setMaxSizeBytes(4);

  QVERIFY(!fixture.send("abcde"));

  QCOMPARE(fixture.sink.count(), static_cast<size_t>(0));
  QCOMPARE(fixture.engines, static_cast<size_t>(0));
  QCOMPARE(fixture.events, std::vector<std::string>{"failed 0 12 0"});
}

void FileSendEndpointTests::secondRequest_isRefusedBusyWhileOneRuns()
{
  SendFixture fixture;
  QVERIFY(fixture.send("abcde"));

  QVERIFY(!fixture.send("xy"));

  QCOMPARE(fixture.sink.codes(), std::string("FTOF"));
  QVERIFY(fixture.endpoint->isActive());
  QCOMPARE(fixture.endpoint->transferId(), FirstId);
  QCOMPARE(fixture.engines, static_cast<size_t>(1));
  QCOMPARE(fixture.events, std::vector<std::string>{"failed 0 2 0"});
}

void FileSendEndpointTests::messagesOfAnotherId_areIgnored()
{
  SendFixture fixture;
  QVERIFY(fixture.send("abcde"));

  const uint32_t other = FirstId + 1;
  fixture.endpoint->onAccept({other, AnswerAccept, DefaultCredit});
  fixture.endpoint->onAck({other, 0});
  fixture.endpoint->onWindowUpdate({other, 10});
  fixture.endpoint->onResult({other, TransferResultOk, "x.txt"});
  fixture.endpoint->onCancel({other, static_cast<uint8_t>(CancelReason::User)});

  QCOMPARE(fixture.sink.codes(), std::string("FTOF"));
  QVERIFY(fixture.endpoint->isActive());
  QCOMPARE(fixture.endpoint->transferId(), FirstId);
  QVERIFY(fixture.events.empty());
}

void FileSendEndpointTests::sizeTravelsAsBothWords()
{
  SendFixture fixture;
  fixture.endpoint->setMaxSizeBytes(UINT64_MAX);
  const uint64_t size = (static_cast<uint64_t>(1) << 32) + 5;

  QVERIFY(fixture.endpoint->sendFile("big.bin", size, sourceOf("")));

  const auto offer = fixture.sink.at<FileOfferMsg>(0);
  QCOMPARE(offer.sizeHigh, 1u);
  QCOMPARE(offer.sizeLow, 5u);
  QCOMPARE(joinFileSize(offer.sizeHigh, offer.sizeLow), size);
}

void FileSendEndpointTests::sendAs_offersUnderTheIdOfTheCaller_andNoLaterOfferRepeatsIt()
{
  SendFixture fixture;
  std::optional<FileFailure> refusal = FileFailure::Disk;

  QVERIFY(fixture.endpoint->sendFileAs(CallerId, "C:\\dir\\pasted.txt", 5, sourceOf("abcde"), refusal));

  QVERIFY(!refusal.has_value());
  QCOMPARE(fixture.sink.codes(), std::string("FTOF"));
  const auto offer = fixture.sink.at<FileOfferMsg>(0);
  QCOMPARE(offer.transferId, CallerId);
  QCOMPARE(joinFileSize(offer.sizeHigh, offer.sizeLow), static_cast<uint64_t>(5));
  QCOMPARE(offer.fileName, std::string("pasted.txt"));
  QCOMPARE(fixture.endpoint->transferId(), CallerId);
  QCOMPARE(fixture.endpoint->lastWireId(), CallerId);
  QCOMPARE(fixture.engines, static_cast<size_t>(1));
  QVERIFY(fixture.events.empty());

  // from here on it is a transfer like any other
  fixture.accept();
  QCOMPARE(fixture.sink.codes(), std::string("FTOF FTCH FTEN"));
  fixture.endpoint->onAck({CallerId, 0});
  fixture.endpoint->onResult({CallerId, TransferResultOk, "pasted (1).txt"});
  QVERIFY(!fixture.endpoint->isActive());
  const std::vector<std::string> expected{"progress 2147483648 5 5", "finished 2147483648 pasted (1).txt"};
  QCOMPARE(fixture.events, expected);

  // the number of the caller, and everything below the next of this end, is
  // never offered again by an ordinary request
  QVERIFY(fixture.send("f"));
  QCOMPARE(fixture.sink.at<FileOfferMsg>(3).transferId, CallerId + 1);
}

void FileSendEndpointTests::sendAs_withALowerNumber_movesNoLaterOfferBack()
{
  SendFixture fixture;
  std::optional<FileFailure> refusal;

  // a number of this end that was never used, but below one that went out
  QVERIFY(fixture.send("abcde"));
  fixture.accept();
  fixture.endpoint->onResult({FirstId, TransferResultOk, "a.txt"});
  QVERIFY(fixture.endpoint->sendFileAs(FirstId + 20, "pasted.txt", 1, sourceOf("a"), refusal));
  QCOMPARE(fixture.sink.at<FileOfferMsg>(3).transferId, FirstId + 20);
  fixture.accept();
  fixture.endpoint->onResult({FirstId + 20, TransferResultOk, "a.txt"});
  QVERIFY(!fixture.endpoint->isActive());

  QVERIFY(fixture.endpoint->sendFileAs(FirstId + 3, "pasted.txt", 1, sourceOf("a"), refusal));

  // the caller's number is used as given, but the next of this end stays above
  // the highest one that went out
  QCOMPARE(fixture.sink.at<FileOfferMsg>(6).transferId, FirstId + 3);
  QVERIFY(!fixture.endpoint->sendFileAs(FirstId + 21, "b.txt", 1, sourceOf("a"), refusal));
  QCOMPARE(*refusal, FileFailure::Busy);
  fixture.accept();
  fixture.endpoint->onResult({FirstId + 3, TransferResultOk, "pasted.txt"});
  QVERIFY(!fixture.endpoint->isActive());
  QVERIFY(fixture.send("f"));
  QCOMPARE(fixture.sink.at<FileOfferMsg>(9).transferId, FirstId + 21);
  QCOMPARE(fixture.endpoint->lastWireId(), FirstId + 21);
}

void FileSendEndpointTests::sendAs_refused_tellsWhyAndReportsNothing()
{
  SendFixture fixture;
  fixture.endpoint->setMaxSizeBytes(4);
  std::optional<FileFailure> refusal;

  // the caller answers a refusal of a paste request itself: the endpoint
  // raises no report, so nothing fails twice on this computer
  QVERIFY(!fixture.endpoint->sendFileAs(CallerId, "a.txt", 5, sourceOf("abcde"), refusal));
  QVERIFY(refusal.has_value());
  QCOMPARE(*refusal, FileFailure::TooLarge);

  // zero is no number on the wire
  QVERIFY(!fixture.endpoint->sendFileAs(0, "a.txt", 1, sourceOf("a"), refusal));
  QCOMPARE(*refusal, FileFailure::Busy);

  fixture.endpoint->setEnabled(false);
  QVERIFY(!fixture.endpoint->sendFileAs(CallerId, "a.txt", 1, sourceOf("a"), refusal));
  QCOMPARE(*refusal, FileFailure::Disabled);
  fixture.endpoint->setEnabled(true);
  fixture.endpoint->setMaxSizeBytes(100);

  QVERIFY(fixture.send("abcde"));
  QVERIFY(!fixture.endpoint->sendFileAs(CallerId + 9, "a.txt", 1, sourceOf("a"), refusal));
  QCOMPARE(*refusal, FileFailure::Busy);

  QCOMPARE(fixture.sink.codes(), std::string("FTOF"));
  QCOMPARE(fixture.engines, static_cast<size_t>(1));
  QCOMPARE(fixture.endpoint->transferId(), FirstId);
  QVERIFY(fixture.events.empty());
}

QTEST_GUILESS_MAIN(FileSendEndpointTests)
#include "FileSendEndpointTests.moc"
