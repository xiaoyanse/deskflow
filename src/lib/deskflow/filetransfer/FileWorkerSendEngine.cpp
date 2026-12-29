/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/filetransfer/FileWorkerSendEngine.h"

#include <QByteArray>
#include <QObject>

#include <string>
#include <utility>

namespace deskflow::filetransfer {

FileWorkerSendEngine::FileWorkerSendEngine(ReadCallback source, Clock clock, const SendEngineEvents &events)
    : m_worker(std::move(source), std::move(clock))
{
  // The worker emits from its own thread. This object is the context of the
  // connections, so the events run on the thread of this object and stop
  // when it is gone; they are queued, the form the worker is built for.
  connect(
      &m_worker, &FileTransferWorker::messageReady, this,
      [events](const QByteArray &bytes) {
        events.messageReady(std::string(bytes.constData(), static_cast<size_t>(bytes.size())));
      },
      Qt::QueuedConnection
  );
  connect(
      &m_worker, &FileTransferWorker::transferEnded, this,
      [events](quint32 state, quint32 reason, quint32 result) {
        events.transferEnded(static_cast<uint8_t>(state), static_cast<uint8_t>(reason), static_cast<uint8_t>(result));
      },
      Qt::QueuedConnection
  );
  connect(
      &m_worker, &FileTransferWorker::resultReceived, this,
      [events](quint32 status) { events.resultReceived(static_cast<uint8_t>(status)); }, Qt::QueuedConnection
  );
}

void FileWorkerSendEngine::offer(const FileOfferMsg &msg)
{
  m_worker.offer(msg);
}

void FileWorkerSendEngine::onAccept(const FileAcceptMsg &msg)
{
  m_worker.onAccept(msg);
}

void FileWorkerSendEngine::onWindowUpdate(const WindowUpdateMsg &msg)
{
  m_worker.onWindowUpdate(msg);
}

void FileWorkerSendEngine::onAck(const FileAckMsg &msg)
{
  m_worker.onAck(msg);
}

void FileWorkerSendEngine::onResult(const FileResultMsg &msg)
{
  m_worker.onResult(msg);
}

void FileWorkerSendEngine::onCancel(const FileCancelMsg &msg)
{
  m_worker.onCancel(msg);
}

void FileWorkerSendEngine::cancel(CancelReason reason)
{
  m_worker.cancel(reason);
}

SendEngineFactory makeWorkerEngineFactory(Clock clock)
{
  return [clock = std::move(clock)](ReadCallback source, const SendEngineEvents &events) {
    return std::make_unique<FileWorkerSendEngine>(std::move(source), clock, events);
  };
}

} // namespace deskflow::filetransfer
