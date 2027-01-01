/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

/**
 * @file ServerFilePeer.cpp
 * @brief The connection state of the server's file transfer manager: the
 * router that receives what the proxy parsed, and the two endpoints.
 */

#include "server/ServerFilePeer.h"

#include <QString>

#include <cstdint>
#include <functional>
#include <memory>
#include <utility>

namespace deskflow::server {

namespace {

namespace paste = ::deskflow::clipboardpaste;

/**
 * @brief PeerRouter is the receiver of the parsed messages of one connection.
 * The messages of the transfers go to the endpoints; the three the template
 * leaves open go to the callbacks, which know the peer. A message that
 * belongs to a transfer relayed through this computer goes to a relay and to
 * no endpoint.
 */
class PeerRouter : public proto::FileMessageRouter<ClientProxyFileMessages>
{
public:
  std::function<void(const proto::FileOfferMsg &)> onOffer;
  std::function<void()> onQuery;
  std::function<void(uint16_t)> onPause;
  std::function<bool(RelayMessage)> onRelay;
  std::function<bool(uint32_t)> onCancel;

  template <typename Msg> bool relayed(const Msg &msg)
  {
    return onRelay && onRelay(RelayMessage(msg));
  }

  void fileOffer(const proto::FileOfferMsg &msg) override
  {
    onOffer(msg);
  }

  // an offer held for an answer of the user owns its number: its cancel
  // ends the request and reaches no endpoint, which knows nothing of it
  void fileCancel(const proto::FileCancelMsg &msg) override
  {
    if (onCancel && onCancel(msg.transferId)) {
      return;
    }
    if (!relayed(msg)) {
      proto::FileMessageRouter<ClientProxyFileMessages>::fileCancel(msg);
    }
  }

  // the relay is asked first: a relayed transfer owns its number on that
  // connection, whatever an endpoint would make of the same number
  void fileAccept(const proto::FileAcceptMsg &msg) override
  {
    if (!relayed(msg)) {
      proto::FileMessageRouter<ClientProxyFileMessages>::fileAccept(msg);
    }
  }
  void windowUpdate(const proto::WindowUpdateMsg &msg) override
  {
    if (!relayed(msg)) {
      proto::FileMessageRouter<ClientProxyFileMessages>::windowUpdate(msg);
    }
  }
  void fileChunk(const proto::FileChunkMsg &msg) override
  {
    if (!relayed(msg)) {
      proto::FileMessageRouter<ClientProxyFileMessages>::fileChunk(msg);
    }
  }
  void fileAck(const proto::FileAckMsg &msg) override
  {
    if (!relayed(msg)) {
      proto::FileMessageRouter<ClientProxyFileMessages>::fileAck(msg);
    }
  }
  void fileDataEnd(const proto::FileDataEndMsg &msg) override
  {
    if (!relayed(msg)) {
      proto::FileMessageRouter<ClientProxyFileMessages>::fileDataEnd(msg);
    }
  }
  void fileResult(const proto::FileResultMsg &msg) override
  {
    if (!relayed(msg)) {
      proto::FileMessageRouter<ClientProxyFileMessages>::fileResult(msg);
    }
  }

  void fileQuery(const proto::FileQueryMsg &) override
  {
    onQuery();
  }

  void fileList(const proto::FileListMsg &) override
  {
    // the primary never asks, so a list it is sent is noise
  }

  void switchPause(const proto::SwitchPauseMsg &msg) override
  {
    onPause(msg.leaseSeconds);
  }
};

} // namespace

/**
 * @brief The router of one peer: a PeerRouter bound to this connection.
 */
class ServerFilePeer::Router : public PeerRouter, public paste::ClientProxyPasteMessages
{
public:
  explicit Router(ServerFilePeer &peer)
  {
    onOffer = [&peer](const proto::FileOfferMsg &msg) { peer.takeOffer(msg); };
    onQuery = [&peer] { peer.takeQuery(); };
    onPause = [&peer](uint16_t leaseSeconds) { peer.takePause(leaseSeconds); };
    onRelay = [&peer](const RelayMessage &msg) { return peer.relayMessage(msg); };
    onCancel = [&peer](uint32_t wireId) { return peer.takeCancel(wireId); };
    m_owner = &peer.manager();
    m_key = peer.key();
  }

