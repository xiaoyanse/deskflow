/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#pragma once

#include "client/ServerProxy1_11.h"
#include "deskflow/clipboardpaste/PasteProtocol.h"

#include <cstdint>

#include <functional>
#include <memory>

//! Proxy for server implementing protocol version 1.12
/*!
Adds the paste-to-send-files messages of 1.12: the sender of kMsgFPasteRequest
and the parser of kMsgFPasteInvalid. The request is written only while the
feature is on here; a refusal is parsed to its full length whether or not
there is a receiver, so a dropped one leaves the stream at the next message.
*/
class ServerProxy1_12 : public ServerProxy1_11
{
public:
  ServerProxy1_12(Client *client, deskflow::IStream *stream, IEventQueue *events);
  ~ServerProxy1_12() override = default;

  //! Set the receiver of the parsed refusals; not owned, may be null
  void setPasteMessages(deskflow::clipboardpaste::ServerProxyPasteMessages *messages)
  {
    m_heldPasteMessages.reset();
    m_pasteMessages = messages;
  }

  //! Set the receiver of the parsed refusals and keep it as long as this proxy
  //! lives: an owner that lets go of it first is not reached after that
  void holdPasteMessages(std::shared_ptr<deskflow::clipboardpaste::ServerProxyPasteMessages> messages)
  {
    m_pasteMessages = messages.get();
    m_heldPasteMessages = std::move(messages);
  }

  //! Ask for a file of a reference; nothing is written while the feature is off
  void sendPasteRequest(const deskflow::clipboardpaste::PasteRequestMsg &msg);

  //! Refuse a request of the server; nothing is written while the feature is off
  void sendPasteInvalid(const deskflow::clipboardpaste::PasteInvalidMsg &msg);

  using PasteRequestHandler = std::function<void(const deskflow::clipboardpaste::PasteRequestMsg &)>;

  //! Set the receiver of the parsed requests; not owned, may be empty
  void setPasteRequestHandler(PasteRequestHandler handler)
  {
    m_pasteRequestHandler = std::move(handler);
  }

  //! Whether the proxy holds a receiver or a sender of the paste; the tests watch it
  bool pasteIsWired() const
  {
    return m_pasteMessages != nullptr || static_cast<bool>(m_pasteRequestHandler);
  }

protected:
  ConnectionResult parseMessage(const uint8_t *code) override;

private:
  deskflow::clipboardpaste::ServerProxyPasteMessages *m_pasteMessages = nullptr;
  PasteRequestHandler m_pasteRequestHandler;
  std::shared_ptr<deskflow::clipboardpaste::ServerProxyPasteMessages> m_heldPasteMessages;
};
