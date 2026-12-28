/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QString>

#include <functional>
#include <optional>

namespace deskflow::filetransfer {

/**
 * @brief MaxNameBytes is the maximum length of a sanitised name in UTF-8 bytes.
 */
constexpr qsizetype MaxNameBytes = 180;

/**
 * @brief MaxCandidateIndex is the last index tried when resolving a collision.
 */
constexpr int MaxCandidateIndex = 9999;

/**
 * @brief NameExists tells whether a name is already taken.
 */
using NameExists = std::function<bool(const QString &)>;

/**
 * @brief baseName returns the last element of a path, with either separator.
 */
QString baseName(const QString &path);

/**
 * @brief sanitize makes a name safe to use as a file name on any platform.
 */
QString sanitize(const QString &name);

/**
 * @brief candidate returns the name for a collision index; index 0 is the name
 * itself, higher indexes insert a bracketed number before the extension.
 */
QString candidate(const QString &name, int index);

/**
 * @brief pickAvailableName returns the first candidate that is not taken.
 * @return std::nullopt when every candidate up to MaxCandidateIndex is taken.
 */
std::optional<QString> pickAvailableName(const QString &name, const NameExists &exists);

/**
 * @brief sanitizeAvailableName sanitizes a raw name, then picks an available one.
 */
std::optional<QString> sanitizeAvailableName(const QString &rawName, const NameExists &exists);

} // namespace deskflow::filetransfer
