/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QString>

#include <optional>

namespace deskflow::filetransfer {

/**
 * @brief resolveReceiveDir is the folder a received file is written to.
 *
 * An empty configured folder means the default download folder of the user,
 * or the home folder when the platform names none. A configured folder is
 * taken as it is when it is absolute, as FileSettings::isValid requires.
 *
 * @return std::nullopt for a relative path. The folder is not checked for
 * existence and is never created here.
 */
std::optional<QString> resolveReceiveDir(const QString &configured);

} // namespace deskflow::filetransfer
