/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QString>

class Event;

namespace deskflow::core::ipc {

/**
 * @brief switchNoticeArgument is the IPC argument of the switch notice for a computer
 *        switched event; empty when the event names no computer.
 */
QString switchNoticeArgument(const Event &event);

/**
 * @brief sendSwitchNotice tells the GUI that the cursor moved to another computer.
 */
void sendSwitchNotice(const Event &event);

} // namespace deskflow::core::ipc
