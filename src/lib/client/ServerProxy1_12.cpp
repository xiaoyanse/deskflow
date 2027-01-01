/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "client/ServerProxy1_12.h"

#include "base/Log.h"
#include "deskflow/DeskflowException.h"
#include "deskflow/clipboardpaste/PasteFeature.h"
#include "io/IOException.h"

#include <cstring>

namespace {

using deskflow::clipboardpaste::PasteInvalidMsg;
using deskflow::clipboardpaste::PasteRequestMsg;
using deskflow::clipboardpaste::kMsgFPasteInvalid;

} // namespace

ServerProxy1_12::ServerProxy1_12(Client *client, deskflow::IStream *stream, IEventQueue *events)
    : ServerProxy1_11(client, stream, events)
{
  // do nothing
}

void ServerProxy1_12::sendPasteRequest(const deskflow::clipboardpaste::PasteRequestMsg &msg)
{
  if (!deskflow::clipboardpaste::isEnabled()) {
    return;
  }
  deskflow::clipboardpaste::encode(*getStream(), msg);
}

void ServerProxy1_12::sendPasteInvalid(const PasteInvalidMsg &msg)
{
  if (!deskflow::clipboardpaste::isEnabled()) {
    return;
  }
  deskflow::clipboardpaste::encode(*getStream(), msg);
}

ServerProxy::ConnectionResult ServerProxy1_12::parseMessage(const uint8_t *code)
{
  if (memcmp(code, kMsgFPasteInvalid, 4) != 0) {
    if (memcmp(code, deskflow::clipboardpaste::kMsgFPasteRequest, 4) == 0) {
      // a request is read to its end as well, so a dropped one leaves nothing behind
      try {
        PasteRequestMsg msg;
        deskflow::clipboardpaste::decode(*getStream(), msg);
        if (deskflow::clipboardpaste::isEnabled() && m_pasteRequestHandler) {
          m_pasteRequestHandler(msg);
        }
      } catch (const deskflow::filetransfer::BadFileMessageException &) {
        LOG_WARN("bad paste request from the server dropped");
      } catch (const IOException &) {
        throw BadClientException("Incomplete paste request");
      }
      return ConnectionResult::Okay;
    }
    return ServerProxy1_11::parseMessage(code);
  }

  // like a file message: read to its end, then drop it if it broke a limit
  try {
    PasteInvalidMsg msg;
    deskflow::clipboardpaste::decode(*getStream(), msg);
    if (deskflow::clipboardpaste::isEnabled() && m_pasteMessages != nullptr) {
      m_pasteMessages->pasteInvalid(msg);
    }
  } catch (const deskflow::filetransfer::BadFileMessageException &) {
    LOG_WARN("bad paste refusal from the server dropped");
  } catch (const IOException &) {
    throw BadClientException("Incomplete paste refusal");
  }
  return ConnectionResult::Okay;
}
