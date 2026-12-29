/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "deskflow/filetransfer/FileMessages.h"

namespace deskflow::filetransfer {

/**
 * @brief FileMessageSink is where a session layer of file transfer sends its
 * messages to the peer. The method names are those of the send methods of
 * ServerProxy1_10 and ClientProxy1_10, so ProxyFileMessageSink wraps either
 * without a line of its own in the proxy.
 */
class FileMessageSink
{
public:
  FileMessageSink() = default;
  FileMessageSink(const FileMessageSink &) = delete;
  FileMessageSink(FileMessageSink &&) = delete;
  virtual ~FileMessageSink() = default;

  FileMessageSink &operator=(const FileMessageSink &) = delete;
  FileMessageSink &operator=(FileMessageSink &&) = delete;

  virtual void sendFileOffer(const FileOfferMsg &msg) = 0;
  virtual void sendFileAccept(const FileAcceptMsg &msg) = 0;
  virtual void sendFileQuery(const FileQueryMsg &msg) = 0;
  virtual void sendFileList(const FileListMsg &msg) = 0;
  virtual void sendSwitchPause(const SwitchPauseMsg &msg) = 0;
  virtual void sendWindowUpdate(const WindowUpdateMsg &msg) = 0;
  virtual void sendFileCancel(const FileCancelMsg &msg) = 0;
  virtual void sendFileChunk(const FileChunkMsg &msg) = 0;
  virtual void sendFileAck(const FileAckMsg &msg) = 0;
  virtual void sendFileDataEnd(const FileDataEndMsg &msg) = 0;
  virtual void sendFileResult(const FileResultMsg &msg) = 0;
};

/**
 * @brief ProxyFileMessageSink sends through the send methods of a 1.10 proxy.
 * The proxy is not owned and must live as long as this sink.
 */
template <typename Proxy> class ProxyFileMessageSink : public FileMessageSink
{
public:
  explicit ProxyFileMessageSink(Proxy &proxy) : m_proxy(proxy)
  {
  }

  void sendFileOffer(const FileOfferMsg &msg) override
  {
    m_proxy.sendFileOffer(msg);
  }
  void sendFileAccept(const FileAcceptMsg &msg) override
  {
    m_proxy.sendFileAccept(msg);
  }
  void sendFileQuery(const FileQueryMsg &msg) override
  {
    m_proxy.sendFileQuery(msg);
  }
  void sendFileList(const FileListMsg &msg) override
  {
    m_proxy.sendFileList(msg);
  }
  void sendSwitchPause(const SwitchPauseMsg &msg) override
  {
    m_proxy.sendSwitchPause(msg);
  }
  void sendWindowUpdate(const WindowUpdateMsg &msg) override
  {
    m_proxy.sendWindowUpdate(msg);
  }
  void sendFileCancel(const FileCancelMsg &msg) override
  {
    m_proxy.sendFileCancel(msg);
  }
  void sendFileChunk(const FileChunkMsg &msg) override
  {
    m_proxy.sendFileChunk(msg);
  }
  void sendFileAck(const FileAckMsg &msg) override
  {
    m_proxy.sendFileAck(msg);
  }
  void sendFileDataEnd(const FileDataEndMsg &msg) override
  {
    m_proxy.sendFileDataEnd(msg);
  }
  void sendFileResult(const FileResultMsg &msg) override
  {
    m_proxy.sendFileResult(msg);
  }

private:
  Proxy &m_proxy;
};

} // namespace deskflow::filetransfer
