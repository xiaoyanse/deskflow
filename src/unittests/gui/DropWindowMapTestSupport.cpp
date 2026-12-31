/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "DropWindowMapTestSupport.h"

#include <QCoreApplication>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QLabel>
#include <QMimeData>
#include <QPushButton>
#include <QTest>
#include <QUrl>
#include <QWindow>

namespace deskflow::test::dropwindow {

using namespace deskflow::ipc;
using deskflow::gui::DropWindow;
using deskflow::gui::FileTransferController;

namespace {
constexpr int kRenewMs = 60000;
}

const QString kHost{QStringLiteral("host")};
const QString kStudy{QStringLiteral("书房电脑")};

void RecordingClient::feed(const QString &command, const QString &argument)
{
  Q_EMIT commandReceived(command, argument);
}

QList<QPair<QString, QString>> RecordingClient::commandsNamed(const QString &command) const
{
  QList<QPair<QString, QString>> result;
  for (const auto &entry : m_commands) {
    if (entry.first == command) {
      result.append(entry);
    }
  }
  return result;
}

void RecordingClient::sendCommand(const QString &command, const QString &argument)
{
  m_commands.append({command, argument});
}

TestDropWindow::TestDropWindow(FileTransferController *controller) : DropWindow(controller, kRenewMs)
{
}

void TestDropWindow::acceptPath(const QString &path)
{
  acceptFile(path);
}

void TestDropWindow::showAt(const QPoint &point)
{
  move(point);
  show();
  QVERIFY(QTest::qWaitForWindowExposed(this));
  // The tiles are hit-tested through the layout, which settles after the show.
  QTRY_VERIFY(size().width() > 20 && size().height() > 20);
}

// the host at the origin, one target to the left of it and this computer left of that
QList<FileTargetPlace> places()
{
  return {{kHost, 0, 0, false}, {kStudy, -1, 0, false}, {SelfPlaceName, -2, 0, true}};
}

/**
 * @brief drop lets a drag of \p path arrive over the window at a global
 *        position and be released there, the way the window system delivers
 *        it: through the window handle, which finds the child under the
 *        pointer and, behind it, the window that takes drops.
 */
void drop(DropWindow &window, const QPoint &globalPos, const QString &path)
{
  QMimeData mime;
  mime.setUrls({QUrl::fromLocalFile(path)});
  const QPointF position(window.mapFromGlobal(globalPos));
  QDragEnterEvent enter(position.toPoint(), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
  QCoreApplication::sendEvent(window.windowHandle(), &enter);
  QDropEvent event(position, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
  QCoreApplication::sendEvent(window.windowHandle(), &event);
}

QString sentTarget(const RecordingClient &client)
{
  const auto sends = client.commandsNamed(Commands::FileSend);
  QString target;
  for (const auto &send : sends) {
    const auto file = decodePayload<FileSend>(send.second);
    if (file.has_value()) {
      target += file->target;
    }
  }
  return target;
}

/// labelTexts are the texts of the labels that are not hidden.
QStringList labelTexts(const DropWindow &window)
{
  QStringList texts;
  for (auto *label : window.findChildren<QLabel *>()) {
    if (!label->isHidden()) {
      texts.append(label->text());
    }
  }
  return texts;
}

QPushButton *buttonWithText(const DropWindow &window, const QString &text)
{
  for (auto *button : window.findChildren<QPushButton *>()) {
    if (button->text() == text) {
      return button;
    }
  }
  return nullptr;
}

} // namespace deskflow::test::dropwindow
