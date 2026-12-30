/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#pragma once

#include "client/FileTransferManager.h"

namespace deskflow::client {

/**
 * @brief productManagerDeps is the ManagerDeps of the product: files are read
 * and written on the real disk, a file is read on the worker thread, and time
 * is that of the steady clock.
 */
ManagerDeps productManagerDeps();

} // namespace deskflow::client
