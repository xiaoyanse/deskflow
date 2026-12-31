/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#pragma once

#include "common/IpcPayload.h"

#include <QList>
#include <QStringList>

#include <string>
#include <vector>

namespace deskflow::server {

class Config;

/**
 * @brief placesFrom gives the place in the layout of each of \p names that
 * has one, in their order and under the name it was given.
 *
 * The places are counted in columns and rows from the primary computer of
 * \p config, which is (0, 0) and isSelf. A computer is reached from the
 * primary along the links of the layout; one that is not reached, or that
 * lands on a cell another computer took first, gets no place. An alias is
 * read as the computer it names. A \p primary that is not in the layout
 * gives no place at all.
 */
QList<ipc::FileTargetPlace> placesFrom(const Config &config, const QString &primary, const QStringList &names);

/// Local GUI layout: preserve sendable names, then append bounded offline places from the same config.
QList<ipc::FileTargetPlace> localPlacesFrom(
    const Config &config, const QString &primary, const QStringList &targets, const std::vector<std::string> &connected
);

} // namespace deskflow::server
