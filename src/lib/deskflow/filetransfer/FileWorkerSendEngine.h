/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "deskflow/filetransfer/FileSendEngine.h"
#include "deskflow/filetransfer/FileTransferWorker.h"

#include <QObject>

#include <memory>

namespace deskflow::filetransfer {

/**
 * @brief FileWorkerSendEngine is a FileSendEngine on a FileTransferWorker,
 * so the file is read and the digest taken on the thread of the worker. What
 * the worker says arrives as a queued signal on the thread of the endpoint
 * and is handed to the events there.
 *
 * The endpoint lives on a thread that runs an event loop, as the worker
 * needs one for its inputs and its reports.
 */
class FileWorkerSendEngine : public QObject, public FileSendEngine
{
public:
  FileWorkerSendEngine(ReadCallback source, Clock clock, const SendEngineEvents &events);
  FileWorkerSendEngine(const FileWorkerSendEngine &) = delete;
  FileWorkerSendEngine &operator=(const FileWorkerSendEngine &) = delete;
  ~FileWorkerSendEngine() override = default;

  void offer(const FileOfferMsg &msg) override;
  void onAccept(const FileAcceptMsg &msg) override;
  void onWindowUpdate(const WindowUpdateMsg &msg) override;
  void onAck(const FileAckMsg &msg) override;
  void onResult(const FileResultMsg &msg) override;
  void onCancel(const FileCancelMsg &msg) override;
  void cancel(CancelReason reason) override;

private:
  FileTransferWorker m_worker;
};

/**
 * @brief makeWorkerEngineFactory is the engine factory of the product: the
 * reads of the source run on a worker thread that tells the time with \p
 * clock.
 */
SendEngineFactory makeWorkerEngineFactory(Clock clock);

} // namespace deskflow::filetransfer
