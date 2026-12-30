/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

//! The thread of the event queue as the core runs it, for tests of code that
//! hands its work over to that thread.

#pragma once

#include "base/CoreThreadCommand.h"
#include "base/Event.h"
#include "base/EventQueue.h"

#include "FileEngineTestFakes.h"

#include <QTest>

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <thread>
#include <utility>

using deskflow::EventTypes;

namespace {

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
