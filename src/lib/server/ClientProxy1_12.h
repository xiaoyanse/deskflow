/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#pragma once

#include "deskflow/clipboardpaste/PasteProtocol.h"
#include "server/ClientProxy1_11.h"

#include <cstdint>

//! Proxy for client implementing protocol version 1.12
/*!
Adds the paste-to-send-files messages of 1.12: the parsers of kMsgFPasteRequest
and kMsgFPasteInvalid, and the sender of kMsgFPasteInvalid. Either message is
parsed to its full length whether or not there is a receiver; a refusal is
written only when this connection carries the feature, which is read each time
rather than cached.
*/
class ClientProxy1_12 : public ClientProxy1_11
{
public:
  ClientProxy1_12(const std::string &name, deskflow::IStream *adoptedStream, Server *server, IEventQueue *events);
  ~ClientProxy1_12() override = default;

  //! Set the receiver of the parsed requests; not owned, may be null
  void setPasteMessages(deskflow::clipboardpaste::ClientProxyPasteMessages *messages)
  {
    m_pasteMessages = messages;
  }

  //! Refuse a paste request; nothing is written unless this connection carries
  //! the feature
  void sendPasteInvalid(const deskflow::clipboardpaste::PasteInvalidMsg &msg);

protected:
  bool parseMessage(const uint8_t *code) override;

private:
  deskflow::clipboardpaste::ClientProxyPasteMessages *m_pasteMessages = nullptr;
};
