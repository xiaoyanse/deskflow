/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "server/ServerFileTransferGlue.h"

#include "base/Event.h"
#include "base/EventQueueTimer.h"
#include "base/IEventQueue.h"
#include "base/Log.h"
#include "common/IpcPayload.h"
#include "deskflow/filetransfer/FileMessageSink.h"
#include "deskflow/ipc/CoreIpcServer.h"
#include "server/BaseClientProxy.h"
#include "server/ClientProxy1_0.h"
#include "server/ClientProxy1_10.h"
#include "server/Server.h"

#include <QMetaObject>
#include <QObject>
#include <QPointer>

#include <QtGlobal>

#include <functional>
#include <memory>
#include <string>
#include <utility>

namespace deskflow::server {

namespace {

//! How often the timeouts of the endpoints are checked.
constexpr double kTickSeconds = 1.0;

//! Carries one call to the event thread; freed with its event.
class CallData : public EventData
{
public:
  explicit CallData(std::function<void()> call) : m_call(std::move(call))
  {
    // do nothing
  }
  ~CallData() override = default;

  void run()
  {
    m_call();
  }

private:
  std::function<void()> m_call;
};

//! The event that hands a call to the event thread.
//! 待同步：the name of the generic event type of EventTypes.h is not here
//! yet; this line is the only one to change when it arrives.
constexpr auto kCallOnEventThread = EventTypes::RunOnEventThread;

/**
 * @brief ProxyFilePeerPort is the connection of a real 1.10 proxy: the proxy
 * is the receiver of its own parsed messages, and its send methods are the
 * outlet. The proxy is not owned and must live as long as the port.
 */
class ProxyFilePeerPort : public FilePeerPort
{
public:
  explicit ProxyFilePeerPort(ClientProxy1_10 &proxy) : m_proxy(proxy), m_sink(proxy)
  {
    // do nothing
  }

  void attach(ClientProxyFileMessages &router) override
  {
    // the receiver stands before the gate opens, so no message is lost
    m_proxy.setFileMessages(&router);
    m_proxy.setFileTransferEnabled(true);
  }

  void detach() override
  {
    m_proxy.setFileMessages(nullptr);
    m_proxy.setFileTransferEnabled(false);
  }

