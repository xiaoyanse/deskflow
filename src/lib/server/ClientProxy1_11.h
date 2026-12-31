/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#pragma once

#include "server/ClientProxy1_10.h"

#include <cstdint>

//! Proxy for client implementing protocol version 1.11
/*!
Adds the reverse-control messages of 1.11: the sender of kMsgCReleaseInput,
which lifts the keys and mouse buttons the secondary holds for a controller,
and kMsgULocalInputActivity, which reports local input made on the secondary.

FTOF carries a fifth field here, the name of the screen the file is for: it
is read into FileOfferMsg::targetName, and written from it.
*/
class ClientProxy1_11 : public ClientProxy1_10
{
public:
  ClientProxy1_11(const std::string &name, deskflow::IStream *adoptedStream, Server *server, IEventQueue *events);
  ~ClientProxy1_11() override = default;

  //! Lift the keys and the mouse buttons of \p buttonMask on the client
  void sendReleaseInput(uint16_t buttonMask);

  //! Offer a file, to the screen named by FileOfferMsg::targetName
  void sendFileOffer(const FileOfferMsg &msg) override;

protected:
  // ClientProxy overrides
  bool parseMessage(const uint8_t *code) override;
  void readOffer(FileOfferMsg &msg) override;
  //! FTLX carries a list with cells; a list without any stays FTLI
  bool isList(const uint8_t *code) override;
  void writeList(const FileListMsg &msg) override;
  void readList(const uint8_t *code, FileListMsg &msg) override;
};
