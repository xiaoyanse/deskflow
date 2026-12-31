/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "client/ServerProxy1_9.h"
#include "deskflow/filetransfer/FileMessages.h"

using deskflow::filetransfer::FileAcceptMsg;
using deskflow::filetransfer::FileAckMsg;
using deskflow::filetransfer::FileCancelMsg;
using deskflow::filetransfer::FileChunkMsg;
using deskflow::filetransfer::FileDataEndMsg;
using deskflow::filetransfer::FileListMsg;
using deskflow::filetransfer::FileOfferMsg;
using deskflow::filetransfer::FileQueryMsg;
using deskflow::filetransfer::FileResultMsg;
using deskflow::filetransfer::SwitchPauseMsg;
using deskflow::filetransfer::WindowUpdateMsg;

//! Where a ServerProxy1_10 hands over the file transfer messages it has parsed
class ServerProxyFileMessages
{
public:
  ServerProxyFileMessages() = default;
  ServerProxyFileMessages(const ServerProxyFileMessages &) = delete;
  ServerProxyFileMessages(ServerProxyFileMessages &&) = delete;
  virtual ~ServerProxyFileMessages() = default;

  ServerProxyFileMessages &operator=(const ServerProxyFileMessages &) = delete;
  ServerProxyFileMessages &operator=(ServerProxyFileMessages &&) = delete;

  virtual void fileOffer(const FileOfferMsg &) = 0;
  virtual void fileAccept(const FileAcceptMsg &) = 0;
  virtual void fileQuery(const FileQueryMsg &) = 0;
  virtual void fileList(const FileListMsg &) = 0;
  virtual void switchPause(const SwitchPauseMsg &) = 0;
  virtual void windowUpdate(const WindowUpdateMsg &) = 0;
  virtual void fileCancel(const FileCancelMsg &) = 0;
  virtual void fileChunk(const FileChunkMsg &) = 0;
  virtual void fileAck(const FileAckMsg &) = 0;
  virtual void fileDataEnd(const FileDataEndMsg &) = 0;
  virtual void fileResult(const FileResultMsg &) = 0;
};

//! Proxy for server implementing protocol version 1.10
/*!
Every 1.10 code is parsed here to its full length and is never passed to the
parent class, so a bad or unwanted file message cannot throw the stream off
its message boundaries. While file transfer is off the file messages are
parsed and discarded; the switch pause is handed over either way.
*/
class ServerProxy1_10 : public ServerProxy1_9
{
public:
  ServerProxy1_10(Client *client, deskflow::IStream *stream, IEventQueue *events);
  ~ServerProxy1_10() override = default;

  //! @name file transfer
  //@{

  //! File transfer is off until this is called with \c true
  void setFileTransferEnabled(bool enabled);
  bool isFileTransferEnabled() const
  {
    return m_fileTransferEnabled;
  }

  //! Set the receiver of the parsed file messages; not owned, may be null
  void setFileMessages(ServerProxyFileMessages *messages)
  {
    m_fileMessages = messages;
  }

  virtual void sendFileOffer(const FileOfferMsg &msg);
  void sendFileAccept(const FileAcceptMsg &msg);
  void sendFileQuery(const FileQueryMsg &msg);
  void sendFileList(const FileListMsg &msg);
  void sendSwitchPause(const SwitchPauseMsg &msg);
  void sendWindowUpdate(const WindowUpdateMsg &msg);
  void sendFileCancel(const FileCancelMsg &msg);
  void sendFileChunk(const FileChunkMsg &msg);
  void sendFileAck(const FileAckMsg &msg);
  void sendFileDataEnd(const FileDataEndMsg &msg);
  void sendFileResult(const FileResultMsg &msg);

  //@}

protected:
  ConnectionResult parseMessage(const uint8_t *code) override;

  //! Deliver the lease of FSWP, whether or not file transfer is on
  virtual void switchPauseReceived(uint16_t leaseSeconds);
  //! Read the payload of an offer whose code matched; 1.11 reads a target too
  virtual void readOffer(FileOfferMsg &msg);

private:
  //! Parses a file transfer code; false when \p code is none of them
  bool parseFileMessage(const uint8_t *code);

  ServerProxyFileMessages *m_fileMessages = nullptr;
  bool m_fileTransferEnabled = false;
};
