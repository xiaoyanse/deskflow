/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#pragma once

#include "deskflow/filetransfer/FileMessageRouter.h"
#include "deskflow/filetransfer/FileWireIds.h"
#include "server/ServerFileRelay.h"
#include "server/ServerFileTransferManager.h"

#include <QString>

#include <cstdint>
#include <memory>
#include <utility>

namespace deskflow::server {

// the band of the primary lives with the wire ids of the file transfer
using filetransfer::kPrimaryFirstWireId;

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
  /// The manager of this peer; it takes what the router hands over.
  ServerFileTransferManager &manager() const
  {
    return m_owner;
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
  /// at the end of a request of the ask flow: the user said no, nobody
  /// answered, or the offer was one too many.
  bool isAskRefused(uint32_t wireId) const
  {
    return m_askRefused == wireId;
  }
  void setAskRefused(uint32_t wireId)
  {
    m_askRefused = wireId;
  }
  /// lastPasteRequestId is the number the last paste request to this peer
  /// went out with, 0 if none did.
  uint32_t lastPasteRequestId() const
  {
    return m_lastPasteRequestId;
  }
  void notePasteRequestId(uint32_t id)
  {
    m_lastPasteRequestId = id;
  }

  /// @name offers refused because the feature is off
  /// A peer that keeps offering while the feature is off gets every offer
  /// answered, but the GUI is told at most once in kPolicyRefusalReportSeconds: a report per offer would flood it and spend
  /// its numbers for nothing.
  //@{
  /// notePolicyRefusal counts an offer refused at \p now and tells whether
  /// this one is to be reported.
  bool notePolicyRefusal(double now);
  /// takePolicyRefusals is how many were counted since the last report, and
  /// counts from zero again.
  uint32_t takePolicyRefusals();
  //@}

  /// @name what the router hands over
  //@{
  void takeOffer(const proto::FileOfferMsg &msg);
  /// takeQuery answers the target list to this peer.
  void takeQuery() const;
  /// takePause applies a switch pause of \p leaseSeconds.
  void takePause(uint16_t leaseSeconds) const;
  /// takeCancel hands over the cancel of the offer \p wireId.
  /// @return true when an ask request of that offer ended by it.
  bool takeCancel(uint32_t wireId) const;
  //@}

  /// relayMessage hands \p msg, which the proxy parsed on this connection,
  /// to the relays of the manager.
  /// @return false when no relayed transfer is its.
  bool relayMessage(const RelayMessage &msg) const
  {
    return m_owner.relayMessage(m_key, msg);
  }

private:
  class Router;

  /// @name reports of the endpoints, each bound to this connection
  //@{
  void reportProgress(bool sending, uint32_t wireId, uint64_t done, uint64_t total) const;
  void reportFinished(bool sending, uint32_t wireId, const QString &finalName) const;
  void reportCancelled(bool sending, uint32_t wireId) const;
  void reportFailed(bool sending, uint32_t wireId, proto::FileFailure failure, uint32_t detail) const;
  void reportAsked(uint32_t wireId) const;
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
  uint32_t m_lastPasteRequestId = 0;
  uint32_t m_policyRefusals = 0;
  double m_policyRefusalAt = 0.0;
  bool m_policyReported = false;
  bool m_closed = false;
};

inline bool ServerFilePeer::notePolicyRefusal(double now)
{
  ++m_policyRefusals;
  // the first refusal is news, whatever the clock says
  const bool due = !m_policyReported || now - m_policyRefusalAt >= kPolicyRefusalReportSeconds;
  if (due) {
    m_policyReported = true;
    m_policyRefusalAt = now;
  }
  return due;
}

inline uint32_t ServerFilePeer::takePolicyRefusals()
{
  return std::exchange(m_policyRefusals, 0);
}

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

inline void ServerFilePeer::reportAsked(uint32_t wireId) const
{
  m_owner.reportAsked(m_key, wireId);
}

inline void ServerFilePeer::reportRefused(uint32_t wireId, uint8_t answer, const QString &name)
{
  const bool asked = isAskRefused(wireId);
  setAskRefused(0);
  m_owner.reportRefused(m_key, wireId, answer, name, asked);
}

} // namespace deskflow::server
