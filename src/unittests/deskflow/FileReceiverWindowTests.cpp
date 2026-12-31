/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/filetransfer/FileReceiver.h"

#include "FileReceiverTestFakes.h"

#include "base/Log.h"

#include <QTest>

#include <cstdint>
#include <string>

using deskflow::filetransfer::FileReceiver;
using deskflow::filetransfer::FileResultMsg;
using deskflow::filetransfer::kMsgFFileAck;
using deskflow::filetransfer::kMsgFWindowUpdate;
using deskflow::filetransfer::ReceiverState;
using deskflow::filetransfer::TransferResultDisk;
using deskflow::filetransfer::TransferResultStalled;
using deskflow::filetransfer::WindowUpdateMsg;

#ifdef FT_HARNESS
#define FT_TEST_LIST(F)                                                                                                \
  F(window_outOfOrderOrBeyond_discardedSilently)                                                                       \
  F(window_lowerToZero_keepsInFlightChunksWritable)                                                                    \
  F(window_raiseBack_resumesTheStream)                                                                                 \
  F(window_zeroSuspendsIdle_untilRaised)                                                                               \
  F(window_zeroHeartbeatsEveryTenSeconds)                                                                              \
  F(window_updatesForUnknownOrLateIds_discarded)                                                                       \
  F(window_setCredit_sameValue_sendsNothing)                                                                           \
  F(zeroCreditFiveMinutes_failsAsDiskStuck)                                                                            \
  F(zeroCreditAcrossLowerings_accumulates)                                                                             \
  F(chunkIdleThirtySeconds_failsAsStalled)                                                                             \
  F(tick_withoutTransfer_doesNothing)
#endif

class FileReceiverWindowTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:

  // Test are run in order top to bottom
  void window_outOfOrderOrBeyond_discardedSilently();
  void window_lowerToZero_keepsInFlightChunksWritable();
  void window_raiseBack_resumesTheStream();
  void window_zeroSuspendsIdle_untilRaised();
  void window_zeroHeartbeatsEveryTenSeconds();
  void window_updatesForUnknownOrLateIds_discarded();
  void window_setCredit_sameValue_sendsNothing();
  void zeroCreditFiveMinutes_failsAsDiskStuck();
  void zeroCreditAcrossLowerings_accumulates();
  void chunkIdleThirtySeconds_failsAsStalled();
  void tick_withoutTransfer_doesNothing();

private:
  // ProtocolUtil logs on every read and write and needs the log to exist.
  [[maybe_unused]] Log m_log;
};

void FileReceiverWindowTests::window_outOfOrderOrBeyond_discardedSilently()
{
  FakeSink storage;
  Capture capture;
  FileReceiver receiver(sinkOf(storage), [&capture](const std::string &bytes) { capture.record(bytes); });
  receiver.onOffer(offerOf(TransferId, 100000), 0.0);

  // A chunk out of order is dropped without an answer.
  receiver.onChunk(chunkOf(TransferId, 1, "aa"), 1.0);
  QCOMPARE(capture.count(), size_t(1));
  QCOMPARE(receiver.receivedChunks(), uint32_t(0));
  QCOMPARE(storage.writes(), uint32_t(0));

  // A chunk beyond the window in force is dropped without an answer.
  receiver.onChunk(chunkOf(TransferId, 16, "bb"), 2.0);
  QCOMPARE(capture.count(), size_t(1));
  QCOMPARE(receiver.receivedChunks(), uint32_t(0));
  QCOMPARE(storage.writes(), uint32_t(0));

  // The stream itself still moves on from the first chunk.
  receiver.onChunk(chunkOf(TransferId, 0, "cc"), 3.0);
  QCOMPARE(capture.count(), size_t(2));
  QCOMPARE(capture.codeAt(1), codeOf(kMsgFFileAck));
  QCOMPARE(receiver.receivedChunks(), uint32_t(1));
  QCOMPARE(storage.writes(), uint32_t(1));
}

