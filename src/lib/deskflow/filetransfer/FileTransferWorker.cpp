/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/filetransfer/FileTransferWorker.h"

#include <QMetaObject>
#include <QObject>
#include <QThread>
#include <QTimer>

#include <string>
#include <utility>

namespace deskflow::filetransfer {

namespace {

/**
 * @brief ended tells whether a sender state is final for the transfer.
 */
bool ended(SenderState state)
{
  return state == SenderState::Finished || state == SenderState::Cancelled;
}

} // namespace

FileTransferWorker::FileTransferWorker(ReadCallback source, Clock clock, QObject *parent)
    : QObject(parent),
      m_source(std::move(source)),
      m_clock(std::move(clock))
{
  // The timer belongs to the job, so it moves to the worker thread with it and
  // starts there; a timer is only used from its own thread.
  m_job = new QObject; // NOSONAR - deleted in the destructor
  m_timer = new QTimer(m_job);
  connect(m_timer, &QTimer::timeout, m_job, [this] { tick(); });
  m_job->moveToThread(&m_thread);

  m_thread.start();
  runOnWorker([this] { m_timer->start(WorkerTickMilliseconds); });
}

FileTransferWorker::~FileTransferWorker()
{
  // The thread is stopped first, so no work of this object is left behind.
  if (m_thread.isRunning()) {
    m_thread.quit();
    m_thread.wait();
  }
  delete m_job;
}

void FileTransferWorker::runOnWorker(const std::function<void()> &work)
{
  // Queued, so the work runs on the thread of the job whatever thread calls.
  QMetaObject::invokeMethod(m_job, work, Qt::QueuedConnection);
}

FileSender &FileTransferWorker::sender()
{
  if (!m_sender) {
    m_sender = std::make_unique<FileSender>(m_source, [this](const std::string &bytes) {
      Q_EMIT messageReady(QByteArray(bytes.data(), static_cast<qsizetype>(bytes.size())));
    });
  }
  return *m_sender;
}

void FileTransferWorker::tick()
{
  const double now = m_clock();
  sender().pump(now);
  sender().checkTimeout(now);
  report();
}

void FileTransferWorker::report()
{
  if (sender().resultStatus() != m_reportedResult) {
    m_reportedResult = sender().resultStatus();
    if (m_reportedResult != NoResult) {
      Q_EMIT resultReceived(m_reportedResult);
    }
  }

  const auto state = static_cast<uint8_t>(sender().state());
  if (ended(sender().state()) && state != m_reportedState) {
    m_reportedState = state;
    Q_EMIT transferEnded(state, static_cast<uint8_t>(sender().cancelReason()), sender().resultStatus());
  }
}

void FileTransferWorker::offer(const FileOfferMsg &msg)
{
  runOnWorker([this, msg] {
    if (sender().offer(msg, m_clock())) {
      // The next end of the transfer is news again.
      m_reportedState = static_cast<uint8_t>(SenderState::Idle);
    }
  });
}

void FileTransferWorker::onAccept(const FileAcceptMsg &msg)
{
  runOnWorker([this, msg] {
    sender().onAccept(msg, m_clock());
    report();
  });
}

void FileTransferWorker::onWindowUpdate(const WindowUpdateMsg &msg)
{
  runOnWorker([this, msg] {
    sender().onWindowUpdate(msg, m_clock());
    report();
  });
}

void FileTransferWorker::onAck(const FileAckMsg &msg)
{
  runOnWorker([this, msg] {
    sender().onAck(msg, m_clock());
    report();
  });
}

void FileTransferWorker::onResult(const FileResultMsg &msg)
{
  runOnWorker([this, msg] {
    sender().onResult(msg);
    report();
  });
}

void FileTransferWorker::onCancel(const FileCancelMsg &msg)
{
  runOnWorker([this, msg] {
    sender().onCancel(msg);
    report();
  });
}

void FileTransferWorker::cancel(CancelReason reason)
{
  runOnWorker([this, reason] {
    sender().cancel(reason, m_clock());
    report();
  });
}

} // namespace deskflow::filetransfer
