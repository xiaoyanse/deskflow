/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2027 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "gui/core/FileTransferController.h"

#include <QHash>
#include <QList>
#include <QMetaObject>
#include <QObject>
#include <QPointer>
#include <QString>

#include <functional>

namespace deskflow::gui {

namespace payload = ::deskflow::ipc;

/**
 * @brief TransferHistory keeps what the transfers of this computer did, on the
 *        GUI side, in one file of the settings directory.
 *
 * A state is recorded only when the core named the peer, the local file and
 * the direction: without the three there is no telling which transfer it was,
 * and a guess would blame the wrong computer or file. The words of the states
 * drive the outcome: a running word opens or updates an entry, an ending word
 * closes it. Entries left running by a session that ended are retitled
 * interrupted when the next one starts, and stay retryable.
 *
 * The file is written whole each time something changed: a temp file first,
 * then a replace, so a crash leaves the old file or the new one, never half of
 * each. A file that cannot be read is discarded and rebuilt from nothing.
 */
class TransferHistory : public QObject
{
  Q_OBJECT

public:
  /// Result is what the last state of a transfer said, in the words of the list.
  inline static const QString Running = QStringLiteral("running");
  inline static const QString Succeeded = QStringLiteral("finished");
  inline static const QString Failed = QStringLiteral("failed");
  inline static const QString Cancelled = QStringLiteral("cancelled");
  inline static const QString Interrupted = QStringLiteral("interrupted");

  struct Entry
  {
    quint64 id = 0;
    QString peer;
    /// name is for showing only; the path is what a retry needs.
    QString name;
    QString path;
    QString role;
    qint64 size = 0;
    qint64 transferred = 0;
    qint64 startedMs = 0;
    qint64 endedMs = 0;
    QString result = Running;
    QString reason;
    bool retried = false;
  };

  /**
   * @param filePath where the history is kept; tests point this at their own
   *        scratch folder.
   * @param clock the milliseconds of "now"; tests pass a movable one.
   */
  explicit TransferHistory(QString filePath, std::function<qint64()> clock = {}, QObject *parent = nullptr);

  /// attachToController records what this controller hears; a controller of a
  /// new core session replaces the one before, and what that one left running
  /// is retitled interrupted. The same controller again changes nothing.
  void attachToController(FileTransferController *controller);

  /// markUnfinishedInterrupted retitles the entries still running, which no
  /// session of the GUI ever saw end. @return how many were retitled.
  int markUnfinishedInterrupted();

  const QList<Entry> &entries() const
  {
    return m_entries;
  }
  bool isEmpty() const
  {
    return m_entries.isEmpty();
  }
  /// entryOf is the entry the GUI knows by its own number, or null.
  const Entry *entryOf(quint64 id) const;

  /// markRetried notes that the user sent this transfer again by hand; the
  /// entry stays, the next transfer becomes an entry of its own.
  void markRetried(quint64 id);
  /// clear forgets every entry at once, and empties the file.
  void clear();

  /// save writes the history now; every change already saved it.
  void save();

Q_SIGNALS:
  void changed();

private:
  void recordState(const payload::FileTransferState &state);
  void closeRunning(const payload::FileTransferState &state, const QString &result);
  void prune();
  void load();

  const QString m_filePath;
  std::function<qint64()> m_clock;
  QList<Entry> m_entries;
  /// m_runningByCoreId maps the id the running core gave a transfer to the
  /// entry that follows it; ids repeat with every restart of the core.
  QHash<quint32, quint64> m_runningByCoreId;
  /// m_progressToldAt is when a running entry last told the window and the
  /// file its progress; progress closer than ProgressSignalIntervalMs is kept
  /// in memory only.
  QHash<quint64, qint64> m_progressToldAt;
  /// m_controller is the controller attached last; another one means a new core.
  QPointer<FileTransferController> m_controller;
  /// m_controllerLink is the link to the controller attached last.
  QMetaObject::Connection m_controllerLink;
  quint64 m_nextId = 1;
};

} // namespace deskflow::gui
