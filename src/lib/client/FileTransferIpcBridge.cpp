/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "client/FileTransferIpcBridge.h"

#include "base/CoreThreadCommand.h"
#include "client/FileTransferCoreBinding.h"
#include "client/FileTransferManager.h"
#include "common/IpcPayload.h"
#include "deskflow/ipc/CoreIpc.h"
#include "deskflow/ipc/CoreIpcServer.h"

#include <QMetaObject>
#include <QStringList>

#include <utility>

namespace deskflow::client {

namespace {

namespace payload = ::deskflow::ipc;

/**
 * @brief sendState tells the GUI one transfer state; queued to the thread of
 * the application, as the IPC socket belongs to it.
 */
void sendState(const payload::FileTransferState &state)
{
  ipcSendToClient(payload::Commands::FileTransferState, payload::encodePayload(state));
}

void sendTargets(const QStringList &targets, const QList<payload::FileTargetPlace> &places)
{
  ipcSendToClient(payload::Commands::FileTargets, payload::encodePayload(payload::FileTargets{targets, 0, places}));
}

} // namespace

ManagerReports guiReports()
{
  ManagerReports reports;
  reports.transfer = sendState;
  reports.targets = sendTargets;
  reports.receiveRequest = [](const payload::FileReceiveRequest &request) {
    ipcSendToClient(payload::Commands::FileReceiveRequest, payload::encodePayload(request));
  };
  reports.receiveResolved = [](const payload::FileReceiveResolved &resolved) {
    ipcSendToClient(payload::Commands::FileReceiveResolved, payload::encodePayload(resolved));
  };
  return reports;
}

FileTransferIpcBridge::FileTransferIpcBridge(
    IEventQueue &events, FileTransferCoreBinding &binding, deskflow::core::ipc::CoreIpcServer &server
)
{
  // Direct: each slot runs where the signal is raised and only posts a command.
  const auto connection = Qt::DirectConnection;
  using Server = deskflow::core::ipc::CoreIpcServer;

  // What a slot needs is held by value: this object is never touched by a slot.
  const auto post = [queue = &events, alive = binding.alive(),
                     target = &binding](const std::function<void(FileTransferManager &)> &work) {
    postCommand(*queue, alive, target, work);
  };
  m_connections.append(
      QObject::connect(
          &server, &Server::fileSettingsReceived, this,
          [post](const filetransfer::FileSettings &settings) {
            post([settings](FileTransferManager &manager) { manager.applySettings(settings); });
          },
          connection
      )
  );
  m_connections.append(
      QObject::connect(
          &server, &Server::fileSendRequested, this,
          [post](const payload::FileSend &file) {
            post([file](FileTransferManager &manager) { manager.sendFile(file.path, file.target); });
          },
          connection
      )
  );
  m_connections.append(
      QObject::connect(
          &server, &Server::fileCancelRequested, this,
          [post](quint32 id) { post([id](FileTransferManager &manager) { manager.cancel(id); }); }, connection
      )
  );
  m_connections.append(
      QObject::connect(
          &server, &Server::fileTargetsRequested, this,
          [post] { post([](FileTransferManager &manager) { manager.requestFileTargets(); }); }, connection
      )
  );
  m_connections.append(
      QObject::connect(
          &server, &Server::switchPauseRequested, this,
          [post](int seconds) { post([seconds](FileTransferManager &manager) { manager.setSwitchPause(seconds); }); },
          connection
      )
  );
  m_connections.append(
      QObject::connect(
          &server, &Server::fileReceiveReplyRequested, this,
          [post](quint32 id, bool accept) {
            post([id, accept](FileTransferManager &manager) { manager.replyFileReceive(id, accept); });
          },
          connection
      )
  );

  // The settings the GUI pushed before the client existed: read on the thread
  // that writes them, so the two do not race. Until the GUI pushes any, the
  // startup seed of the settings file is applied instead: through the same command.
  QMetaObject::invokeMethod(
      &server,
      [queue = &events, alive = binding.alive(), target = &binding, &server] {
        const filetransfer::FileSettings settings =
            server.hasFileSettings() ? server.fileSettings() : filetransfer::startupSettings();
        postCommand(*queue, alive, target, [settings](FileTransferManager &manager) {
          manager.applySettings(settings);
        });
      },
      Qt::QueuedConnection
  );
}

FileTransferIpcBridge::~FileTransferIpcBridge()
{
  for (const auto &connection : m_connections) {
    QObject::disconnect(connection);
  }
}

void postCommand(
    IEventQueue &events, const std::weak_ptr<int> &alive, FileTransferCoreBinding *binding,
    const std::function<void(FileTransferManager &)> &work
)
{
  CoreThreadCommand::post(events, binding, [alive, binding, work] {
    if (const auto keep = alive.lock()) {
      work(binding->manager());
    }
  });
}

} // namespace deskflow::client
