/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#pragma once

#include "client/ServerProxy1_10.h"

#include <cstdint>

//! Proxy for server implementing protocol version 1.11
/*!
Adds the reverse-control messages of 1.11: the parser of kMsgCReleaseInput,
which lifts the keys and the mouse buttons of a mask, and the sender of
kMsgULocalInputActivity. The sender follows the send rule of 1.9: it writes
nothing while the local mode is Off.

FTOF carries a fifth field here, the name of the screen the file is for: it
is written from FileOfferMsg::targetName, and read into it.
*/
class ServerProxy1_11 : public ServerProxy1_10
{
public:
  ServerProxy1_11(Client *client, deskflow::IStream *stream, IEventQueue *events);
  ~ServerProxy1_11() override = default;

  //! Tell the server that local input was made on this computer
  void sendLocalInputActivity();

  //! Offer a file, to the screen named by FileOfferMsg::targetName
  void sendFileOffer(const FileOfferMsg &msg) override;

protected:
  ConnectionResult parseMessage(const uint8_t *code) override;
  void readOffer(FileOfferMsg &msg) override;
  //! FTLX carries a list with cells; a list without any stays FTLI
  bool isList(const uint8_t *code) override;
  void writeList(const FileListMsg &msg) override;
  void readList(const uint8_t *code, FileListMsg &msg) override;

  //! Deliver the button mask carried by kMsgCReleaseInput
  virtual void releaseInputReceived(uint16_t buttonMask);
};
