/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "base/CoreThreadCommand.h"

#include <utility>

void CoreThreadCommand::post(IEventQueue &events, void *target, std::function<void()> command)
{
  // The queue takes the data object over and deletes it after the dispatch.
  events.addEvent(Event(EventTypes::CoreThreadCommand, target, new CoreThreadCommand(std::move(command))));
}
