/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "common/IpcPayload.h"

#include <QJsonObject>
#include <QString>

/**
 * @file SwitchNoticePayload.h
 * @brief Payload of the switch notice command on the local IPC channel, core to GUI.
 *
 * Encoded with encodePayload and decoded with decodePayload of IpcPayload.h.
 */
namespace deskflow::ipc {

/**
 * @brief SwitchNoticeCommand is the command name of the notice; it is transient like the file
 *        and pause messages, so the core drops it while no GUI is connected.
 */
inline const QString SwitchNoticeCommand = QStringLiteral("switchNotice");

/**
 * @brief SwitchNotice tells that the cursor moved to another computer.
 *
 * computer is the name in the layout of the computer switched to; source is optional and left
 * out of the JSON when the core does not know it.
 */
struct SwitchNotice
{
  QString computer;
  QString source;

  bool operator==(const SwitchNotice &) const = default;
};

QJsonObject toJson(const SwitchNotice &value);
template <> std::optional<SwitchNotice> fromJson<SwitchNotice>(const QJsonObject &object);

} // namespace deskflow::ipc
