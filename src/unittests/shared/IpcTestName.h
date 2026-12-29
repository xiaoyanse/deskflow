/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#pragma once

#include <QCoreApplication>
#include <QRandomGenerator>
#include <QString>

namespace deskflow::unittest {

/**
 * @brief uniqueIpcName returns a local ipc name for this run only.
 *
 * A fixed name would let a running deskflow, or another test binary, answer the test's clients.
 */
inline QString uniqueIpcName(const QString &prefix)
{
  const auto random = QRandomGenerator::system()->bounded(1000000);
  return prefix + QStringLiteral("-%1-%2").arg(QCoreApplication::applicationPid()).arg(random);
}

} // namespace deskflow::unittest
