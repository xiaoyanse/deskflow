/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "DropTargetLayout.h"

#include <QSet>

#include <algorithm>

namespace deskflow::gui {

namespace {

constexpr qreal kHitEpsilon = 0.5;

using Cell = QPair<int, int>;

/**
 * @brief placedItems drops the items whose cell is already taken by an earlier
 *        item and reports them as unplaced; the first item wins the cell.
 */
QList<DropTargetItem> placedItems(const QList<DropTargetItem> &items, QList<QString> &unplaced)
{
  QSet<Cell> occupied;
  QList<DropTargetItem> placed;
  for (const auto &item : items) {
    const auto cell = qMakePair(item.col, item.row);
    if (occupied.contains(cell)) {
      unplaced.append(item.name);
      continue;
    }
    occupied.insert(cell);
    placed.append(item);
  }
  return placed;
}

QPointF centreOf(const DropTargetGeometry &geometry, const QString &name)
{
  for (const auto &tile : geometry.tiles) {
    if (tile.name == name) {
      return tile.rect.center();
    }
  }
  return {};
}

bool isInDirection(qreal dx, qreal dy, Qt::Key key)
{
  switch (key) {
  case Qt::Key_Left:
    return dx < -kHitEpsilon;
  case Qt::Key_Right:
    return dx > kHitEpsilon;
  case Qt::Key_Up:
    return dy < -kHitEpsilon;
  case Qt::Key_Down:
    return dy > kHitEpsilon;
  default:
    return false;
  }
}

} // namespace

QList<QString> DropTargetGeometry::selectableNames() const
{
  QList<QString> names;
  names.reserve(tiles.count());
  for (const auto &tile : tiles) {
    if (tile.selectable) {
      names.append(tile.name);
    }
  }
  return names;
}

DropTargetGeometry layoutTargets(const QList<DropTargetItem> &items, const QSizeF &viewportSize)
{
  DropTargetGeometry geometry;
  QList<QString> unplaced;
  auto placed = placedItems(items, unplaced);
  geometry.unplaced = unplaced;
  if (placed.isEmpty()) {
    return geometry;
  }

  // row-major order fixes the painting order and the Tab order
  std::sort(placed.begin(), placed.end(), [](const DropTargetItem &a, const DropTargetItem &b) {
    if (a.row != b.row) {
      return a.row < b.row;
    }
    return a.col < b.col;
  });

  int minCol = placed.first().col;
  int minRow = placed.first().row;
  int maxCol = minCol;
  int maxRow = minRow;
  for (const auto &item : placed) {
    minCol = (std::min)(minCol, item.col);
    minRow = (std::min)(minRow, item.row);
    maxCol = (std::max)(maxCol, item.col);
    maxRow = (std::max)(maxRow, item.row);
  }

  const int cols = maxCol - minCol + 1;
  const int rows = maxRow - minRow + 1;
  const qreal baseWidth = cols * kTileBaseSize.width() + (cols - 1) * kTileGap;
  const qreal baseHeight = rows * kTileBaseSize.height() + (rows - 1) * kTileGap;

  qreal scale = 1.0;
  if (viewportSize.width() > 0 && viewportSize.height() > 0) {
    scale = (std::min)({1.0, viewportSize.width() / baseWidth, viewportSize.height() / baseHeight});
    scale = (std::max)(scale, kMinTileScale);
  }
  geometry.scale = scale;

  const qreal strideWidth = (kTileBaseSize.width() + kTileGap) * scale;
  const qreal strideHeight = (kTileBaseSize.height() + kTileGap) * scale;

  for (const auto &item : placed) {
    const QRectF rect{
        (item.col - minCol) * strideWidth, (item.row - minRow) * strideHeight, kTileBaseSize.width() * scale,
        kTileBaseSize.height() * scale
    };
    geometry.tiles.append({item.name, rect, !item.isSelf});
    geometry.bounds = geometry.bounds.united(rect);
  }
  return geometry;
}

QString targetAt(const DropTargetGeometry &geometry, const QPointF &position)
{
  for (const auto &tile : geometry.tiles) {
    if (tile.selectable && tile.rect.contains(position)) {
      return tile.name;
    }
  }
  return {};
}

QString nextTarget(const DropTargetGeometry &geometry, const QString &current, Qt::Key key)
{
  const auto names = geometry.selectableNames();
  if (names.isEmpty()) {
    return {};
  }
  if (!names.contains(current)) {
    return names.first();
  }

  const auto centre = centreOf(geometry, current);
  QString best;
  qreal bestDistance = 0.0;
  for (const auto &tile : geometry.tiles) {
    if (!tile.selectable) {
      continue;
    }
    const auto candidate = tile.rect.center();
    const qreal dx = candidate.x() - centre.x();
    const qreal dy = candidate.y() - centre.y();
    if (!isInDirection(dx, dy, key)) {
      continue;
    }
    const qreal distance = dx * dx + dy * dy;
    if (best.isEmpty() || distance < bestDistance) {
      best = tile.name;
      bestDistance = distance;
    }
  }
  return best.isEmpty() ? current : best;
}

QString nextInTabOrder(const DropTargetGeometry &geometry, const QString &current)
{
  const auto names = geometry.selectableNames();
  if (names.isEmpty()) {
    return {};
  }
  const int index = names.indexOf(current);
  if (index < 0) {
    return names.first();
  }
  return names.at((index + 1) % names.count());
}

bool needsList(const QList<DropTargetItem> &items)
{
  QSet<Cell> occupied;
  for (const auto &item : items) {
    const auto cell = qMakePair(item.col, item.row);
    if (occupied.contains(cell)) {
      return true;
    }
    occupied.insert(cell);
  }
  return false;
}

} // namespace deskflow::gui
