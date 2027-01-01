/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2027 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QFileInfo>
#include <QString>
#include <QStringList>

#include <optional>

namespace deskflow::gui {

/**
 * @brief RevealCommand is a program and its arguments, as an array: nothing
 *        is handed to a shell, so a path cannot be read as a command.
 */
struct RevealCommand
{
  QString program;
  QStringList arguments;
};

/**
 * @brief revealCommand tells how to show \p filePath selected in its folder.
 *
 * Windows gets the select switch of the file manager and macOS the reveal
 * option of its opener; another system has no such command. @return nothing
 * when the file is not there or the system cannot, so the caller opens the
 * folder alone.
 */
inline std::optional<RevealCommand> revealCommand(const QString &filePath)
{
  if (!QFileInfo::exists(filePath)) {
    return std::nullopt;
  }
#if defined(Q_OS_WIN)
  return RevealCommand{QStringLiteral("explorer.exe"), {QStringLiteral("/select,"), filePath}};
#elif defined(Q_OS_MAC)
  return RevealCommand{QStringLiteral("/usr/bin/open"), {QStringLiteral("-R"), filePath}};
#else
  return std::nullopt;
#endif
}

} // namespace deskflow::gui
