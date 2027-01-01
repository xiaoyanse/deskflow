/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "DropWindowMapTestSupport.h"

#include "../shared/FileDiskTestUtil.h"
#include "gui/core/FileTransferController.h"
#include "gui/widgets/DropTargetArea.h"
#include "gui/widgets/DropTargetLayout.h"
#include "gui/widgets/DropTargetMap.h"

#include <QApplication>
#include <QFileInfo>
#include <QPushButton>
#include <QTest>
#include <QWindow>

using namespace deskflow::ipc;
using namespace deskflow::test::dropwindow;
using deskflow::gui::DropTargetMap;
using deskflow::gui::DropWindow;
using deskflow::gui::FileTransferController;
using deskflow::gui::layoutTargets;

class DropWindowMapTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // Tests are run in order top to bottom
  void initTestCase();

  void places_showTheMapInsteadOfButtons();
  void noPlaces_keepTheButtons();
  void targetWithoutPlace_getsAButtonBelowTheMap();
  void noTargets_showsANoteInsteadOfButtons();
  void dropOnATile_sendsToThatComputer();
  void dropOnSelfOrGreyedTile_sendsNothing();
  void localFocus_arrowTabAndReturn_sendFromTheKeyboard();
  void desktopFocus_arrowTabAndReturn_sendFromTheKeyboard();
  void keyboardCycle_skipsBlockedTileAndKeepsSelfLabel();
  void askedState_isShownAsWaiting_andTheEndStateReplacesIt();
  void show_asksForTheTargetsOnce();

private:
  enum class FocusScope { Local, Desktop };
  void exerciseKeyboardFocus(FocusScope scope);

  // the scratch folder of the file that is dropped; declared before the slots
  deskflow::test::TestTempDir m_scratch{QStringLiteral("DropWindowMapTests")};
  QString m_filePath;
};

void DropWindowMapTests::initTestCase()
{
  QVERIFY(m_scratch.isValid());
  m_filePath = m_scratch.filePath(QStringLiteral("报告.pdf"));
  QVERIFY(deskflow::test::writeFile(m_filePath, "report"));
}

void DropWindowMapTests::places_showTheMapInsteadOfButtons()
{
  RecordingClient client;
  FileTransferController controller(&client);
  DropWindow window(&controller);
  client.feed(Commands::FileTargets, encodePayload(FileTargets{{kHost, kStudy}, 0, places()}));
  window.show();
  QVERIFY(QTest::qWaitForWindowExposed(&window));

  auto *map = window.findChild<DropTargetMap *>();
  QVERIFY(map);
  QVERIFY(map->isVisible());
  QCOMPARE(map->places().size(), 3);
  QVERIFY(map->places().at(2).isSelf);
  // the name of the self place is not what the tile shows
  QCOMPARE(map->places().at(2).name, SelfPlaceName);
  QCOMPARE(map->roleLabel(kHost), QStringLiteral("Host"));
  QCOMPARE(map->roleLabel(kStudy), QStringLiteral("Via host"));
  QCOMPARE(map->selfLabel(), QStringLiteral("This computer"));

  for (auto *button : window.findChildren<QPushButton *>()) {
    QVERIFY(!button->isVisible());
  }
}

void DropWindowMapTests::noPlaces_keepTheButtons()
{
  RecordingClient client;
  FileTransferController controller(&client);
  TestDropWindow window(&controller);
  client.feed(Commands::FileTargets, encodePayload(FileTargets{{kHost, kStudy}, 0, {}}));
  window.showAt(QPoint(200, 200));

  auto *map = window.findChild<DropTargetMap *>();
  QVERIFY(map && map->isVisible());
  QCOMPARE(map->places().size(), 1);
  QVERIFY(map->places().first().isSelf);
  QVERIFY(map->reachableTargets().isEmpty());
  QVERIFY(map->roleLabel(kHost).isEmpty());
  QCOMPARE(map->selfLabel(), QStringLiteral("This computer"));
  QVERIFY(labelTexts(window).contains(QStringLiteral("Layout unavailable")));

  QStringList shown;
  for (auto *button : window.findChildren<QPushButton *>()) {
    if (button->isVisible()) {
      shown.append(button->text());
    }
  }
  QCOMPARE(shown, (QStringList{kHost, kStudy}));

  // a click on a button sends, as before
  window.acceptPath(m_filePath);
  auto *button = buttonWithText(window, kStudy);
  QVERIFY(button);
  button->click();
  QCOMPARE(sentTarget(client), kStudy);
  QVERIFY(!window.isVisible());
}

