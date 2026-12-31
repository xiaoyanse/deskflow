/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "gui/widgets/DropTargetLayout.h"

#include <QTest>

namespace {

using namespace deskflow::gui;

const QSizeF kBigViewport{1000.0, 1000.0};
const QSizeF kMapViewport = kMaxViewportSize;

DropTargetItem makeItem(const QString &name, int col, int row, bool isSelf = false)
{
  return {name, col, row, isSelf};
}

} // namespace

class DropTargetLayoutTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // Tests are run in order top to bottom
  void twoTilesFillTheirBoundingRect();
  void cornerThreeTilesStackTwoRows();
  void fullGridScalesToTheViewport();
  void tinyViewportClampsToTheMinimumScale();
  void recentresWhenTheFirstColumnIsUnused();
  void hitOnTileReturnsItsName();
  void hitInGapAndOutsideReturnsEmpty();
  void hitOnSelfTileReturnsEmpty();
  void duplicateCellGoesToUnplacedAndNeedsList();
  void distinctCellsNeedNoList();
  void arrowRightPicksTheNearestOfTwoCandidates();
  void arrowLeftAndRightStayInsideAtTheEdges();
  void arrowDownAndUpFollowTheColumn();
  void emptyCurrentPicksTheFirstSelectable();
  void keyboardSkipsTheSelfTile();
  void tabOrderCyclesAndWraps();
  void relayoutAfterTheListChanges();

private:
  DropTargetGeometry layout(const QList<DropTargetItem> &items, const QSizeF &viewport = kBigViewport) const;
};

DropTargetGeometry DropTargetLayoutTests::layout(const QList<DropTargetItem> &items, const QSizeF &viewport) const
{
  return layoutTargets(items, viewport);
}

void DropTargetLayoutTests::twoTilesFillTheirBoundingRect()
{
  const auto geometry = layout({makeItem(QStringLiteral("self"), 0, 0, true), makeItem(QStringLiteral("box"), 1, 0)});

  QCOMPARE(geometry.tiles.count(), 2);
  QVERIFY(qFuzzyCompare(geometry.scale, 1.0));
  QCOMPARE(geometry.bounds, QRectF(0, 0, 200, 60));
  QCOMPARE(geometry.tiles.at(0).rect, QRectF(0, 0, 96, 60));
  QCOMPARE(geometry.tiles.at(1).rect, QRectF(104, 0, 96, 60));
  QVERIFY(!geometry.tiles.at(0).selectable);
  QVERIFY(geometry.tiles.at(1).selectable);
}

void DropTargetLayoutTests::cornerThreeTilesStackTwoRows()
{
  const auto geometry = layout(
      {makeItem(QStringLiteral("a"), 0, 0), makeItem(QStringLiteral("b"), 1, 0), makeItem(QStringLiteral("c"), 0, 1)}
  );

  QCOMPARE(geometry.tiles.count(), 3);
  QCOMPARE(geometry.bounds, QRectF(0, 0, 200, 128));
  QCOMPARE(geometry.tiles.at(2).rect, QRectF(0, 68, 96, 60));
}

void DropTargetLayoutTests::fullGridScalesToTheViewport()
{
  QList<DropTargetItem> items;
  for (int row = 0; row < 3; ++row) {
    for (int col = 0; col < 5; ++col) {
      items.append(makeItem(QStringLiteral("c%1r%2").arg(col).arg(row), col, row));
    }
  }

  const auto geometry = layout(items, kMapViewport);

  QCOMPARE(geometry.tiles.count(), 15);
  // 376 / (5 * 96 + 4 * 8) puts the tile at roughly 71 x 44 as designed
  QVERIFY(qFuzzyCompare(geometry.scale, 376.0 / 512.0));
  QVERIFY(qFuzzyCompare(geometry.tiles.at(0).rect.width(), 70.5));
  QVERIFY(qFuzzyCompare(geometry.tiles.at(0).rect.height(), 44.0625));
  QVERIFY(geometry.bounds.width() <= kMaxViewportSize.width() + 1.0);
}

