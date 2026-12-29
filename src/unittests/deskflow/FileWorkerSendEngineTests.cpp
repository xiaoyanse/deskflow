/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "FileSessionTestFakes.h"

#include "arch/Arch.h"
#include "base/Log.h"
#include "deskflow/filetransfer/FileSendEndpoint.h"
#include "deskflow/filetransfer/FileWorkerSendEngine.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QTest>

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <thread>
#include <vector>

using namespace deskflow::filetransfer;
using namespace deskflow::test;

namespace {

constexpr int kTimeoutMs = 5000;

/**
 * @brief ThreadedSource is a file in memory that notes whether a read ran
 * away from the thread that created it. It is read on the worker thread.
 */
class ThreadedSource
{
public:
  explicit ThreadedSource(std::string bytes) : m_bytes(std::move(bytes)), m_owner(std::this_thread::get_id())
  {
  }

  ReadCallback read()
  {
    return [this](uint32_t maxBytes) {
      // Every read runs on the worker thread alone, so the offset is plain.
      m_readOnAnotherThread = m_readOnAnotherThread || std::this_thread::get_id() != m_owner;
      SourceResult part;
      if (m_offset >= m_bytes.size()) {
        part.endOfData = true;
        return part;
      }
      const size_t count = std::min<size_t>({maxBytes, size_t(3), m_bytes.size() - m_offset});
      part.data = m_bytes.substr(m_offset, count);
      m_offset += count;
      part.endOfData = m_offset == m_bytes.size();
      return part;
    };
  }

  bool readOnAnotherThread() const
  {
    return m_readOnAnotherThread;
  }

private:
  const std::string m_bytes;
  const std::thread::id m_owner;
  size_t m_offset = 0;
  std::atomic<bool> m_readOnAnotherThread{false};
};

/**
 * @brief waitFor pumps the event loop until \p done holds or the time is up.
 * The reports of the worker engine arrive as queued signals, which only a
 * running event loop delivers.
 */
bool waitFor(const std::function<bool()> &done)
{
  QElapsedTimer elapsed;
  elapsed.start();
  while (!done() && elapsed.elapsed() < kTimeoutMs) {
    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
  }
  return done();
}

/**
 * @brief Fixture is a send endpoint on the engine of the product, whose
 * reads run on a worker thread.
 */
struct Fixture
{
  explicit Fixture(std::string bytes) : source(std::move(bytes)), endpoint(sink, makeWorkerEngineFactory(steadyNow))
  {
    SendReports reports;
    reports.finished = [this](uint32_t id, const QString &name) {
      notes.push_back("finished " + text(id, name.toStdString()));
    };
    reports.cancelled = [this](uint32_t id) { notes.push_back("cancelled " + text(id)); };
    reports.failed = [this](uint32_t id, FileFailure failure, uint32_t detail) {
      notes.push_back("failed " + text(id, static_cast<uint32_t>(failure), detail));
    };
    endpoint.setReports(reports);
    endpoint.setEnabled(true);
  }

  //! send offers the file of the source and waits for the offer on the wire.
  bool send()
  {
    return endpoint.sendFile("notes.txt", 5, source.read()) && waitFor([this] { return sink.count() == 1; });
  }

  ThreadedSource source;
  RecordingSink sink;
  std::vector<std::string> notes;
  FileSendEndpoint endpoint;
};

} // namespace

class FileWorkerSendEngineTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void initTestCase();
  void dataIsReadOnTheWorkerThread_andTheReportsArriveOnTheOwner();
  void cancel_reachesThePeerThroughTheWorker();

private:
  // One per test program, declared before the slots: the queue needs the arch
  // layer and the code under test logs through the log.
  Arch m_arch;
  Log m_log;
};

void FileWorkerSendEngineTests::initTestCase()
{
  m_arch.init();
}

/**
 * @brief Given the engine of the product, when a file is offered, accepted
 * and reported, then the file is read on another thread, every message of
 * the sender reaches the sink, and the owner hears the outcome on its own
 * thread.
 */
void FileWorkerSendEngineTests::dataIsReadOnTheWorkerThread_andTheReportsArriveOnTheOwner()
{
  const std::string body = "abcde";
  Fixture fixture(body);
  const auto owner = std::this_thread::get_id();
  std::thread::id reportedOn;
  SendReports reports;
  reports.finished = [&](uint32_t, const QString &) { reportedOn = std::this_thread::get_id(); };
  reports.failed = [&](uint32_t, FileFailure, uint32_t) { reportedOn = std::this_thread::get_id(); };
  fixture.endpoint.setReports(reports);

  QVERIFY(fixture.send());
  QCOMPARE(fixture.sink.codes(), std::string("FTOF"));
  const auto id = fixture.endpoint.transferId();

  fixture.endpoint.onAccept({id, AnswerAccept, DefaultCredit});
  QVERIFY(waitFor([&] { return fixture.endpoint.isAwaitingResult(); }));
  QCOMPARE(fixture.sink.codes(), std::string("FTOF FTCH FTCH FTEN"));
  QVERIFY(fixture.source.readOnAnotherThread());

  fixture.endpoint.onResult({id, TransferResultOk, "notes.txt"});
  QVERIFY(waitFor([&] { return reportedOn != std::thread::id(); }));
  QVERIFY(reportedOn == owner);
  QVERIFY(!fixture.endpoint.isActive());
}

/**
 * @brief Given the engine of the product, when this computer cancels an
 * offered transfer, then the cancel reaches the sink through the worker and
 * the owner hears it.
 */
void FileWorkerSendEngineTests::cancel_reachesThePeerThroughTheWorker()
{
  Fixture fixture("abcde");
  QVERIFY(fixture.send());

  fixture.endpoint.cancel();
  QVERIFY(waitFor([&] { return !fixture.notes.empty(); }));

  QCOMPARE(fixture.sink.codes(), std::string("FTOF FTCL"));
  const std::vector<std::string> expected{"cancelled 1"};
  QCOMPARE(fixture.notes, expected);
  QVERIFY(!fixture.endpoint.isActive());
}

QTEST_GUILESS_MAIN(FileWorkerSendEngineTests)
#include "FileWorkerSendEngineTests.moc"
