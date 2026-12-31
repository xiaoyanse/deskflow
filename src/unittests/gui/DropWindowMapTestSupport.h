/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "common/IpcPayload.h"
#include "gui/ipc/CoreIpcClient.h"
#include "gui/widgets/DropWindow.h"

#include <QPair>
#include <QStringList>

class QPushButton;

namespace deskflow::test::dropwindow {

extern const QString kHost;
extern const QString kStudy;

class RecordingClient : public gui::ipc::CoreIpcClient
{
public:
  QList<QPair<QString, QString>> m_commands;

  void feed(const QString &command, const QString &argument);
  QList<QPair<QString, QString>> commandsNamed(const QString &command) const;

protected:
  void sendCommand(const QString &command, const QString &argument) override;
};

class TestDropWindow : public gui::DropWindow
{
public:
  explicit TestDropWindow(gui::FileTransferController *controller);

  void acceptPath(const QString &path);
  void showAt(const QPoint &point);
};

QList<ipc::FileTargetPlace> places();
void drop(gui::DropWindow &window, const QPoint &globalPos, const QString &path);
QString sentTarget(const RecordingClient &client);
QStringList labelTexts(const gui::DropWindow &window);
QPushButton *buttonWithText(const gui::DropWindow &window, const QString &text);

} // namespace deskflow::test::dropwindow
