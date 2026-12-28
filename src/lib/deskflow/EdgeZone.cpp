/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/EdgeZone.h"

bool EdgeZoneHit::isOnEdge() const
{
  return horizontal != Direction::NoDirection || vertical != Direction::NoDirection;
}

Direction EdgeZoneHit::direction() const
{
  return horizontal != Direction::NoDirection ? horizontal : vertical;
}

EdgeZoneHit getEdgeZoneHit(int32_t x, int32_t y, const EdgeZoneShape &shape, int32_t zoneSize)
{
  EdgeZoneHit hit;
  if (zoneSize <= 0) {
    return hit;
  }
  if (x < shape.x || x >= shape.x + shape.width || y < shape.y || y >= shape.y + shape.height) {
    return hit;
  }

  if (x < shape.x + zoneSize) {
    hit.horizontal = Direction::Left;
  } else if (x >= shape.x + shape.width - zoneSize) {
    hit.horizontal = Direction::Right;
  }

  if (y < shape.y + zoneSize) {
    hit.vertical = Direction::Top;
  } else if (y >= shape.y + shape.height - zoneSize) {
    hit.vertical = Direction::Bottom;
  }

  return hit;
}
