/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "base/DirectionTypes.h"
#include "deskflow/EdgeZone.h"

#include <QTest>

namespace {

constexpr int32_t kZoneSize = 4;
constexpr EdgeZoneShape kShape = {0, 0, 100, 100};

// QCOMPARE has no text for scoped enums, so compare the underlying value.
int side(Direction direction)
{
  return static_cast<int>(direction);
}

int noSide()
{
  return side(Direction::NoDirection);
}

} // namespace

class EdgeZoneTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // Test are run in order top to bottom
  void getEdgeZoneHit_center_notOnEdge();
  void getEdgeZoneHit_leftEdge_isLeft();
  void getEdgeZoneHit_rightEdge_isRight();
  void getEdgeZoneHit_topEdge_isTop();
  void getEdgeZoneHit_bottomEdge_isBottom();
  void getEdgeZoneHit_lastPixelInsideZone_isOnEdge();
  void getEdgeZoneHit_onePixelPastZone_notOnEdge();
  void getEdgeZoneHit_topLeftCorner_isLeftAndTop();
  void getEdgeZoneHit_topRightCorner_isRightAndTop();
  void getEdgeZoneHit_bottomLeftCorner_isLeftAndBottom();
  void getEdgeZoneHit_bottomRightCorner_isRightAndBottom();
  void getEdgeZoneHit_outsideShape_notOnEdge();
  void getEdgeZoneHit_zeroZone_notOnEdge();
  void getEdgeZoneHit_negativeZone_notOnEdge();
  void getEdgeZoneHit_negativeOrigin_isOnEdge();
  void getEdgeZoneHit_negativeOriginLastPixelInsideZone_isOnEdge();
  void getEdgeZoneHit_negativeOriginInside_notOnEdge();
  void getEdgeZoneHit_offsetShape_isOnEdge();
};

void EdgeZoneTests::getEdgeZoneHit_center_notOnEdge()
{
  const auto hit = getEdgeZoneHit(50, 50, kShape, kZoneSize);

  QVERIFY(!hit.isOnEdge());
  QCOMPARE(side(hit.horizontal), noSide());
  QCOMPARE(side(hit.vertical), noSide());
  QCOMPARE(side(hit.direction()), noSide());
}

void EdgeZoneTests::getEdgeZoneHit_leftEdge_isLeft()
{
  const auto hit = getEdgeZoneHit(0, 50, kShape, kZoneSize);

  QVERIFY(hit.isOnEdge());
  QCOMPARE(side(hit.horizontal), side(Direction::Left));
  QCOMPARE(side(hit.vertical), noSide());
  QCOMPARE(side(hit.direction()), side(Direction::Left));
}

void EdgeZoneTests::getEdgeZoneHit_rightEdge_isRight()
{
  const auto hit = getEdgeZoneHit(99, 50, kShape, kZoneSize);

  QVERIFY(hit.isOnEdge());
  QCOMPARE(side(hit.horizontal), side(Direction::Right));
  QCOMPARE(side(hit.vertical), noSide());
  QCOMPARE(side(hit.direction()), side(Direction::Right));
}

void EdgeZoneTests::getEdgeZoneHit_topEdge_isTop()
{
  const auto hit = getEdgeZoneHit(50, 0, kShape, kZoneSize);

  QVERIFY(hit.isOnEdge());
  QCOMPARE(side(hit.horizontal), noSide());
  QCOMPARE(side(hit.vertical), side(Direction::Top));
  QCOMPARE(side(hit.direction()), side(Direction::Top));
}

void EdgeZoneTests::getEdgeZoneHit_bottomEdge_isBottom()
{
  const auto hit = getEdgeZoneHit(50, 99, kShape, kZoneSize);

  QVERIFY(hit.isOnEdge());
  QCOMPARE(side(hit.horizontal), noSide());
  QCOMPARE(side(hit.vertical), side(Direction::Bottom));
  QCOMPARE(side(hit.direction()), side(Direction::Bottom));
}

