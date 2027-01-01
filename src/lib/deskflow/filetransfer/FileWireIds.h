/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#pragma once

#include <cstdint>

namespace deskflow::filetransfer {

/**
 * @brief kPrimaryFirstWireId is the number of the first offer the primary
 * makes on a connection, direct or relayed. The offers of the peer count from
 * 1, so the two never share a number on a connection: a cancel names a number
 * only, and would else end the transfer of the other side. A paste of the
 * primary asks above everything answered on the connection, still under this
 * number, and a paste of the secondary asks in the band of the primary.
 */
inline constexpr uint32_t kPrimaryFirstWireId = 0x8000'0000u;

} // namespace deskflow::filetransfer
