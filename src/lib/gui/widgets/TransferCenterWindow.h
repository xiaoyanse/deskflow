/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2027 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "gui/core/RetryGate.h"
#include "gui/core/TransferHistory.h"

#include <QPointer>
#include <QWidget>

#include <functional>

class QTreeWidget;
class QLabel;
class QPushButton;

namespace deskflow::gui {

class FileTransferController;

/**
 * @brief TransferCenterWindow is the non-modal window that lists what the
 *        transfers of this computer did and lets the user act on them.
 *
 * An empty history says so in one line. A running transfer shows its progress;
 * a failed or interrupted one offers a retry, which sends the same file to the
 * same computer over the entry the drop window uses, at most once per
 * cooldown, and only while the file is still there. A finished one offers
 * opening the folder it landed in or was sent from. Clearing the history asks
 * first; the ask is replaceable so tests can answer for the user.
 */
class TransferCenterWindow : public QWidget
{
  Q_OBJECT

public:
  explicit TransferCenterWindow(
      TransferHistory *history, FileTransferController *controller, QWidget *parent = nullptr
  );

  /// setConfirmClear replaces the ask that clearing the history shows; tests
  /// answer for the user here.
  void setConfirmClear(std::function<bool()> confirm)
  {
    m_confirmClear = std::move(confirm);
  }

  /// controller is the controller this window retries through.
  FileTransferController *controller() const
  {
    return m_controller;
  }

  /// setClock replaces the clock the cooldown counts with; tests pass a
  /// movable one.
  void setClock(std::function<qint64()> clock)
  {
    m_clock = std::move(clock);
  }

  /// canRetryEntry tells whether the retry of an entry would be sent now:
  /// the file must be there and the cooldown of the entry must be over.
  bool canRetryEntry(const TransferHistory::Entry &entry) const;

  /// retryEntry sends the transfer again and is what the retry button calls.
  void retryEntry(const TransferHistory::Entry &entry);

private:
  void rebuild();
  void clearHistory();
  void openFolder(const TransferHistory::Entry &entry);

  TransferHistory *m_history = nullptr;
  QPointer<FileTransferController> m_controller;
  QTreeWidget *m_list = nullptr;
  QLabel *m_emptyNote = nullptr;
  QPushButton *m_clearButton = nullptr;
  RetryGate m_retryGate;
  std::function<qint64()> m_clock;
  std::function<bool()> m_confirmClear;
};

} // namespace deskflow::gui
