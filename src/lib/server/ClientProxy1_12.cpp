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

using deskflow::clipboardpaste::PasteRequestMsg;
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
  if (memcmp(code, kMsgFPasteRequest, 4) != 0) {
    return ClientProxy1_11::parseMessage(code);
  }

  // like a file message: read to its end, then drop it if it broke a limit
  try {
    PasteRequestMsg msg;
    deskflow::clipboardpaste::decode(*getStream(), msg);
    if (deskflow::clipboardpaste::isEnabled() && m_pasteMessages != nullptr) {
      m_pasteMessages->pasteRequest(msg);
    }
  } catch (const deskflow::filetransfer::BadFileMessageException &) {
    LOG_WARN("bad paste request from \"%s\" dropped", getName().c_str());
  } catch (const IOException &) {
    throw BadClientException("Incomplete paste request");
  }
  return true;
}
