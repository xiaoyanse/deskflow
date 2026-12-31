/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#pragma once

#include "ServerFileRelayFixture.h"

#include <QString>

#include <cstdint>
#include <memory>
#include <string>

//! Test support code; not part of any shipped library.
namespace deskflow::test::relay {

/**
 * @brief SenderEnd is the sending end of a peer of 1.11, as a test drives it:
 * a send endpoint with the sender of the fixture, whose outlet is the router
 * of that peer. What the primary writes to the peer is kept in seen and
 * reaches the endpoint by deliver().
 */
class SenderEnd
{
public:
  class In : public SilentSink
  {
  public:
    explicit In(FileSendEndpoint &send) : m_send(send)
    {
    }
    void sendFileAccept(const FileAcceptMsg &msg) override
    {
      m_send.onAccept(msg);
    }
    void sendWindowUpdate(const WindowUpdateMsg &msg) override
    {
      m_send.onWindowUpdate(msg);
    }
    void sendFileCancel(const FileCancelMsg &msg) override
    {
      m_send.onCancel(msg);
    }
    void sendFileAck(const FileAckMsg &msg) override
    {
      m_send.onAck(msg);
    }
    void sendFileResult(const FileResultMsg &msg) override
    {
      m_send.onResult(msg);
    }

  private:
    FileSendEndpoint &m_send;
  };

  SenderEnd(ManagerWorld &world, TestFilePeerPort &port)
      : m_world(world),
        m_port(port),
        m_wire(*port.router),
        m_send(m_wire, nullptr, [this] { return m_world.now; }),
        m_in(m_send)
  {
    SendReports reports;
    reports.finished = [this](uint32_t, const QString &name) { outcome = "finished " + name.toStdString(); };
    reports.cancelled = [this](uint32_t) { outcome = "cancelled"; };
    reports.failed = [this](uint32_t, FileFailure failure, uint32_t detail) {
      outcome = "failed " + std::to_string(static_cast<int>(failure)) + " " + std::to_string(detail);
    };
    m_send.setReports(reports);
    m_send.setEngineFactory(fakeEngineFactory([this] { return m_world.now; }));
    m_send.setEnabled(true);
  }

  //! send offers a file called demo.txt with the body \p body to \p target.
  bool send(const QString &target, const std::string &body)
  {
    m_wire.offerTarget = target.toStdString();
    return m_send.sendFile(QStringLiteral("demo.txt"), body.size(), sourceOf(body));
  }

  //! deliver hands the endpoint everything the primary wrote to the peer.
  void deliver()
  {
    const auto bytes = m_port.sink.takeBytes();
    sendAll(bytes, seen);
    sendAll(bytes, m_in);
  }

  RecordingSink seen;
  std::string outcome;

private:
  ManagerWorld &m_world;
  TestFilePeerPort &m_port;
  ToRouter m_wire;
  FileSendEndpoint m_send;
  In m_in;
};

/**
 * @brief ReceiverEnd is the receiving end of a peer as a test drives it: a
 * receive endpoint that lands its files in the world, standing where the
 * peer's own endpoint is. take() hands it what the primary wrote to the
 * peer; reply() feeds what it answered back to the primary.
 */
class ReceiverEnd
{
public:
  class In : public SilentSink
  {
  public:
    explicit In(FileReceiveEndpoint &receive) : m_receive(receive)
    {
    }
    void sendFileOffer(const FileOfferMsg &msg) override
    {
      m_receive.onOffer(msg);
    }
    void sendFileCancel(const FileCancelMsg &msg) override
    {
      m_receive.onCancel(msg);
    }
    void sendFileChunk(const FileChunkMsg &msg) override
    {
      m_receive.onChunk(msg);
    }
    void sendWindowUpdate(const WindowUpdateMsg &msg) override
    {
      m_receive.onWindowUpdate(msg);
    }
    void sendFileDataEnd(const FileDataEndMsg &msg) override
    {
      m_receive.onDataEnd(msg);
    }

  private:
    FileReceiveEndpoint &m_receive;
  };

  explicit ReceiverEnd(ManagerWorld &world)
      : m_world(world),
        m_receive(out, nullptr, [this] { return m_world.now; }),
        m_in(m_receive)
  {
    m_receive.setSinkFactory([this] { return m_world.sink(); });
    m_receive.setEnabled(true);
  }

  //! take hands the endpoint what the primary wrote to the peer since.
  bool take(TestFilePeerPort &port)
  {
    const auto bytes = port.sink.takeBytes();
    sendAll(bytes, seen);
    return sendAll(bytes, m_in) != 0;
  }

  //! reply feeds what the endpoint answered to the router \p router.
  bool reply(ClientProxyFileMessages &router)
  {
    ToRouter toHost(router);
    return sendAll(out.takeBytes(), toHost) != 0;
  }

  RecordingSink seen;
  //! out is what the endpoint answered and reply() did not feed yet.
  RecordingSink out;

private:
  ManagerWorld &m_world;
  FileReceiveEndpoint m_receive;
  In m_in;
};

/**
 * @brief RelayWorld is a primary with two peers: alpha, whose sending end is
 * real, and beta, whose receiving end is real. The peers are 1.11.
 */
struct RelayWorld
{
  RelayWorld()
  {
    portA = world.connect(&world.a, QString("alpha"), 11);
    portB = world.connect(&world.b, QString("beta"), 11);
    sender = std::make_unique<SenderEnd>(world, *portA);
    receiver = std::make_unique<ReceiverEnd>(world);
  }

  //! settle hands each end what the other wrote until nothing moves.
  void settle()
  {
    for (int round = 0; round < 64; ++round) {
      const bool took = receiver->take(*portB);
      const bool answered = receiver->reply(*portB->router);
      const size_t seen = sender->seen.count();
      sender->deliver();
      if (!took && !answered && sender->seen.count() == seen) {
        return;
      }
    }
  }

  //! offer makes alpha offer \p body to beta and hands beta the offer.
  void offer(const std::string &body)
  {
    sender->send(QString("beta"), body);
    receiver->take(*portB);
  }

  //! accept feeds beta's acceptance of the running transfer to alpha, and
  //! alpha's first messages to beta.
  void accept()
  {
    receiver->reply(*portB->router);
    sender->deliver();
  }

  ManagerWorld world;
  TestFilePeerPort *portA = nullptr;
  TestFilePeerPort *portB = nullptr;
  std::unique_ptr<SenderEnd> sender;
  std::unique_ptr<ReceiverEnd> receiver;
};

} // namespace deskflow::test::relay
