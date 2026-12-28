/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "base/DirectionTypes.h"

#include <cstdint>

//! Screen position and size in the global coordinate space
struct EdgeZoneShape
{
  int32_t x = 0;
  int32_t y = 0;
  int32_t width = 0;
  int32_t height = 0;
};

//! Result of testing a cursor position against the jump zone of a screen
struct EdgeZoneHit
{
  //! Left or Right edge of the screen, NoDirection if the cursor is not on that axis
  Direction horizontal = Direction::NoDirection;

  //! Top or Bottom edge of the screen, NoDirection if the cursor is not on that axis
  Direction vertical = Direction::NoDirection;

  //! True if the cursor is in the jump zone on at least one edge
  bool isOnEdge() const;

  /**
   * @brief Preferred edge, horizontal before vertical (the order used to look for a neighbor).
   */
  Direction direction() const;
};

/**
 * @brief Finds which edges of the screen the cursor is in the jump zone of.
 *
 * The jump zone is the `zoneSize` pixel wide band along each edge of the shape.
 * A cursor outside the shape, or a `zoneSize` of zero or less, is never in the jump zone.
 */
EdgeZoneHit getEdgeZoneHit(int32_t x, int32_t y, const EdgeZoneShape &shape, int32_t zoneSize);
