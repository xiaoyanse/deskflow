/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "client/FileTransferProductDeps.h"

#include "deskflow/filetransfer/FileReadSource.h"
#include "deskflow/filetransfer/FileReceiveDir.h"
#include "deskflow/filetransfer/FileReceiveSink.h"
#include "deskflow/filetransfer/FileWorkerSendEngine.h"

#include <memory>
#include <utility>

namespace deskflow::client {

namespace {

using filetransfer::FileReceiveSink;
using filetransfer::ReceiverSink;

/**
 * @brief keepsAlive wraps a call of a ReceiverSink so that the sink it was
 * made on lives as long as the wrapper does.
 */
template <typename Result, typename... Args>
std::function<Result(Args...)>
keepsAlive(const std::shared_ptr<FileReceiveSink> &sink, std::function<Result(Args...)> call)
{
  return [sink, call = std::move(call)](Args... args) { return call(args...); };
}

/**
 * @brief diskSinkFactory makes the sink that writes a received file into \p
 * dir, the configured folder or the default download folder when empty. The
 * folder is not created; one that is missing fails the transfer as no space.
 */
filetransfer::SinkFactory diskSinkFactory(const QString &dir)
{
  const auto folder = filetransfer::resolveReceiveDir(dir);
  if (!folder.has_value()) {
    return nullptr;
  }
  return [folder = *folder] {
    const auto sink = std::make_shared<FileReceiveSink>(folder);
    // The calls of the sink refer to the sink itself, so each one holds it.
    ReceiverSink inner = sink->sink();
    ReceiverSink result;
    result.openTemp = keepsAlive<bool>(sink, std::move(inner.openTemp));
    result.write = keepsAlive<bool, const char *, uint32_t>(sink, std::move(inner.write));
    result.nameExists = keepsAlive<bool, const QString &>(sink, std::move(inner.nameExists));
    result.renameTemp = keepsAlive<bool, const QString &>(sink, std::move(inner.renameTemp));
    result.discardTemp = keepsAlive<void>(sink, std::move(inner.discardTemp));
    return result;
  };
}

/**
 * @brief diskOpener opens a local file for sending; a directory or a file
 * that cannot be read gives no source and tells why.
 */
OpenedFile diskOpener(const QString &path)
{
  const auto source = filetransfer::openFileSource(path);
  OpenedFile file;
  file.open = source->isOpen();
  file.size = source->size();
  file.source = filetransfer::sourceCallback(source);
  file.error = source->errorString();
  return file;
}

} // namespace

ManagerDeps productManagerDeps()
{
  ManagerDeps deps;
  deps.sinkFactory = diskSinkFactory;
  deps.engineFactory = filetransfer::makeWorkerEngineFactory(filetransfer::steadyNow);
  deps.clock = filetransfer::steadyNow;
  deps.opener = diskOpener;
  return deps;
}

} // namespace deskflow::client
