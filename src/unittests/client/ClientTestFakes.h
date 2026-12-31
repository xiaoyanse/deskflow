/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "base/IEventQueue.h"
#include "deskflow/AppUtil.h"
#include "deskflow/IPlatformComputer.h"
#include "io/IStream.h"
#include "net/ISocketFactory.h"

#include <QByteArray>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

//! Test support code; not part of any shipped library.
namespace deskflow::test {

class TestAppUtil : public AppUtil
{
public:
  int run() override
  {
    return 0;
  }

  std::vector<std::string> getKeyboardLayoutList() override
  {
    return {"en"};
  }

  std::string getCurrentLanguageCode() override
  {
    return "en";
  }
};

class FakeStream : public deskflow::IStream
{
public:
  void push(const std::string &bytes)
  {
    m_chunks.push_back(bytes);
  }

  void close() override
  {
    m_chunks.clear();
    m_inputShutdown = true;
  }

  uint32_t read(void *buffer, uint32_t size) override
  {
    if (m_inputShutdown || m_chunks.empty() || size == 0) {
      return 0;
    }

    auto &front = m_chunks.front();
    const size_t bytesToRead = (std::min)(static_cast<size_t>(size), front.size());
    if (buffer != nullptr) {
      std::memcpy(buffer, front.data(), bytesToRead);
    }

    front.erase(0, bytesToRead);
    if (front.empty()) {
      m_chunks.pop_front();
    }
    return static_cast<uint32_t>(bytesToRead);
  }

  void write(const void *buffer, uint32_t size) override
  {
    m_written.append(static_cast<const char *>(buffer), static_cast<qsizetype>(size));
  }

  QByteArray takeWritten()
  {
    QByteArray written = m_written;
    m_written.clear();
    return written;
  }

  void flush() override
  {
  }

  void shutdownInput() override
  {
    close();
  }

  void shutdownOutput() override
  {
  }

  void *getEventTarget() const override
  {
    return const_cast<FakeStream *>(this);
  }

  bool isReady() const override
  {
    return !m_inputShutdown && !m_chunks.empty();
  }

  uint32_t getSize() const override
  {
    size_t total = 0;
    for (const auto &chunk : m_chunks) {
      total += chunk.size();
    }
    return static_cast<uint32_t>((std::min<size_t>)(total, UINT32_MAX));
  }

private:
  std::deque<std::string> m_chunks;
  QByteArray m_written;
  bool m_inputShutdown = false;
};

//! Event queue with a manually advanced clock for the resend timers.
class FakeEventQueue : public IEventQueue
{
public:
  ~FakeEventQueue() override
  {
    for (const auto &event : m_addedEvents) {
      Event::deleteData(event);
    }
  }

  int loop() override
  {
    return 0;
  }

  void adoptBuffer(IEventQueueBuffer *) override
  {
  }

  bool getEvent(Event &, double = -1.0) override
  {
    return false;
  }

  bool dispatchEvent(const Event &event) override
  {
    const auto handler = m_handlers.find(HandlerKey{event.getType(), event.getTarget()});
    if (handler == m_handlers.end()) {
      return false;
    }

    const auto callback = handler->second;
    callback(event);
    return true;
  }

  void addEvent(Event &&event) override
  {
    m_addedEvents.emplace_back(std::move(event));
  }

  EventQueueTimer *newTimer(double duration, void *target) override
  {
    return addTimer(duration, target, true);
  }

  EventQueueTimer *newOneShotTimer(double duration, void *target) override
  {
    return addTimer(duration, target, false);
  }

  void deleteTimer(EventQueueTimer *timer) override
  {
    std::erase_if(m_timers, [timer](const PendingTimer &pending) { return pending.id == timer; });
  }

  void addHandler(EventTypes type, void *target, const EventHandler &handler) override
  {
    m_handlers[HandlerKey{type, target}] = handler;
  }

  void removeHandler(EventTypes type, void *target) override
  {
    m_handlers.erase(HandlerKey{type, target});
  }

  void removeHandlers(void *target) override
  {
    for (auto it = m_handlers.begin(); it != m_handlers.end();) {
      if (it->first.target == target) {
        it = m_handlers.erase(it);
      } else {
        ++it;
      }
    }
  }

  void waitForReady() const override
  {
  }

  void *getSystemTarget() override
  {
    return this;
  }

  //! The fake clock, which a test may also hand out as the clock of a rate limit.
  double now() const
  {
    return m_now;
  }

  //! Move the fake clock forward and fire every timer that comes due.
  void advance(double seconds)
  {
    m_now += seconds;
    for (;;) {
      auto next = m_timers.end();
      for (auto it = m_timers.begin(); it != m_timers.end(); ++it) {
        if (it->deadline <= m_now && (next == m_timers.end() || it->deadline < next->deadline)) {
          next = it;
        }
      }
      if (next == m_timers.end()) {
        return;
      }

      const PendingTimer timer = *next;
      if (timer.recurring) {
        next->deadline += timer.interval;
      } else {
        m_timers.erase(next);
      }

      IEventQueue::TimerEvent timerEvent{timer.id, 1};
      Event event(EventTypes::Timer, timer.target, &timerEvent);
      dispatchEvent(event);
    }
  }

private:
  struct HandlerKey
  {
    EventTypes type;
    void *target;

    bool operator<(const HandlerKey &other) const
    {
      if (type != other.type) {
        return static_cast<uint32_t>(type) < static_cast<uint32_t>(other.type);
      }
      return std::less<void *>{}(target, other.target);
    }
  };

  struct PendingTimer
  {
    EventQueueTimer *id;
    void *target;
    double interval;
    double deadline;
    bool recurring;
  };

