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
#include "base/Log.h"

#include "../deskflow/FileMessageTestFakes.h"
#include "CoreThreadTestHarness.h"

#include <QTest>

#include <QElapsedTimer>
#include <chrono>
#include <memory>
#include <string>
#include <utility>

using namespace deskflow::filetransfer;

using deskflow::EventTypes;
using deskflow::test::offerOf;

namespace {

constexpr uint32_t TransferId = 7;
//! kPatientMs is longer than a destructor that returns at once may take.
constexpr int kPatientMs = 500;
constexpr int kQuietMs = 300;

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
