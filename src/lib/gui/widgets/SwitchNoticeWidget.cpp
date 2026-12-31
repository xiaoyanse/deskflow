/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "SwitchNoticeWidget.h"

#include <QAbstractAnimation>
#include <QCursor>
#include <QGuiApplication>
#include <QLabel>
#include <QPropertyAnimation>
#include <QScreen>
#include <QTimer>
#include <QVBoxLayout>

namespace deskflow::gui {

SwitchNoticeWidget::SwitchNoticeWidget(int fadeMs, QWidget *parent)
    : QWidget(parent, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint)
{
  // never activate the window: the keystrokes belong to the application the user works in
  setAttribute(Qt::WA_ShowWithoutActivating);
  // let clicks reach the window under the notice (not verified on every platform yet)
  setAttribute(Qt::WA_TransparentForMouseEvents);
  // the corners of the notice are drawn by the style sheet, not by the window
  setAttribute(Qt::WA_TranslucentBackground);
  setFocusPolicy(Qt::NoFocus);

  m_label = new QLabel(this);
  m_label->setAlignment(Qt::AlignCenter);
  // its own colors: the notice must read on any desktop theme
  m_label->setStyleSheet(QStringLiteral(
      "QLabel { background-color: rgba(50, 50, 50, 205); color: #ffffff; border-radius: 8px; padding: 10px 20px; }"
  ));

  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->addWidget(m_label);

  m_holdTimer = new QTimer(this);
  m_holdTimer->setSingleShot(true);
  m_holdTimer->setObjectName(QStringLiteral("switchNoticeHold"));
  connect(m_holdTimer, &QTimer::timeout, this, &SwitchNoticeWidget::beginFade);

  m_fade = new QPropertyAnimation(this, "windowOpacity", this);
  m_fade->setDuration(fadeMs);
  m_fade->setStartValue(1.0);
  m_fade->setEndValue(0.0);
  m_fade->setObjectName(QStringLiteral("switchNoticeFade"));
  connect(m_fade, &QPropertyAnimation::finished, this, &SwitchNoticeWidget::hide);
}

void SwitchNoticeWidget::showNotice(const QString &text, int holdMs)
{
  // a notice that arrives while one fades out is shown fully again
  m_fade->stop();
  setWindowOpacity(1.0);

  m_text = text;
  m_holdMs = holdMs;
  m_label->setText(text);

  placeOnScreen();
  show();
  raise();

  m_holdTimer->start(holdMs);
}

bool SwitchNoticeWidget::isFading() const
{
  return m_fade->state() == QAbstractAnimation::Running;
}

void SwitchNoticeWidget::placeOnScreen()
{
  // the cursor is on this computer when the notice arrives, so that is the screen to use
  auto *screen = QGuiApplication::screenAt(QCursor::pos());
  if (!screen) {
    screen = QGuiApplication::primaryScreen();
  }
  if (!screen) {
    return;
  }

  adjustSize();
  const auto area = screen->availableGeometry();
  const auto x = area.left() + (area.width() - width()) / 2;
  move(x, area.top() + kNoticeTopMargin);
}

void SwitchNoticeWidget::beginFade()
{
  m_fade->start();
}

} // namespace deskflow::gui
