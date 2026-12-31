/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QList>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <QtCore/qnamespace.h>

namespace deskflow::gui {

/**
 * @brief Base tile size for one computer in device-independent pixels (16:10).
 */
constexpr QSizeF kTileBaseSize{96.0, 60.0};

/**
 * @brief Gap between neighbouring tiles.
 */
constexpr qreal kTileGap = 8.0;

/**
 * @brief Lower bound of the uniform tile scale; below it the map overflows the
 *        viewport instead of shrinking further.
 */
constexpr qreal kMinTileScale = 0.6;

/**
 * @brief Upper bound of the viewport the map is laid out for.
 */
constexpr QSizeF kMaxViewportSize{376.0, 232.0};

/**
 * @brief One computer place: a name and its cell relative to the primary
 *        computer, as delivered by the core layout or the host.
 */
struct DropTargetItem
{
  QString name;
  int col{0};
  int row{0};
  bool isSelf{false};
};

/**
 * @brief One placed tile: the item name, its scaled rectangle in local
 *        coordinates and whether it may receive drops or selection.
 */
struct DropTargetTile
{
  QString name;
  QRectF rect;
  bool selectable{true};
};

/**
 * @brief Result of laying out the places: tiles in row-major order, the names
 *        that got no cell, the bounding rectangle of all tiles and the scale
 *        that was applied.
 */
struct DropTargetGeometry
{
  QList<DropTargetTile> tiles;
  QList<QString> unplaced;
  QRectF bounds;
  qreal scale{1.0};

  /**
   * @brief names of the selectable tiles, in row-major order.
   */
  QList<QString> selectableNames() const;
};

/**
 * @brief layoutTargets places the items on their cells, scales them to fit the
 *        viewport (never below kMinTileScale) and crops to the bounding
 *        rectangle of the placed tiles. The first item wins a duplicated cell;
 *        later items with the same cell are reported as unplaced. An empty
 *        item list yields an empty geometry.
 */
DropTargetGeometry layoutTargets(const QList<DropTargetItem> &items, const QSizeF &viewportSize);

/**
 * @brief targetAt tells which selectable tile contains the position; an empty
 *        string is returned for the gaps, for the self tile and for any
 *        position outside the tiles.
 */
QString targetAt(const DropTargetGeometry &geometry, const QPointF &position);

/**
 * @brief nextTarget walks from the current tile to the nearest selectable tile
 *        in the direction of the arrow key (geometrically nearest centre).
 *        An empty current selects the first tile; at an edge with no candidate
 *        in the requested direction the current tile stays.
 */
QString nextTarget(const DropTargetGeometry &geometry, const QString &current, Qt::Key key);

/**
 * @brief nextInTabOrder returns the selectable tile after the current one in
 *        row-major order, wrapping around; an empty or unknown current selects
 *        the first tile.
 */
QString nextInTabOrder(const DropTargetGeometry &geometry, const QString &current);

/**
 * @brief needsList tells whether any item got no cell and therefore must fall
 *        back to the button list below the map.
 */
bool needsList(const QList<DropTargetItem> &items);

} // namespace deskflow::gui
