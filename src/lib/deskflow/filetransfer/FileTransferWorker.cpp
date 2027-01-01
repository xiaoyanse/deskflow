/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/filetransfer/FileTransferWorker.h"

#include <QCoreApplication>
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
  if (m_job == nullptr) {
    // Retired: the job is gone and the loop was told to end; at most the
    // thread is still finishing.
    if (m_thread.isRunning() && QThread::currentThread() != &m_thread) {
      m_thread.wait();
    }
    return;
  }

  if (QThread::currentThread() == &m_thread || !m_thread.isRunning()) {
    // Already on the thread of the job, or the thread is gone: the job can go.
    delete m_job;
    return;
  }

  // The job and its timer live on the worker thread, so they are deleted
  // there, inside its event loop. The work the thread is doing ends first,
  // such as a read that waits; then the job goes and the loop with it.
  QMetaObject::invokeMethod(
      m_job,
      [job = m_job, thread = &m_thread] {
        delete job;
        thread->quit();
      },
      Qt::QueuedConnection
  );
  m_thread.wait();
  m_job = nullptr;
}

void FileTransferWorker::retire()
{
  // Nothing this object still says reaches anybody.
  QObject::disconnect(this, nullptr, nullptr, nullptr);
  // Owned by its own thread from here on, so no parent may delete it.
  setParent(nullptr);
  auto self = std::unique_ptr<FileTransferWorker>(this);

  if (!m_thread.isRunning()) {
    // The thread never ran or has ended: the plain destructor has nothing to wait for.
    return;
  }

  // The job is deleted on its own thread, after the work that goes on there,
  // such as a read that waits; then the loop ends.
  QMetaObject::invokeMethod(
      m_job,
      [self = std::move(self)]() mutable {
        delete self->m_job;
        self->m_job = nullptr;
        self->m_thread.quit();
        // The object itself goes on the thread of the application, which runs
        // the event loop that queued commands need; without one it is left to
        // the process rather than deleted on the thread that is still running.
        if (auto *application = QCoreApplication::instance(); application != nullptr) {
          QMetaObject::invokeMethod(
              application, [self = std::move(self)]() mutable { self.reset(); }, Qt::QueuedConnection
          );
        } else {
          (void)self.release();
        }
      },
      Qt::QueuedConnection
  );
}

void FileTransferWorker::runOnWorker(const std::function<void()> &work)
{
  // Queued, so the work runs on the thread of the job whatever thread calls.
  QMetaObject::invokeMethod(m_job, work, Qt::QueuedConnection);
}

FileSender &FileTransferWorker::sender()
{
  if (!m_sender) {
    m_sender = std::make_unique<FileSender>(
        m_source, [this](const std::string &bytes) {
          Q_EMIT messageReady(QByteArray(bytes.data(), static_cast<qsizetype>(bytes.size())));
        },
        m_throttle
    );
  }
  return *m_sender;
}

void FileTransferWorker::tick()
{
  // a cap makes the bucket worth asking again quickly; without one the tick
  // of a second is kept and the worker wakes no more often than it always did
  const int wanted = tickMillisecondsFor(m_throttle->limited());
  if (m_timer->interval() != wanted) {
    m_timer->setInterval(wanted);
  }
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
