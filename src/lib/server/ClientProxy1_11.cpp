/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "server/ClientProxy1_11.h"

#include "base/Log.h"
#include "deskflow/ProtocolTypes.h"
#include "deskflow/ProtocolUtil.h"
#include "server/Server.h"

#include <cstring>

ClientProxy1_11::ClientProxy1_11(
    const std::string &name, deskflow::IStream *adoptedStream, Server *server, IEventQueue *events
)
    : ClientProxy1_10(name, adoptedStream, server, events)
{
  // do nothing
}

void ClientProxy1_11::sendReleaseInput(uint16_t buttonMask)
{
  LOG_DEBUG("release input on \"%s\" with button mask 0x%04x", getName().c_str(), buttonMask);
  ProtocolUtil::writef(getStream(), kMsgCReleaseInput, buttonMask);
}

bool ClientProxy1_11::parseMessage(const uint8_t *code)
{
  if (memcmp(code, kMsgULocalInputActivity, 4) == 0) {
    LOG_DEBUG("received local input activity from \"%s\"", getName().c_str());
    m_server->onUpstreamLocalInputActivity(this);
    return true;
  }
  return ClientProxy1_10::parseMessage(code);
}
