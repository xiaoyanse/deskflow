/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#pragma once

#include "base/IEventQueue.h"
#include "client/FileTransferManager.h"

#include <QString>

#include <memory>

class Client;
class QObject;
class ServerProxy;
namespace deskflow::core::ipc {
class CoreIpcServer;
}

namespace deskflow::client {

/**
 * @brief FileTransferCoreBinding is the file transfer of one client on the
 * thread of the event queue, where the client and its proxies live. That
 * thread runs no Qt event loop of its own.
 *
 * It owns the manager, a timer of the event queue that advances the manager,
 * and the handler of the EventTypes::CoreThreadCommand events that carry the
 * commands of the GUI: the handler is registered with this object as the
 * target. A command that is still queued when this object goes does nothing,
 * as it holds the keep-alive.
 */
class FileTransferCoreBinding
{
public:
  FileTransferCoreBinding(IEventQueue &events, ManagerDeps deps);
  FileTransferCoreBinding(const FileTransferCoreBinding &) = delete;
  FileTransferCoreBinding &operator=(const FileTransferCoreBinding &) = delete;
  ~FileTransferCoreBinding();

  FileTransferManager &manager()
  {
    return m_manager;
  }

  /// watch names the client whose proxies are bound: the server it is
  /// connected to is the target of every file sent from here.
  void watch(Client &client);

  /**
   * @brief proxyBound is what a client calls with its proxy once the proxy
   * was built and with \\c nullptr right before the proxy goes away. A proxy
   * of a protocol below 1.10 is not bound, and unbinds the one before.
   *
   * The name of the server is taken again on every call: a client that tried
   * the next of its addresses connected to another computer.
   */
  void proxyBound(ServerProxy *proxy);

  /// alive is the keep-alive of the commands and reports in flight.
  const std::shared_ptr<int> &alive() const
  {
    return m_alive;
  }
  /// keepBridge takes the object that receives the commands of the GUI.
  void keepBridge(std::unique_ptr<QObject> bridge);

private:
  /// onCommand runs the command an event carries.
  void onCommand(const Event &event);
  /// onTick is the timer of the event queue.
  void onTick(const Event &event);

  IEventQueue &m_events;
  Client *m_client = nullptr;
  std::shared_ptr<int> m_alive = std::make_shared<int>(0);
  FileTransferManager m_manager;
  std::unique_ptr<QObject> m_bridge;
  EventQueueTimer *m_timer = nullptr;
};

/**
 * @brief attachFileTransfer connects the file transfer of \p client to the
 * GUI through \p server, and returns the binding that owns it. It is called,
 * and the result lives and goes away, on the thread of the event queue, and
 * before the client goes away.
 *
 * The commands of the GUI arrive as CoreThreadCommand events, as the GUI is
 * served on another thread. The settings the GUI pushed before the client
 * existed are applied as well. The server is the only target a file can be
 * sent to from here; it is named after the host the client connects to.
 */
std::unique_ptr<FileTransferCoreBinding>
attachFileTransfer(IEventQueue &events, deskflow::core::ipc::CoreIpcServer &server, Client &client);

} // namespace deskflow::client
