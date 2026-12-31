/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QString>
#include <QWidget>

class QLabel;
class QPropertyAnimation;
class QTimer;

namespace deskflow::gui {

/**
 * @brief kNoticeFadeMs is how long the switch notice takes to fade out.
 */
constexpr int kNoticeFadeMs = 300;

/**
 * @brief kNoticeTopMargin is the gap between the top edge of the screen and the notice.
 */
constexpr int kNoticeTopMargin = 24;

/**
 * @brief SwitchNoticeWidget is the frameless always-on-top window that shows
 *        for a moment which computer the cursor moved to.
 *
 * The window never takes the focus and lets the mouse pass through it, so it
 * does not get in the way of the application under it. It stays for the hold
 * time of the last notice, then fades out and hides itself.
 */
class SwitchNoticeWidget : public QWidget
{
  Q_OBJECT

public:
  /**
   * @param fadeMs length of the fade out; tests pass a short value.
   */
  explicit SwitchNoticeWidget(int fadeMs = kNoticeFadeMs, QWidget *parent = nullptr);

  /**
   * @brief showNotice shows the text at the top centre of the screen under the
   *        cursor and restarts the hold time; a notice shown again replaces the
   *        one on screen.
   */
  void showNotice(const QString &text, int holdMs);

  bool isNoticeVisible() const
  {
    return isVisible();
  }
  bool isFading() const;
  const QString &text() const
  {
    return m_text;
  }
  int holdMs() const
  {
    return m_holdMs;
  }

private:
  void placeOnScreen();
  void beginFade();

  QLabel *m_label = nullptr;
  QTimer *m_holdTimer = nullptr;
  QPropertyAnimation *m_fade = nullptr;
  QString m_text;
  int m_holdMs = 0;
};

} // namespace deskflow::gui
