/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "deskflow/IPlatformComputer.h"
#include "server/ClientProxy1_8.h"

//! Proxy for client implementing protocol version 1.9
class ClientProxy1_9 : public ClientProxy1_8
{
public:
  ClientProxy1_9(const std::string &name, deskflow::IStream *adoptedStream, Server *server, IEventQueue *events);
  ~ClientProxy1_9() override = default;

  //! Tell the client which local input mode to use
  void sendLocalMode(LocalMode mode);

protected:
  // ClientProxy overrides
  bool parseMessage(const uint8_t *code) override;

private:
  void edgeHitReceived();
  void mouseMoveReceived();
  void keyDownReceived();
  void keyUpReceived();
  void keyRepeatReceived();
  void mouseDownReceived();
  void mouseUpReceived();
  void mouseWheelReceived();
};
