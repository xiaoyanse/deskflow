/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "gui/widgets/DropTargetMap.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QSignalSpy>
#include <QTest>

namespace {

using namespace deskflow::gui;

DropTargetItem makeItem(const QString &name, int col, int row, bool isSelf = false)
{
  return {name, col, row, isSelf};
}

bool hasInk(const QPixmap &pixmap)
{
  const auto image = pixmap.toImage();
  for (int y = 0; y < image.height(); ++y) {
    for (int x = 0; x < image.width(); ++x) {
      if (image.pixelColor(x, y).alpha() > 0) {
        return true;
      }
    }
  }
  return false;
}

void sendMouseMove(DropTargetMap &map, const QPointF &position)
{
  QMouseEvent move(QEvent::MouseMove, position, Qt::NoButton, Qt::NoButton, Qt::NoModifier);
  QApplication::sendEvent(&map, &move);
}

void sendClick(DropTargetMap &map, const QPointF &position)
{
  QMouseEvent press(QEvent::MouseButtonPress, position, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(&map, &press);
  QMouseEvent release(QEvent::MouseButtonRelease, position, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
  QApplication::sendEvent(&map, &release);
}

void sendKey(DropTargetMap &map, Qt::Key key)
{
  QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier);
  QApplication::sendEvent(&map, &press);
}

QPointF tileCentre(const DropTargetMap &map, const QString &name)
{
  const auto geometry = layoutTargets(map.places(), QSizeF(map.size()));
  for (const auto &tile : geometry.tiles) {
    if (tile.name == name) {
      return tile.rect.center();
    }
  }
  return {};
}

} // namespace

class DropTargetMapTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // Tests are run in order top to bottom
  void emptyPlacesHaveZeroSizeHintAndPaintNothing();
  void placesGiveASizeHintAndPaint();
  void clickOnReachableTargetActivates();
  void clickOnSelfTileDoesNothing();
  void unreachableTargetDoesNotRespond();
  void hoverEmitsAndFollowsThePointer();
  void keyboardSkipsSelfAndReturnActivates();
  void placesChangeRelayoutsTheMap();
};

void DropTargetMapTests::emptyPlacesHaveZeroSizeHintAndPaintNothing()
{
  DropTargetMap map;
  map.resize(200, 200);

  QCOMPARE(map.sizeHint(), QSize(0, 0));

  QPixmap canvas(200, 200);
  canvas.fill(Qt::transparent);
  // no flags: without them render() fills the window background and the canvas is never empty
  map.render(&canvas, QPoint(), QRegion(), {});
  QVERIFY(!hasInk(canvas));
}

void DropTargetMapTests::placesGiveASizeHintAndPaint()
{
  DropTargetMap map;
  map.setPlaces({makeItem(QStringLiteral("self"), 0, 0, true), makeItem(QStringLiteral("box"), 1, 0)});
  map.resize(map.sizeHint());

  QCOMPARE(map.sizeHint(), QSize(200, 60));

  QPixmap canvas(map.size());
  canvas.fill(Qt::transparent);
  map.render(&canvas, QPoint(), QRegion(), {});
  QVERIFY(hasInk(canvas));
}

void DropTargetMapTests::clickOnReachableTargetActivates()
{
  DropTargetMap map;
  map.setPlaces(
      {makeItem(QStringLiteral("self"), 0, 0, true), makeItem(QStringLiteral("box"), 1, 0),
       makeItem(QStringLiteral("far"), 0, 1)}
  );
  map.setUnreachable({QStringLiteral("far")});
  map.resize(map.sizeHint());

  QSignalSpy activated(&map, &DropTargetMap::targetActivated);
  sendClick(map, tileCentre(map, QStringLiteral("box")));

  QCOMPARE(activated.count(), 1);
  QCOMPARE(activated.first().first().toString(), QStringLiteral("box"));
  QCOMPARE(map.selectedTarget(), QStringLiteral("box"));
}