void DropTargetLayoutTests::tinyViewportClampsToTheMinimumScale()
{
  const auto geometry =
      layout({makeItem(QStringLiteral("a"), 0, 0), makeItem(QStringLiteral("b"), 4, 0)}, QSizeF(100, 60));

  QVERIFY(qFuzzyCompare(geometry.scale, kMinTileScale));
  QVERIFY(qFuzzyCompare(geometry.tiles.at(0).rect.width(), 96.0 * kMinTileScale));
}

void DropTargetLayoutTests::recentresWhenTheFirstColumnIsUnused()
{
  const auto geometry = layout({makeItem(QStringLiteral("a"), 1, 0), makeItem(QStringLiteral("b"), 2, 0)});

  QCOMPARE(geometry.tiles.at(0).rect, QRectF(0, 0, 96, 60));
  QCOMPARE(geometry.tiles.at(1).rect, QRectF(104, 0, 96, 60));
}

void DropTargetLayoutTests::hitOnTileReturnsItsName()
{
  const auto geometry = layout({makeItem(QStringLiteral("a"), 0, 0), makeItem(QStringLiteral("b"), 1, 0)});

  QCOMPARE(targetAt(geometry, QPointF(150, 30)), QStringLiteral("b"));
  QCOMPARE(targetAt(geometry, QPointF(50, 30)), QStringLiteral("a"));
}

void DropTargetLayoutTests::hitInGapAndOutsideReturnsEmpty()
{
  const auto geometry = layout({makeItem(QStringLiteral("a"), 0, 0), makeItem(QStringLiteral("b"), 1, 0)});

  // the gap between the two tiles runs from x = 96 to x = 104
  QCOMPARE(targetAt(geometry, QPointF(100, 30)), QString());
  QCOMPARE(targetAt(geometry, QPointF(-5, 30)), QString());
  QCOMPARE(targetAt(geometry, QPointF(50, 65)), QString());
}

void DropTargetLayoutTests::hitOnSelfTileReturnsEmpty()
{
  const auto geometry = layout({makeItem(QStringLiteral("self"), 0, 0, true), makeItem(QStringLiteral("b"), 1, 0)});

  QCOMPARE(targetAt(geometry, QPointF(50, 30)), QString());
  QCOMPARE(targetAt(geometry, QPointF(150, 30)), QStringLiteral("b"));
}

void DropTargetLayoutTests::duplicateCellGoesToUnplacedAndNeedsList()
{
  const auto geometry = layout(
      {makeItem(QStringLiteral("a"), 0, 0), makeItem(QStringLiteral("b"), 1, 0), makeItem(QStringLiteral("c"), 0, 0)}
  );

  QCOMPARE(geometry.tiles.count(), 2);
  QCOMPARE(geometry.unplaced, (QList<QString>{QStringLiteral("c")}));
  QVERIFY(needsList(
      {makeItem(QStringLiteral("a"), 0, 0), makeItem(QStringLiteral("b"), 1, 0), makeItem(QStringLiteral("c"), 0, 0)}
  ));
}

void DropTargetLayoutTests::distinctCellsNeedNoList()
{
  QVERIFY(!needsList({makeItem(QStringLiteral("a"), 0, 0), makeItem(QStringLiteral("b"), 1, 0)}));
  QVERIFY(!needsList({}));
}

void DropTargetLayoutTests::arrowRightPicksTheNearestOfTwoCandidates()
{
  const auto geometry = layout(
      {makeItem(QStringLiteral("a"), 0, 0), makeItem(QStringLiteral("b"), 1, 0), makeItem(QStringLiteral("c"), 2, 0),
       makeItem(QStringLiteral("d"), 3, 0)}
  );

  QCOMPARE(nextTarget(geometry, QStringLiteral("b"), Qt::Key_Right), QStringLiteral("c"));
  QCOMPARE(nextTarget(geometry, QStringLiteral("a"), Qt::Key_Right), QStringLiteral("b"));
}

void DropTargetLayoutTests::arrowLeftAndRightStayInsideAtTheEdges()
{
  const auto geometry = layout(
      {makeItem(QStringLiteral("a"), 0, 0), makeItem(QStringLiteral("b"), 1, 0), makeItem(QStringLiteral("c"), 2, 0),
       makeItem(QStringLiteral("d"), 3, 0)}
  );

  QCOMPARE(nextTarget(geometry, QStringLiteral("a"), Qt::Key_Left), QStringLiteral("a"));
  QCOMPARE(nextTarget(geometry, QStringLiteral("d"), Qt::Key_Right), QStringLiteral("d"));
  QCOMPARE(nextTarget(geometry, QStringLiteral("d"), Qt::Key_Left), QStringLiteral("c"));
}