void DropWindowMapTests::targetWithoutPlace_getsAButtonBelowTheMap()
{
  const QString laptop{QStringLiteral("laptop")};
  RecordingClient client;
  FileTransferController controller(&client);
  TestDropWindow window(&controller);
  client.feed(Commands::FileTargets, encodePayload(FileTargets{{kHost, kStudy, laptop}, 0, places()}));
  window.showAt(QPoint(200, 200));

  QVERIFY(window.findChild<DropTargetMap *>()->isVisible());
  auto *button = buttonWithText(window, laptop);
  QVERIFY(button && button->isVisible());
  QCOMPARE(button->text(), laptop);

  window.acceptPath(m_filePath);
  button->click();
  QCOMPARE(sentTarget(client), laptop);
}

void DropWindowMapTests::noTargets_showsANoteInsteadOfButtons()
{
  RecordingClient client;
  FileTransferController controller(&client);
  TestDropWindow window(&controller);

  // a list with places and no target, and the plain empty list of before
  for (const auto &list : {FileTargets{{}, 0, places()}, FileTargets{{}, 0, {}}}) {
    client.feed(Commands::FileTargets, encodePayload(list));
    QVERIFY(!buttonWithText(window, kHost));
    QVERIFY(labelTexts(window).contains(QStringLiteral("No computer to send to")));
  }

  client.feed(Commands::FileTargets, encodePayload(FileTargets{{kHost}, 0, {}}));
  QVERIFY(!labelTexts(window).contains(QStringLiteral("No computer to send to")));
}

void DropWindowMapTests::dropOnATile_sendsToThatComputer()
{
  RecordingClient client;
  FileTransferController controller(&client);
  TestDropWindow window(&controller);
  client.feed(Commands::FileTargets, encodePayload(FileTargets{{kHost, kStudy}, 0, places()}));
  window.showAt(QPoint(300, 300));

  auto *map = window.findChild<DropTargetMap *>();
  QVERIFY(map->width() > 0 && map->height() > 0);
  const QRectF tile = layoutTargets(map->places(), QSizeF(map->size())).tiles.at(1).rect;
  drop(window, map->mapToGlobal(tile.center().toPoint()), m_filePath);

  const auto sends = client.commandsNamed(Commands::FileSend);
  QCOMPARE(sends.size(), 1);
  const auto file = decodePayload<FileSend>(sends.constFirst().second);
  QVERIFY(file.has_value());
  QCOMPARE(file->target, kStudy);
  QCOMPARE(file->path, m_filePath);
  QVERIFY(!window.isVisible());
}

void DropWindowMapTests::dropOnSelfOrGreyedTile_sendsNothing()
{
  const QString gamma{QStringLiteral("gamma")};
  RecordingClient client;
  FileTransferController controller(&client);
  TestDropWindow window(&controller);
  auto allPlaces = places();
  allPlaces.append({gamma, 1, 0, false});
  client.feed(Commands::FileTargets, encodePayload(FileTargets{{kHost, kStudy}, 0, allPlaces}));
  window.showAt(QPoint(300, 300));

  auto *map = window.findChild<DropTargetMap *>();
  QVERIFY(!buttonWithText(window, gamma));
  QVERIFY(!map->isReachable(gamma));
  QVERIFY(!map->isReachable(SelfPlaceName));
  QVERIFY(map->isReachable(kHost));
  const auto tiles = layoutTargets(map->places(), QSizeF(map->size())).tiles;

  // the greyed tile and the self tile are no drop targets: the file is only taken
  int dropped = 0;
  for (const auto &tile : tiles) {
    if (tile.selectable && tile.name != gamma) {
      continue;
    }
    window.showAt(QPoint(300, 300));
    drop(window, map->mapToGlobal(tile.rect.center().toPoint()), m_filePath);
    QVERIFY(client.commandsNamed(Commands::FileSend).isEmpty());
    QVERIFY(window.isVisible());
    QVERIFY(labelTexts(window).contains(QFileInfo(m_filePath).fileName()));
    dropped++;
  }
  QCOMPARE(dropped, 2);
  client.feed(Commands::FileTargets, encodePayload(FileTargets{{kHost, kStudy}, 0, places()}));
  QCOMPARE(map->places().size(), places().size());
}