  // a paste request names its connection by where it arrived
  void pasteRequest(const paste::PasteRequestMsg &msg) override
  {
    m_owner->onPasteRequest(m_key, msg);
  }

  // and so does the refusal of one: it answers the request the manager sent
  void pasteInvalid(const paste::PasteInvalidMsg &msg) override
  {
    m_owner->onPasteInvalid(m_key, msg);
  }

private:
  ServerFileTransferManager *m_owner = nullptr;
  const void *m_key = nullptr;
};

ServerFilePeer::ServerFilePeer(
    ServerFileTransferManager &owner, const void *key, QString name, int minorVersion,
    std::unique_ptr<FilePeerPort> port
)
    : m_owner(owner),
      m_key(key),
      m_name(std::move(name)),
      m_minor(minorVersion),
      m_port(std::move(port))
{
  if (m_port == nullptr) {
    return;
  }
  auto &out = m_port->out();
  m_router = std::make_unique<Router>(*this);
  m_receive = std::make_unique<proto::FileReceiveEndpoint>(out, nullptr, owner.clock());
  m_send = std::make_unique<proto::FileSendEndpoint>(out, nullptr, owner.clock());
  // what this computer offers starts at kPrimaryFirstWireId, above the numbers
  // the peer gives the uploads of its own
  m_send->noteWireId(kPrimaryFirstWireId - 1);

  proto::ReceiveReports receive;
  receive.progress = [this](uint32_t id, uint64_t done, uint64_t total) { reportProgress(false, id, done, total); };
  receive.finished = [this](uint32_t id, const QString &name) { reportFinished(false, id, name); };
  receive.cancelled = [this](uint32_t id) { reportCancelled(false, id); };
  receive.failed = [this](uint32_t id, proto::FileFailure failure, uint32_t detail) {
    reportFailed(false, id, failure, detail);
  };
  receive.offerRefused = [this](uint32_t id, uint8_t answer, const QString &name) { reportRefused(id, answer, name); };
  m_receive->setReports(receive);

  proto::SendReports send;
  send.progress = [this](uint32_t id, uint64_t done, uint64_t total) { reportProgress(true, id, done, total); };
  send.finished = [this](uint32_t id, const QString &name) { reportFinished(true, id, name); };
  send.cancelled = [this](uint32_t id) { reportCancelled(true, id); };
  send.failed = [this](uint32_t id, proto::FileFailure failure, uint32_t detail) {
    reportFailed(true, id, failure, detail);
  };
  send.asked = [this](uint32_t id) { reportAsked(id); };
  m_send->setReports(send);

  m_router->setEndpoints(m_receive.get(), m_send.get());
  // last, so no message can arrive before the endpoints can take it
  m_port->attach(*m_router);
}

ServerFilePeer::~ServerFilePeer()
{
  close();
}

void ServerFilePeer::close()
{
  if (m_closed) {
    return;
  }
  m_closed = true;
  // the endpoints send nothing once they are aborted; the reports they
  // raise still reach the manager, which knows this peer until close returns
  if (m_send != nullptr) {
    m_send->abort();
  }
  if (m_receive != nullptr) {
    m_receive->abort();
  }
  if (m_port != nullptr) {
    m_port->detach();
  }
}

ClientProxyFileMessages &ServerFilePeer::router() const
{
  return *m_router;
}

void ServerFilePeer::takeOffer(const proto::FileOfferMsg &msg)
{
  m_owner.onPeerOffer(m_key, msg);
}

bool ServerFilePeer::takeCancel(uint32_t wireId) const
{
  return m_owner.takeCancel(m_key, wireId);
}

void ServerFilePeer::takeQuery() const
{
  m_owner.answerQuery(m_key);
}

void ServerFilePeer::takePause(uint16_t leaseSeconds) const
{
  m_owner.applyPeerPause(m_key, leaseSeconds);
}

} // namespace deskflow::server
