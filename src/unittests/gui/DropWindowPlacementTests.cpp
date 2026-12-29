/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "gui/widgets/DropWindowPlacement.h"

#include <QRect>
#include <QSize>
#include <QTest>

namespace {

using namespace deskflow::gui;

constexpr int kNone = 0;
constexpr int kAllSides = kNeighbourLeft | kNeighbourTop | kNeighbourRight | kNeighbourBottom;

const QRect kScreen{0, 0, 1920, 1080};
const QSize kWindow{240, 160};

bool containsInsetArea(const QRect &window, const QRect &screen, int neighbourEdges)
{
  const auto inset = [neighbourEdges](int bit) {
    return (neighbourEdges & bit) != 0 ? kPlacementInsetWithNeighbour : kPlacementInset;
  };
  return window.left() >= screen.left() + inset(kNeighbourLeft) &&
         window.top() >= screen.top() + inset(kNeighbourTop) &&
         window.right() <= screen.right() - inset(kNeighbourRight) &&
         window.bottom() <= screen.bottom() - inset(kNeighbourBottom);
}

/**
 * @brief balancedAround tells whether the span from first to point and from point
 *        to second differ by at most one, independent of any rounding direction.
 */
bool balancedAround(int first, int second, int point)
{
  return qAbs((point - first) - (second - point)) <= 1;
}

} // namespace

class DropWindowPlacementTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // Tests are run in order top to bottom
  void cursorNearLeftAnchorsLeft();
  void cursorNearTopAnchorsTop();
  void cursorNearRightAnchorsRight();
  void cursorNearBottomAnchorsBottom();
  void sideWithNeighbourIsAvoidedAndInset();
  void neighbourInsetsShrinkTheInsetArea();
  void everySideWithNeighbourCentresTheWindow();
  void otherMonitorsAreIgnored();
  void cursorOutsideTheScreenStaysInside();
  void windowLargerThanInsetAreaIsClamped();
};

void DropWindowPlacementTests::cursorNearLeftAnchorsLeft()
{
  const auto geometry = dropWindowGeometry(kScreen, QPoint(10, 540), kWindow, kNone);

  QCOMPARE(geometry.left(), kPlacementInset);
  QVERIFY(containsInsetArea(geometry, kScreen, kNone));
  // straddles the cursor vertically with margins differing by at most one
  QVERIFY(balancedAround(geometry.top(), geometry.bottom(), 540));
}

void DropWindowPlacementTests::cursorNearTopAnchorsTop()
{
  const auto geometry = dropWindowGeometry(kScreen, QPoint(960, 5), kWindow, kNone);

  QCOMPARE(geometry.top(), kPlacementInset);
  QVERIFY(containsInsetArea(geometry, kScreen, kNone));
  QVERIFY(balancedAround(geometry.left(), geometry.right(), 960));
}

void DropWindowPlacementTests::cursorNearRightAnchorsRight()
{
  const auto geometry = dropWindowGeometry(kScreen, QPoint(1910, 540), kWindow, kNone);

  QCOMPARE(geometry.right(), kScreen.right() - kPlacementInset);
  QVERIFY(containsInsetArea(geometry, kScreen, kNone));
  QVERIFY(balancedAround(geometry.top(), geometry.bottom(), 540));
}

void DropWindowPlacementTests::cursorNearBottomAnchorsBottom()
{
  const auto geometry = dropWindowGeometry(kScreen, QPoint(960, 1075), kWindow, kNone);

  QCOMPARE(geometry.bottom(), kScreen.bottom() - kPlacementInset);
  QVERIFY(containsInsetArea(geometry, kScreen, kNone));
  QVERIFY(balancedAround(geometry.left(), geometry.right(), 960));
}

void DropWindowPlacementTests::sideWithNeighbourIsAvoidedAndInset()
{
  // cursor is nearest to the left edge, but the left side has a neighbour
  const auto geometry = dropWindowGeometry(kScreen, QPoint(10, 100), kWindow, kNeighbourLeft);

  // the nearest remaining side (top) anchors the window
  QCOMPARE(geometry.top(), kPlacementInset);
  // the window is still inset by 192 on the left side with the neighbour
  QCOMPARE(geometry.left(), kPlacementInsetWithNeighbour);
  QVERIFY(containsInsetArea(geometry, kScreen, kNeighbourLeft));
}

void DropWindowPlacementTests::neighbourInsetsShrinkTheInsetArea()
{
  const auto geometry = dropWindowGeometry(kScreen, QPoint(960, 540), kWindow, kAllSides);

  // centred in the area inset by 192 on every side
  const int expectedX =
      kScreen.left() + kPlacementInsetWithNeighbour + (kScreen.width() - 192 * 2 - kWindow.width()) / 2;
  QCOMPARE(geometry.left(), expectedX);
  QVERIFY(containsInsetArea(geometry, kScreen, kAllSides));
}

void DropWindowPlacementTests::everySideWithNeighbourCentresTheWindow()
{
  const auto geometry = dropWindowGeometry(kScreen, QPoint(10, 10), kWindow, kAllSides);

  // margins to both sides of the inset area differ by at most one
  QVERIFY(balancedAround(geometry.left(), geometry.right(), 960));
  QVERIFY(balancedAround(geometry.top(), geometry.bottom(), 540));
  QVERIFY(containsInsetArea(geometry, kScreen, kAllSides));
}

void DropWindowPlacementTests::otherMonitorsAreIgnored()
{
  // a monitor to the left of the primary; the cursor sits in its right half
  const QRect otherMonitor{-1920, 0, 1920, 1080};
  const auto geometry = dropWindowGeometry(otherMonitor, QPoint(-100, 540), kWindow, kNone);

  QVERIFY(geometry.right() <= otherMonitor.right() - kPlacementInset);
  QVERIFY(containsInsetArea(geometry, otherMonitor, kNone));
  QVERIFY(balancedAround(geometry.top(), geometry.bottom(), 540));
}

void DropWindowPlacementTests::cursorOutsideTheScreenStaysInside()
{
  // the cursor coordinates are clamped to the screen before they are used
  const auto geometry = dropWindowGeometry(kScreen, QPoint(-500, -500), kWindow, kNone);

  QVERIFY(containsInsetArea(geometry, kScreen, kNone));
  QCOMPARE(geometry.left(), kPlacementInset);
  QCOMPARE(geometry.top(), kPlacementInset);
}

void DropWindowPlacementTests::windowLargerThanInsetAreaIsClamped()
{
  const QSize huge{1800, 900};
  const auto geometry = dropWindowGeometry(kScreen, QPoint(960, 540), huge, kNone);

  QCOMPARE(geometry.left(), kPlacementInset);
  QCOMPARE(geometry.top(), kPlacementInset);
}

QTEST_GUILESS_MAIN(DropWindowPlacementTests)

#include "DropWindowPlacementTests.moc"
