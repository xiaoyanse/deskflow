/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "server/ServerFileTransferGlue.h"
#include "server/ServerFileLayout.h"

#include "base/CoreThreadCommand.h"
#include "base/Event.h"
#include "base/EventQueueTimer.h"
#include "base/IEventQueue.h"
#include "common/IpcPayload.h"
#include "deskflow/filetransfer/FileMessageSink.h"
#include "deskflow/ipc/CoreIpcServer.h"
#include "server/BaseClientProxy.h"
#include "deskflow/clipboardpaste/PasteFeature.h"

#include "server/ClientProxy1_0.h"
#include "server/ClientProxy1_12.h"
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
#include <vector>

namespace deskflow::server {

namespace {

namespace paste = ::deskflow::clipboardpaste;

//! How often the timeouts of the endpoints are checked.
constexpr double kTickSeconds = 1.0;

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
    // the receivers stand before the gates close
    if (auto *latest = dynamic_cast<ClientProxy1_12 *>(&m_proxy)) {
      latest->setPasteMessages(nullptr);
    }
    m_proxy.setFileMessages(nullptr);
    m_proxy.setFileTransferEnabled(false);
  }

  proto::FileMessageSink &out() override
  {
    return m_sink;
  }

  // the messages of a paste go out only over a 1.12 connection with the
  // feature on, which the proxy checks itself
  bool pasteRequest(const paste::PasteRequestMsg &msg) override
  {
    auto *latest = dynamic_cast<ClientProxy1_12 *>(&m_proxy);
    if (latest == nullptr || !paste::wireCarriesPaste(latest->peerMinorVersion())) {
      return false;
    }
    paste::encode(*latest->getStream(), msg);
    return true;
  }

  bool pasteInvalid(const paste::PasteInvalidMsg &msg) override
  {
    auto *latest = dynamic_cast<ClientProxy1_12 *>(&m_proxy);
    if (latest == nullptr || !paste::wireCarriesPaste(latest->peerMinorVersion())) {
      return false;
    }
    latest->sendPasteInvalid(msg);
    return true;
  }

private:
  ClientProxy1_10 &m_proxy;
  proto::ProxyFileMessageSink<ClientProxy1_10> m_sink;
};

/**
 * @brief postCommand carries \p work to the glue as a command of the event
 * queue. The glue is reached through the keep-alive, so a command that is
 * still queued when the glue is gone does nothing.
 */
void postCommand(
    IEventQueue &events, const std::weak_ptr<int> &alive, ServerFileTransferGlue *glue,
    const std::function<void(ServerFileTransferGlue &)> &work
)
{
  CoreThreadCommand::post(events, glue, [alive, glue, work] {
    if (const auto keep = alive.lock()) {
      work(*glue);
    }
  });
}

} // namespace

std::unique_ptr<FilePeerPort> makeProxyFilePeerPort(ClientProxy1_10 &proxy)
{
  return std::make_unique<ProxyFilePeerPort>(proxy);
}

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
  if (!environment.placesOf) {
    // the layout is read here, on the event thread, and nowhere else
    environment.placesOf = [slot, primaryName](const QStringList &names) {
      QList<payload::FileTargetPlace> places;
      if (*slot != nullptr && (*slot)->getConfig() != nullptr) {
        places = placesFrom(*(*slot)->getConfig(), primaryName, names);
      }
      return places;
    };
    if (!environment.localPlacesOf) {
      environment.localPlacesOf = [slot, primaryName](const QStringList &targets) {
        const auto *server = *slot;
        if (server == nullptr || server->getConfig() == nullptr) {
          return QList<payload::FileTargetPlace>{};
        }
        std::vector<std::string> connected;
        server->getClients(connected);
        return localPlacesFrom(*server->getConfig(), primaryName, targets, connected);
      };
    }
  }
  if (!environment.clipboardReference) {
    environment.clipboardReference = [slot](ClipboardID id) {
      return *slot != nullptr ? (*slot)->clipboardFileReference(id) : std::string();
    };
  }
  if (!environment.clipboardOwner) {
    environment.clipboardOwner = [slot](ClipboardID id) {
      return *slot != nullptr ? (*slot)->clipboardOwnerName(id) : std::string();
    };
  }
  // the engine of the product reports back as commands for this object
  fillProductEnvironment(environment, m_events, this);
  m_manager = std::make_unique<ServerFileTransferManager>(primaryName, std::move(environment));

  // the commands of the GUI, and what the send engine reports, arrive here
  m_events.addHandler(EventTypes::CoreThreadCommand, this, [this](const Event &event) { onCommand(event); });
  m_timer = m_events.newTimer(kTickSeconds, this);
  m_events.addHandler(EventTypes::Timer, this, [this](const auto &) { m_manager->tick(); });
}

ServerFileTransferGlue::~ServerFileTransferGlue()
{
  // the keep-alive ends first, so a command that is still queued does nothing
  m_alive.reset();
  detach();
  m_events.removeHandler(EventTypes::Timer, this);
  m_events.deleteTimer(m_timer);
  m_events.removeHandler(EventTypes::CoreThreadCommand, this);
  for (const auto &connection : m_connections) {
    QObject::disconnect(connection);
  }
}

void ServerFileTransferGlue::onCommand(const Event &event)
{
  static_cast<CoreThreadCommand *>(event.getDataObject())->run();
}

void ServerFileTransferGlue::attach(Server &server)
{
  detach();
  m_server = &server;
  *m_serverSlot = &server;
  m_server->setPeerObserver(this);
  bindPaste(server);
}

