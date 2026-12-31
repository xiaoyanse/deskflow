/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "common/IpcPayload.h"

#include <QDialog>

class QLabel;
class QPushButton;
class QTimer;

namespace deskflow::gui {

/**
 * @brief FileReceivePromptDialog asks the user to take an incoming file or to decline it.
 *
 * The dialog stays above other windows but is not modal and does not take the
 * keyboard focus when it appears, so it never interrupts the work in hand; the
 * user answers with the mouse. Closing it, or letting the countdown run out,
 * is a decline. It hides itself after an answer or once the core ended the
 * request; the owner deletes it on closed().
 */
class FileReceivePromptDialog : public QDialog
{
  Q_OBJECT

public:
  /**
   * @brief kCloseDelayMs is how long the reason stays readable before the dialog closes.
   */
  constexpr static int kCloseDelayMs = 3000;

  explicit FileReceivePromptDialog(
      quint32 id, const QString &source, const QString &name, qint64 size, QWidget *parent = nullptr
  );
  ~FileReceivePromptDialog() override = default;

  quint32 id() const
  {
    return m_id;
  }

  /**
   * @brief secondsLeft is the time left before the dialog declines by itself; 0 once it did.
   */
  int secondsLeft() const
  {
    return m_secondsLeft;
  }

  /**
   * @brief resolution is the reason the core ended the request with, or empty while it is open.
   */
  QString resolution() const
  {
    return m_resolution;
  }

  /**
   * @brief setCloseDelayMs sets how long a reason stays readable; it applies when set before resolve().
   */
  void setCloseDelayMs(int milliseconds)
  {
    m_closeDelayMs = milliseconds;
  }

  /**
   * @brief resolve ends the request the way the core reports it; the dialog closes by itself.
   */
  void resolve(const QString &reason);

  /**
   * @brief displayName makes a name from the core safe to read: no control characters, no markup, bounded length.
   */
  static QString displayName(const QString &name);

Q_SIGNALS:
  /**
   * @brief answered carries the user's answer, or the decline of a countdown that ran out.
   */
  void answered(quint32 id, bool accept);

  /**
   * @brief closed tells the owner that the dialog hid itself and can be deleted.
   */
  void closed();

private Q_SLOTS:
  void tick();

protected:
  void showEvent(QShowEvent *event) override;
  void closeEvent(QCloseEvent *event) override;

public Q_SLOTS:
  void reject() override;

private:
  void decline();
  void finish();
  void showResolution(const QString &reason);

  quint32 m_id{0};
  QString m_resolution;
  int m_secondsLeft{deskflow::ipc::ReceiveAskTimeoutSeconds};
  int m_closeDelayMs{kCloseDelayMs};
  bool m_ending{false};
  QLabel *m_lblSource = nullptr;
  QLabel *m_lblCountdown = nullptr;
  QPushButton *m_btnAccept = nullptr;
  QPushButton *m_btnDecline = nullptr;
  QTimer *m_timer = nullptr;
};

} // namespace deskflow::gui
