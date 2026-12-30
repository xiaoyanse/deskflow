/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "deskflow/filetransfer/FileEventQueueSendEngine.h"

#include "base/CoreThreadCommand.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QMetaObject>
#include <QObject>

#include <cstdint>
#include <functional>
#include <string>
#include <utility>

namespace deskflow::filetransfer {

namespace {

//! loopThread is the thread of the application, the one with a Qt event loop.
QThread *loopThread()
{
  const auto *application = QCoreApplication::instance();
  return application != nullptr ? application->thread() : nullptr;
}

} // namespace

FileEventQueueSendEngine::FileEventQueueSendEngine(
    ReadCallback source, Clock clock, const SendEngineEvents &callbacks, IEventQueue &queue, void *target
)
    : m_queue(queue),
      m_target(target),
      m_relay(new QObject), // NOSONAR - deleted on the thread of the application
      m_worker(std::make_unique<FileTransferWorker>(std::move(source), std::move(clock)))
{
  // The relay goes to the thread of the application first, so that what is
  // queued to it from the worker is delivered by the Qt event loop there.
  if (const auto *thread = loopThread(); thread != nullptr) {
    m_relay->moveToThread(const_cast<QThread *>(thread));
  }

  // The relays never touch the engine, which can go away on the thread of
  // the queue while one of them runs: they check the keep-alive and let go of
  // it before they post, and the command checks it again when it is dispatched.
  const std::weak_ptr<int> alive = m_alive;
  const auto relay = [alive, queue = &m_queue, target = m_target](std::function<void()> work) {
    {
      const auto keep = alive.lock();
      if (!keep) {
        return;
      }
    }
    CoreThreadCommand::post(*queue, target, [alive, work = std::move(work)] {
      if (const auto running = alive.lock()) {
        work();
      }
    });
  };
  m_connections[0] = QObject::connect(
      m_worker.get(), &FileTransferWorker::messageReady, m_relay, [relay, callbacks](const QByteArray &bytes) {
        relay([callbacks, text = std::string(bytes.constData(), static_cast<size_t>(bytes.size()))] {
          callbacks.messageReady(text);
        });
      }
  );
  m_connections[1] = QObject::connect(
      m_worker.get(), &FileTransferWorker::transferEnded, m_relay,
      [relay, callbacks](quint32 state, quint32 reason, quint32 result) {
        relay([callbacks, state, reason, result] {
          callbacks.transferEnded(
              static_cast<uint8_t>(state), static_cast<uint8_t>(reason), static_cast<uint8_t>(result)
          );
        });
      }
  );
  m_connections[2] = QObject::connect(
      m_worker.get(), &FileTransferWorker::resultReceived, m_relay, [relay, callbacks](quint32 status) {
        relay([callbacks, status] { callbacks.resultReceived(static_cast<uint8_t>(status)); });
      }
  );
}

FileEventQueueSendEngine::~FileEventQueueSendEngine()
{
  // The keep-alive ends first, so that a command already in the queue is
  // dropped when it is dispatched. The relay is cut off before the worker is
  // let go of: the worker then ends by itself, whatever its thread is doing.
  m_alive.reset();
  for (const auto &connection : m_connections) {
    QObject::disconnect(connection);
  }
  m_worker.release()->retire();
  QMetaObject::invokeMethod(m_relay, [relay = m_relay] { delete relay; }, Qt::QueuedConnection);
}

void FileEventQueueSendEngine::offer(const FileOfferMsg &msg)
{
  m_worker->offer(msg);
}

void FileEventQueueSendEngine::onAccept(const FileAcceptMsg &msg)
{
  m_worker->onAccept(msg);
}

void FileEventQueueSendEngine::onWindowUpdate(const WindowUpdateMsg &msg)
{
  m_worker->onWindowUpdate(msg);
}

void FileEventQueueSendEngine::onAck(const FileAckMsg &msg)
{
  m_worker->onAck(msg);
}

void FileEventQueueSendEngine::onResult(const FileResultMsg &msg)
{
  m_worker->onResult(msg);
}

void FileEventQueueSendEngine::onCancel(const FileCancelMsg &msg)
{
  m_worker->onCancel(msg);
}

void FileEventQueueSendEngine::cancel(CancelReason reason)
{
  m_worker->cancel(reason);
}

SendEngineFactory makeEventQueueEngineFactory(IEventQueue &events, void *target, Clock clock)
{
  return [events = &events, target, clock = std::move(clock)](ReadCallback source, const SendEngineEvents &callbacks) {
    return std::make_unique<FileEventQueueSendEngine>(std::move(source), clock, callbacks, *events, target);
  };
}

} // namespace deskflow::filetransfer
