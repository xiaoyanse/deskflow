/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "gui/core/FileTransferController.h"

#include <QPointer>
#include <QWidget>

class QDragEnterEvent;
class QDragLeaveEvent;
class QDragMoveEvent;
class QLabel;
class QProgressBar;
class QPushButton;
class QTimer;
class QVBoxLayout;

namespace deskflow::gui {

class DropTargetArea;

/**
 * @brief The edge switch pause is renewed at this interval while the window is shown;
 *        the lease itself is one MaxPauseSeconds long.
 */
constexpr int kPauseRenewalMs = 10000;

/**
 * @brief DropWindow is the frameless always-on-top tool window that accepts one
 *        local file and sends it to one of the target computers.
 *
 * The window shows the targets at their places in the layout, or one button
 * per target while the core told no place, and the progress of the transfer
 * it started. While it is shown it pauses edge switching and renews the pause;
 * hiding the window or starting a send releases it. It hides itself after a
 * send, on Escape, and after the auto-hide time without a drop.
 */
class DropWindow : public QWidget
{
  Q_OBJECT

public:
  /**
   * @param renewalMs pause renewal interval in milliseconds; tests pass a short
   *        value so the renewal does not wait for the real interval.
   */
  explicit DropWindow(FileTransferController *controller, int renewalMs = kPauseRenewalMs, QWidget *parent = nullptr);
  ~DropWindow() override;

  /**
   * @brief showAtCursor shows the window on the monitor under the cursor,
   *        placed by dropWindowGeometry.
   */
  void showAtCursor();

Q_SIGNALS:
  /**
   * @brief sendStarted tells that a drop was sent to a target and the window hid itself.
   */
  void sendStarted();

  /**
   * @brief windowShown and windowHidden bracket the period in which the user may
   *        drag across an edge.
   */
  void windowShown();
  void windowHidden();

protected:
  void dragEnterEvent(QDragEnterEvent *event) override;
  void dragMoveEvent(QDragMoveEvent *event) override;
  void dragLeaveEvent(QDragLeaveEvent *event) override;
  void dropEvent(QDropEvent *event) override;
  void showEvent(QShowEvent *event) override;
  void hideEvent(QHideEvent *event) override;
  void keyPressEvent(QKeyEvent *event) override;

  // protected so tests can drop a file and start a send without synthesizing events
  void acceptFile(const QString &path);
  void sendTo(const QString &target);

private:
  void buildUi();
  void cancelTransfer();
  void renewSwitchPause();
  void pauseSwitch();
  void releaseSwitchPause();
  void onTransferStatusUpdated(
      quint32 id, const QString &state, qint64 transferred, qint64 size, const QString &error, const QString &name,
      const QString &peer, const QString &path, const QString &role
  );
  void updateProgress(const QString &text, qint64 transferred, qint64 size);
  void startAutoHideTimer();

  QPointer<FileTransferController> m_controller;
  QLabel *m_fileLabel = nullptr;
  QLabel *m_stateLabel = nullptr;
  QProgressBar *m_progress = nullptr;
  QPushButton *m_cancelButton = nullptr;
  DropTargetArea *m_targetArea = nullptr;
  QTimer *m_autoHideTimer = nullptr;
  QTimer *m_renewTimer = nullptr;
  QString m_filePath;
  /// m_target is the computer the file in hand was sent to; with the peer and
  /// the role of a report it identifies the transfer of this window, where a
  /// report of a file arriving at the same time would be mistaken for it.
  QString m_target;
  quint32 m_transferId = 0;
  bool m_awaitingTransferId = false;
  bool m_pauseActive = false;
};

} // namespace deskflow::gui
