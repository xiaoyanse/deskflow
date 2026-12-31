/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "deskflow/filetransfer/FileMessages.h"
#include "server/ClientProxy1_9.h"

class Server;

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

//! Where a ClientProxy1_10 hands over the file transfer messages it has parsed
class ClientProxyFileMessages
{
public:
  ClientProxyFileMessages() = default;
  ClientProxyFileMessages(const ClientProxyFileMessages &) = delete;
  ClientProxyFileMessages(ClientProxyFileMessages &&) = delete;
  virtual ~ClientProxyFileMessages() = default;

  ClientProxyFileMessages &operator=(const ClientProxyFileMessages &) = delete;
  ClientProxyFileMessages &operator=(ClientProxyFileMessages &&) = delete;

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

//! Proxy for client implementing protocol version 1.10
/*!
Every 1.10 code is parsed here to its full length and is never passed to the
parent class, so a bad or unwanted file message cannot throw the stream off
its message boundaries. While file transfer is off the file messages are
parsed and discarded; the switch pause is handed over either way.
*/
class ClientProxy1_10 : public ClientProxy1_9
{
public:
  ClientProxy1_10(const std::string &name, deskflow::IStream *adoptedStream, Server *server, IEventQueue *events);
  ~ClientProxy1_10() override = default;

  //! @name file transfer
  //@{

  //! File transfer is off until this is called with \c true
  void setFileTransferEnabled(bool enabled);
  bool isFileTransferEnabled() const
  {
    return m_fileTransferEnabled;
  }

  //! Set the receiver of the parsed file messages; not owned, may be null
  void setFileMessages(ClientProxyFileMessages *messages)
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
  // ClientProxy overrides
  bool parseMessage(const uint8_t *code) override;

  //! Deliver the lease of FSWP, whether or not file transfer is on
  virtual void switchPauseReceived(uint16_t leaseSeconds);
  //! Read the payload of an offer whose code matched; 1.11 reads a target too
  virtual void readOffer(FileOfferMsg &msg);
  //! Whether \p code is a list this version reads; 1.11 also reads FTLX
  virtual bool isList(const uint8_t *code);
  //! Write the payload of a list; 1.11 adds the cells the message carries
  virtual void writeList(const FileListMsg &msg);
  //! Read the payload of the list whose \p code isList() accepted; cells
  //! stay empty here
  virtual void readList(const uint8_t *code, FileListMsg &msg);

private:
  //! Parses a file transfer code; false when \p code is none of them
  bool parseFileMessage(const uint8_t *code);

  ClientProxyFileMessages *m_fileMessages = nullptr;
  bool m_fileTransferEnabled = false;
};
