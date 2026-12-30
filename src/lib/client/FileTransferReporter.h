/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#pragma once

#include "deskflow/filetransfer/FileSessionTypes.h"

#include <QString>

#include <cstdint>

namespace deskflow::client {

/**
 * @brief failureReason is the error of a failed transfer for a FileFailure:
 * a reason word of TransferReasons, followed by " (code)" when \p detail is
 * the protocol code that came with the failure.
 */
QString failureReason(filetransfer::FileFailure failure, uint32_t detail);

/**
 * @brief refusalReason is the error for an offer this computer refused with
 * \p answer, an FTAR result.
 */
QString refusalReason(uint8_t answer);

} // namespace deskflow::client
