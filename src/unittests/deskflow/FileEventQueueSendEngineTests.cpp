/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "base/CoreThreadCommand.h"
#include "deskflow/filetransfer/FileEncodedMessages.h"
#include "deskflow/filetransfer/FileEventQueueSendEngine.h"
#include "deskflow/filetransfer/FileReceiver.h"
#include "deskflow/filetransfer/FileTransferWorker.h"

#include "arch/Arch.h"
#include "base/Event.h"
#include "base/EventQueue.h"
#include "base/Log.h"

#include "../deskflow/FileMessageTestFakes.h"

#include <QTest>

#include <QElapsedTimer>
#include <atomic>
#include <chrono>
#include <condition_variable>

#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace deskflow::filetransfer;

using deskflow::EventTypes;
using deskflow::test::offerOf;

namespace {

constexpr uint32_t TransferId = 7;
constexpr int kTimeoutMs = 5000;
//! kPatientMs is longer than a destructor that returns at once may take.
constexpr int kPatientMs = 500;
constexpr int kQuietMs = 300;

/**
 * @brief GatedSource is a file in memory whose read waits for a gate. It is
 * held through a shared pointer, so the test can tell when the worker that
 * read from it is gone.
 */
class GatedSource
{
public:
  SourceResult read(uint32_t maxBytes)
  {
    std::unique_lock<std::mutex> lock(m_mutex);
    ++m_reads;
    m_gate.wait(lock, [this] { return !m_gated; });
    SourceResult part;
    if (m_offset == m_bytes.size()) {
      part.endOfData = true;
      return part;
    }
    const size_t take = (std::min)((std::min)(static_cast<size_t>(maxBytes), m_bytes.size() - m_offset), size_t(1));
    part.data = m_bytes.substr(m_offset, take);
    m_offset += take;
    part.endOfData = m_offset == m_bytes.size();
    return part;
  }

  bool gateIsClosed() const
  {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_gated;
  }

  void gate(bool gated)
  {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_gated = gated;
    if (!m_gated) {
      m_gate.notify_all();
    }
  }
  size_t reads() const
  {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_reads;
  }

private:
  const std::string m_bytes = "abc";
  mutable std::mutex m_mutex;
  std::condition_variable m_gate;
  size_t m_reads = 0;
  size_t m_offset = 0;
  bool m_gated = false;
};

ReadCallback sourceOf(const std::shared_ptr<GatedSource> &source)
{
  return [source](uint32_t maxBytes) { return source->read(maxBytes); };
}

/**
 * @brief Reports keeps what the callbacks of an engine said, and where. The
 * callbacks run on the core thread while the test reads on its own.
 */
struct Reports
{
  std::function<void(const std::string &)> message()
  {
    return [this](const std::string &bytes) {
      const std::lock_guard<std::mutex> lock(m_mutex);
      m_messages.push_back(bytes);
      m_threads.insert(std::this_thread::get_id());
    };
  }
  std::function<void(uint8_t, uint8_t, uint8_t)> ended()
  {
    return [this](uint8_t state, uint8_t reason, uint8_t result) {
      const std::lock_guard<std::mutex> lock(m_mutex);
      m_ended.emplace_back(state, reason, result);
      m_threads.insert(std::this_thread::get_id());
    };
  }
  std::function<void(uint8_t)> result()
  {
    return [this](uint8_t status) {
      const std::lock_guard<std::mutex> lock(m_mutex);
      m_results.push_back(status);
      m_threads.insert(std::this_thread::get_id());
    };
  }

  std::vector<std::string> messages()
  {
    const std::lock_guard<std::mutex> lock(m_mutex);
    return m_messages;
  }
  std::vector<std::tuple<uint8_t, uint8_t, uint8_t>> ends()
  {
    const std::lock_guard<std::mutex> lock(m_mutex);
    return m_ended;
  }
  std::vector<uint8_t> results()
  {
    const std::lock_guard<std::mutex> lock(m_mutex);
    return m_results;
  }
  size_t count()
  {
    const std::lock_guard<std::mutex> lock(m_mutex);
    return m_messages.size() + m_ended.size() + m_results.size();
  }
  //! threads runs the callbacks: it must be the core thread and no other.
  std::set<std::thread::id> threads()
  {
    const std::lock_guard<std::mutex> lock(m_mutex);
    return m_threads;
  }

private:
  std::mutex m_mutex;
  std::vector<std::string> m_messages;
  std::vector<std::tuple<uint8_t, uint8_t, uint8_t>> m_ended;
  std::vector<uint8_t> m_results;
  std::set<std::thread::id> m_threads;
};

std::string codeOf(const std::string &bytes)
{
  return bytes.substr(0, 4);
}

/**
 * @brief WarningCounter counts the Qt messages of one test that hold a text.
 * A message handler is process wide, so one counter is current at a time.
 */
class WarningCounter
{
public:
  explicit WarningCounter(QString text) : m_text(std::move(text))
  {
    s_current = this;
    m_previous = qInstallMessageHandler(handle);
  }
  ~WarningCounter()
  {
    qInstallMessageHandler(m_previous);
    s_current = nullptr;
  }
  WarningCounter(const WarningCounter &) = delete;
  WarningCounter &operator=(const WarningCounter &) = delete;