  EventQueueTimer *addTimer(double duration, void *target, bool recurring)
  {
    auto *id = reinterpret_cast<EventQueueTimer *>(m_nextId++);
    const auto effectiveTarget = (target != nullptr) ? target : id;
    m_timers.push_back(PendingTimer{id, effectiveTarget, duration, m_now + duration, recurring});
    return id;
  }

  std::uintptr_t m_nextId = 1;
  double m_now = 0.0;
  std::deque<PendingTimer> m_timers;
  std::map<HandlerKey, EventHandler> m_handlers;
  std::vector<Event> m_addedEvents;
};

//! Minimal platform computer: records cursor moves, reports a 1920x1080
//! shape and a 1 pixel jump zone.
class FakePlatform : public IPlatformComputer
{
public:
  explicit FakePlatform(const IEventQueue *events) : IPlatformComputer(events)
  {
  }

  LocalMode localMode() const
  {
    return m_mode;
  }

  const std::vector<std::pair<int32_t, int32_t>> &cursorMoves() const
  {
    return m_cursorMoves;
  }

  //! Calls of fakeAllKeysUp() since the platform was built.
  int allKeysUpCount() const
  {
    return m_allKeysUp;
  }

  //! Every fakeMouseButton() call as button and press.
  const std::vector<std::pair<ButtonID, bool>> &buttonEvents() const
  {
    return m_buttonEvents;
  }

  void *getEventTarget() const override
  {
    return const_cast<FakePlatform *>(this);
  }

  bool getClipboard(ClipboardID, IClipboard *) const override
  {
    return false;
  }

  void getShape(int32_t &x, int32_t &y, int32_t &width, int32_t &height) const override
  {
    x = 0;
    y = 0;
    width = 1920;
    height = 1080;
  }

  void getCursorPos(int32_t &x, int32_t &y) const override
  {
    x = m_cursorX;
    y = m_cursorY;
  }

  void reconfigure(uint32_t) override
  {
  }

  uint32_t activeSides() override
  {
    return 0;
  }

  void warpCursor(int32_t, int32_t) override
  {
  }

  uint32_t registerHotKey(KeyID, KeyModifierMask) override
  {
    return 0;
  }

  void unregisterHotKey(uint32_t) override
  {
  }

  void fakeInputBegin() override
  {
  }

  void fakeInputEnd() override
  {
  }

  int32_t getJumpZoneSize() const override
  {
    return 1;
  }

  bool isAnyMouseButtonDown(uint32_t &buttonID) const override
  {
    buttonID = 0;
    return false;
  }

  void getCursorCenter(int32_t &x, int32_t &y) const override
  {
    x = 960;
    y = 540;
  }

  void fakeMouseButton(ButtonID button, bool press) override
  {
    m_buttonEvents.emplace_back(button, press);
  }

  void fakeMouseMove(int32_t x, int32_t y) override
  {
    m_cursorX = x;
    m_cursorY = y;
    m_cursorMoves.emplace_back(x, y);
  }

  void fakeMouseRelativeMove(int32_t, int32_t) const override
  {
  }

  void fakeMouseWheel(ScrollDelta) const override
  {
  }

  void updateKeyMap() override
  {
  }

  void updateKeyState() override
  {
  }

  void setHalfDuplexMask(KeyModifierMask) override
  {
  }

  void fakeKeyDown(KeyID, KeyModifierMask, KeyButton, const std::string &) override
  {
  }

  bool fakeKeyRepeat(KeyID, KeyModifierMask, int32_t, KeyButton, const std::string &) override
  {
    return false;
  }

  bool fakeKeyUp(KeyButton) override
  {
    return false;
  }

  void fakeAllKeysUp() override
  {
    ++m_allKeysUp;
  }

  bool fakeCtrlAltDel() override
  {
    return false;
  }

  bool isKeyDown(KeyButton) const override
  {
    return false;
  }

  KeyModifierMask getActiveModifiers() const override
  {
    return 0;
  }

  KeyModifierMask pollActiveModifiers() const override
  {
    return 0;
  }

  int32_t pollActiveGroup() const override
  {
    return 0;
  }

  void pollPressedKeys(KeyButtonSet &pressedKeys) const override
  {
    pressedKeys.clear();
  }

  void enable() override
  {
  }

  void disable() override
  {
  }

  void enter() override
  {
  }

  bool canLeave() override
  {
    return true;
  }

  void leave() override
  {
  }

  bool setClipboard(ClipboardID, const IClipboard *) override
  {
    return true;
  }

  void checkClipboards() override
  {
  }

  void openScreensaver(bool) override
  {
  }

  void closeScreensaver() override
  {
  }

  void screensaver(bool) override
  {
  }

  void resetOptions() override
  {
  }

  void setOptions(const OptionsList &) override
  {
  }

  void setSequenceNumber(uint32_t) override
  {
  }

  std::string getSecureInputApp() const override
  {
    return {};
  }

  void setLocalMode(LocalMode mode) override
  {
    m_mode = mode;
  }

  bool isPrimary() const override
  {
    return false;
  }

protected:
  void handleSystemEvent(const Event &) override
  {
  }

private:
  LocalMode m_mode = LocalMode::Off;
  int m_allKeysUp = 0;
  std::vector<std::pair<ButtonID, bool>> m_buttonEvents;
  int32_t m_cursorX = 960;
  int32_t m_cursorY = 540;
  std::vector<std::pair<int32_t, int32_t>> m_cursorMoves;
};

class StubSocketFactory : public ISocketFactory
{
public:
  IDataSocket *create(IArchNetwork::AddressFamily, SecurityLevel) const override
  {
    return nullptr;
  }

  IListenSocket *createListen(IArchNetwork::AddressFamily, SecurityLevel) const override
  {
    return nullptr;
  }
};
} // namespace deskflow::test
