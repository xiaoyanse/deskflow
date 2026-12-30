/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

//! The observer of the peers of Server, kept outside Server.cpp so that file
//! stays as it is.

#include "server/Server.h"

#include "base/DirectionTypes.h"
#include "server/BaseClientProxy.h"
#include "server/PrimaryClient.h"
#include "server/ServerPeerObserver.h"

uint32_t Server::getPrimaryNeighbourSides() const
{
  // the sides as they are linked, whatever a pause or a lock makes of them
  using enum DirectionMask;
  using enum Direction;
  uint32_t sides = 0;
  if (hasAnyNeighbor(m_primaryClient, Left)) {
    sides |= static_cast<int>(LeftMask);
  }
  if (hasAnyNeighbor(m_primaryClient, Right)) {
    sides |= static_cast<int>(RightMask);
  }
  if (hasAnyNeighbor(m_primaryClient, Top)) {
    sides |= static_cast<int>(TopMask);
  }
  if (hasAnyNeighbor(m_primaryClient, Bottom)) {
    sides |= static_cast<int>(BottomMask);
  }
  return sides;
}

void Server::setPeerObserver(ServerPeerObserver *observer)
{
  if (observer == nullptr) {
    m_peerObserver = nullptr;
    return;
  }
  m_peerObserver = observer;
  // the clients that are already in were adopted before anyone watched; the
  // list is by name, so the order does not depend on where the proxies are
  for (const auto &[name, client] : m_clients) {
    if (client != m_primaryClient) {
      observer->peerAdopted(client, getName(client));
    }
  }
}