  proto::FileMessageSink &out() override
  {
    return m_sink;
  }

private:
  ClientProxy1_10 &m_proxy;
  proto::ProxyFileMessageSink<ClientProxy1_10> m_sink;
};

} // namespace

ServerFileTransferGlue::ServerFileTransferGlue(
    IEventQueue &events, const QString &primaryName, ServerFileEnvironment environment
)
    : m_events(events),
      m_serverSlot(std::make_shared<Server *>())
{

  // the callbacks of the environment are bound once, to a slot that holds
  // the server while one is attached
  const auto slot = m_serverSlot;
  if (!environment.setSwitchPaused) {
    environment.setSwitchPaused = [slot](double seconds) {
      if (*slot != nullptr) {
        (*slot)->setSwitchPaused(seconds);
      }
    };
  }
  if (!environment.neighbourSides) {
    environment.neighbourSides = [slot] { return *slot != nullptr ? (*slot)->getPrimaryNeighbourSides() : 0; };
  }
  fillProductEnvironment(environment);
  m_manager = std::make_unique<ServerFileTransferManager>(primaryName, std::move(environment));

  m_events.addHandler(kCallOnEventThread, this, [](const Event &event) {
    auto *call = static_cast<CallData *>(event.getDataObject());
    if (call != nullptr) {
      call->run();
    }
  });
  m_timer = m_events.newTimer(kTickSeconds, this);
  m_events.addHandler(EventTypes::Timer, this, [this](const auto &) { m_manager->tick(); });
}

ServerFileTransferGlue::~ServerFileTransferGlue()
{
  detach();
  m_events.removeHandler(EventTypes::Timer, this);
  m_events.removeHandler(kCallOnEventThread, this);
  if (m_timer != nullptr) {
    m_events.deleteTimer(m_timer);
  }
}

void ServerFileTransferGlue::attach(Server &server)
{
  detach();
  m_server = &server;
  *m_serverSlot = &server;
  m_server->setPeerObserver(this);
}

void ServerFileTransferGlue::detach()
{
  if (m_server != nullptr) {
    m_server->setPeerObserver(nullptr);
    m_server = nullptr;
  }
  *m_serverSlot = nullptr;
  // whatever was bound must not reach a proxy that is about to go
  m_manager->removeAllPeers();
}

void ServerFileTransferGlue::connectCommands(deskflow::core::ipc::CoreIpcServer &ipc)
{
  using deskflow::core::ipc::CoreIpcServer;
  using payload::FileSend;
  // Direct: the lambda runs on the thread of the IPC server and does nothing
  // there but hand the command over
  const auto direct = Qt::DirectConnection;
  QObject::connect(
      &ipc, &CoreIpcServer::fileSettingsReceived, this,
      [this](const proto::FileSettings &settings) { post([this, settings] { applySettings(settings); }); }, direct
  );
  QObject::connect(
      &ipc, &CoreIpcServer::fileSendRequested, this,
      [this](const FileSend &file) { post([this, file] { sendFile(file.target, file.path); }); }, direct
  );
  QObject::connect(
      &ipc, &CoreIpcServer::fileCancelRequested, this, [this](quint32 id) { post([this, id] { cancelFile(id); }); },
      direct
  );
  QObject::connect(
      &ipc, &CoreIpcServer::fileTargetsRequested, this, [this] { post([this] { requestTargets(); }); }, direct
  );
  QObject::connect(
      &ipc, &CoreIpcServer::fileReceiveReplyRequested, this,
      [this](quint32 id, bool accept) { post([this, id, accept] { replyFileReceive(id, accept); }); }, direct
  );
  QObject::connect(
      &ipc, &CoreIpcServer::switchPauseRequested, this,
      [this](int seconds) { post([this, seconds] { setSwitchPause(seconds); }); }, direct
  );

  // The settings the GUI pushed before anyone listened are kept by the IPC
  // server, on its own thread. That thread reads them out and hands them over;
  // this thread never reads them.
  // the guard keeps a glue that is long gone from being called
  const QPointer<ServerFileTransferGlue> self(this);
  QMetaObject::invokeMethod(
      &ipc,
      [self, &ipc] {
        if (self != nullptr) {
          const auto settings = ipc.fileSettings();
          self->post([self, settings] { self->applySettings(settings); });
        }
      },
      Qt::QueuedConnection
  );
}

void ServerFileTransferGlue::peerAdopted(BaseClientProxy *client, const std::string &canonicalName)
{
  // a proxy of 1.10 speaks for every version down to 1.9; the version tells
  // whether the peer at the other end knows the file messages
  auto *proxy = dynamic_cast<ClientProxy1_10 *>(client);
  std::unique_ptr<FilePeerPort> port;
  if (proxy != nullptr) {
    port = std::make_unique<ProxyFilePeerPort>(*proxy);
  }
  const auto *base = dynamic_cast<ClientProxy1_0 *>(client);
  const int minor = base != nullptr ? base->peerMinorVersion() : ClientProxy1_0::kPeerVersionUnknown;
  m_manager->addPeer(client, QString::fromStdString(canonicalName), minor, std::move(port));
}

void ServerFileTransferGlue::peerRemoved(BaseClientProxy *client)
{
  m_manager->removePeer(client);
}

void ServerFileTransferGlue::applySettings(const proto::FileSettings &settings)
{
  m_manager->applySettings(settings);
}

void ServerFileTransferGlue::sendFile(const QString &target, const QString &path)
{
  m_manager->sendFile(target, path);
}

void ServerFileTransferGlue::cancelFile(quint32 id)
{
  m_manager->cancel(id);
}

void ServerFileTransferGlue::requestTargets()
{
  m_manager->requestTargets();
}

void ServerFileTransferGlue::replyFileReceive(quint32 id, bool accept)
{
  // no offer is ever held back for an answer while there is no ask flow
  LOG_DEBUG("file receive reply (id: %u, accept: %d) has no request to answer", id, accept ? 1 : 0);
}

void ServerFileTransferGlue::setSwitchPause(int seconds)
{
  m_manager->setSwitchPause(seconds);
}

void ServerFileTransferGlue::post(std::function<void()> work)
{
  auto *call = new CallData(std::move(work)); // NOSONAR - owned by the event
  m_events.addEvent(Event(kCallOnEventThread, this, call));
}

} // namespace deskflow::server
