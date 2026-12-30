/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "EventQueueTests.h"

#include "base/EventQueue.h"

#include <QTest>

#include <atomic>
#include <memory>
#include <thread>
#include <vector>

namespace {

constexpr int kStartRounds = 1500;
constexpr int kStartPosters = 4;
constexpr int kStartPosts = 200;

//! CountedData is the payload of one event of the start test: it counts itself.
class CountedData : public EventData
{
public:
  explicit CountedData(std::atomic<int> *delivered) : m_delivered(delivered)
  {
  }
  ~CountedData() override = default;

  std::atomic<int> *m_delivered;
};

} // namespace

void EventQueueTests::initTestCase()
{
  m_arch.init();
}

void EventQueueTests::dispatchEvent_noHandler_returnsFalse()
{
  EventQueue events;

  QVERIFY(!events.dispatchEvent(Event(EventTypes::ClientDisconnected, this)));
}

void EventQueueTests::dispatchEvent_noTypeHandler_dispatchesUnknownHandler()
{
  EventQueue events;
  bool fallbackCalled = false;
  events.addHandler(EventTypes::Unknown, this, [&fallbackCalled](const Event &) { fallbackCalled = true; });

  QVERIFY(events.dispatchEvent(Event(EventTypes::ClientDisconnected, this)));
  QVERIFY(fallbackCalled);
}

void EventQueueTests::dispatchEvent_handlerRemovesItself_keepsHandlerAliveUntilReturn()
{
  EventQueue events;
  auto handlerLifetime = std::make_shared<int>(1);
  std::weak_ptr<int> handlerLifetimeObserver = handlerLifetime;
  bool handlerAliveAfterRemoval = false;

  events.addHandler(
      EventTypes::ClientDisconnected, this,
      [this, &events, &handlerLifetimeObserver, &handlerAliveAfterRemoval, handlerLifetime](const Event &) {
        events.removeHandler(EventTypes::ClientDisconnected, this);
        handlerAliveAfterRemoval = handlerLifetime != nullptr && !handlerLifetimeObserver.expired();
      }
  );
  handlerLifetime.reset();

  QVERIFY(events.dispatchEvent(Event(EventTypes::ClientDisconnected, this)));
  QVERIFY(handlerAliveAfterRemoval);
  QVERIFY(handlerLifetimeObserver.expired());
}

void EventQueueTests::waitForReady_loopSignalledBeforeWait_returns()
{
  EventQueue events;
  events.addEvent(Event(EventTypes::Quit));
  events.loop();

  events.waitForReady();
}

/**
 * @brief Given a fresh event queue, when its loop starts while other threads
 * post events, then every event posted is dispatched. The queue keeps what is
 * posted before the loop runs in reserve and takes it over when the loop
 * starts; an event that slips between the two must not be left behind.
 */
void EventQueueTests::loop_startingWhileOthersPost_losesNoEvent()
{
  for (int round = 0; round < kStartRounds; round++) {
    EventQueue events;
    std::atomic<int> delivered{0};
    std::atomic<bool> go{false};
    events.addHandler(EventTypes::ClientDisconnected, this, [&delivered](const Event &event) {
      static_cast<CountedData *>(event.getDataObject())->m_delivered->fetch_add(1);
    });

    // The posters and the loop start together, on a common signal.
    std::vector<std::thread> posters;
    for (int poster = 0; poster < kStartPosters; poster++) {
      posters.emplace_back([&events, &go, &delivered, receiver = this] {
        while (!go.load()) {
          std::this_thread::yield();
        }
        for (int post = 0; post < kStartPosts; post++) {
          events.addEvent(Event(EventTypes::ClientDisconnected, receiver, new CountedData(&delivered)));
        }
      });
    }
    std::thread loop([&events, &go] {
      while (!go.load()) {
        std::this_thread::yield();
      }
      events.loop();
    });

    go.store(true);
    for (auto &poster : posters) {
      poster.join();
    }
    // First in, first out: the quit ends the loop after everything before it.
    events.addEvent(Event(EventTypes::Quit));
    loop.join();

    const auto expected = kStartPosters * kStartPosts;
    QVERIFY2(
        delivered.load() == expected,
        qPrintable(
            QStringLiteral("%1 of %2 events delivered in round %3").arg(delivered.load()).arg(expected).arg(round)
        )
    );
  }
}

QTEST_MAIN(EventQueueTests)
