/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/filetransfer/FileTransferWorker.h"

#include "../shared/MemoryStream.h"

#include "arch/Arch.h"
#include "base/Log.h"

#include <QSignalSpy>
#include <QTest>
#include <QThread>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using deskflow::filetransfer::AcceptResultOk;
using deskflow::filetransfer::CancelReason;
using deskflow::filetransfer::decode;
using deskflow::filetransfer::FileAcceptMsg;
using deskflow::filetransfer::FileChunkMsg;
using deskflow::filetransfer::FileOfferMsg;
using deskflow::filetransfer::FileResultMsg;
using deskflow::filetransfer::FileTransferWorker;
using deskflow::filetransfer::kMsgFFileCancel;
using deskflow::filetransfer::kMsgFFileChunk;
using deskflow::filetransfer::kMsgFFileOffer;
using deskflow::filetransfer::NoResult;
using deskflow::filetransfer::SenderState;
using deskflow::filetransfer::splitFileSize;

#ifdef FT_HARNESS
#define FT_TEST_LIST(F)                                                                                                \
  F(messages_arriveOnTheOwnerThreadAndTheSourceIsReadOnTheWorker)                                                      \
  F(slowSource_isPumpedByTheWorkerWithoutACaller)                                                                      \
  F(declinedOffer_endsAsDeclinedOnce)                                                                                  \
  F(result_isReportedAfterTheEnd)                                                                                      \
  F(cancel_whileOffered_sendsTheCancelOnce)                                                                            \
  F(destructor_waitsForASlowRead)
#endif

namespace {

constexpr uint32_t TransferId = 7;
constexpr uint16_t Credit16 = 16;
constexpr int kTimeoutMs = 5000;
/// kDeclined is the FTAR result that refuses an offer.
constexpr uint8_t kDeclined = 1;

/**
 * @brief SlowSource is a file in memory that gives one byte per read. It is
 * read on the worker thread: every call is counted with its thread. While
 * closed it has nothing to give; while gated a read waits for the gate.
 */
class SlowSource
{
public:
  explicit SlowSource(std::string bytes) : m_bytes(std::move(bytes))
  {
  }

  deskflow::filetransfer::SourceResult read(uint32_t maxBytes)
  {
    std::unique_lock<std::mutex> lock(m_mutex);
    ++m_reads;
    m_threads.push_back(std::this_thread::get_id());
    if (m_gated) {
      m_gate.wait(lock, [this] { return !m_gated; });
    }

    deskflow::filetransfer::SourceResult part;
    if (!m_open || m_offset == m_bytes.size()) {
      return part;
    }

    const size_t take = std::min<size_t>({maxBytes, size_t(1), m_bytes.size() - m_offset});
    part.data = m_bytes.substr(m_offset, take);
    m_offset += take;
    part.endOfData = m_offset == m_bytes.size();
    return part;
  }

  /// @name Test controls
  //@{
  void open()
  {
    const std::lock_guard<std::mutex> lock(m_mutex);
    m_open = true;
  }

  void gate(bool gated)
  {
    const std::lock_guard<std::mutex> lock(m_mutex);
    m_gated = gated;
    if (!m_gated) {
      m_gate.notify_all();
    }
  }
  //@}

  /// @name Observations
  //@{
  uint32_t reads() const
  {
    const std::lock_guard<std::mutex> lock(m_mutex);
    return m_reads;
  }

  /// readOff tells whether every read ran on one thread other than caller.
  bool readOff(std::thread::id caller) const
  {
    const std::lock_guard<std::mutex> lock(m_mutex);
    return !m_threads.empty() && m_threads.front() != caller &&
           std::all_of(m_threads.begin(), m_threads.end(), [this](std::thread::id thread) {
             return thread == m_threads.front();
           });
  }
  //@}

private:
  std::condition_variable m_gate;
  mutable std::mutex m_mutex;
  std::string m_bytes;
  std::vector<std::thread::id> m_threads;
  size_t m_offset = 0;
  uint32_t m_reads = 0;
  bool m_open = false;
  bool m_gated = false;
};

deskflow::filetransfer::ReadCallback sourceOf(SlowSource &source)
{
  return [&source](uint32_t maxBytes) { return source.read(maxBytes); };
}

FileOfferMsg offerOf(uint32_t transferId, uint64_t size)
{
  FileOfferMsg msg;
  msg.transferId = transferId;
  const auto words = splitFileSize(size);
  msg.sizeHigh = words.first;
  msg.sizeLow = words.second;
  msg.fileName = "notes.txt";
  return msg;
}

/** codeOf returns the four byte code of a message format. */
std::string codeOf(const char *format)
{
  return std::string(format, 4);
}

std::string codeAt(const QSignalSpy &spy, qsizetype index)
{
  return spy.at(index).at(0).toByteArray().toStdString().substr(0, 4);
}

uint8_t byteAt(const QSignalSpy &spy, qsizetype index, int argument)
{
  return static_cast<uint8_t>(spy.at(index).at(argument).toUInt());
}

/** bodyOf joins the bodies of the chunks the worker handed over. */
std::string bodyOf(const QSignalSpy &spy)
{
  std::string all;
  for (qsizetype i = 0; i < spy.count(); ++i) {
    if (codeAt(spy, i) == codeOf(kMsgFFileChunk)) {
      deskflow::test::MemoryStream stream;
      const QByteArray bytes = spy.at(i).at(0).toByteArray();
      stream.push(bytes.toStdString());
      char code[4];
      stream.read(code, sizeof(code));
      FileChunkMsg chunk;
      deskflow::filetransfer::decode(stream, chunk);
      all += chunk.data;
    }
  }
  return all;
}

} // namespace

class FileTransferWorkerTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:

  // Test are run in order top to bottom

  void initTestCase();
  void messages_arriveOnTheOwnerThreadAndTheSourceIsReadOnTheWorker();
  void slowSource_isPumpedByTheWorkerWithoutACaller();
  void declinedOffer_endsAsDeclinedOnce();
  void result_isReportedAfterTheEnd();
  void cancel_whileOffered_sendsTheCancelOnce();
  void destructor_waitsForASlowRead();

private:
  // The arch layer comes first, and the log outlives every worker thread the
  // tests start: the sender encodes on the worker thread and the protocol
  // layer logs there.
  Arch m_arch;
  Log m_log;
};

void FileTransferWorkerTests::initTestCase()
{
  m_arch.init();
}

void FileTransferWorkerTests::messages_arriveOnTheOwnerThreadAndTheSourceIsReadOnTheWorker()
{
  SlowSource source("abc");
  source.open();
  FileTransferWorker worker(sourceOf(source), deskflow::filetransfer::steadyNow);
  QSignalSpy messages(&worker, &FileTransferWorker::messageReady);
  QSignalSpy ended(&worker, &FileTransferWorker::transferEnded);
  std::vector<QThread *> deliveryThreads;
  connect(&worker, &FileTransferWorker::messageReady, &worker, [&deliveryThreads](const QByteArray &) {
    deliveryThreads.push_back(QThread::currentThread());
  });

  worker.offer(offerOf(TransferId, 3));
  QTRY_COMPARE_WITH_TIMEOUT(messages.count(), qsizetype(1), kTimeoutMs);

  worker.onAccept(FileAcceptMsg{TransferId, AcceptResultOk, Credit16});

  // The offer, three chunks and the end of the data.
  QTRY_COMPARE_WITH_TIMEOUT(messages.count(), qsizetype(5), kTimeoutMs);
  QTRY_COMPARE_WITH_TIMEOUT(ended.count(), qsizetype(1), kTimeoutMs);
  QCOMPARE(byteAt(ended, 0, 0), static_cast<uint8_t>(SenderState::Finished));
  QCOMPARE(bodyOf(messages), std::string("abc"));

  QTRY_COMPARE_WITH_TIMEOUT(deliveryThreads.size(), size_t(5), kTimeoutMs);
  for (const auto *thread : deliveryThreads) {
    QCOMPARE(thread, QThread::currentThread());
  }
  QVERIFY(source.readOff(std::this_thread::get_id()));
}

void FileTransferWorkerTests::slowSource_isPumpedByTheWorkerWithoutACaller()
{
  SlowSource source("abcde");
  FileTransferWorker worker(sourceOf(source), deskflow::filetransfer::steadyNow);
  QSignalSpy messages(&worker, &FileTransferWorker::messageReady);
  QSignalSpy ended(&worker, &FileTransferWorker::transferEnded);

  worker.offer(offerOf(TransferId, 5));
  QTRY_COMPARE_WITH_TIMEOUT(messages.count(), qsizetype(1), kTimeoutMs);

  // The source has nothing yet: the sender waits, and nothing is sent.
  worker.onAccept(FileAcceptMsg{TransferId, AcceptResultOk, Credit16});
  QTRY_VERIFY_WITH_TIMEOUT(source.reads() > 0, kTimeoutMs);
  QCOMPARE(messages.count(), qsizetype(1));
  QCOMPARE(ended.count(), qsizetype(0));

  // Nobody calls the worker from here on; its own tick pumps the source.
  source.open();

  // The offer, five one byte chunks and the end of the data.
  QTRY_COMPARE_WITH_TIMEOUT(messages.count(), qsizetype(7), kTimeoutMs);
  QTRY_COMPARE_WITH_TIMEOUT(ended.count(), qsizetype(1), kTimeoutMs);
  QCOMPARE(byteAt(ended, 0, 0), static_cast<uint8_t>(SenderState::Finished));
  QCOMPARE(bodyOf(messages), std::string("abcde"));
}