void EdgeZoneTests::getEdgeZoneHit_lastPixelInsideZone_isOnEdge()
{
  QCOMPARE(side(getEdgeZoneHit(3, 50, kShape, kZoneSize).horizontal), side(Direction::Left));
  QCOMPARE(side(getEdgeZoneHit(96, 50, kShape, kZoneSize).horizontal), side(Direction::Right));
  QCOMPARE(side(getEdgeZoneHit(50, 3, kShape, kZoneSize).vertical), side(Direction::Top));
  QCOMPARE(side(getEdgeZoneHit(50, 96, kShape, kZoneSize).vertical), side(Direction::Bottom));
}

void EdgeZoneTests::getEdgeZoneHit_onePixelPastZone_notOnEdge()
{
  QVERIFY(!getEdgeZoneHit(4, 50, kShape, kZoneSize).isOnEdge());
  QVERIFY(!getEdgeZoneHit(95, 50, kShape, kZoneSize).isOnEdge());
  QVERIFY(!getEdgeZoneHit(50, 4, kShape, kZoneSize).isOnEdge());
  QVERIFY(!getEdgeZoneHit(50, 95, kShape, kZoneSize).isOnEdge());
}

void EdgeZoneTests::getEdgeZoneHit_topLeftCorner_isLeftAndTop()
{
  const auto hit = getEdgeZoneHit(0, 0, kShape, kZoneSize);

  QVERIFY(hit.isOnEdge());
  QCOMPARE(side(hit.horizontal), side(Direction::Left));
  QCOMPARE(side(hit.vertical), side(Direction::Top));
  QCOMPARE(side(hit.direction()), side(Direction::Left));
}

void EdgeZoneTests::getEdgeZoneHit_topRightCorner_isRightAndTop()
{
  const auto hit = getEdgeZoneHit(99, 0, kShape, kZoneSize);

  QVERIFY(hit.isOnEdge());
  QCOMPARE(side(hit.horizontal), side(Direction::Right));
  QCOMPARE(side(hit.vertical), side(Direction::Top));
  QCOMPARE(side(hit.direction()), side(Direction::Right));
}

void EdgeZoneTests::getEdgeZoneHit_bottomLeftCorner_isLeftAndBottom()
{
  const auto hit = getEdgeZoneHit(0, 99, kShape, kZoneSize);

  QVERIFY(hit.isOnEdge());
  QCOMPARE(side(hit.horizontal), side(Direction::Left));
  QCOMPARE(side(hit.vertical), side(Direction::Bottom));
  QCOMPARE(side(hit.direction()), side(Direction::Left));
}

void EdgeZoneTests::getEdgeZoneHit_bottomRightCorner_isRightAndBottom()
{
  const auto hit = getEdgeZoneHit(99, 99, kShape, kZoneSize);

  QVERIFY(hit.isOnEdge());
  QCOMPARE(side(hit.horizontal), side(Direction::Right));
  QCOMPARE(side(hit.vertical), side(Direction::Bottom));
  QCOMPARE(side(hit.direction()), side(Direction::Right));
}

void EdgeZoneTests::getEdgeZoneHit_outsideShape_notOnEdge()
{
  QVERIFY(!getEdgeZoneHit(-1, 50, kShape, kZoneSize).isOnEdge());
  QVERIFY(!getEdgeZoneHit(100, 50, kShape, kZoneSize).isOnEdge());
  QVERIFY(!getEdgeZoneHit(50, -1, kShape, kZoneSize).isOnEdge());
  QVERIFY(!getEdgeZoneHit(50, 100, kShape, kZoneSize).isOnEdge());
}