void ServerFileTransferGlue::bindPaste(Server &server)
{
  m_manager->setPasteSource(&server.pasteSource());
  // the keys are told to the manager on this thread, where it is used
  server.setPasteKeyObserver([this](KeyID keyId, KeyModifierMask mask, bool down) {
    m_manager->noteLocalKey(keyId, mask, down);
  });
}

void ServerFileTransferGlue::detach()
{
  if (m_server != nullptr) {
    // the manager takes nothing of the server from here on
    m_manager->setPasteSource(nullptr);
    m_server->setPasteKeyObserver(nullptr);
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
  // Direct: each lambda runs where the signal is raised, the thread of the
  // IPC server, and only posts a command. What a lambda needs is held by
  // value: this object is never touched where a command arrives.
  const auto direct = Qt::DirectConnection;
  const auto post = [events = &m_events, alive = m_alive,
                     target = this](const std::function<void(ServerFileTransferGlue &)> &work) {
    postCommand(*events, alive, target, work);
  };

  m_connections.append(
      QObject::connect(
          &ipc, &CoreIpcServer::fileSettingsReceived, this,
          [post](const proto::FileSettings &settings) {
            post([settings](ServerFileTransferGlue &glue) { glue.applySettings(settings); });
          },
          direct
      )
  );
  m_connections.append(
      QObject::connect(
          &ipc, &CoreIpcServer::fileSendRequested, this,
          [post](const payload::FileSend &file) {
            post([file](ServerFileTransferGlue &glue) { glue.sendFile(file.target, file.path); });
          },
          direct
      )
  );
  m_connections.append(
      QObject::connect(
          &ipc, &CoreIpcServer::fileCancelRequested, this,
          [post](quint32 id) { post([id](ServerFileTransferGlue &glue) { glue.cancelFile(id); }); }, direct
      )
  );
  m_connections.append(
      QObject::connect(
          &ipc, &CoreIpcServer::fileTargetsRequested, this,
          [post] { post([](ServerFileTransferGlue &glue) { glue.requestTargets(); }); }, direct
      )
  );
  m_connections.append(
      QObject::connect(
          &ipc, &CoreIpcServer::fileReceiveReplyRequested, this,
          [post](quint32 id, bool accept) {
            post([id, accept](ServerFileTransferGlue &glue) { glue.replyFileReceive(id, accept); });
          },
          direct
      )
  );
  m_connections.append(
      QObject::connect(
          &ipc, &CoreIpcServer::switchPauseRequested, this,
          [post](int seconds) { post([seconds](ServerFileTransferGlue &glue) { glue.setSwitchPause(seconds); }); },
          direct
      )
  );

  // The settings the GUI pushed before anyone listened are kept by the IPC
  // server, on its own thread. That thread reads them out and hands them
  // over; this thread never reads them. Until the GUI pushes any, the startup
  // seed of the settings file is applied instead: through the same command.
  //
  // The keep-alive is held weakly here: this call waits on the thread of the
  // IPC server until its event loop runs, which can be after this object is
  // long gone. Held strongly it would keep the keep-alive alive past the
  // destructor, and the command would then run on whatever is at this address.
  QMetaObject::invokeMethod(
      &ipc,
      [events = &m_events, alive = std::weak_ptr<int>(m_alive), target = this, &ipc] {
        const proto::FileSettings settings = ipc.hasFileSettings() ? ipc.fileSettings() : proto::startupSettings();
        postCommand(*events, alive, target, [settings](ServerFileTransferGlue &glue) {
          glue.applySettings(settings);
        });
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
    port = makeProxyFilePeerPort(*proxy);
  }
  const auto *base = dynamic_cast<ClientProxy1_0 *>(client);
  const int minor = base != nullptr ? base->peerMinorVersion() : ClientProxy1_0::kPeerVersionUnknown;
  m_manager->addPeer(client, QString::fromStdString(canonicalName), minor, std::move(port));
  // a proxy of 1.12 hands its paste requests to the peer it named
  if (auto *latest = dynamic_cast<ClientProxy1_12 *>(client)) {
    latest->setPasteMessages(m_manager->peerPasteMessages(client));
  }
}

void ServerFileTransferGlue::peerRemoved(BaseClientProxy *client)
{
  // a copy that was made is not trusted after a peer went away: nothing that
  // holds its reference may pull the file any more
  if (m_server != nullptr) {
    m_server->invalidatePasteSource();
  }
  m_manager->removePeer(client);
}

void ServerFileTransferGlue::applySettings(const proto::FileSettings &settings)
{
  // the switch is read by the proxies at each send, so it is set first
  // the paste is part of the file transfer: both switches have to be on
  const bool wasOn = paste::isEnabled() && m_manager->isEnabled();
  paste::setEnabled(settings.pasteEnabled);
  if (wasOn && !(settings.pasteEnabled && settings.enabled)) {
    // S4 and G6: the paste that runs ends, and no reference is left to paste
    m_manager->pasteFeatureOff();
    if (m_server != nullptr) {
      m_server->clearFileReferences();
    }
  }
  m_manager->applySettings(settings);

  // the switch is read where the keys are grabbed too: a change is put in
  // effect now, not at the next change of computer
  if (wasOn != (paste::isEnabled() && m_manager->isEnabled()) && m_server != nullptr) {
    m_server->updatePasteKeyGrab();
  }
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
  m_manager->replyFileReceive(id, accept);
}

void ServerFileTransferGlue::setSwitchPause(int seconds)
{
  m_manager->setSwitchPause(seconds);
}

void ServerFileTransferGlue::post(std::function<void()> work)
{
  const std::weak_ptr<int> alive = m_alive;
  CoreThreadCommand::post(m_events, this, [alive, work = std::move(work)] {
    if (const auto keep = alive.lock()) {
      work();
    }
  });
}

} // namespace deskflow::server
