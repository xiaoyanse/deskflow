/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "client/ServerProxy1_8.h"
#include "deskflow/IPlatformComputer.h"

#include <string>

//! Proxy for server implementing protocol version 1.9
/*!
Adds the reverse-control messages: senders for the upstream input the
local computer generates while it controls another computer, and the
kMsgULocalMode message that tells this computer what its local input
should do. Until the first kMsgULocalMode arrives the mode is Off and
every sender drops its message without writing to the stream.
*/
class ServerProxy1_9 : public ServerProxy1_8
{
public:
  ServerProxy1_9(Client *client, deskflow::IStream *stream, IEventQueue *events);
  ~ServerProxy1_9() override = default;

  //! @name upstream senders
  //@{

  //! Send the cursor hitting (or leaving) the jump zone
  /*!
  Same fields and value ranges as kMsgCEnter; \c NoDirection means the
  cursor left the zone.
  */
  void sendEdgeHit(Direction direction, int32_t x, int32_t y);

  //! Send relative mouse motion made while controlling another computer
  void sendMouseRelativeMove(int32_t dx, int32_t dy);

  //! Send a key press made while controlling another computer
  void sendKeyDown(KeyID id, KeyModifierMask mask, KeyButton button, const std::string &lang);

  //! Send a key release made while controlling another computer
  void sendKeyUp(KeyID id, KeyModifierMask mask, KeyButton button);

  //! Send a key repeat made while controlling another computer
  void sendKeyRepeat(KeyID id, KeyModifierMask mask, uint16_t count, KeyButton button, const std::string &lang);

  //! Send a mouse button press made while controlling another computer
  void sendMouseDown(ButtonID button);

  //! Send a mouse button release made while controlling another computer
  void sendMouseUp(ButtonID button);

  //! Send mouse wheel motion made while controlling another computer
  void sendMouseWheel(int32_t xDelta, int32_t yDelta);

  //@}

protected:
  ConnectionResult parseMessage(const uint8_t *code) override;

  //! Deliver the mode carried by kMsgULocalMode
  /*!
  Stores the mode for the send rule and hands it to the client.
  */
  virtual void localModeReceived(LocalMode mode);

  //! Whether the local mode lets an upstream message through
  bool canSend() const
  {
    return m_localMode != LocalMode::Off;
  }

private:
  LocalMode m_localMode = LocalMode::Off;
};