void EdgeZoneTests::getEdgeZoneHit_zeroZone_notOnEdge()
{
  QVERIFY(!getEdgeZoneHit(0, 0, kShape, 0).isOnEdge());
  QVERIFY(!getEdgeZoneHit(99, 99, kShape, 0).isOnEdge());
  QVERIFY(!getEdgeZoneHit(50, 50, kShape, 0).isOnEdge());
}

void EdgeZoneTests::getEdgeZoneHit_negativeZone_notOnEdge()
{
  QVERIFY(!getEdgeZoneHit(0, 0, kShape, -1).isOnEdge());
}

void EdgeZoneTests::getEdgeZoneHit_negativeOrigin_isOnEdge()
{
  const EdgeZoneShape shape = {-1920, -200, 1920, 1080};

  QCOMPARE(side(getEdgeZoneHit(-1920, 300, shape, kZoneSize).horizontal), side(Direction::Left));
  QCOMPARE(side(getEdgeZoneHit(-1, 300, shape, kZoneSize).horizontal), side(Direction::Right));
  QCOMPARE(side(getEdgeZoneHit(-900, -200, shape, kZoneSize).vertical), side(Direction::Top));
  QCOMPARE(side(getEdgeZoneHit(-900, 879, shape, kZoneSize).vertical), side(Direction::Bottom));

  const auto hit = getEdgeZoneHit(-1920, -200, shape, kZoneSize);
  QCOMPARE(side(hit.horizontal), side(Direction::Left));
  QCOMPARE(side(hit.vertical), side(Direction::Top));
}

void EdgeZoneTests::getEdgeZoneHit_negativeOriginLastPixelInsideZone_isOnEdge()
{
  const EdgeZoneShape shape = {-1920, -200, 1920, 1080};

  QCOMPARE(side(getEdgeZoneHit(-1917, 300, shape, kZoneSize).horizontal), side(Direction::Left));
  QCOMPARE(side(getEdgeZoneHit(-4, 300, shape, kZoneSize).horizontal), side(Direction::Right));
  QCOMPARE(side(getEdgeZoneHit(-900, -197, shape, kZoneSize).vertical), side(Direction::Top));
  QCOMPARE(side(getEdgeZoneHit(-900, 876, shape, kZoneSize).vertical), side(Direction::Bottom));
}

void EdgeZoneTests::getEdgeZoneHit_negativeOriginInside_notOnEdge()
{
  const EdgeZoneShape shape = {-1920, -200, 1920, 1080};

  const auto left = getEdgeZoneHit(-1916, 300, shape, kZoneSize);
  QVERIFY(!left.isOnEdge());
  QCOMPARE(side(left.horizontal), noSide());

  const auto right = getEdgeZoneHit(-5, 300, shape, kZoneSize);
  QVERIFY(!right.isOnEdge());
  QCOMPARE(side(right.horizontal), noSide());

  const auto top = getEdgeZoneHit(-900, -196, shape, kZoneSize);
  QVERIFY(!top.isOnEdge());
  QCOMPARE(side(top.vertical), noSide());

  const auto bottom = getEdgeZoneHit(-900, 875, shape, kZoneSize);
  QVERIFY(!bottom.isOnEdge());
  QCOMPARE(side(bottom.vertical), noSide());
}

void EdgeZoneTests::getEdgeZoneHit_offsetShape_isOnEdge()
{
  const EdgeZoneShape shape = {1920, 0, 2560, 1440};

  QCOMPARE(side(getEdgeZoneHit(1920, 700, shape, kZoneSize).horizontal), side(Direction::Left));
  QCOMPARE(side(getEdgeZoneHit(4479, 700, shape, kZoneSize).horizontal), side(Direction::Right));
  QVERIFY(!getEdgeZoneHit(2000, 700, shape, kZoneSize).isOnEdge());
  QVERIFY(!getEdgeZoneHit(1919, 700, shape, kZoneSize).isOnEdge());
}

QTEST_GUILESS_MAIN(EdgeZoneTests)
#include "EdgeZoneTests.moc"
