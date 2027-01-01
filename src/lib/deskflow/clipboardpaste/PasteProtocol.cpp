/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "deskflow/clipboardpaste/PasteProtocol.h"

#include "deskflow/DeskflowException.h"
#include "deskflow/filetransfer/FileMessages.h"
#include "deskflow/ProtocolUtil.h"
#include "io/IOException.h"

#include <algorithm>

namespace deskflow::clipboardpaste {

const char *const kMsgFPasteRequest = "FPRQ%4i%4i%4i%4i%4i%4i";
const char *const kMsgFPasteInvalid = "FPIV%4i%1i";

namespace {

//! Turns a failed ProtocolUtil::readf into the exception of a short payload.
void requireRead(bool ok)
{
  if (!ok) {
    throw IOEndOfStreamException();
  }
}

bool isKnownReason(uint32_t reason)
{
  switch (static_cast<PasteRefusal>(reason)) {
  case PasteRefusal::Expired:
  case PasteRefusal::Used:
  case PasteRefusal::Changed:
  case PasteRefusal::SourceOff:
  case PasteRefusal::Busy:
  case PasteRefusal::TooLarge:
  case PasteRefusal::Unreadable:
    return true;
  }
  return false;
}

} // namespace

void encode(deskflow::IStream &stream, const PasteRequestMsg &msg)
{
  ProtocolUtil::writef(
      &stream, kMsgFPasteRequest, msg.transferId, msg.index, msg.token[0], msg.token[1], msg.token[2], msg.token[3]
  );
}

void encode(deskflow::IStream &stream, const PasteInvalidMsg &msg)
{
  ProtocolUtil::writef(&stream, kMsgFPasteInvalid, msg.transferId, static_cast<uint32_t>(msg.reason));
}

void decode(deskflow::IStream &stream, PasteRequestMsg &msg)
{
  msg = PasteRequestMsg{};
  PasteRequestMsg read;
  requireRead(ProtocolUtil::readf(
      &stream, kMsgFPasteRequest + 4, &read.transferId, &read.index, &read.token[0], &read.token[1], &read.token[2],
      &read.token[3]
  ));
  const bool tokenIsZero = std::all_of(read.token.begin(), read.token.end(), [](uint32_t w) { return w == 0; });
  if (read.transferId == 0 || tokenIsZero) {
    throw deskflow::filetransfer::BadFileMessageException("Paste request without an id or a token");
  }
  msg = read;
}

void decode(deskflow::IStream &stream, PasteInvalidMsg &msg)
{
  msg = PasteInvalidMsg{};
  uint32_t reason = 0;
  requireRead(ProtocolUtil::readf(&stream, kMsgFPasteInvalid + 4, &msg.transferId, &reason));
  if (msg.transferId == 0 || !isKnownReason(reason)) {
    msg = PasteInvalidMsg{};
    throw deskflow::filetransfer::BadFileMessageException("Paste refusal with an unknown reason");
  }
  msg.reason = static_cast<PasteRefusal>(reason);
}

} // namespace deskflow::clipboardpaste
