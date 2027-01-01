/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2027 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "gui/widgets/TransferCenterWindow.h"

#include "common/IpcPayload.h"
#include "gui/core/FileReveal.h"
#include "gui/core/FileTransferNotifier.h"
#include "gui/core/FileTransferController.h"

#include <QDateTime>
#include <QDesktopServices>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

namespace deskflow::gui {

namespace payload = ::deskflow::ipc;

namespace {

//! Columns of the list, in the order they are shown.
enum Column
{
  Name,
  Peer,
  Direction,
  Size,
  Time,
  Result,
  Actions
};

QString sizeText(qint64 bytes)
{
  if (bytes <= 0) {
    return QStringLiteral("-");
  }
  // the unit follows the size, the way the settings page writes them
  const auto size = static_cast<double>(bytes);
  if (bytes < 1024) {
    return QStringLiteral("%1 B").arg(bytes);
  }
  if (bytes < 1024 * 1024) {
    return QStringLiteral("%1 KiB").arg(size / 1024, 0, 'f', 1);
  }
  if (bytes < 1024LL * 1024 * 1024) {
    return QStringLiteral("%1 MiB").arg(size / (1024 * 1024), 0, 'f', 1);
  }
  return QStringLiteral("%1 GiB").arg(size / (1024LL * 1024 * 1024), 0, 'f', 1);
}

QString timeText(qint64 startedMs, qint64 endedMs)
{
  const QDateTime started = QDateTime::fromMSecsSinceEpoch(startedMs);
  const QString format = QStringLiteral("MM-dd hh:mm");
  return endedMs > startedMs + 60000
             ? QStringLiteral("%1-%2").arg(
                   started.toString(format), QDateTime::fromMSecsSinceEpoch(endedMs).toString(QStringLiteral("hh:mm"))
               )
             : started.toString(format);
}

} // namespace

TransferCenterWindow::TransferCenterWindow(
    TransferHistory *history, FileTransferController *controller, QWidget *parent
)
    : QWidget(parent),
      m_history(history),
      m_controller(controller),
      // a monotonic clock: the cooldown must not stretch when the system time
      // is set back
      m_clock([] {
        // started once, at the first ask; every later ask reads the same timer
        static const QElapsedTimer clock = [] {
          QElapsedTimer started;
          started.start();
          return started;
        }();
        return clock.elapsed();
      }),
      m_confirmClear([] {
        return QMessageBox::question(
                   nullptr, QObject::tr("Clear History"), QObject::tr("Forget every transfer in the list?")
               ) == QMessageBox::Yes;
      })
{
  setWindowTitle(tr("Transfer Center"));

  auto *layout = new QVBoxLayout(this);
  m_emptyNote = new QLabel(tr("No transfers yet. Drop a file on the edge to send one."), this);
  layout->addWidget(m_emptyNote);

  m_list = new QTreeWidget(this);
  m_list->setRootIsDecorated(false);
  m_list->setHeaderLabels({tr("File"), tr("Computer"), tr("Direction"), tr("Size"), tr("Time"), tr("Result")});
  layout->addWidget(m_list, 1);

  auto *buttons = new QHBoxLayout();
  buttons->addStretch(1);
  m_clearButton = new QPushButton(tr("Clear History"), this);
  buttons->addWidget(m_clearButton);
  layout->addLayout(buttons);

  connect(m_clearButton, &QPushButton::clicked, this, &TransferCenterWindow::clearHistory);
  connect(m_history, &TransferHistory::changed, this, &TransferCenterWindow::rebuild);
  rebuild();
}

void TransferCenterWindow::rebuild()
{
  m_list->clear();
  const bool empty = m_history->isEmpty();
  m_emptyNote->setVisible(empty);
  m_list->setVisible(!empty);
  m_clearButton->setVisible(!empty);
  if (empty) {
    return;
  }

  for (const auto &entry : m_history->entries()) {
    auto *row = new QTreeWidgetItem(m_list);
    row->setText(Name, entry.name);
    row->setText(Peer, entry.peer);
    row->setText(Direction, entry.role == payload::TransferStates::Sending ? tr("Sent to") : tr("Received from"));
    row->setText(
        Size, entry.result == TransferHistory::Running && entry.transferred > 0
                  ? QStringLiteral("%1 / %2").arg(sizeText(entry.transferred), sizeText(entry.size))
                  : sizeText(entry.size)
    );
    row->setText(Time, timeText(entry.startedMs, entry.endedMs));

    QString result = entry.result;
    if (entry.result == TransferHistory::Running) {
      result = tr("In progress");
    } else if (entry.result == TransferHistory::Succeeded) {
      result = tr("Done");
    } else if (entry.result == TransferHistory::Failed) {
      result = tr("Failed");
    } else if (entry.result == TransferHistory::Interrupted) {
      result = tr("Interrupted");
    } else if (entry.result == TransferHistory::Cancelled) {
      result = tr("Cancelled");
    }
    // the stored reason is a word; the column shows what the notification says
    if (!entry.reason.isEmpty()) {
      result = QStringLiteral("%1: %2").arg(result, FileTransferNotifier::failureText(entry.reason));
    }
    row->setText(Result, entry.retried ? QStringLiteral("%1 (%2)").arg(result, tr("sent again")) : result);

    auto *actions = new QWidget(m_list);
    auto *cell = new QHBoxLayout(actions);
    cell->setContentsMargins(0, 0, 0, 0);
    const bool ended = entry.result != TransferHistory::Running;
    if (entry.result == TransferHistory::Failed || entry.result == TransferHistory::Interrupted ||
        entry.result == TransferHistory::Cancelled) {
      auto *retry = new QPushButton(tr("Retry"), actions);
      // a file that is gone cannot be sent again, whatever the button says
      const bool sourceThere = QFileInfo::exists(entry.path);
      retry->setEnabled(sourceThere && entry.role == payload::TransferStates::Sending);
      if (!sourceThere) {
        retry->setToolTip(tr("The file is no longer on this computer"));
      }
      const auto entryCopy = entry;
      connect(retry, &QPushButton::clicked, this, [this, entryCopy] { retryEntry(entryCopy); });
      cell->addWidget(retry);
    }
    if (ended && QFileInfo::exists(entry.path)) {
      auto *folder = new QPushButton(tr("Open Folder"), actions);
      const auto entryCopy = entry;
      connect(folder, &QPushButton::clicked, this, [this, entryCopy] { openFolder(entryCopy); });
      cell->addWidget(folder);
    }
    cell->addStretch(1);
    m_list->setItemWidget(row, Actions, actions);
    m_list->setColumnWidth(Actions, 220);
  }
}

bool TransferCenterWindow::canRetryEntry(const TransferHistory::Entry &entry) const
{
  return entry.role == payload::TransferStates::Sending && QFileInfo::exists(entry.path) &&
         m_retryGate.canAttempt(entry.id, m_clock());
}

void TransferCenterWindow::retryEntry(const TransferHistory::Entry &entry)
{
  // the retry is an ordinary send: the other computer is asked about it just
  // like any first one, and the same entry of the drop window is used
  if (!m_controller || !canRetryEntry(entry)) {
    return;
  }
  m_retryGate.markAttempt(entry.id, m_clock());
  m_controller->sendFile(entry.peer, entry.path);
  m_history->markRetried(entry.id);
}

void TransferCenterWindow::openFolder(const TransferHistory::Entry &entry)
{
  // where the system can, the file is shown selected in its folder; a system
  // that cannot only gets the folder opened
  const QFileInfo file(entry.path);
  if (const auto reveal = revealCommand(entry.path)) {
    QProcess::startDetached(reveal->program, reveal->arguments);
    return;
  }
  QDesktopServices::openUrl(QUrl::fromLocalFile(file.absolutePath()));
}

void TransferCenterWindow::clearHistory()
{
  if (!m_confirmClear()) {
    return;
  }
  m_history->clear();
}

} // namespace deskflow::gui
