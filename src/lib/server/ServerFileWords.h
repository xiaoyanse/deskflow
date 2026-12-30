/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#pragma once

#include "deskflow/filetransfer/FileSessionTypes.h"

#include <QString>

#include <cstdint>

namespace deskflow::server {

namespace proto = ::deskflow::filetransfer;

/**
 * @brief ServerFileWords turns what the session layer reports into the state
 * and reason words the GUI is told. The words are fixed identifiers, not
 * text for the user: the GUI translates them.
 */
namespace fileWords {

/// State of a transfer the peer acknowledged bytes of.
QString sending();
/// State of a transfer the peer sends to this computer.
QString receiving();
/// State of a transfer this computer sent and the peer landed.
QString finished();
/// State of a file the peer sent that landed here.
QString received();
QString failed();
QString cancelled();

/// reason is the word for why a transfer of this computer ended without
/// landing. A protocol code the peer sent is added in brackets.
QString reason(proto::FileFailure failure, uint32_t detail);
/// displayName is \p name as the peer gave it, made fit for a log line and
/// for the GUI: only printable text is kept, cut to the length limit of a
/// name. The name of a file of this computer is not passed through it.
QString displayName(const QString &name);

/// refusalReason is the word for why an offer of the peer was not accepted;
/// \p asked tells that the ask policy of this computer refused it.
QString refusalReason(uint8_t answer, bool asked);

} // namespace fileWords
} // namespace deskflow::server
