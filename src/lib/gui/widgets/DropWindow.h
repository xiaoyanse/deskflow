/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "gui/core/FileTransferController.h"

#include <QPointer>
#include <QWidget>

class QLabel;
class QProgressBar;
class QPushButton;
class QTimer;
class QVBoxLayout;

namespace deskflow::gui {

/**
 * @brief DropWindow is the frameless always-on-top tool window that accepts one
 *        local file and sends it to one of the target computers.
 *
 * The window shows one button per target and the progress of the transfer it
 * started. It hides itself after a send, on Escape, and after the auto-hide
 * time without a drop. The edge-switch pause is not managed here.
 */
class DropWindow : public QWidget
{
  Q_OBJECT

public:
  explicit DropWindow(FileTransferController *controller, QWidget *parent = nullptr);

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
  void dropEvent(QDropEvent *event) override;
  void hideEvent(QHideEvent *event) override;
  void keyPressEvent(QKeyEvent *event) override;

private:
  void buildUi();
  void rebuildTargetButtons();
  void acceptFile(const QString &path);
  void sendTo(const QString &target);
  void cancelTransfer();
  void onTransferStatusUpdated(quint32 id, const QString &state, qint64 transferred, qint64 size, const QString &error);
  void updateProgress(const QString &text, qint64 transferred, qint64 size);
  void startAutoHideTimer();

  QPointer<FileTransferController> m_controller;
  QLabel *m_fileLabel = nullptr;
  QLabel *m_stateLabel = nullptr;
  QProgressBar *m_progress = nullptr;
  QPushButton *m_cancelButton = nullptr;
  QVBoxLayout *m_targetLayout = nullptr;
  QTimer *m_autoHideTimer = nullptr;
  QString m_filePath;
  QStringList m_targets;
  quint32 m_transferId = 0;
  bool m_awaitingTransferId = false;
};

} // namespace deskflow::gui