  int count() const
  {
    return m_count;
  }

private:
  static void handle(QtMsgType type, const QMessageLogContext &context, const QString &message)
  {
    // Warnings can come from another thread than the test, hence the atomics.
    if (auto *current = s_current.load(); current != nullptr && message.contains(current->m_text)) {
      current->m_count.fetch_add(1);
    }
    if (const auto previous = s_previous.load(); previous != nullptr) {
      previous(type, context, message);
    }
  }

  const QString m_text;
  std::atomic<int> m_count{0};
  QtMessageHandler m_previous = nullptr;
  inline static std::atomic<WarningCounter *> s_current{nullptr};
  inline static std::atomic<QtMessageHandler> s_previous{nullptr};
};

/**
 * @brief Core is the thread of the event queue as the core runs it: a thread
 * without a Qt event loop that runs the loop of the queue, and so runs what
 * the test asks of it there, handed over as commands. The engine is made and
 * destroyed on this thread. The queue keeps what is posted before its loop
 * runs in reserve, so the loop has to run for anything to be dispatched.
 */
class Core
{
public:
  Core()
  {
    // The handler of the target is this sink, as the binding of the core is.
    m_events.addHandler(EventTypes::CoreThreadCommand, &m_sink, [](const Event &event) {
      static_cast<CoreThreadCommand *>(event.getDataObject())->run();
    });
    m_thread = std::thread([this] { m_exit = m_events.loop(); });
    startLoop();
  }
  ~Core()
  {
    stop();
  }
  Core(const Core &) = delete;
  Core &operator=(const Core &) = delete;

  /**
   * @brief runOnCore runs \p work on the core thread and returns when it is
   * done. A core thread that does not get to it in time fails the test and is
   * named as the place, instead of leaving the test waiting with no end.
   */
  void runOnCore(const std::function<void()> &work)
  {
    // Shared: a command that runs after this call gave up still finds it.
    const auto done = std::make_shared<std::promise<void>>();
    auto finished = done->get_future();
    post([work, done] {
      work();
      done->set_value();
    });
    if (finished.wait_for(std::chrono::milliseconds(kTimeoutMs)) != std::future_status::ready) {
      QTest::qFail("the core thread did not run the command in time", __FILE__, __LINE__);
    }
  }
  //! postToCore queues \p work for the core thread and returns at once.
  void postToCore(const std::function<void()> &work)
  {
    post(work);
  }
  //! pumpFor lets the queue run for \p milliseconds after what it held was dispatched.
  void pumpFor(int milliseconds)
  {
    runOnCore([] {});
    std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
    runOnCore([] {});
  }
  std::thread::id id() const
  {
    return m_thread.get_id();
  }
  void stop()
  {
    if (!m_thread.joinable()) {
      return;
    }
    m_events.addEvent(Event(EventTypes::Quit));
    m_thread.join();
  }

  EventQueue &events()
  {
    return m_events;
  }
  //! target is the object the commands of the queue are meant for.
  void *target()
  {
    return &m_sink;
  }

private:
  void post(const std::function<void()> &work)
  {
    CoreThreadCommand::post(m_events, &m_sink, work);
  }

  /**
   * @brief startLoop hands the first command over until the loop of the queue
   * ran it. The queue keeps what is posted before its loop runs in reserve and
   * moves it into the queue when the loop starts, without one lock over both:
   * a command posted in that moment can be left in the reserve for good. Once
   * a command ran, the loop is past that moment; a command left behind does
   * no harm.
   */
  void startLoop()
  {
    for (int attempt = 0; attempt < kAttempts && !m_running.load(); attempt++) {
      post([this] { m_running.store(true); });
      for (int tick = 0; tick < kRoundMs / 5 && !m_running.load(); tick++) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
      }
    }
    if (!m_running.load()) {
      QTest::qFail("the core thread did not start the loop of the queue", __FILE__, __LINE__);
    }
  }

