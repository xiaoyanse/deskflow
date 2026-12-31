/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QString>

#include <optional>
#ifdef _WIN32
#include <string>
#endif

namespace deskflow::common {

// Returns `name` unchanged, or `name-<label>` when a valid DESKFLOW_INSTANCE label is set.
QString instanceName(const QString &name);

QString coreIpcName();
QString daemonIpcName();

#ifdef _WIN32
std::wstring closeEventName();
#endif

// Absolute file path from DESKFLOW_SETTINGS_FILE / DESKFLOW_STATE_FILE; unset, empty or relative gives nullopt.
std::optional<QString> settingsFileOverride();
std::optional<QString> stateFileOverride();

} // namespace deskflow::common