void FileReceiverWindowTests::window_lowerToZero_keepsInFlightChunksWritable()
{
  FakeSink storage;
  Capture capture;
  FileReceiver receiver(sinkOf(storage), [&capture](const std::string &bytes) { capture.record(bytes); });
  receiver.onOffer(offerOf(TransferId, 100000), 0.0);
  receiver.onChunk(chunkOf(TransferId, 0, "aa"), 1.0);
  receiver.onChunk(chunkOf(TransferId, 1, "bb"), 1.5);

  receiver.setCredit(0, 2.0);

  QCOMPARE(receiver.credit(), uint16_t(0));
  QCOMPARE(capture.codeAt(3), codeOf(kMsgFWindowUpdate));
  QCOMPARE(capture.messageAt<WindowUpdateMsg>(3).transferId, TransferId);
  QCOMPARE(capture.messageAt<WindowUpdateMsg>(3).credit, uint16_t(0));

  // The chunks sent while the old credit was in force are still written.
  for (uint32_t index = 2; index < 16; ++index) {
    receiver.onChunk(chunkOf(TransferId, index, "x"), 3.0);
  }
  QCOMPARE(receiver.receivedChunks(), uint32_t(16));
  QCOMPARE(storage.writes(), uint32_t(16));
  QCOMPARE(capture.countOf(codeOf(kMsgFFileAck)), size_t(16));

  // The window had slid to two received plus sixteen before the lowering, so
  // the chunk at that edge is still writable.
  receiver.onChunk(chunkOf(TransferId, 16, "y"), 4.0);
  QCOMPARE(receiver.receivedChunks(), uint32_t(17));
  QCOMPARE(storage.writes(), uint32_t(17));
  QCOMPARE(capture.countOf(codeOf(kMsgFFileAck)), size_t(17));

  // A chunk beyond the window that was in force is discarded silently.
  receiver.onChunk(chunkOf(TransferId, 18, "z"), 5.0);
  QCOMPARE(receiver.receivedChunks(), uint32_t(17));
  QCOMPARE(storage.writes(), uint32_t(17));
  QCOMPARE(capture.count(), size_t(19));
}

void FileReceiverWindowTests::window_raiseBack_resumesTheStream()
{
  FakeSink storage;
  Capture capture;
  FileReceiver receiver(sinkOf(storage), [&capture](const std::string &bytes) { capture.record(bytes); });
  receiver.onOffer(offerOf(TransferId, 100000), 0.0);
  receiver.onChunk(chunkOf(TransferId, 0, "aa"), 1.0);
  receiver.setCredit(0, 2.0);
  receiver.setCredit(16, 10.0);

  QCOMPARE(capture.codeAt(3), codeOf(kMsgFWindowUpdate));
  QCOMPARE(capture.messageAt<WindowUpdateMsg>(3).credit, uint16_t(16));
  QCOMPARE(receiver.credit(), uint16_t(16));

  // The window counts from what has arrived, so the stream resumes at once.
  for (uint32_t index = 1; index < 6; ++index) {
    receiver.onChunk(chunkOf(TransferId, index, "x"), 11.0);
  }
  QCOMPARE(receiver.receivedChunks(), uint32_t(6));
  QCOMPARE(storage.writes(), uint32_t(6));
}

void FileReceiverWindowTests::window_zeroSuspendsIdle_untilRaised()
{
  FakeSink storage;
  Capture capture;
  FileReceiver receiver(sinkOf(storage), [&capture](const std::string &bytes) { capture.record(bytes); });
  receiver.onOffer(offerOf(TransferId, 100000), 0.0);
  receiver.setCredit(0, 0.0);

  // The idle timer does not run while the receiver holds the credit.
  receiver.tick(35.0);
  QCOMPARE(stateOf(receiver), static_cast<int>(ReceiverState::Receiving));

  receiver.setCredit(16, 40.0);
  receiver.tick(69.9);
  QCOMPARE(stateOf(receiver), static_cast<int>(ReceiverState::Receiving));
  receiver.tick(70.0);
  QCOMPARE(stateOf(receiver), static_cast<int>(ReceiverState::Failed));
  QCOMPARE(storage.discards(), uint32_t(1));
  QCOMPARE(capture.messageAt<FileResultMsg>(4).status, TransferResultStalled);
}

