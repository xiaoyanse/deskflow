/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "base/EventQueue.h"
#include "base/IEventQueueBuffer.h"
#include "io/IStream.h"

#include <cstdint>
#include <deque>
#include <utility>
#include <vector>

//! Test support code; not part of any shipped library.
namespace deskflow::test {

//! Most events one driver round dispatches before it stops.
constexpr int kMaxEventsPerRound = 1000;
//! Most rounds pump() runs before it stops.
constexpr int kMaxPumpRounds = 50;

/*!
In-memory stand-in for a data socket. Writing appends to the input of the peer
stream, or to a capture buffer when the stream has no peer. Nothing is
delivered by itself: a test posts StreamInputReady and drives the queue.
Like a socket, read() returns zero when no data is available.
*/
class FakeStream : public deskflow::IStream
{
public:
  explicit FakeStream(IEventQueue *events) : m_events(events)
  {
    // do nothing
  }

  FakeStream(const FakeStream &) = delete;
  FakeStream(FakeStream &&) = delete;
  ~FakeStream() override = default;

  FakeStream &operator=(const FakeStream &) = delete;
  FakeStream &operator=(FakeStream &&) = delete;

  //! @name test configuration and inspection
  //@{
  //! Makes writes of each stream arrive on the input of the other.
  void connectPeer(FakeStream *peer)
  {
    m_peer = peer;
  }

  //! Appends bytes to the input, as if the peer had sent them.
  void feed(const std::vector<uint8_t> &bytes);
  //! Bytes written while the stream had no peer.
  std::vector<uint8_t> takeWritten();
  //@}

  // IStream overrides
  void close() override;
  uint32_t read(void *buffer, uint32_t n) override;
  void write(const void *buffer, uint32_t n) override;
  void flush() override;
  void shutdownInput() override;
  void shutdownOutput() override;
  void *getEventTarget() const override;
  bool isReady() const override;
  uint32_t getSize() const override;

private:
  void dropInput();
  void handlePeerClosed();
  void postEvent(EventTypes type);

  IEventQueue *m_events = nullptr;
  FakeStream *m_peer = nullptr;
  std::deque<uint8_t> m_input;
  std::vector<uint8_t> m_written;
  bool m_inputOpen = true;
  bool m_outputOpen = true;
};

//! Two connected streams: one for a proxy, one for the test playing the peer.
class FakeStreamPair
{
public:
  explicit FakeStreamPair(IEventQueue *events) : m_proxySide(events), m_clientSide(events)
  {
    m_proxySide.connectPeer(&m_clientSide);
    m_clientSide.connectPeer(&m_proxySide);
  }

  FakeStreamPair(const FakeStreamPair &) = delete;
  FakeStreamPair(FakeStreamPair &&) = delete;
  ~FakeStreamPair() = default;

  FakeStreamPair &operator=(const FakeStreamPair &) = delete;
  FakeStreamPair &operator=(FakeStreamPair &&) = delete;

  //! The stream handed to a proxy.
  FakeStream &proxySide()
  {
    return m_proxySide;
  }

  //! The stream the test reads and writes as the peer of the proxy.
  FakeStream &clientSide()
  {
    return m_clientSide;
  }

private:
  FakeStream m_proxySide;
  FakeStream m_clientSide;
};

//! Event buffer of FakeEventQueue: never blocks and ends a round with Quit.
//! Timer events are handed out as system events because addEvent() drops them.
class FakeEventQueueBuffer : public IEventQueueBuffer
{
public:
  void init() override
  {
    // do nothing
  }

  void waitForEvent(double) override
  {
    // do nothing
  }

  Type getEvent(Event &event, uint32_t &dataID) override
  {
    if (m_dispatched >= kMaxEventsPerRound) {
      event = Event(EventTypes::Quit);
      return Type::System;
    }
    if (!m_timerEvents.empty()) {
      event = std::move(m_timerEvents.front());
      m_timerEvents.pop_front();
      ++m_dispatched;
      return Type::System;
    }
    if (m_eventIDs.empty()) {
      event = Event(EventTypes::Quit);
      return Type::System;
    }
    ++m_dispatched;
    dataID = m_eventIDs.front();
    m_eventIDs.pop_front();
    return Type::User;
  }

  bool addEvent(uint32_t dataID) override
  {
    m_eventIDs.push_back(dataID);
    return true;
  }

  bool isEmpty() const override
  {
    return false;
  }

  void beginRound()
  {
    m_dispatched = 0;
  }

  void addTimerEvent(Event &&event)
  {
    m_timerEvents.push_back(std::move(event));
  }

  int dispatched() const
  {
    return m_dispatched;
  }

private:
  std::deque<Event> m_timerEvents;
  std::deque<uint32_t> m_eventIDs;
  int m_dispatched = 0;
};

/*!
The real EventQueue with deterministic timing. It never waits: a round ends
when no event is pending or kMaxEventsPerRound were dispatched. Timers run on
advanceTime() instead of the clock, so no test depends on real time.
*/
class FakeEventQueue : public EventQueue
{
public:
  FakeEventQueue() : m_fakeBuffer(new FakeEventQueueBuffer)
  {
    adoptBuffer(m_fakeBuffer);
  }

  FakeEventQueue(const FakeEventQueue &) = delete;
  FakeEventQueue(FakeEventQueue &&) = delete;
  ~FakeEventQueue() override;

  FakeEventQueue &operator=(const FakeEventQueue &) = delete;
  FakeEventQueue &operator=(FakeEventQueue &&) = delete;

  // IEventQueue overrides
  EventQueueTimer *newTimer(double duration, void *target) override;
  EventQueueTimer *newOneShotTimer(double duration, void *target) override;
  void deleteTimer(EventQueueTimer *timer) override;

  //! @name driving
  //@{
  //! Dispatches queued events until the queue is quiet or the round is full.
  int runRound();

  //! Runs rounds until one dispatches nothing or kMaxPumpRounds ran.
  int pump();

  //! Moves the clock forward and queues one event per expired timer.
  //! The events are dispatched by the next round.
  void advanceTime(double seconds);

  int timerCount() const
  {
    return static_cast<int>(m_manualTimers.size());
  }
  //@}

private:
  struct ManualTimer
  {
    EventQueueTimer *timer = nullptr;
    void *target = nullptr;
    double timeout = 0.0;
    double remaining = 0.0;
    bool isOneShot = false;
  };

  EventQueueTimer *addTimer(double duration, void *target, bool isOneShot);

  FakeEventQueueBuffer *m_fakeBuffer = nullptr;
  std::vector<ManualTimer> m_manualTimers;
  TimerEvent m_timerEvent;
};

//! Posts StreamInputReady for the reader, as the socket multiplexer would.
void postInputReady(deskflow::IStream &reader, IEventQueue &events);

//! Feeds bytes to the stream, posts StreamInputReady and runs one round.
int feedMessage(FakeStream &reader, const std::vector<uint8_t> &bytes, FakeEventQueue &events);

} // namespace deskflow::test
