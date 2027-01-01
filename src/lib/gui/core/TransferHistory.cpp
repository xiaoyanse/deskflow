/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2027 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "gui/core/TransferHistory.h"

#include "common/IpcPayload.h"

#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QSaveFile>

#include <algorithm>

namespace deskflow::gui {

namespace {

//! MaxKeptEntries is how many transfers the history remembers at most, and
//! MaxAgeDays is how long an ended transfer stays in it.
constexpr int MaxKeptEntries = 200;
constexpr qint64 MaxAgeDays = 30;
constexpr qint64 MsPerDay = 24 * 60 * 60 * 1000LL;

//! kHomePlaceholder stands for the home folder in the stored file, so the file
//! never names the user account of this computer (same mark as the diagnostics
//! report, but kept here: that one is private to its own file).
const auto kHomePlaceholder = QStringLiteral("<home>");

//! ProgressSignalIntervalMs is how often a running entry tells the window and
//! the file about its progress at most. A big file on a fast network reports
//! every chunk; telling the whole table and rewriting the file each time would
//! cost more than the transfer itself. The numbers in memory stay exact.
constexpr qint64 ProgressSignalIntervalMs = 500;

/// storedPath swaps the leading home folder of a path for the placeholder;
/// other folders are the places the user chose, and stay as they are.
QString storedPath(const QString &path)
{
  const QString home = QDir::homePath();
  if (home.isEmpty() || !(path.startsWith(home + '/') || path.startsWith(home + '\\'))) {
    return path;
  }
  return kHomePlaceholder + path.mid(home.size());
}

/// localPath is the path as the user knows it, placeholder or not.
QString localPath(const QString &path)
{
  if (!path.startsWith(kHomePlaceholder)) {
    return path;
  }
  return QDir::homePath() + path.mid(kHomePlaceholder.size());
}

QString displayName(const QString &path, const QString &stateName)
{
  return stateName.isEmpty() ? QFileInfo(path).fileName() : stateName;
}

QJsonObject toJson(const TransferHistory::Entry &entry)
{
  return QJsonObject{
      {QStringLiteral("id"), static_cast<double>(entry.id)},
      {QStringLiteral("peer"), entry.peer},
      {QStringLiteral("name"), entry.name},
      {QStringLiteral("path"), storedPath(entry.path)},
      {QStringLiteral("role"), entry.role},
      {QStringLiteral("size"), static_cast<double>(entry.size)},
      {QStringLiteral("transferred"), static_cast<double>(entry.transferred)},
      {QStringLiteral("started"), static_cast<double>(entry.startedMs)},
      {QStringLiteral("ended"), static_cast<double>(entry.endedMs)},
      {QStringLiteral("result"), entry.result},
      {QStringLiteral("reason"), entry.reason},
      {QStringLiteral("retried"), entry.retried}
  };
}

std::optional<TransferHistory::Entry> fromJson(const QJsonObject &object)
{
  TransferHistory::Entry entry;
  entry.id = static_cast<quint64>(object.value(QStringLiteral("id")).toDouble());
  entry.peer = object.value(QStringLiteral("peer")).toString();
  entry.name = object.value(QStringLiteral("name")).toString();
  entry.path = localPath(object.value(QStringLiteral("path")).toString());
  entry.role = object.value(QStringLiteral("role")).toString();
  entry.size = static_cast<qint64>(object.value(QStringLiteral("size")).toDouble());
  entry.transferred = static_cast<qint64>(object.value(QStringLiteral("transferred")).toDouble());
  entry.startedMs = static_cast<qint64>(object.value(QStringLiteral("started")).toDouble());
  entry.endedMs = static_cast<qint64>(object.value(QStringLiteral("ended")).toDouble());
  entry.result = object.value(QStringLiteral("result")).toString();
  entry.reason = object.value(QStringLiteral("reason")).toString();
  entry.retried = object.value(QStringLiteral("retried")).toBool();
  // an entry without the three names cannot be shown or retried: it is noise
  if (entry.id == 0 || entry.peer.isEmpty() || entry.path.isEmpty() || entry.role.isEmpty() || entry.result.isEmpty()) {
    return std::nullopt;
  }
  return entry;
}

} // namespace

TransferHistory::TransferHistory(QString filePath, std::function<qint64()> clock, QObject *parent)
    : QObject(parent),
      m_filePath(std::move(filePath)),
      m_clock(clock ? std::move(clock) : [] { return QDateTime::currentMSecsSinceEpoch(); })
{
  load();
}

void TransferHistory::attachToController(FileTransferController *controller)
{
  if (!controller) {
    return;
  }
  // the controller of a new core session hears nothing of what the last one
  // ran: what is still running belongs to the session that ended. The same
  // controller attached again is still the one reporting, so its running
  // transfers are left alone.
  if (controller != m_controller) {
    // a fresh core session counts its transfers from one again: the map of the
    // last session would answer the new ids with the wrong entries
    markUnfinishedInterrupted();
    m_runningByCoreId.clear();
  }
  m_controller = controller;
  // the link of an earlier attach is dropped first, so a controller that is
  // attached again does not record every state twice
  disconnect(m_controllerLink);
  m_controllerLink = connect(
      controller, &FileTransferController::transferStatusUpdated, this,
      [this](
          quint32 id, const QString &state, qint64 transferred, qint64 size, const QString &error, const QString &name,
          const QString &peer, const QString &path, const QString &role
      ) {
        payload::FileTransferState parsed;
        parsed.id = id;
        parsed.state = state;
        parsed.transferred = transferred;
        parsed.size = size;
        parsed.error = error;
        parsed.name = name;
        parsed.peer = peer;
        parsed.path = path;
        parsed.role = role;
        recordState(parsed);
      }
  );
}

int TransferHistory::markUnfinishedInterrupted()
{
  int count = 0;
  for (auto &entry : m_entries) {
    if (entry.result == Running) {
      entry.result = Interrupted;
      entry.endedMs = m_clock();
      ++count;
    }
  }
  m_runningByCoreId.clear();
  m_progressToldAt.clear();
  if (count) {
    save();
    Q_EMIT changed();
  }
  return count;
}

const TransferHistory::Entry *TransferHistory::entryOf(quint64 id) const
{
  for (const auto &entry : m_entries) {
    if (entry.id == id) {
      return &entry;
    }
  }
  return nullptr;
}

void TransferHistory::markRetried(quint64 id)
{
  if (auto *entry = const_cast<Entry *>(entryOf(id))) {
    entry->retried = true;
    save();
    Q_EMIT changed();
  }
}

void TransferHistory::clear()
{
  m_entries.clear();
  m_runningByCoreId.clear();
  m_progressToldAt.clear();
  save();
  Q_EMIT changed();
}

void TransferHistory::recordState(const payload::FileTransferState &state)
{
  // without the three names the state cannot be told apart from the others
  if (state.peer.isEmpty() || state.path.isEmpty() || state.role.isEmpty()) {
    return;
  }
  using namespace payload;
  if (state.state == TransferStates::Finished || state.state == TransferStates::Received) {
    closeRunning(state, Succeeded);
  } else if (state.state == TransferStates::Failed) {
    closeRunning(state, Failed);
  } else if (state.state == TransferStates::Cancelled) {
    closeRunning(state, Cancelled);
  } else if (state.state == TransferStates::Sending || state.state == TransferStates::Receiving) {
    const auto known = m_runningByCoreId.constFind(state.id);
    if (known != m_runningByCoreId.constEnd()) {
      for (auto &entry : m_entries) {
        if (entry.id == *known) {
          entry.transferred = state.transferred;
          entry.size = state.size;
          entry.name = displayName(state.path, state.name);
          entry.reason = state.error;
          break;
        }
      }
      // the numbers are current in memory; too soon for the window and the file
      const auto lastTold = m_progressToldAt.constFind(*known);
      if (lastTold != m_progressToldAt.constEnd() && m_clock() - *lastTold < ProgressSignalIntervalMs) {
        return;
      }
      m_progressToldAt.insert(*known, m_clock());
      save();
      Q_EMIT changed();
      return;
    }
    Entry entry;
    entry.id = m_nextId++;
    entry.peer = state.peer;
    entry.name = displayName(state.path, state.name);
    entry.path = state.path;
    entry.role = state.role;
    entry.size = state.size;
    entry.transferred = state.transferred;
    entry.startedMs = m_clock();
    m_entries.append(entry);
    m_runningByCoreId.insert(state.id, entry.id);
    m_progressToldAt.insert(entry.id, entry.startedMs);
    prune();
    save();
    Q_EMIT changed();
  }
}

void TransferHistory::closeRunning(const payload::FileTransferState &state, const QString &result)
{
  const QString &reason = state.error;
  const auto known = m_runningByCoreId.constFind(state.id);
  quint64 id = 0;
  if (known != m_runningByCoreId.constEnd()) {
    id = *known;
    m_runningByCoreId.erase(known);
    m_progressToldAt.remove(id);
  } else {
    // an end without a seen start is whole in one state: it still says the
    // peer, the file and the direction
    id = m_nextId++;
  }
  for (auto &entry : m_entries) {
    if (entry.id == id && entry.result == Running) {
      entry.result = result;
      entry.reason = reason;
      entry.size = state.size;
      entry.transferred = state.transferred;
      entry.endedMs = m_clock();
      prune();
      save();
      Q_EMIT changed();
      return;
    }
  }
  // never seen running: file it whole, so a transfer that started before the
  // GUI did is not lost
  Entry entry;
  entry.id = id;
  entry.result = result;
  entry.reason = reason;
  entry.peer = state.peer;
  entry.name = displayName(state.path, state.name);
  entry.path = state.path;
  entry.role = state.role;
  entry.size = state.size;
  entry.transferred = state.transferred;
  entry.endedMs = m_clock();
  entry.startedMs = entry.endedMs;
  m_entries.append(entry);
  prune();
  save();
  Q_EMIT changed();
}

void TransferHistory::prune()
{
  const qint64 now = m_clock();
  const qint64 oldest = now - MaxAgeDays * MsPerDay;
  m_entries.erase(
      std::remove_if(
          m_entries.begin(), m_entries.end(),
          [oldest](const Entry &entry) { return (entry.endedMs != 0 ? entry.endedMs : entry.startedMs) < oldest; }
      ),
      m_entries.end()
  );
  while (m_entries.size() > MaxKeptEntries) {
    // the oldest entry goes first; a running one is always the newest
    m_entries.removeFirst();
  }
  quint64 highest = 0;
  for (const auto &entry : m_entries) {
    highest = qMax(highest, entry.id);
  }
  m_nextId = qMax(m_nextId, highest + 1);
}

void TransferHistory::load()
{
  m_entries.clear();
  m_runningByCoreId.clear();
  m_progressToldAt.clear();
  QFile stored(m_filePath);
  if (!stored.open(QIODevice::ReadOnly)) {
    return;
  }
  const auto document = QJsonDocument::fromJson(stored.readAll());
  if (!document.isObject()) {
    // a file that cannot be read is discarded; the history rebuilds itself
    return;
  }
  const auto entries = document.object().value(QStringLiteral("entries")).toArray();
  for (const auto &value : entries) {
    // an entry still marked running waits for markUnfinishedInterrupted: the
    // id of the core that ran it is not known here any more
    if (auto entry = fromJson(value.toObject())) {
      m_entries.append(*entry);
    }
  }
  quint64 highest = 0;
  for (const auto &entry : m_entries) {
    highest = qMax(highest, entry.id);
  }
  m_nextId = highest + 1;
  prune();
}

void TransferHistory::save()
{
  QJsonObject root;
  root.insert(QStringLiteral("version"), 1);
  QJsonArray entries;
  for (const auto &entry : m_entries) {
    entries.append(toJson(entry));
  }
  root.insert(QStringLiteral("entries"), entries);
  // only the folder of the file itself is made, nothing above or beside it
  const QDir folder(QFileInfo(m_filePath).absolutePath());
  if (!folder.exists() && !folder.mkpath(QStringLiteral("."))) {
    qWarning().noquote() << QStringLiteral("cannot make the folder of the transfer history: %1").arg(m_filePath);
    return;
  }
  QSaveFile stored(m_filePath);
  if (!stored.open(QIODevice::WriteOnly)) {
    qWarning().noquote() << QStringLiteral(
                              "cannot write the transfer history %1: %2")
                              .arg(QDir::toNativeSeparators(m_filePath), stored.errorString());
    return;
  }
  stored.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
  // a crash leaves the old file or the whole new one, never half of each
  if (!stored.commit()) {
    qWarning().noquote() << QStringLiteral(
                              "cannot keep the transfer history %1: %2")
                              .arg(QDir::toNativeSeparators(m_filePath), stored.errorString());
  }
}

} // namespace deskflow::gui
