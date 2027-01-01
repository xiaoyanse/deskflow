/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "deskflow/filetransfer/FileSender.h"
#include "deskflow/filetransfer/SendThrottle.h"

#include <QByteArray>
#include <QObject>
#include <QThread>

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>

class QTimer;
class QThread;

namespace deskflow::filetransfer {

/**
 * @brief WorkerTickMilliseconds is how often the worker thread pumps a slow
 * source and checks the stall timeout.
 */
constexpr int WorkerTickMilliseconds = 1000;
//! While a cap is set the sender is pumped again shortly after each denial,
//! so the bucket is asked about every piece as soon as it can go.
constexpr int WorkerLimitedTickMilliseconds = 20;

/**
 * @brief tickMillisecondsFor is the worker tick for a sender: the original
 *        tick unless a cap makes the bucket worth asking more often.
 */
constexpr int tickMillisecondsFor(bool limiting)
{
  return limiting ? WorkerLimitedTickMilliseconds : WorkerTickMilliseconds;
}

/**
 * @brief Clock tells the time in seconds. It is called on the worker thread
 * only, so tests feed a fake one.
 */
using Clock = std::function<double()>;

/**
 * @brief steadyNow is the clock of a worker in the product: seconds of a
 * monotonic clock, so a changed wall clock cannot stall or extend a transfer.
 */
inline double steadyNow()
{
  const auto elapsed = std::chrono::steady_clock::now().time_since_epoch();
  return std::chrono::duration<double>(elapsed).count();
}

/**
 * @brief FileTransferWorker runs one FileSender, with the reads of its source
 * and the digest, on a thread of its own.
 *
 * The object lives on a thread that runs a Qt event loop. Its inputs hand the
 * message to the worker thread and return at once. What the sender has to say
 * leaves the worker thread only as a signal; connected with Qt::QueuedConnection,
 * the receiver gets it on its own thread. The worker never touches the event
 * queue, which is not safe to use from another thread.
 *
 * A source that has nothing to give is asked again on every tick, so a slow
 * source needs no pump from the caller. The tick also checks the stall timeout.
 *
 * The object that holds the timer lives on the worker thread and is deleted
 * there, inside the event loop of that thread, when this object goes away: an
 * object with a running timer must be destroyed by its own thread. The
 * destructor waits for the thread to end; it returns once the work the thread
 * was doing, such as a read, has finished. An owner that must not wait, as
 * the core thread, calls retire() instead and lets go of the object.
 */
class FileTransferWorker : public QObject
{
  Q_OBJECT

public:
  FileTransferWorker(ReadCallback source, Clock clock, QObject *parent = nullptr);
  FileTransferWorker(const FileTransferWorker &) = delete;
  FileTransferWorker &operator=(const FileTransferWorker &) = delete;
  ~FileTransferWorker() override;

  /**
   * @brief retire hands this object over to its own thread and returns at
   * once, whether or not the thread is inside a read.
   *
   * The signals of this object are cut off first, so nothing it still says
   * reaches anybody. Once the work the thread is doing has finished, it
   * deletes the object with the timer on its own thread and ends; the thread
   * of the application then deletes this object. This object must have been
   * made on the heap: after retire() its caller no longer owns it and must
   * neither use nor delete it.
   */
  void retire();

  /// @name Inputs
  /// Called on the thread of this object. None of them answers: an offer that
  /// the sender refuses, and a message of another transfer, are dropped.
  //@{
  void offer(const FileOfferMsg &msg);
  void onAccept(const FileAcceptMsg &msg);
  void onWindowUpdate(const WindowUpdateMsg &msg);
  void onAck(const FileAckMsg &msg);
  void onResult(const FileResultMsg &msg);
  void onCancel(const FileCancelMsg &msg);
  void cancel(CancelReason reason);
  //@}

Q_SIGNALS:
  /// messageReady carries one encoded message, code included, for the peer.
  void messageReady(const QByteArray &bytes);
  /// transferEnded reports a transfer that finished or was cancelled, once.
  /// state is a SenderState and cancelReason is meaningful only when the
  /// transfer was cancelled.
  void transferEnded(quint32 state, quint32 cancelReason, quint32 resultStatus);
  /// resultReceived reports the answer of the peer to a finished transfer.
  void resultReceived(quint32 status);

private:
  /// runOnWorker hands work to the worker thread.
  void runOnWorker(const std::function<void()> &work);
  /// tick pumps a slow source and checks the stall timeout.
  void tick();
  /// report raises the signals for what the sender has to say.
  void report();
  /// sender creates the sender on first use; worker thread only.
  FileSender &sender();

  const ReadCallback m_source;
  const Clock m_clock;
  QThread m_thread;
  /// m_job is the object the worker thread works for; it holds the timer.
  QObject *m_job = nullptr;
  QTimer *m_timer = nullptr;
  std::unique_ptr<FileSender> m_sender;
  /// m_throttle is the one bucket of this process; it caps what leaves.
  std::shared_ptr<SendThrottle> m_throttle = SendThrottle::instance();
  uint8_t m_reportedState = static_cast<uint8_t>(SenderState::Idle);
  uint8_t m_reportedResult = NoResult;
};

} // namespace deskflow::filetransfer