void DropTargetLayoutTests::arrowDownAndUpFollowTheColumn()
{
  const auto geometry = layout(
      {makeItem(QStringLiteral("a"), 1, 0), makeItem(QStringLiteral("b"), 0, 1), makeItem(QStringLiteral("c"), 1, 1),
       makeItem(QStringLiteral("d"), 2, 1), makeItem(QStringLiteral("e"), 1, 2)}
  );

  QCOMPARE(nextTarget(geometry, QStringLiteral("a"), Qt::Key_Down), QStringLiteral("c"));
  QCOMPARE(nextTarget(geometry, QStringLiteral("c"), Qt::Key_Down), QStringLiteral("e"));
  QCOMPARE(nextTarget(geometry, QStringLiteral("e"), Qt::Key_Down), QStringLiteral("e"));
  QCOMPARE(nextTarget(geometry, QStringLiteral("e"), Qt::Key_Up), QStringLiteral("c"));
  QCOMPARE(nextTarget(geometry, QStringLiteral("c"), Qt::Key_Up), QStringLiteral("a"));
}

void DropTargetLayoutTests::emptyCurrentPicksTheFirstSelectable()
{
  const auto geometry = layout(
      {makeItem(QStringLiteral("a"), 0, 0), makeItem(QStringLiteral("b"), 1, 0), makeItem(QStringLiteral("c"), 2, 0),
       makeItem(QStringLiteral("d"), 3, 0)}
  );

  QCOMPARE(nextTarget(geometry, QString(), Qt::Key_Right), QStringLiteral("a"));
  QCOMPARE(nextInTabOrder(geometry, QString()), QStringLiteral("a"));
}

void DropTargetLayoutTests::keyboardSkipsTheSelfTile()
{
  const auto geometry = layout(
      {makeItem(QStringLiteral("self"), 0, 0, true), makeItem(QStringLiteral("t1"), 1, 0),
       makeItem(QStringLiteral("t2"), 0, 1)}
  );

  QCOMPARE(geometry.selectableNames(), (QList<QString>{QStringLiteral("t1"), QStringLiteral("t2")}));
  QCOMPARE(nextTarget(geometry, QString(), Qt::Key_Right), QStringLiteral("t1"));
  QCOMPARE(nextTarget(geometry, QStringLiteral("t1"), Qt::Key_Down), QStringLiteral("t2"));
}

void DropTargetLayoutTests::tabOrderCyclesAndWraps()
{
  const auto geometry = layout(
      {makeItem(QStringLiteral("self"), 0, 0, true), makeItem(QStringLiteral("t1"), 1, 0),
       makeItem(QStringLiteral("t2"), 0, 1)}
  );

  QCOMPARE(nextInTabOrder(geometry, QStringLiteral("t1")), QStringLiteral("t2"));
  QCOMPARE(nextInTabOrder(geometry, QStringLiteral("t2")), QStringLiteral("t1"));
  QCOMPARE(nextInTabOrder(geometry, QStringLiteral("unknown")), QStringLiteral("t1"));
}

void DropTargetLayoutTests::relayoutAfterTheListChanges()
{
  const auto before = layout(
      {makeItem(QStringLiteral("a"), 0, 0), makeItem(QStringLiteral("b"), 1, 0), makeItem(QStringLiteral("c"), 2, 0)}
  );
  QCOMPARE(before.tiles.count(), 3);

  // after the third computer disappears the two remaining tiles keep their cells
  const auto after = layout({makeItem(QStringLiteral("a"), 0, 0), makeItem(QStringLiteral("b"), 1, 0)});
  QCOMPARE(after.tiles.count(), 2);
  QCOMPARE(after.tiles.at(1).rect, QRectF(104, 0, 96, 60));
}

QTEST_GUILESS_MAIN(DropTargetLayoutTests)

#include "DropTargetLayoutTests.moc"
