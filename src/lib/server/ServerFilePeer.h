/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#pragma once

#include "deskflow/filetransfer/FileMessageRouter.h"
#include "server/ServerFileTransferManager.h"

#include <QString>

#include <cstdint>
#include <memory>

namespace deskflow::server {

/**
 * @brief ServerFilePeer is the file transfer state of one connection of the
 * server: the router the proxy hands its parsed messages to, and the two
 * endpoints of that connection. A peer below 1.10 has a name and no endpoints.
 *
 * The object is used on the thread of its manager. Its port is detached and
 * its transfers ended by close(), which the manager calls before it forgets
 * the peer; the destructor does it for a peer that was never closed.
 */
class ServerFilePeer
{
public:
  /**
   * @param key is the proxy; it tells the manager which peer reported.
   * @param port is null for a peer that does not speak 1.10.
   */
  ServerFilePeer(
      ServerFileTransferManager &owner, const void *key, QString name, int minorVersion,
      std::unique_ptr<FilePeerPort> port
  );
  ServerFilePeer(const ServerFilePeer &) = delete;
  ServerFilePeer &operator=(const ServerFilePeer &) = delete;
  ~ServerFilePeer();

  /// close ends the transfers without a message to the peer and takes the
  /// router back from the proxy. The reports the endpoints raise are made.
  void close();

  const void *key() const
  {
    return m_key;
  }
  const QString &name() const
  {
    return m_name;
  }
  int minorVersion() const
  {
    return m_minor;
  }
  /// bound tells whether the peer has endpoints.
  bool bound() const
  {
    return m_port != nullptr;
  }
  /// port is where this end sends; only for a bound peer.
  FilePeerPort &port() const
  {
    return *m_port;
  }
  /// router is what the proxy hands its parsed file messages to.
  ClientProxyFileMessages &router() const;
  proto::FileReceiveEndpoint *receive() const
  {
    return m_receive.get();
  }
  proto::FileSendEndpoint *send() const
  {
    return m_send.get();
  }
  /// isAskRefused tells whether the manager refused the offer \p wireId
  /// because this computer asks first.
  bool isAskRefused(uint32_t wireId) const
  {
    return m_askRefused == wireId;
  }
  void setAskRefused(uint32_t wireId)
  {
    m_askRefused = wireId;
  }

  /// @name what the router hands over
  //@{
  void takeOffer(const proto::FileOfferMsg &msg);
  /// takeQuery answers the target list to this peer.
  void takeQuery() const;
  /// takePause applies a switch pause of \p leaseSeconds.
  void takePause(uint16_t leaseSeconds) const;
  //@}

private:
  class Router;

  /// @name reports of the endpoints, each bound to this connection
  //@{
  void reportProgress(bool sending, uint32_t wireId, uint64_t done, uint64_t total) const;
  void reportFinished(bool sending, uint32_t wireId, const QString &finalName) const;
  void reportCancelled(bool sending, uint32_t wireId) const;
  void reportFailed(bool sending, uint32_t wireId, proto::FileFailure failure, uint32_t detail) const;
  void reportRefused(uint32_t wireId, uint8_t answer, const QString &name);
  //@}

  ServerFileTransferManager &m_owner;
  const void *m_key;
  const QString m_name;
  const int m_minor;
  /// m_port is declared before what writes through it, so it is the last to
  /// go: the endpoints and the router are reached through it.
  std::unique_ptr<FilePeerPort> m_port;
  std::unique_ptr<Router> m_router;
  std::unique_ptr<proto::FileReceiveEndpoint> m_receive;
  std::unique_ptr<proto::FileSendEndpoint> m_send;
  uint32_t m_askRefused = 0;
  bool m_closed = false;
};

inline void ServerFilePeer::reportProgress(bool sending, uint32_t wireId, uint64_t done, uint64_t total) const
{
  m_owner.reportProgress(m_key, sending, wireId, done, total);
}

inline void ServerFilePeer::reportFinished(bool sending, uint32_t wireId, const QString &finalName) const
{
  m_owner.reportFinished(m_key, sending, wireId, finalName);
}

inline void ServerFilePeer::reportCancelled(bool sending, uint32_t wireId) const
{
  m_owner.reportCancelled(m_key, sending, wireId);
}

inline void
ServerFilePeer::reportFailed(bool sending, uint32_t wireId, proto::FileFailure failure, uint32_t detail) const
{
  m_owner.reportFailed(m_key, sending, wireId, failure, detail);
}

inline void ServerFilePeer::reportRefused(uint32_t wireId, uint8_t answer, const QString &name)
{
  const bool asked = isAskRefused(wireId);
  setAskRefused(0);
  m_owner.reportRefused(m_key, wireId, answer, name, asked);
}

} // namespace deskflow::server