void DropWindowMapTests::localFocus_arrowTabAndReturn_sendFromTheKeyboard()
{
  exerciseKeyboardFocus(FocusScope::Local);
}

void DropWindowMapTests::desktopFocus_arrowTabAndReturn_sendFromTheKeyboard()
{
  const auto platform = QGuiApplication::platformName();
  if (qEnvironmentVariableIntValue("DESKFLOW_ISOLATED_DESKTOP_TESTS") != 1 || platform == QStringLiteral("offscreen") ||
      platform == QStringLiteral("minimal")) {
    QSKIP("Global desktop focus acceptance was not run; requires an explicitly isolated native desktop.");
  }
  exerciseKeyboardFocus(FocusScope::Desktop);
}

void DropWindowMapTests::exerciseKeyboardFocus(FocusScope scope)
{
  const QString laptop{QStringLiteral("laptop")};
  RecordingClient client;
  FileTransferController controller(&client);
  TestDropWindow window(&controller);
  const bool desktop = scope == FocusScope::Desktop;
  const auto focused = [&]() { return desktop ? QApplication::focusWidget() : window.focusWidget(); };
  const auto press = [&](Qt::Key key) {
    if (desktop) {
      QTest::keyClick(window.windowHandle(), key);
    } else {
      QTest::keyClick(focused(), key);
    }
  };

  client.feed(Commands::FileTargets, encodePayload(FileTargets{{kHost, kStudy, laptop}, 0, places()}));
  window.showAtCursor();
  QVERIFY(QTest::qWaitForWindowExposed(&window));
  if (desktop) {
    QTRY_COMPARE(QApplication::activeWindow(), static_cast<QWidget *>(&window));
  }
  window.acceptPath(m_filePath);
  auto *map = window.findChild<DropTargetMap *>();
  QVERIFY(map);
  QTRY_COMPARE(focused(), static_cast<QWidget *>(map));

  QCOMPARE(map->selectedTarget(), kStudy);
  press(Qt::Key_Right);
  QCOMPARE(map->selectedTarget(), kHost);
  // No tile to the right of the host: the selection stays.
  press(Qt::Key_Right);
  QCOMPARE(map->selectedTarget(), kHost);
  press(Qt::Key_Left);
  press(Qt::Key_Left);
  QCOMPARE(map->selectedTarget(), kStudy);

  // Tab walks both tiles before leaving the map.
  press(Qt::Key_Tab);
  QCOMPARE(map->selectedTarget(), kHost);
  QCOMPARE(focused(), static_cast<QWidget *>(map));
  press(Qt::Key_Tab);
  auto *button = buttonWithText(window, laptop);
  QVERIFY(button);
  QCOMPARE(focused(), static_cast<QWidget *>(button));
  press(Qt::Key_Return);
  QCOMPARE(sentTarget(client), laptop);
  QVERIFY(!window.isVisible());

  // Reopen after sending, this time without a button below the map.
  client.feed(Commands::FileTargets, encodePayload(FileTargets{{kHost, kStudy}, 0, places()}));
  window.showAtCursor();
  QVERIFY(QTest::qWaitForWindowExposed(&window));
  if (desktop) {
    QTRY_COMPARE(QApplication::activeWindow(), static_cast<QWidget *>(&window));
  }
  QTRY_COMPARE(focused(), static_cast<QWidget *>(map));
  QCOMPARE(map->selectedTarget(), kStudy);
  press(Qt::Key_Tab);
  QCOMPARE(map->selectedTarget(), kHost);
  QCOMPARE(focused(), static_cast<QWidget *>(map));
  press(Qt::Key_Return);
  QCOMPARE(sentTarget(client), laptop + kHost);
  QVERIFY(!window.isVisible());
}

