/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QObject>
#include <QString>

#include <functional>
#include <memory>

namespace deskflow::gui {

namespace ipc {
class CoreIpcClient;
}
class SwitchNoticeWidget;

/**
 * @brief SwitchNoticeController shows the switch notice window for the switch
 *        notices the core sends on the local IPC channel.
 *
 * Nothing is shown while the switch notice setting is off. Notices that arrive
 * while one is on screen replace it, so there is never more than one window.
 */
class SwitchNoticeController : public QObject
{
  Q_OBJECT

public:
  using SoundAction = std::function<void()>;

  explicit SwitchNoticeController(ipc::CoreIpcClient *client, QObject *parent = nullptr);

  /**
   * @brief attach makes a controller for the client owned by the window and
   *        ends the one of the client it replaces. Call it for every new client.
   */
  static void attach(ipc::CoreIpcClient *client, QObject *owner);
  ~SwitchNoticeController() override;

  /**
   * @brief setSoundAction installs what plays the notice sound; by default it
   *        is the system beep, tests record the call instead.
   */
  void setSoundAction(const SoundAction &soundAction);

  // Observability for tests and for hiding the notice when the session ends.
  SwitchNoticeWidget *noticeWidget() const
  {
    return m_widget.get();
  }

Q_SIGNALS:
  void noticeShown(const QString &text);

private:
  void onCommandReceived(const QString &command, const QString &argument);
  void showNotice(const QString &computer);

  std::unique_ptr<SwitchNoticeWidget> m_widget;
  SoundAction m_soundAction;
};

} // namespace deskflow::gui
