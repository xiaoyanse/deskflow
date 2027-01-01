/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "server/ClientProxy1_12.h"

#include "base/Log.h"
#include "deskflow/DeskflowException.h"
#include "deskflow/clipboardpaste/PasteFeature.h"
#include "io/IOException.h"

#include <cstring>

namespace {

using deskflow::clipboardpaste::PasteInvalidMsg;
using deskflow::clipboardpaste::PasteRequestMsg;
using deskflow::clipboardpaste::kMsgFPasteInvalid;
using deskflow::clipboardpaste::kMsgFPasteRequest;

} // namespace

ClientProxy1_12::ClientProxy1_12(
    const std::string &name, deskflow::IStream *adoptedStream, Server *server, IEventQueue *events
)
    : ClientProxy1_11(name, adoptedStream, server, events)
{
  // do nothing
}

void ClientProxy1_12::sendPasteInvalid(const deskflow::clipboardpaste::PasteInvalidMsg &msg)
{
  // the peer version is the one this connection negotiated, set after its hello
  if (!deskflow::clipboardpaste::wireCarriesPaste(peerMinorVersion())) {
    return;
  }
  deskflow::clipboardpaste::encode(*getStream(), msg);
}

bool ClientProxy1_12::parseMessage(const uint8_t *code)
{
  const bool isRequest = memcmp(code, kMsgFPasteRequest, 4) == 0;
  if (!isRequest && memcmp(code, kMsgFPasteInvalid, 4) != 0) {
    return ClientProxy1_11::parseMessage(code);
  }

  // like a file message: read to its end, then drop it if it broke a limit
  try {
    if (isRequest) {
      PasteRequestMsg msg;
      deskflow::clipboardpaste::decode(*getStream(), msg);
      if (deskflow::clipboardpaste::isEnabled() && m_pasteMessages != nullptr) {
        m_pasteMessages->pasteRequest(msg);
      }
    } else {
      PasteInvalidMsg msg;
      deskflow::clipboardpaste::decode(*getStream(), msg);
      if (deskflow::clipboardpaste::isEnabled() && m_pasteMessages != nullptr) {
        m_pasteMessages->pasteInvalid(msg);
      }
    }
  } catch (const deskflow::filetransfer::BadFileMessageException &) {
    LOG_WARN(
        "%s from \"%s\" dropped", isRequest ? "bad paste request" : "bad paste refusal", getName().c_str()
    );
  } catch (const IOException &) {
    throw BadClientException(isRequest ? "Incomplete paste request" : "Incomplete paste refusal");
  }
  return true;
}