void FileReceiverWindowTests::window_zeroHeartbeatsEveryTenSeconds()
{
  FakeSink storage;
  Capture capture;
  FileReceiver receiver(sinkOf(storage), [&capture](const std::string &bytes) { capture.record(bytes); });
  receiver.onOffer(offerOf(TransferId, 100000), 0.0);
  receiver.setCredit(0, 10.0);
  QCOMPARE(capture.countOf(codeOf(kMsgFWindowUpdate)), size_t(1));

  receiver.tick(19.9);
  QCOMPARE(capture.countOf(codeOf(kMsgFWindowUpdate)), size_t(1));
  receiver.tick(20.0);
  QCOMPARE(capture.countOf(codeOf(kMsgFWindowUpdate)), size_t(2));
  receiver.tick(29.9);
  QCOMPARE(capture.countOf(codeOf(kMsgFWindowUpdate)), size_t(2));
  receiver.tick(30.0);
  QCOMPARE(capture.countOf(codeOf(kMsgFWindowUpdate)), size_t(3));
  QCOMPARE(stateOf(receiver), static_cast<int>(ReceiverState::Receiving));
}

void FileReceiverWindowTests::window_updatesForUnknownOrLateIds_discarded()
{
  FakeSink storage;
  Capture capture;
  FileReceiver receiver(sinkOf(storage), [&capture](const std::string &bytes) { capture.record(bytes); });
  receiver.onOffer(offerOf(TransferId, 10), 0.0);

  receiver.onWindowUpdate({TransferId + 5, 0}, 1.0);
  QCOMPARE(capture.count(), size_t(1));
  QCOMPARE(receiver.credit(), uint16_t(16));

  const std::string body = "abcdefghij";
  receiver.onChunk(chunkOf(TransferId, 0, body), 2.0);
  receiver.onDataEnd(endOf(TransferId, 1, body));
  QCOMPARE(stateOf(receiver), static_cast<int>(ReceiverState::Finished));

  // A window update for a finished transfer is discarded, not an error.
  receiver.onWindowUpdate({TransferId, 0}, 5.0);
  QCOMPARE(capture.count(), size_t(3));
  QCOMPARE(stateOf(receiver), static_cast<int>(ReceiverState::Finished));
}

void FileReceiverWindowTests::window_setCredit_sameValue_sendsNothing()
{
  FakeSink storage;
  Capture capture;
  FileReceiver receiver(sinkOf(storage), [&capture](const std::string &bytes) { capture.record(bytes); });
  receiver.onOffer(offerOf(TransferId, 10), 0.0);

  receiver.setCredit(16, 1.0);
  QCOMPARE(capture.count(), size_t(1));
  receiver.setCredit(0, 2.0);
  QCOMPARE(capture.count(), size_t(2));
  receiver.setCredit(0, 3.0);
  QCOMPARE(capture.count(), size_t(2));
  QCOMPARE(receiver.credit(), uint16_t(0));
}