void FileTransferWorkerTests::declinedOffer_endsAsDeclinedOnce()
{
  SlowSource source("abc");
  source.open();
  FileTransferWorker worker(sourceOf(source), deskflow::filetransfer::steadyNow);
  QSignalSpy messages(&worker, &FileTransferWorker::messageReady);
  QSignalSpy ended(&worker, &FileTransferWorker::transferEnded);

  worker.offer(offerOf(TransferId, 3));
  worker.onAccept(FileAcceptMsg{TransferId, kDeclined, Credit16});

  QTRY_COMPARE_WITH_TIMEOUT(ended.count(), qsizetype(1), kTimeoutMs);
  QCOMPARE(messages.count(), qsizetype(1));
  QCOMPARE(codeAt(messages, 0), codeOf(kMsgFFileOffer));
  QCOMPARE(byteAt(ended, 0, 0), static_cast<uint8_t>(SenderState::Cancelled));
  QCOMPARE(byteAt(ended, 0, 1), static_cast<uint8_t>(CancelReason::Declined));
  QCOMPARE(byteAt(ended, 0, 2), NoResult);
  QCOMPARE(source.reads(), uint32_t(0));
}

void FileTransferWorkerTests::result_isReportedAfterTheEnd()
{
  SlowSource source("abc");
  source.open();
  FileTransferWorker worker(sourceOf(source), deskflow::filetransfer::steadyNow);
  QSignalSpy ended(&worker, &FileTransferWorker::transferEnded);
  QSignalSpy results(&worker, &FileTransferWorker::resultReceived);

  worker.offer(offerOf(TransferId, 3));
  worker.onAccept(FileAcceptMsg{TransferId, AcceptResultOk, Credit16});
  worker.onResult(FileResultMsg{TransferId, 0, "notes.txt"});

  QTRY_COMPARE_WITH_TIMEOUT(results.count(), qsizetype(1), kTimeoutMs);
  QCOMPARE(byteAt(results, 0, 0), uint8_t(0));
  QCOMPARE(ended.count(), qsizetype(1));
  QCOMPARE(byteAt(ended, 0, 0), static_cast<uint8_t>(SenderState::Finished));
}

void FileTransferWorkerTests::cancel_whileOffered_sendsTheCancelOnce()
{
  SlowSource source("abc");
  FileTransferWorker worker(sourceOf(source), deskflow::filetransfer::steadyNow);
  QSignalSpy messages(&worker, &FileTransferWorker::messageReady);
  QSignalSpy ended(&worker, &FileTransferWorker::transferEnded);

  worker.offer(offerOf(TransferId, 3));
  worker.cancel(CancelReason::User);

  QTRY_COMPARE_WITH_TIMEOUT(ended.count(), qsizetype(1), kTimeoutMs);
  QCOMPARE(messages.count(), qsizetype(2));
  QCOMPARE(codeAt(messages, 0), codeOf(kMsgFFileOffer));
  QCOMPARE(codeAt(messages, 1), codeOf(kMsgFFileCancel));
  QCOMPARE(byteAt(ended, 0, 0), static_cast<uint8_t>(SenderState::Cancelled));
  QCOMPARE(byteAt(ended, 0, 1), static_cast<uint8_t>(CancelReason::User));
  QCOMPARE(source.reads(), uint32_t(0));
}

void FileTransferWorkerTests::destructor_waitsForASlowRead()
{
  std::thread opener;
  {
    SlowSource source("abc");
    source.open();
    source.gate(true);
    {
      FileTransferWorker worker(sourceOf(source), deskflow::filetransfer::steadyNow);
      worker.offer(offerOf(TransferId, 3));
      worker.onAccept(FileAcceptMsg{TransferId, AcceptResultOk, Credit16});

      // The worker thread is inside a read and waits for the gate.
      QTRY_COMPARE_WITH_TIMEOUT(source.reads(), uint32_t(1), kTimeoutMs);

      // Another thread lets the read finish while the worker is destroyed, so
      // the destructor has to wait for it instead of pulling the ground away.
      opener = std::thread([&source] {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        source.gate(false);
      });
    }
  }
  opener.join();

  // A message still queued for this thread is gone with the worker.
  QTest::qWait(100);
}

QTEST_MAIN(FileTransferWorkerTests)

#ifndef FT_HARNESS
#include "FileTransferWorkerTests.moc"
#endif
