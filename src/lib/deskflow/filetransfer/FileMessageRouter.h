/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "deskflow/filetransfer/FileReceiveEndpoint.h"
#include "deskflow/filetransfer/FileSendEndpoint.h"

namespace deskflow::filetransfer {

/**
 * @brief FileMessageRouter hands the file messages a proxy parsed to the
 * endpoints of a connection. \p Messages is the receiver interface of the
 * proxy, ServerProxyFileMessages or ClientProxyFileMessages.
 *
 * An endpoint that is not set, or a message that belongs to no transfer of
 * it, is ignored by this class or by the endpoint. fileQuery, fileList and
 * switchPause belong to the manager and are left to its subclass.
 */
template <typename Messages> class FileMessageRouter : public Messages
{
public:
  /// setEndpoints sets the endpoints of the connection; not owned, may be
  /// null.
  void setEndpoints(FileReceiveEndpoint *receive, FileSendEndpoint *send)
  {
    m_receive = receive;
    m_send = send;
  }

  void fileOffer(const FileOfferMsg &msg) override
  {
    if (m_receive != nullptr) {
      m_receive->onOffer(msg);
    }
  }
  void fileAccept(const FileAcceptMsg &msg) override
  {
    if (m_send != nullptr) {
      m_send->onAccept(msg);
    }
  }
  void windowUpdate(const WindowUpdateMsg &msg) override
  {
    if (m_send != nullptr) {
      m_send->onWindowUpdate(msg);
    }
  }
  void fileCancel(const FileCancelMsg &msg) override
  {
    if (m_receive != nullptr) {
      m_receive->onCancel(msg);
    }
    if (m_send != nullptr) {
      m_send->onCancel(msg);
    }
  }
  void fileChunk(const FileChunkMsg &msg) override
  {
    if (m_receive != nullptr) {
      m_receive->onChunk(msg);
    }
  }
  void fileAck(const FileAckMsg &msg) override
  {
    if (m_send != nullptr) {
      m_send->onAck(msg);
    }
  }
  void fileDataEnd(const FileDataEndMsg &msg) override
  {
    if (m_receive != nullptr) {
      m_receive->onDataEnd(msg);
    }
  }
  void fileResult(const FileResultMsg &msg) override
  {
    if (m_send != nullptr) {
      m_send->onResult(msg);
    }
  }

private:
  FileReceiveEndpoint *m_receive = nullptr;
  FileSendEndpoint *m_send = nullptr;
};

} // namespace deskflow::filetransfer