  static constexpr int kAttempts = 20;
  static constexpr int kRoundMs = 1000;
  EventQueue m_events;
  int m_sink = 0;
  std::atomic<bool> m_running{false};
  int m_exit = 0;
  std::thread m_thread;
};

} // namespace

class FileEventQueueSendEngineTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // Tests are run in order top to bottom
  void initTestCase();
  void dataAndResult_arriveThroughTheEventQueueOnTheCoreThread();
  void cancel_reachesTheWorkerAndIsReportedOnce();
  void destructor_returnsAtOnceWhileTheWorkerEndsByItself_andALateEventDoesNothing();
  void destructor_stopsTheTimerOnTheThreadOfTheJob();

private:
  // One per test program: the queue needs the arch layer, and the log outlives
  // every thread the tests start. Declared before the slots.
  Arch m_arch;
  Log m_log;
};

void FileEventQueueSendEngineTests::initTestCase()
{
  m_arch.init();
}

void FileEventQueueSendEngineTests::dataAndResult_arriveThroughTheEventQueueOnTheCoreThread()
{
  Core core;
  auto source = std::make_shared<GatedSource>();
  Reports reports;
  std::unique_ptr<FileEventQueueSendEngine> engine;
  const auto make = [&] {
    SendEngineEvents events;
    events.messageReady = reports.message();
    events.transferEnded = reports.ended();
    events.resultReceived = reports.result();
    engine =
        std::make_unique<FileEventQueueSendEngine>(sourceOf(source), steadyNow, events, core.events(), core.target());
  };
  core.runOnCore(make);

  core.runOnCore([&] { engine->offer(offerOf(TransferId, 3)); });
  core.runOnCore([&] { engine->onAccept(FileAcceptMsg{TransferId, AcceptResultOk, 16}); });

  // The offer, three chunks and the end of the data, each one an event.
  QTRY_COMPARE_WITH_TIMEOUT(reports.messages().size(), size_t(5), kTimeoutMs);
  QTRY_COMPARE_WITH_TIMEOUT(reports.ends().size(), size_t(1), kTimeoutMs);
  QVERIFY(!reports.messages().empty());
  QVERIFY(!reports.ends().empty());
  QCOMPARE(codeOf(reports.messages().front()), std::string(kMsgFFileOffer, 4));
  QCOMPARE(codeOf(reports.messages().back()), std::string(kMsgFFileDataEnd, 4));
  QCOMPARE(std::get<0>(reports.ends().front()), static_cast<uint8_t>(SenderState::Finished));
  // Every callback ran on the thread of the queue, which is neither the
  // thread of the test nor the one that read the file.
  QCOMPARE(reports.threads().size(), size_t(1));
  QCOMPARE(reports.threads().count(core.id()), size_t(1));
  QCOMPARE(reports.threads().count(std::this_thread::get_id()), size_t(0));

  core.runOnCore([&] { engine->onResult(FileResultMsg{TransferId, TransferResultOk, "a.txt"}); });
  QTRY_COMPARE_WITH_TIMEOUT(reports.results().size(), size_t(1), kTimeoutMs);
  QVERIFY(!reports.results().empty());
  QCOMPARE(reports.results().front(), TransferResultOk);

  core.runOnCore([&] { engine.reset(); });
}

void FileEventQueueSendEngineTests::cancel_reachesTheWorkerAndIsReportedOnce()
{
  Core core;
  auto source = std::make_shared<GatedSource>();
  Reports reports;
  std::unique_ptr<FileEventQueueSendEngine> engine;
  core.runOnCore([&] {
    SendEngineEvents events;
    events.messageReady = reports.message();
    events.transferEnded = reports.ended();
    events.resultReceived = reports.result();
    engine =
        std::make_unique<FileEventQueueSendEngine>(sourceOf(source), steadyNow, events, core.events(), core.target());
    engine->offer(offerOf(TransferId, 3));
  });
  QTRY_COMPARE_WITH_TIMEOUT(reports.messages().size(), size_t(1), kTimeoutMs);

  // The cancel is handed to the worker thread and comes back as an event.
  core.runOnCore([&] { engine->cancel(CancelReason::User); });

  QTRY_COMPARE_WITH_TIMEOUT(reports.ends().size(), size_t(1), kTimeoutMs);
  const auto messages = reports.messages();
  QCOMPARE(messages.size(), size_t(2));
  QVERIFY(!messages.empty());
  QCOMPARE(codeOf(messages.back()), std::string(kMsgFFileCancel, 4));
  QVERIFY(!reports.ends().empty());
  QCOMPARE(std::get<0>(reports.ends().front()), static_cast<uint8_t>(SenderState::Cancelled));

  // Nothing more comes, whatever time passes.
  core.pumpFor(kQuietMs);
  QCOMPARE(reports.ends().size(), size_t(1));
  core.runOnCore([&] { engine.reset(); });
}

