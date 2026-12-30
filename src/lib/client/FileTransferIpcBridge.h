/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#pragma once

#include "base/IEventQueue.h"

#include <QObject>

#include <functional>
#include <memory>

namespace deskflow::core::ipc {
class CoreIpcServer;
}

namespace deskflow::client {

class FileTransferCoreBinding;
class FileTransferManager;
struct ManagerReports;

/**
 * @brief postCommand hands \p work for the manager of \p binding to the thread
 * of \p events. It may be called from any thread and does nothing once the
 * binding is gone: the command holds the keep-alive of the binding by weak
 * reference and checks it when it is dispatched.
 */
void postCommand(
    IEventQueue &events, const std::weak_ptr<int> &alive, FileTransferCoreBinding *binding,
    const std::function<void(FileTransferManager &)> &work
);

/**
 * @brief FileTransferIpcBridge turns the file transfer commands of the GUI
 * into commands for the thread of the event queue, and the reports of the
 * manager into messages to the GUI.
 *
 * The IPC server lives on the thread of the Qt application and raises its
 * signals there; the manager lives on the thread of the event queue, which
 * runs no Qt event loop. So every signal is handled where it is raised, and
 * only posts a command. The slots hold the queue, the target and the keep-alive
 * of the binding by value and call no member of this object: they touch
 * nothing of it, so a slot that runs on the thread of the application while
 * the bridge is destroyed on the thread of the event queue is safe.
 *
 * The object is owned by the binding and goes away with it.
 */
class FileTransferIpcBridge : public QObject
{
public:
  FileTransferIpcBridge(
      IEventQueue &events, FileTransferCoreBinding &binding, deskflow::core::ipc::CoreIpcServer &server
  );
  FileTransferIpcBridge(const FileTransferIpcBridge &) = delete;
  FileTransferIpcBridge &operator=(const FileTransferIpcBridge &) = delete;
  ~FileTransferIpcBridge() override;

private:
  QList<QMetaObject::Connection> m_connections;
};

/// guiReports are the ManagerReports of the product: every report is sent to
/// the GUI as a message of the local IPC channel.
ManagerReports guiReports();

} // namespace deskflow::client
