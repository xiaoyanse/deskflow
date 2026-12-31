/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#pragma once

#include "client/ServerProxy1_10.h"
#include "deskflow/filetransfer/FileReceiveEndpoint.h"
#include "deskflow/filetransfer/FileSendEndpoint.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <utility>

namespace deskflow::client {

using filetransfer::Clock;
using filetransfer::FileMessageSink;
using filetransfer::FileReceiveEndpoint;
using filetransfer::FileSendEndpoint;
using filetransfer::SendEngineFactory;

/**
 * @brief FileTransferConnection is the file transfer side of one connection to
 * the server: the outlet into the proxy and the two endpoints of it.
 *
 * The proxy is not owned and must outlive this object. Everything here is
 * used on one thread. A connection is made for every proxy and never reused,
 * as the receive endpoint answers an offer only by an id above the highest it
 * answered, and ids start over on a new connection.
 */
class FileTransferConnection
{
public:
  using SetMessages = std::function<void(ServerProxyFileMessages *)>;
  using SetEnabled = std::function<void(bool)>;
  using SendPause = std::function<void(uint16_t)>;

  /**
   * @param out sends through the send methods of the proxy.
   * @param setMessages hands the receiver of the parsed messages to the proxy.
   * @param setEnabled opens and closes the gate of the proxy.
   * @param sendPause sends a switch pause through the proxy.
   */
  FileTransferConnection(
      std::unique_ptr<FileMessageSink> out, SetMessages setMessages, SetEnabled setEnabled, SendPause sendPause,
      SendEngineFactory engineFactory, Clock clock
  )
      : m_out(std::move(out)),
        m_setMessages(std::move(setMessages)),
        m_setEnabled(std::move(setEnabled)),
        m_sendPause(std::move(sendPause)),
        m_receive(*m_out, nullptr, clock),
        m_send(*m_out, std::move(engineFactory), std::move(clock))
  {
  }

  FileTransferConnection(const FileTransferConnection &) = delete;
  FileTransferConnection &operator=(const FileTransferConnection &) = delete;

  FileReceiveEndpoint &receive()
  {
    return m_receive;
  }
  FileSendEndpoint &send()
  {
    return m_send;
  }
  void setMessages(ServerProxyFileMessages *messages)
  {
    m_setMessages(messages);
  }
  void setEnabled(bool enabled)
  {
    m_setEnabled(enabled);
  }
  void sendPause(uint16_t seconds)
  {
    m_sendPause(seconds);
  }
  /// out is where this end writes to the server, for a message that is no
  /// transfer, such as the note that an offer is being asked about.
  FileMessageSink &out()
  {
    return *m_out;
  }

private:
  // The outlet goes first, so it is the last to go: the endpoints refer to it.
  std::unique_ptr<FileMessageSink> m_out;
  const SetMessages m_setMessages;
  const SetEnabled m_setEnabled;
  const SendPause m_sendPause;
  FileReceiveEndpoint m_receive;
  FileSendEndpoint m_send;
};

} // namespace deskflow::client