void FileEventQueueSendEngineTests::destructor_returnsAtOnceWhileTheWorkerEndsByItself_andALateEventDoesNothing()
{
  Core core;
  auto source = std::make_shared<GatedSource>();
  source->gate(true);
  // Whatever way the test leaves, the gate opens, so a read never blocks for good.
  const std::shared_ptr<void> openGate(nullptr, [weak = std::weak_ptr<GatedSource>(source)](void *) {
    if (const auto held = weak.lock()) {
      held->gate(false);
    }
  });
  Reports reports;
  std::unique_ptr<FileEventQueueSendEngine> engine;
  core.runOnCore([&] {
    SendEngineEvents events;
    events.messageReady = reports.message();
    events.transferEnded = reports.ended();
    events.resultReceived = reports.result();
    engine =
        std::make_unique<FileEventQueueSendEngine>(sourceOf(source), steadyNow, events, core.events(), core.target());
    engine->offer(offerOf(TransferId, 3));
    engine->onAccept(FileAcceptMsg{TransferId, AcceptResultOk, 16});
  });
  QTRY_VERIFY_WITH_TIMEOUT(source->reads() > 0, kTimeoutMs);
  // The offer goes out before the read blocks. It is relayed through the
  // thread of the application and the queue, so it is in flight until both
  // ran: the baseline is taken only once it arrived, and it is that offer.
  for (int round = 0; round < kTimeoutMs / 20 && reports.count() < 1; round++) {
    QTest::qWait(20);
    core.runOnCore([] {});
  }
  const auto before = reports.count();
  QCOMPARE(before, size_t(1));

  // The engine goes while the worker is blocked in a read. The thread of the
  // core does not wait for a read that has not returned: the destructor
  // returns at once, with the gate still closed.
  QElapsedTimer destroying;
  destroying.start();
  core.runOnCore([&] { engine.reset(); });
  QVERIFY2(destroying.elapsed() < kPatientMs, "the destructor waited for the read");
  QVERIFY(source->gateIsClosed());
  // The thread of the core is free, and the worker still holds its source.
  core.runOnCore([] {});
  QVERIFY(source.use_count() > 1);

  // Once the read returns, the worker ends by itself and lets go.
  source->gate(false);
  QTRY_COMPARE_WITH_TIMEOUT(source.use_count(), 1, kTimeoutMs);

  // An event that was posted before the engine went finds nothing to call.
  core.pumpFor(kQuietMs);
  QCOMPARE(reports.count(), before);
}

void FileEventQueueSendEngineTests::destructor_stopsTheTimerOnTheThreadOfTheJob()
{
  Core core;
  WarningCounter warnings(QStringLiteral("Timers cannot be stopped from another thread"));
  QCOMPARE(warnings.count(), 0);

  // The worker starts its timer once its thread runs, so the engine lives
  // until the worker answered: an engine destroyed before that has no timer.
  const auto source = std::make_shared<GatedSource>();
  Reports reports;
  std::unique_ptr<FileEventQueueSendEngine> engine;
  core.runOnCore([&] {
    SendEngineEvents events;
    events.messageReady = reports.message();
    engine =
        std::make_unique<FileEventQueueSendEngine>(sourceOf(source), steadyNow, events, core.events(), core.target());
    engine->offer(offerOf(TransferId, 3));
  });
  QTRY_COMPARE_WITH_TIMEOUT(reports.messages().size(), size_t(1), kTimeoutMs);

  core.runOnCore([&] { engine.reset(); });
  QTest::qWait(kQuietMs);

  QCOMPARE(warnings.count(), 0);
}

QTEST_GUILESS_MAIN(FileEventQueueSendEngineTests)

#include "FileEventQueueSendEngineTests.moc"
