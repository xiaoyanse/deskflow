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

/**
 * @brief landingPath is the path a received file is expected to take: the
 * resolved receive folder joined with @p name. The receiver may still land it
 * under a name of its own, so this is the best knowledge of a transfer that
 * has not ended yet, not a promise.
 * @return empty when the folder cannot be resolved or @p name is empty.
 */
QString landingPath(const QString &configured, const QString &name);

} // namespace deskflow::filetransfer
