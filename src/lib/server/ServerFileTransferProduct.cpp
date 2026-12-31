/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

/**
 * @file ServerFileTransferProduct.cpp
 * @brief What the product puts into the environment of the file transfer
 * manager: the receive folder on disk, local files to read, and the GUI of
 * this computer over the local IPC.
 */

#include "base/IEventQueue.h"
#include "base/Log.h"
#include "common/IpcPayload.h"
#include "deskflow/filetransfer/FileEventQueueSendEngine.h"
#include "deskflow/filetransfer/FileReadSource.h"
#include "deskflow/filetransfer/FileReceiveDir.h"
#include "deskflow/filetransfer/FileReceiveSink.h"
#include "deskflow/ipc/CoreIpc.h"
#include "server/ServerFileTransferGlue.h"

#include <QString>

#include <memory>
#include <optional>
#include <utility>

namespace deskflow::server {

namespace {

namespace payload = ::deskflow::ipc;

using proto::ReceiverSink;

//! diskSinkFactory makes the sinks of one receive folder on disk.
proto::SinkFactory diskSinkFactory(const QString &configured)
{
  const auto dir = proto::resolveReceiveDir(configured);
  if (!dir.has_value()) {
    LOG_WARN("file transfer: the receive folder is not absolute, no file can be received");
    return nullptr;
  }
  return [dir = *dir]() -> ReceiverSink {
    // the holder goes last, so a temp file that never landed is removed
    auto holder = std::make_shared<proto::FileReceiveSink>(dir);
    const ReceiverSink inner = holder->sink();
    ReceiverSink sink;
    sink.openTemp = [holder, inner] { return inner.openTemp(); };
    sink.write = [holder, inner](const char *data, uint32_t size) { return inner.write(data, size); };
    sink.nameExists = [holder, inner](const QString &name) { return inner.nameExists(name); };
    sink.renameTemp = [holder, inner](const QString &name) { return inner.renameTemp(name); };
    sink.discardTemp = [holder, inner] { inner.discardTemp(); };
    return sink;
  };
}

//! openLocalFile opens a file to send; only a regular file that can be read.
std::optional<OpenedFile> openLocalFile(const QString &path)
{
  const auto source = proto::openFileSource(path);
  if (!source->isOpen()) {
    LOG_WARN(
        "file transfer: cannot read \"%s\": %s", path.toStdString().c_str(), source->errorString().toStdString().c_str()
    );
    return std::nullopt;
  }
  return OpenedFile{source->size(), proto::sourceCallback(source)};
}

//! productGui reports to the GUI of this computer over the local IPC.
GuiReports productGui()
{
  GuiReports gui;
  gui.transfer = [](const payload::FileTransferState &state) {
    ipcSendToClient(payload::Commands::FileTransferState, payload::encodePayload(state));
  };
  gui.targets = [](const payload::FileTargets &targets) {
    ipcSendToClient(payload::Commands::FileTargets, payload::encodePayload(targets));
  };
  gui.pause = [](const payload::SwitchPauseState &state) {
    ipcSendToClient(payload::Commands::SwitchPauseState, payload::encodePayload(state));
  };
  gui.receiveRequest = [](const payload::FileReceiveRequest &request) {
    ipcSendToClient(payload::Commands::FileReceiveRequest, payload::encodePayload(request));
  };
  gui.receiveResolved = [](const payload::FileReceiveResolved &resolved) {
    ipcSendToClient(payload::Commands::FileReceiveResolved, payload::encodePayload(resolved));
  };
  return gui;
}

} // namespace

void fillProductEnvironment(ServerFileEnvironment &environment, IEventQueue &events, void *target)
{
  if (!environment.sinkFactory) {
    environment.sinkFactory = &diskSinkFactory;
  }
  if (!environment.openSource) {
    environment.openSource = &openLocalFile;
  }
  // the engine reads on a thread of its own and reports back through the
  // event queue, as commands for the handler of the commands
  if (!environment.engineFactory) {
    environment.engineFactory = proto::makeEventQueueEngineFactory(events, target, environment.clock);
  }
  if (!environment.gui.transfer) {
    environment.gui = productGui();
  }
}

} // namespace deskflow::server
