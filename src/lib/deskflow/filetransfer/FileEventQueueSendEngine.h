/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#pragma once

#include "base/IEventQueue.h"
#include "deskflow/filetransfer/FileSendEngine.h"
#include "deskflow/filetransfer/FileTransferWorker.h"

#include <QMetaObject>
#include <QObject>

#include <memory>

namespace deskflow::filetransfer {

/**
 * @brief FileEventQueueSendEngine is a FileSendEngine on a FileTransferWorker
 * for an endpoint on the thread of an event queue, where no Qt event loop
 * runs. That is the thread of the core: its loop is that of the event queue.
 *
 * The worker reads the file and emits on its own thread. Its signals are
 * queued to m_relay, an object on the thread of the Qt application, which is
 * the one thread that runs a Qt event loop; m_relay hands what the worker
 * said to the event queue as a CoreThreadCommand for \p target. The callbacks
 * of the engine then run on the thread of the queue, where the endpoint is.
 * FileWorkerSendEngine does the same without the detour, and needs a Qt event
 * loop on the thread of the endpoint; this class is the one for the product.
 *
 *
 * Lifetime. The engine is made and destroyed on the thread of the event
 * queue. Its destructor ends the keep-alive, cuts the relay off and then hands
 * the worker over to its own thread, which returns at once: the thread of the
 * core must not wait for a read that may not return, as from a network share.
 * The worker finishes the read it is in, deletes its timer object on its own
 * thread and ends by itself. A command that was posted before finds the
 * keep-alive expired and does nothing, so a late event never touches the
 * endpoint. The relay is deleted on its own thread, through the Qt event loop;
 * when that loop has ended already, as at the exit of the process, the small
 * object is left to the process.
 *
 * \param source reads the file; on the worker thread only.
 * \param clock tells the time; on the worker thread only.
 * \param callbacks the events of the transfer; they run on the thread of the
 * queue, inside its dispatch.
 * \param queue the event queue of the core.
 * \param target the object that handles EventTypes::CoreThreadCommand on the
 * thread of the queue. The queue and the application must outlive the engine.
 */
class FileEventQueueSendEngine : public FileSendEngine
{
public:
  FileEventQueueSendEngine(
      ReadCallback source, Clock clock, const SendEngineEvents &callbacks, IEventQueue &queue, void *target
  );
  FileEventQueueSendEngine(const FileEventQueueSendEngine &) = delete;
  FileEventQueueSendEngine &operator=(const FileEventQueueSendEngine &) = delete;
  ~FileEventQueueSendEngine() override;

  void offer(const FileOfferMsg &msg) override;
  void onAccept(const FileAcceptMsg &msg) override;
  void onWindowUpdate(const WindowUpdateMsg &msg) override;
  void onAck(const FileAckMsg &msg) override;
  void onResult(const FileResultMsg &msg) override;
  void onCancel(const FileCancelMsg &msg) override;
  void cancel(CancelReason reason) override;

private:
  IEventQueue &m_queue;
  void *m_target;
  /// m_alive is the keep-alive of the commands in flight.
  std::shared_ptr<int> m_alive = std::make_shared<int>(0);
  /// m_relay is deleted on the thread of the Qt application; see the class.
  QObject *m_relay;
  /// m_connections are the three from the worker to the relay.
  QMetaObject::Connection m_connections[3];
  /// m_worker is owned until the destructor retires it; see the class.
  std::unique_ptr<FileTransferWorker> m_worker;
};

/**
 * @brief makeEventQueueEngineFactory is the engine factory of the product:
 * the file is read on a worker thread and what it says reaches the endpoint
 * through \p events, for the handler of \p target.
 */
SendEngineFactory makeEventQueueEngineFactory(IEventQueue &events, void *target, Clock clock);

} // namespace deskflow::filetransfer
