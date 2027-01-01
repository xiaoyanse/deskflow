/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "SwitchNoticeController.h"

#include "common/Settings.h"
#include "common/SwitchNoticePayload.h"
#include "gui/ipc/CoreIpcClient.h"
#include "gui/widgets/SwitchNoticeWidget.h"

#include <QApplication>
#include <QDebug>

namespace deskflow::gui {

namespace payload = deskflow::ipc;

namespace {

constexpr int kSecondsToMs = 1000;

int holdMs()
{
  // the dialog bounds the value; a hand-edited settings file is bounded here too
  const int seconds = Settings::value(Settings::Gui::SwitchNoticeDurationSeconds).toInt();
  return qBound(1, seconds, 10) * kSecondsToMs;
}

} // namespace

SwitchNoticeController::SwitchNoticeController(ipc::CoreIpcClient *client, QObject *parent) : QObject(parent)
{
  m_soundAction = [] { QApplication::beep(); };

  if (client) {
    connect(client, &ipc::CoreIpcClient::commandReceived, this, &SwitchNoticeController::onCommandReceived);
  }
}

SwitchNoticeController::~SwitchNoticeController() = default;

void SwitchNoticeController::attach(ipc::CoreIpcClient *client, QObject *owner)
{
  // a fresh client means the last core session ended; its notice goes away with its controller
  const auto previous = owner->findChildren<SwitchNoticeController *>();
  for (auto *controller : previous) {
    delete controller;
  }
  new SwitchNoticeController(client, owner);
}

void SwitchNoticeController::setSoundAction(const SoundAction &soundAction)
{
  m_soundAction = soundAction;
}

void SwitchNoticeController::onCommandReceived(const QString &command, const QString &argument)
{
  if (command != payload::SwitchNoticeCommand) {
    return;
  }

  // the switch itself happened already; a notice that cannot be read is skipped with a line
  const auto notice = payload::decodePayload<payload::SwitchNotice>(argument);
  if (!notice) {
    qWarning().noquote() << QStringLiteral("core ipc got invalid switch notice");
    return;
  }

  showNotice(notice->computer);
}

void SwitchNoticeController::showNotice(const QString &computer)
{
  if (!Settings::value(Settings::Gui::SwitchNoticeEnabled).toBool()) {
    return;
  }

  // the name is what a layout shows for the computer, so it is taken as it is
  const auto showName = Settings::value(Settings::Gui::SwitchNoticeShowName).toBool();
  const auto text = showName ? tr("Switched to %1").arg(computer) : tr("Switched computer");

  if (!m_widget) {
    m_widget = std::make_unique<SwitchNoticeWidget>();
  }
  m_widget->showNotice(text, holdMs());

  if (Settings::value(Settings::Gui::SwitchNoticeSound).toBool() && m_soundAction) {
    m_soundAction();
  }

  Q_EMIT noticeShown(text);
}

} // namespace deskflow::gui