void DropWindowMapTests::keyboardCycle_skipsBlockedTileAndKeepsSelfLabel()
{
  const QString sameName = QStringLiteral("This computer");
  const QString laptop = QStringLiteral("laptop");
  const QString tablet = QStringLiteral("tablet");
  const QList<FileTargetPlace> cells{
      {kStudy, 0, 0, false}, {QStringLiteral("offline"), 1, 0, false},
      {sameName, 2, 0, false}, {SelfPlaceName, 3, 0, true}
  };
  RecordingClient client;
  FileTransferController controller(&client);
  TestDropWindow window(&controller);
  client.feed(Commands::FileTargets, encodePayload(FileTargets{{kStudy, sameName, laptop, tablet}, 0, cells}));
  window.showAt(QPoint(300, 300));
  window.activateWindow();
  QVERIFY(QTest::qWaitForWindowActive(&window));
  window.acceptPath(m_filePath);

  auto *map = window.findChild<DropTargetMap *>();
  auto *first = buttonWithText(window, laptop);
  auto *last = buttonWithText(window, tablet);
  QVERIFY(map && first && last);
  QCOMPARE(map->selfLabel(), sameName);
  QVERIFY(map->isReachable(sameName));
  QVERIFY(!map->isReachable(SelfPlaceName));
  QCOMPARE(map->selectedTarget(), kStudy);
  QTest::keyClick(map, Qt::Key_Right);
  QCOMPARE(map->selectedTarget(), sameName);
  QTest::keyClick(map, Qt::Key_Tab);
  QCOMPARE(QApplication::focusWidget(), first);
  QTest::keyClick(first, Qt::Key_Tab);
  QCOMPARE(QApplication::focusWidget(), last);
  QTest::keyClick(last, Qt::Key_Tab);
  QCOMPARE(QApplication::focusWidget(), map);
  QCOMPARE(map->selectedTarget(), kStudy);
  QTest::keyClick(map, Qt::Key_Backtab);
  QCOMPARE(QApplication::focusWidget(), last);
  QTest::keyClick(last, Qt::Key_Backtab);
  QCOMPARE(QApplication::focusWidget(), first);
  QTest::keyClick(first, Qt::Key_Backtab);
  QCOMPARE(QApplication::focusWidget(), map);
  QCOMPARE(map->selectedTarget(), sameName);
  QTest::keyClick(map, Qt::Key_Backtab);
  QCOMPARE(map->selectedTarget(), kStudy);
}

void DropWindowMapTests::askedState_isShownAsWaiting_andTheEndStateReplacesIt()
{
  const QString waiting{QStringLiteral("Waiting for the other computer…")};
  RecordingClient client;
  FileTransferController controller(&client);
  TestDropWindow window(&controller);
  window.showAt(QPoint(300, 300));
  window.acceptPath(m_filePath);

  // the send hides the window; its state area still follows the transfer
  auto *area = window.findChild<deskflow::gui::DropTargetArea *>();
  QVERIFY(area);
  QMetaObject::invokeMethod(area, "sendRequested", Q_ARG(QString, kHost));
  QVERIFY(!window.isVisible());

  client.feed(
      Commands::FileTransferState,
      encodePayload(FileTransferState{7, TransferStates::Sending, 0, 10, TransferReasons::Asked, kHost})
  );
  QVERIFY(labelTexts(window).contains(waiting));
  QVERIFY(!labelTexts(window).contains(QStringLiteral("sending: asked")));
  QCOMPARE(controller.transferStatus(7).state, TransferStates::Sending);

  client.feed(
      Commands::FileTransferState,
      encodePayload(FileTransferState{7, TransferStates::Finished, 10, 10, QString(), kHost})
  );
  QVERIFY(!labelTexts(window).contains(waiting));
  QVERIFY(labelTexts(window).contains(TransferStates::Finished));

  // other states keep their text, errors included
  client.feed(
      Commands::FileTransferState,
      encodePayload(FileTransferState{7, TransferStates::Failed, 4, 10, TransferReasons::Busy, kHost})
  );
  // the reason reads as the notification says it, never as the word of the protocol
  QVERIFY(labelTexts(window).contains(QStringLiteral("failed: The other computer is busy")));
}

void DropWindowMapTests::show_asksForTheTargetsOnce()
{
  RecordingClient client;
  FileTransferController controller(&client);
  TestDropWindow window(&controller);
  client.feed(Commands::FileTargets, encodePayload(FileTargets{{kHost, kStudy}, 0, places()}));

  QCOMPARE(client.commandsNamed(Commands::FileTargetsRequest).size(), 0);
  window.show();
  QVERIFY(QTest::qWaitForWindowExposed(&window));
  QCOMPARE(client.commandsNamed(Commands::FileTargetsRequest).size(), 1);

  // a computer that joined appears without a reconnect
  client.feed(Commands::FileTargets, encodePayload(FileTargets{{kHost, kStudy, "laptop"}, 0, places()}));
  QVERIFY(window.findChild<QPushButton *>());

  window.hide();
  window.show();
  QCOMPARE(client.commandsNamed(Commands::FileTargetsRequest).size(), 2);
}

QTEST_MAIN(DropWindowMapTests)

#include "DropWindowMapTests.moc"
