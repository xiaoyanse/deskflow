/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QPoint>
#include <QRect>
#include <QSize>

namespace deskflow::gui {

/**
 * @brief Bits of the edges value of the file targets message: the sides of this
 *        computer that have a neighbour computer.
 *
 * Keep in sync with the core side that builds the list.
 */
constexpr int kNeighbourLeft = 0x01;
constexpr int kNeighbourTop = 0x02;
constexpr int kNeighbourRight = 0x04;
constexpr int kNeighbourBottom = 0x08;

/**
 * @brief Insets applied to the sides of the monitor without and with a neighbour.
 */
constexpr int kPlacementInset = 96;
constexpr int kPlacementInsetWithNeighbour = 192;

/**
 * @brief dropWindowGeometry computes the geometry of the drop window on one
 *        monitor, inset from that monitor's four edges.
 *
 * The caller passes the geometry of the monitor under the cursor; this function
 * never looks at other monitors. Sides with a neighbour get the larger inset and
 * are not used as anchor sides; among the remaining sides the one nearest the
 * cursor anchors the window, kept inside the inset area and centred on the
 * cursor along the anchor axis. When every side has a neighbour the window is
 * centred in the inset area.
 */
QRect dropWindowGeometry(const QRect &screen, const QPoint &cursor, const QSize &windowSize, int neighbourEdges);

} // namespace deskflow::gui
