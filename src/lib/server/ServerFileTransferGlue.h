/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#pragma once

#include "deskflow/filetransfer/FileSettings.h"
#include "server/ServerFileTransferManager.h"
#include "server/ServerPeerObserver.h"

#include <QList>
#include <QMetaObject>
#include <QObject>
#include <QString>

#include <cstdint>
#include <functional>
#include <list>
#include <memory>

class ClientProxy1_10;
class EventQueueTimer;
class IEventQueue;
namespace deskflow::core::ipc {
class CoreIpcServer;
}

namespace deskflow::server {

/**
 * @brief ServerFileTransferGlue puts ServerFileTransferManager behind a real
 * server: it binds a proxy of 1.10 or later as each client is adopted, drives
 * the timeouts from a timer of the event queue, and takes the commands of the
 * GUI over from the local IPC server.
 *
 * The commands arrive on the thread of the IPC server, which is not the event
 * thread of the server; that thread runs the event queue and no Qt event loop.
 * So nothing of the manager is touched where a command arrives: the command
 * is carried to the event queue as an event and runs there.
 *
 * An environment the caller fills in replaces the product's: a test brings its
 * own files in memory and its own reports. What it leaves empty is the
 * product's.
 */
class ServerFileTransferGlue : public QObject, private ServerPeerObserver
{
public:
  /**
   * @param primaryName is the name of this computer as the GUI knows it.
   */
  explicit ServerFileTransferGlue(
      IEventQueue &events, const QString &primaryName, ServerFileEnvironment environment = {}
  );
  ServerFileTransferGlue(const ServerFileTransferGlue &) = delete;
  ServerFileTransferGlue &operator=(const ServerFileTransferGlue &) = delete;
  ~ServerFileTransferGlue() override;

  /// attach binds the clients of \p server, and every client it adopts after;
  /// the glue is its peer observer until detach.
  void attach(Server &server);
  /// detach forgets every client and lets the server go. Call it before the
  /// server goes away.
  void detach();

  /// connectCommands wires the file commands and the switch pause of \p ipc.
  void connectCommands(deskflow::core::ipc::CoreIpcServer &ipc);

  ServerFileTransferManager &manager()
  {
    return *m_manager;
  }

  /// @name commands of the GUI of this computer
  /// Each runs on the event thread; the IPC side reaches them through post().
  //@{
  void applySettings(const proto::FileSettings &settings);
  void sendFile(const QString &target, const QString &path);
  void cancelFile(quint32 id);
  void requestTargets();
  /// replyFileReceive answers a request to take a file that the manager
  /// holds for the user; one that ended meanwhile is dropped with a log line.
  void replyFileReceive(quint32 id, bool accept);
  void setSwitchPause(int seconds);
  //@}

  /// post carries \p work to the event thread. It returns at once and is
  /// safe to call from any thread once the event queue runs.
  void post(std::function<void()> work);

  /// alive is the keep-alive of the commands in flight: a command that is
  /// still queued when this object goes does nothing.
  const std::shared_ptr<int> &alive() const
  {
    return m_alive;
  }

private:
  /// onCommand runs the command an event carries.
  void onCommand(const Event &event);

  /// @name ServerPeerObserver
  //@{
  void peerAdopted(BaseClientProxy *client, const std::string &canonicalName) override;
  void peerRemoved(BaseClientProxy *client) override;
  //@}

  /// Binds the paste of the server to the manager: the keys of the local user
  /// and the reader of its cached clipboards.
  void bindPaste(Server &server);

  IEventQueue &m_events;
  Server *m_server = nullptr;
  //! shared with the callbacks of the environment, which are bound once
  std::shared_ptr<Server *> m_serverSlot;
  std::unique_ptr<ServerFileTransferManager> m_manager;
  std::shared_ptr<int> m_alive = std::make_shared<int>(0);
  QList<QMetaObject::Connection> m_connections;
  EventQueueTimer *m_timer = nullptr;
};

/**
 * @brief makeProxyFilePeerPort is the connection of a real 1.10 proxy: the
 * proxy is the receiver of its own parsed messages and its send methods are
 * the outlet. It is what the glue binds for every client that speaks 1.10.
 * The proxy is not owned and must live as long as the port.
 */
std::unique_ptr<FilePeerPort> makeProxyFilePeerPort(ClientProxy1_10 &proxy);

/**
 * @brief fillProductEnvironment completes \p environment with what the product
 * uses where the caller left it empty. \p target is the object that handles
 * EventTypes::CoreThreadCommand on the thread of \p events: the send engine
 * of the product reports back to it.
 */
void fillProductEnvironment(ServerFileEnvironment &environment, IEventQueue &events, void *target);

} // namespace deskflow::server
