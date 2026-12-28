/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "FakeStreams.h"

#include "base/EventQueueTimer.h"

namespace deskflow::test {

//
// FakeStream
//

void FakeStream::feed(const std::vector<uint8_t> &bytes)
{
  if (!m_inputOpen) {
    return;
  }
  m_input.insert(m_input.end(), bytes.begin(), bytes.end());
}

std::vector<uint8_t> FakeStream::takeWritten()
{
  std::vector<uint8_t> bytes;
  bytes.swap(m_written);
  return bytes;
}

void FakeStream::close()
{
  const bool wasOpen = m_inputOpen || m_outputOpen;
  m_inputOpen = false;
  m_outputOpen = false;
  dropInput();
  m_written.clear();

  if (!wasOpen) {
    return;
  }
  postEvent(EventTypes::SocketDisconnected);
  if (m_peer != nullptr) {
    m_peer->handlePeerClosed();
  }
}

uint32_t FakeStream::read(void *buffer, uint32_t n)
{
  if (!m_inputOpen || n > m_input.size()) {
    n = static_cast<uint32_t>(m_input.size());
  }
  for (uint32_t i = 0; i < n; ++i) {
    auto byte = m_input.front();
    m_input.pop_front();
    if (buffer != nullptr) {
      static_cast<uint8_t *>(buffer)[i] = byte;
    }
  }
  return n;
}

void FakeStream::write(const void *buffer, uint32_t n)
{
  if (!m_outputOpen) {
    postEvent(EventTypes::StreamOutputError);
    return;
  }
  if (n == 0) {
    return;
  }
  const auto *bytes = static_cast<const uint8_t *>(buffer);
  if (m_peer != nullptr && m_peer->m_inputOpen) {
    m_peer->m_input.insert(m_peer->m_input.end(), bytes, bytes + n);
  } else {
    m_written.insert(m_written.end(), bytes, bytes + n);
  }
}

void FakeStream::flush()
{
  // do nothing: writes are never buffered
}

void FakeStream::shutdownInput()
{
  if (!m_inputOpen) {
    return;
  }
  m_inputOpen = false;
  dropInput();
  postEvent(EventTypes::StreamInputShutdown);
}

void FakeStream::shutdownOutput()
{
  if (!m_outputOpen) {
    return;
  }
  m_outputOpen = false;
  m_written.clear();
  postEvent(EventTypes::StreamOutputShutdown);
}

void *FakeStream::getEventTarget() const
{
  return const_cast<void *>(static_cast<const void *>(this));
}

bool FakeStream::isReady() const
{
  return m_inputOpen && !m_input.empty();
}

uint32_t FakeStream::getSize() const
{
  return isReady() ? static_cast<uint32_t>(m_input.size()) : 0;
}

void FakeStream::dropInput()
{
  m_input.clear();
}

void FakeStream::handlePeerClosed()
{
  if (!m_inputOpen) {
    return;
  }
  m_inputOpen = false;
  dropInput();
  postEvent(EventTypes::StreamInputShutdown);
}

void FakeStream::postEvent(EventTypes type)
{
  if (m_events != nullptr) {
    m_events->addEvent(Event(type, getEventTarget()));
  }
}

//
// FakeEventQueue
//

FakeEventQueue::~FakeEventQueue()
{
  for (const auto &timer : m_manualTimers) {
    delete timer.timer;
  }
}

EventQueueTimer *FakeEventQueue::newTimer(double duration, void *target)
{
  return addTimer(duration, target, false);
}

EventQueueTimer *FakeEventQueue::newOneShotTimer(double duration, void *target)
{
  return addTimer(duration, target, true);
}

void FakeEventQueue::deleteTimer(EventQueueTimer *timer)
{
  for (auto it = m_manualTimers.begin(); it != m_manualTimers.end(); ++it) {
    if (it->timer == timer) {
      delete timer;
      m_manualTimers.erase(it);
      return;
    }
  }
}

int FakeEventQueue::runRound()
{
  m_fakeBuffer->beginRound();
  EventQueue::loop();
  return m_fakeBuffer->dispatched();
}

int FakeEventQueue::pump()
{
  int total = 0;
  for (int round = 0; round < kMaxPumpRounds; ++round) {
    const int dispatched = runRound();
    total += dispatched;
    if (dispatched == 0) {
      break;
    }
  }
  return total;
}

void FakeEventQueue::advanceTime(double seconds)
{
  for (auto it = m_manualTimers.begin(); it != m_manualTimers.end();) {
    it->remaining -= seconds;
    if (it->remaining > 0.0) {
      ++it;
      continue;
    }
    m_timerEvent.m_timer = it->timer;
    m_timerEvent.m_count = static_cast<uint32_t>((it->timeout - it->remaining) / it->timeout);
    m_fakeBuffer->addTimerEvent(Event(EventTypes::Timer, it->target, &m_timerEvent));

    if (it->isOneShot) {
      delete it->timer;
      it = m_manualTimers.erase(it);
    } else {
      // a repeating timer fires once however long the step was
      it->remaining += it->timeout;
      ++it;
    }
  }
}

EventQueueTimer *FakeEventQueue::addTimer(double duration, void *target, bool isOneShot)
{
  auto *timer = new EventQueueTimer;
  if (target == nullptr) {
    target = timer;
  }
  ManualTimer entry;
  entry.timer = timer;
  entry.target = target;
  entry.timeout = duration;
  entry.remaining = duration;
  entry.isOneShot = isOneShot;
  m_manualTimers.push_back(entry);
  return timer;
}

//
// helpers
//

void postInputReady(deskflow::IStream &reader, IEventQueue &events)
{
  events.addEvent(Event(EventTypes::StreamInputReady, reader.getEventTarget()));
}

int feedMessage(FakeStream &reader, const std::vector<uint8_t> &bytes, FakeEventQueue &events)
{
  reader.feed(bytes);
  postInputReady(reader, events);
  return events.runRound();
}

} // namespace deskflow::test