void FileReceiverWindowTests::zeroCreditFiveMinutes_failsAsDiskStuck()
{
  FakeSink storage;
  Capture capture;
  FileReceiver receiver(sinkOf(storage), [&capture](const std::string &bytes) { capture.record(bytes); });
  receiver.onOffer(offerOf(TransferId, 10), 0.0);
  receiver.setCredit(0, 0.0);

  receiver.tick(100.0);
  QCOMPARE(stateOf(receiver), static_cast<int>(ReceiverState::Receiving));
  receiver.tick(200.0);
  QCOMPARE(stateOf(receiver), static_cast<int>(ReceiverState::Receiving));
  receiver.tick(299.9);
  QCOMPARE(stateOf(receiver), static_cast<int>(ReceiverState::Receiving));

  receiver.tick(300.0);
  QCOMPARE(stateOf(receiver), static_cast<int>(ReceiverState::Failed));
  QCOMPARE(storage.discards(), uint32_t(1));
  QCOMPARE(storage.renames(), uint32_t(0));
  // The disk-stuck failure replaces the heartbeat of that tick.
  QCOMPARE(capture.countOf(codeOf(kMsgFWindowUpdate)), size_t(4));
  QCOMPARE(capture.messageAt<FileResultMsg>(5).status, TransferResultDisk);
  QCOMPARE(capture.messageAt<FileResultMsg>(5).fileName, std::string());
}

void FileReceiverWindowTests::zeroCreditAcrossLowerings_accumulates()
{
  FakeSink storage;
  Capture capture;
  FileReceiver receiver(sinkOf(storage), [&capture](const std::string &bytes) { capture.record(bytes); });
  receiver.onOffer(offerOf(TransferId, 10), 0.0);

  receiver.setCredit(0, 0.0);
  receiver.tick(200.0);
  QCOMPARE(stateOf(receiver), static_cast<int>(ReceiverState::Receiving));

  // One second with the credit raised adds nothing to the total.
  receiver.setCredit(16, 201.0);
  receiver.setCredit(0, 202.0);
  receiver.tick(300.0);
  QCOMPARE(stateOf(receiver), static_cast<int>(ReceiverState::Receiving));

  receiver.tick(301.0);
  QCOMPARE(stateOf(receiver), static_cast<int>(ReceiverState::Failed));
  QCOMPARE(capture.messageAt<FileResultMsg>(capture.count() - 1).status, TransferResultDisk);
}

void FileReceiverWindowTests::chunkIdleThirtySeconds_failsAsStalled()
{
  FakeSink storage;
  Capture capture;
  FileReceiver receiver(sinkOf(storage), [&capture](const std::string &bytes) { capture.record(bytes); });
  receiver.onOffer(offerOf(TransferId, 10), 0.0);
  receiver.onChunk(chunkOf(TransferId, 0, "a"), 5.0);

  receiver.tick(34.0);
  QCOMPARE(stateOf(receiver), static_cast<int>(ReceiverState::Receiving));

  receiver.tick(35.0);
  QCOMPARE(stateOf(receiver), static_cast<int>(ReceiverState::Failed));
  QCOMPARE(storage.discards(), uint32_t(1));
  QCOMPARE(storage.renames(), uint32_t(0));
  QCOMPARE(capture.messageAt<FileResultMsg>(2).status, TransferResultStalled);
  QCOMPARE(capture.messageAt<FileResultMsg>(2).fileName, std::string());
}

void FileReceiverWindowTests::tick_withoutTransfer_doesNothing()
{
  FakeSink storage;
  Capture capture;
  FileReceiver receiver(sinkOf(storage), [&capture](const std::string &bytes) { capture.record(bytes); });

  receiver.tick(1000.0);
  QCOMPARE(capture.count(), size_t(0));
  QCOMPARE(stateOf(receiver), static_cast<int>(ReceiverState::Idle));

  receiver.onOffer(offerOf(TransferId, 0), 1000.0);
  receiver.onDataEnd(endOf(TransferId, 0, ""));
  QCOMPARE(stateOf(receiver), static_cast<int>(ReceiverState::Finished));
  receiver.tick(2000.0);
  QCOMPARE(capture.count(), size_t(2));
  QCOMPARE(stateOf(receiver), static_cast<int>(ReceiverState::Finished));
}

QTEST_MAIN(FileReceiverWindowTests)

#ifndef FT_HARNESS
#include "FileReceiverWindowTests.moc"
#endif