void DropTargetMapTests::clickOnSelfTileDoesNothing()
{
  DropTargetMap map;
  map.setPlaces({makeItem(QStringLiteral("self"), 0, 0, true), makeItem(QStringLiteral("box"), 1, 0)});
  map.resize(map.sizeHint());

  QSignalSpy activated(&map, &DropTargetMap::targetActivated);
  sendClick(map, tileCentre(map, QStringLiteral("self")));

  QCOMPARE(activated.count(), 0);
  QCOMPARE(map.selectedTarget(), QStringLiteral("box"));
}

void DropTargetMapTests::unreachableTargetDoesNotRespond()
{
  DropTargetMap map;
  map.setPlaces(
      {makeItem(QStringLiteral("self"), 0, 0, true), makeItem(QStringLiteral("box"), 1, 0),
       makeItem(QStringLiteral("far"), 0, 1)}
  );
  map.setUnreachable({QStringLiteral("far")});
  map.resize(map.sizeHint());

  QVERIFY(!map.isReachable(QStringLiteral("far")));
  QVERIFY(map.isReachable(QStringLiteral("box")));

  QSignalSpy activated(&map, &DropTargetMap::targetActivated);
  QSignalSpy hovered(&map, &DropTargetMap::targetHovered);
  sendMouseMove(map, tileCentre(map, QStringLiteral("far")));
  sendClick(map, tileCentre(map, QStringLiteral("far")));

  QCOMPARE(activated.count(), 0);
  QCOMPARE(hovered.count(), 0);
  QCOMPARE(map.hoveredTarget(), QString());
}

void DropTargetMapTests::hoverEmitsAndFollowsThePointer()
{
  DropTargetMap map;
  map.setPlaces({makeItem(QStringLiteral("self"), 0, 0, true), makeItem(QStringLiteral("box"), 1, 0)});
  map.resize(map.sizeHint());

  QSignalSpy hovered(&map, &DropTargetMap::targetHovered);
  sendMouseMove(map, tileCentre(map, QStringLiteral("box")));

  QCOMPARE(hovered.count(), 1);
  QCOMPARE(hovered.first().first().toString(), QStringLiteral("box"));
  QCOMPARE(map.hoveredTarget(), QStringLiteral("box"));

  // moving into the gap between the tiles clears the hover
  sendMouseMove(map, QPointF(100, 30));
  QCOMPARE(hovered.count(), 2);
  QCOMPARE(hovered.last().first().toString(), QString());
  QCOMPARE(map.hoveredTarget(), QString());
}

void DropTargetMapTests::keyboardSkipsSelfAndReturnActivates()
{
  DropTargetMap map;
  map.setPlaces(
      {makeItem(QStringLiteral("self"), 0, 0, true), makeItem(QStringLiteral("t1"), 1, 0),
       makeItem(QStringLiteral("t2"), 0, 1)}
  );
  map.resize(map.sizeHint());

  // the selection starts on the first selectable tile and never lands on the self tile
  QCOMPARE(map.selectedTarget(), QStringLiteral("t1"));
  map.setSelectedTarget(QStringLiteral("self"));
  QCOMPARE(map.selectedTarget(), QStringLiteral("t1"));

  sendKey(map, Qt::Key_Down);
  QCOMPARE(map.selectedTarget(), QStringLiteral("t2"));
  sendKey(map, Qt::Key_Up);
  QCOMPARE(map.selectedTarget(), QStringLiteral("t1"));

  QSignalSpy activated(&map, &DropTargetMap::targetActivated);
  sendKey(map, Qt::Key_Return);
  QCOMPARE(activated.count(), 1);
  QCOMPARE(activated.first().first().toString(), QStringLiteral("t1"));
}

void DropTargetMapTests::placesChangeRelayoutsTheMap()
{
  DropTargetMap map;
  map.setPlaces({makeItem(QStringLiteral("a"), 0, 0), makeItem(QStringLiteral("b"), 1, 0)});
  QCOMPARE(map.sizeHint(), QSize(200, 60));

  map.setPlaces(
      {makeItem(QStringLiteral("a"), 0, 0), makeItem(QStringLiteral("b"), 1, 0), makeItem(QStringLiteral("c"), 0, 1)}
  );
  QCOMPARE(map.sizeHint(), QSize(200, 128));
}

QTEST_MAIN(DropTargetMapTests)

#include "DropTargetMapTests.moc"
