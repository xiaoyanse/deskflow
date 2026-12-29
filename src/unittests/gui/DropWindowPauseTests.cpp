/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "gui/core/FileTransferController.h"
#include "gui/ipc/CoreIpcClient.h"
#include "gui/widgets/DropWindow.h"

#include "common/IpcPayload.h"

#include <QList>
#include <QPair>
#include <QTest>

namespace {

using namespace deskflow::ipc;
using deskflow::gui::DropWindow;
using deskflow::gui::FileTransferController;
using deskflow::gui::ipc::CoreIpcClient;

// short renewal interval so the tests cover several ticks without waiting for the real one
constexpr int kRenewMs = 20;

class RecordingClient : public CoreIpcClient
{
public:
  RecordingClient() = default;

  QList<QPair<QString, QString>> m_commands;

protected:
  void sendCommand(const QString &command, const QString &argument) override
  {
    m_commands.append({command, argument});
  }
};

class TestDropWindow : public DropWindow
{
public:
  TestDropWindow(FileTransferController *controller, int renewalMs) : DropWindow(controller, renewalMs)
  {
    // do nothing
  }

  // the base keeps these protected so tests can drive them without synthesizing events
  void acceptPath(const QString &path)
  {
    acceptFile(path);
  }
  void sendToTarget(const QString &target)
  {
    sendTo(target);
  }
};

QList<QPair<QString, QString>> pauseCommands(const QList<QPair<QString, QString>> &commands)
{
  QList<QPair<QString, QString>> result;
  for (const auto &entry : commands) {
    if (entry.first == Commands::SwitchPause) {
      result.append(entry);
    }
  }
  return result;
}

int secondsOf(const QString &argument)
{
  const auto pause = decodePayload<SwitchPause>(argument);
  return pause.has_value() ? pause->seconds : -1;
}

} // namespace

class DropWindowPauseTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // Tests are run in order top to bottom
  void show_sendsThePauseOnce();
  void shownWindow_renewsThePause();
  void hide_releasesThePauseAndStopsRenewal();
  void send_releasesBeforeTheSendGoesOut();
  void destruction_releasesThePause();
};

void DropWindowPauseTests::show_sendsThePauseOnce()
{
  RecordingClient client;
  FileTransferController controller(&client);
  TestDropWindow window(&controller, kRenewMs);

  window.show();

  // the first pause goes out synchronously with the show, exactly once
  const auto pauses = pauseCommands(client.m_commands);
  QCOMPARE(pauses.size(), 1);
  QCOMPARE(secondsOf(pauses.constFirst().second), MaxPauseSeconds);
  QVERIFY(client.m_commands.constFirst().first == Commands::SwitchPause);
}

void DropWindowPauseTests::shownWindow_renewsThePause()
{
  RecordingClient client;
  FileTransferController controller(&client);
  TestDropWindow window(&controller, kRenewMs);

  window.show();
  QCOMPARE(pauseCommands(client.m_commands).size(), 1);

  QTest::qWait(kRenewMs * 3 + 20);

  // several ticks happened and every one of them renewed the same lease value
  const auto pauses = pauseCommands(client.m_commands);
  QVERIFY(pauses.size() >= 2);
  for (const auto &pause : pauses) {
    QCOMPARE(secondsOf(pause.second), MaxPauseSeconds);
  }
  // no release while the window stays shown
  for (const auto &entry : client.m_commands) {
    QVERIFY(!(entry.first == Commands::SwitchPause && secondsOf(entry.second) == 0));
  }
}

void DropWindowPauseTests::hide_releasesThePauseAndStopsRenewal()
{
  RecordingClient client;
  FileTransferController controller(&client);
  TestDropWindow window(&controller, kRenewMs);

  window.show();
  QTest::qWait(kRenewMs + 10);

  window.hide();
  QCOMPARE(secondsOf(client.m_commands.constLast().second), 0);

  const int countAtHide = client.m_commands.size();
  QTest::qWait(kRenewMs * 2 + 20);
  QCOMPARE(client.m_commands.size(), countAtHide);
}

void DropWindowPauseTests::send_releasesBeforeTheSendGoesOut()
{
  RecordingClient client;
  FileTransferController controller(&client);
  TestDropWindow window(&controller, kRenewMs);

  window.show();
  window.acceptPath(QStringLiteral("C:/ft/报告.pdf"));
  const int countBeforeSend = client.m_commands.size();

  window.sendToTarget(QStringLiteral("书房电脑"));
  QVERIFY(!window.isVisible());

  int releaseIndex = -1;
  int sendIndex = -1;
  const auto &commands = client.m_commands;
  for (int index = countBeforeSend; index < commands.size(); index++) {
    if (commands.at(index).first == Commands::SwitchPause && secondsOf(commands.at(index).second) == 0) {
      releaseIndex = index;
    }
    if (commands.at(index).first == Commands::FileSend) {
      sendIndex = index;
    }
  }
  QVERIFY(releaseIndex != -1);
  QVERIFY(sendIndex != -1);
  QVERIFY(releaseIndex < sendIndex);

  const auto file = decodePayload<FileSend>(commands.at(sendIndex).second);
  QVERIFY(file.has_value());
  QCOMPARE(file->target, QStringLiteral("书房电脑"));
  QCOMPARE(file->path, QStringLiteral("C:/ft/报告.pdf"));

  // a released pause is not renewed after the window hid itself
  const int countAtEnd = commands.size();
  QTest::qWait(kRenewMs * 2 + 20);
  QCOMPARE(client.m_commands.size(), countAtEnd);
}

void DropWindowPauseTests::destruction_releasesThePause()
{
  RecordingClient client;
  FileTransferController controller(&client);

  auto *window = new TestDropWindow(&controller, kRenewMs);
  window->show();
  delete window;

  QCOMPARE(secondsOf(client.m_commands.constLast().second), 0);
}

QTEST_MAIN(DropWindowPauseTests)

#include "DropWindowPauseTests.moc"
