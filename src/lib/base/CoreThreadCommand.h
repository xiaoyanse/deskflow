/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#pragma once

#include "base/Event.h"
#include "base/IEventQueue.h"

#include <functional>

/**
 * @brief CoreThreadCommand carries a callable to the thread of the event
 * queue, in an event of type EventTypes::CoreThreadCommand.
 *
 * The event queue owns the command from the moment it is posted: it deletes
 * it after the handler returned, or when the event could not be queued. A
 * handler casts the data object of the event back to this class and calls
 * run(). Nothing calls the callable from another thread.
 *
 * post() may be called from any thread. The callable should hold on to what
 * it needs in a way that goes stale safely, as the object it is meant for can
 * be gone by the time the event is dispatched.
 */
class CoreThreadCommand : public EventData
{
public:
  explicit CoreThreadCommand(std::function<void()> command) : m_command(std::move(command))
  {
  }
  ~CoreThreadCommand() override = default;
  CoreThreadCommand(const CoreThreadCommand &) = delete;
  CoreThreadCommand &operator=(const CoreThreadCommand &) = delete;

  /// run calls the callable; once, on the thread of the event queue.
  void run() const
  {
    m_command();
  }

  /// post queues \p command for the handler of \p target on the thread of \p
  /// events. An event with no handler is dropped, and its data deleted.
  static void post(IEventQueue &events, void *target, std::function<void()> command);

private:
  const std::function<void()> m_command;
};
