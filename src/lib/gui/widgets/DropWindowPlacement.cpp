/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "DropWindowPlacement.h"

namespace deskflow::gui {

QRect dropWindowGeometry(const QRect &screen, const QPoint &cursor, const QSize &windowSize, int neighbourEdges)
{
  const auto sideInset = [neighbourEdges](int edgeBit) {
    return (neighbourEdges & edgeBit) != 0 ? kPlacementInsetWithNeighbour : kPlacementInset;
  };

  const QRect available = screen.adjusted(
      sideInset(kNeighbourLeft), sideInset(kNeighbourTop), -sideInset(kNeighbourRight), -sideInset(kNeighbourBottom)
  );

  const int width = windowSize.width();
  const int height = windowSize.height();

  // 0 left, 1 top, 2 right, 3 bottom
  const int edgeBits[4] = {kNeighbourLeft, kNeighbourTop, kNeighbourRight, kNeighbourBottom};
  const int distances[4] = {
      qBound(0, cursor.x() - screen.left(), screen.width()), qBound(0, cursor.y() - screen.top(), screen.height()),
      qBound(0, screen.right() - cursor.x(), screen.width()), qBound(0, screen.bottom() - cursor.y(), screen.height())
  };

  int anchor = -1;
  int bestDistance = 0;
  for (int side = 0; side < 4; side++) {
    if ((neighbourEdges & edgeBits[side]) != 0) {
      continue;
    }
    if (anchor == -1 || distances[side] < bestDistance) {
      anchor = side;
      bestDistance = distances[side];
    }
  }

  if (anchor == -1) {
    // every side has a neighbour: the window goes to the middle of the inset area
    const int x = available.left() + qMax(0, (available.width() - width) / 2);
    const int y = available.top() + qMax(0, (available.height() - height) / 2);
    return QRect(x, y, width, height);
  }

  int x = 0;
  int y = 0;
  switch (anchor) {
  case 0: // left
    x = available.left();
    y = cursor.y() - height / 2;
    break;
  case 1: // top
    x = cursor.x() - width / 2;
    y = available.top();
    break;
  case 2: // right
    x = available.right() - width + 1;
    y = cursor.y() - height / 2;
    break;
  default: // bottom
    x = cursor.x() - width / 2;
    y = available.bottom() - height + 1;
    break;
  }

  // keep the window inside the inset area even when it is larger than it
  if (width >= available.width()) {
    x = available.left();
  } else {
    x = qBound(available.left(), x, available.right() - width + 1);
  }
  if (height >= available.height()) {
    y = available.top();
  } else {
    y = qBound(available.top(), y, available.bottom() - height + 1);
  }

  return QRect(x, y, width, height);
}

} // namespace deskflow::gui
