/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "client/FileTransferCoreBinding.h"

#include "base/CoreThreadCommand.h"
#include "base/Event.h"
#include "client/Client.h"
#include "client/FileTransferIpcBridge.h"
#include "client/FileTransferProductDeps.h"
#include "client/ServerProxy1_10.h"
#include "client/ServerProxy1_11.h"
#include "common/Settings.h"
#include "deskflow/clipboardpaste/PasteFeature.h"
#include "deskflow/filetransfer/FileEventQueueSendEngine.h"
#include "deskflow/ipc/CoreIpcServer.h"

#include <QObject>

#include <type_traits>
#include <utility>

namespace deskflow::client {

namespace {

constexpr double kTickSeconds = 1.0;
const QString kDefaultPeerName = QStringLiteral("server");

//! peerName names the server the client is connected to.
QString peerName(Client &client)
{
  const auto &address = client.getServerAddress();
  const auto host = QString::fromStdString(address.getHostname());
  if (!host.isEmpty()) {
    return host;
  }
  const auto setting = Settings::value(Settings::Client::RemoteHost).toString();
  return setting.isEmpty() ? kDefaultPeerName : setting;
}

} // namespace

FileTransferCoreBinding::FileTransferCoreBinding(IEventQueue &events, ManagerDeps deps)
    : m_events(events),
      m_manager(std::move(deps), guiReports())
{
  // The switch of the paste is what the settings hold until the GUI pushes
  // them; a settings source that has none leaves it off.
  clipboardpaste::setEnabled(Settings::value(Settings::FileTransfer::PasteEnabled).toBool());
  m_events.addHandler(EventTypes::CoreThreadCommand, this, [this](const Event &event) { onCommand(event); });
  m_timer = m_events.newTimer(kTickSeconds, this);
  m_events.addHandler(EventTypes::Timer, this, [this](const Event &event) { onTick(event); });
}

FileTransferCoreBinding::~FileTransferCoreBinding()
{
  // The keep-alive ends first, so a command that is still queued does nothing.
  m_alive.reset();
  m_events.removeHandler(EventTypes::Timer, this);
  m_events.deleteTimer(m_timer);
  m_events.removeHandler(EventTypes::CoreThreadCommand, this);
  m_bridge.reset();
  m_manager.unbind();
}

void FileTransferCoreBinding::proxyBound(ServerProxy *proxy)
{
  if (proxy == nullptr) {
    m_manager.unbind();
    return;
  }
  // Only a proxy that knows the file messages can be bound.
  if (auto *fileProxy = dynamic_cast<ServerProxy1_10 *>(proxy); fileProxy != nullptr) {
    // The address a client connects to can be the next one on its list.
    if (m_client != nullptr) {
      m_manager.setPeerName(peerName(*m_client));
    }
    // only from 1.11 on do a held offer and a refusal get different answers
    m_manager.setPeerKnowsAsk(dynamic_cast<ServerProxy1_11 *>(fileProxy) != nullptr);
    m_manager.bind(*fileProxy);
    if (m_client != nullptr) {
      // a paste here reads the reference the client set on the clipboard, and
      // asks for nothing while this computer owns the clipboard (#11)
      auto *client = m_client;
      m_manager.setPasteClipboardReader([client] { return client->localFileRef(kClipboardClipboard); });
      m_manager.setPasteLocalSource([client] { return client->ownsClipboard(kClipboardClipboard); });
      client->setPasteSource(&m_manager.pasteSource());
    }
  }
}

void FileTransferCoreBinding::watch(Client &client)
{
  m_client = &client;
}

void FileTransferCoreBinding::keepBridge(std::unique_ptr<QObject> bridge)
{
  m_bridge = std::move(bridge);
}

void FileTransferCoreBinding::onCommand(const Event &event)
{
  static_cast<CoreThreadCommand *>(event.getDataObject())->run();
}

void FileTransferCoreBinding::onTick(const Event &)
{
  m_manager.tick();
}

std::unique_ptr<FileTransferCoreBinding>
attachFileTransfer(IEventQueue &events, deskflow::core::ipc::CoreIpcServer &server, Client &client)
{
  // The engine reads on a worker thread and reports back through the queue,
  // for the handler of the commands, which is the binding itself.
  auto binding = std::make_unique<FileTransferCoreBinding>(events, productManagerDeps());
  binding->watch(client);
  // the keys of the local user are seen by the paste; none of them is taken
  auto *bound = binding.get();
  client.setPasteKeys(
      {[bound](KeyID keyId, KeyModifierMask mask) { return bound->manager().pasteKeyDown(keyId, mask); },
       [bound](KeyID keyId) { bound->manager().pasteKeyUp(keyId); }}
  );
  binding->manager().setEngineFactory(
      filetransfer::makeEventQueueEngineFactory(events, binding.get(), filetransfer::steadyNow)
  );
  binding->manager().setPeerName(peerName(client));
  binding->keepBridge(std::make_unique<FileTransferIpcBridge>(events, *binding, server));
  client.setProxyBinding([binding = binding.get()](ServerProxy *proxy) { binding->proxyBound(proxy); });
  return binding;
}

} // namespace deskflow::client
