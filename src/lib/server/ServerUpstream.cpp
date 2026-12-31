/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

//! Key, button, wheel and motion messages of the controller, and the end of a
//! session on the secondary under control: Server members that live outside
//! Server.cpp to keep that file from growing.

#include "server/Server.h"

#include "base/Log.h"
#include "deskflow/ProtocolTypes.h"
#include "server/ClientProxy1_11.h"
#include "server/PrimaryClient.h"

#include <algorithm>

namespace {

//! True when (\p x, \p y), inside the shape \p ax, \p ay, \p aw, \p ah, is
//! off the edge \p side: the edge of a driven server has no jump zone.
bool isOffEdge(Direction side, int32_t x, int32_t y, int32_t ax, int32_t ay, int32_t aw, int32_t ah)
{
  switch (side) {
    using enum Direction;
  case Left:
    return x > ax;
  case Right:
    return x < ax + aw - 1;
  case Top:
    return y > ay;
  case Bottom:
    return y < ay + ah - 1;
  case NoDirection:
    return false;
  }
  return false;
}

} // namespace

uint16_t Server::relayedButtonMask() const
{
  // bit 0 names no button, and bits 16 and up do not exist: a button the
  // mask has no bit for is left out
  constexpr ButtonID kHighestMaskedButton = 15;
  uint16_t mask = 0;
  for (const ButtonID id : m_relayedButtons) {
    if (id >= 1 && id <= kHighestMaskedButton) {
      mask |= static_cast<uint16_t>(1u << id);
    }
  }
  return mask;
}

void Server::releaseOnCursorSecondary(uint16_t buttonMask)
{
  // the release message exists since 1.11 only, and a computer that is being
  // dropped could not read it
  auto *target = dynamic_cast<ClientProxy1_11 *>(m_active);
  if (target == nullptr || !m_clientSet.contains(m_active)) {
    return;
  }
  target->sendReleaseInput(buttonMask);
}

bool Server::isRelayingController(const BaseClientProxy *source) const
{
  // A secondary is in relay from the edge hit that makes it the controller
  // until endControl(), and the server never sends upstream messages.  With
  // the feature off there is no controller but the server.
  return m_bidirectionalControl && source != nullptr && source == m_controller && m_controller != m_primaryClient;
}

void Server::onUpstreamKeyDown(
    BaseClientProxy *source, KeyID id, KeyModifierMask mask, KeyButton button, const std::string &lang
)
{
  if (!isRelayingController(source)) {
    LOG_DEBUG("ignored upstream key down: not the controller");
    return;
  }

  // the cursor computer only: a broadcast would send the key back to the
  // controller, which would inject its own key
  const bool wasBroadcasting = m_keyboardBroadcasting;
  m_keyboardBroadcasting = false;
  onKeyDown(id, mask, button, lang, nullptr);
  m_keyboardBroadcasting = wasBroadcasting;
}

void Server::onUpstreamKeyUp(BaseClientProxy *source, KeyID id, KeyModifierMask mask, KeyButton button)
{
  if (!isRelayingController(source)) {
    LOG_DEBUG("ignored upstream key up: not the controller");
    return;
  }
  const bool wasBroadcasting = m_keyboardBroadcasting;
  m_keyboardBroadcasting = false;
  onKeyUp(id, mask, button, nullptr);
  m_keyboardBroadcasting = wasBroadcasting;
}

void Server::onUpstreamKeyRepeat(
    BaseClientProxy *source, KeyID id, KeyModifierMask mask, int32_t count, KeyButton button, const std::string &lang
)
{
  if (!isRelayingController(source)) {
    LOG_DEBUG("ignored upstream key repeat: not the controller");
    return;
  }
  onKeyRepeat(id, mask, count, button, lang);
}

void Server::onUpstreamMouseDown(BaseClientProxy *source, ButtonID id)
{
  if (!isRelayingController(source)) {
    LOG_DEBUG("ignored upstream mouse down: not the controller");
    return;
  }
  onMouseDown(id);
  m_relayedButtons.insert(id);
}

void Server::onUpstreamMouseUp(BaseClientProxy *source, ButtonID id)
{
  if (!isRelayingController(source)) {
    LOG_DEBUG("ignored upstream mouse up: not the controller");
    return;
  }
  onMouseUp(id);
  m_relayedButtons.erase(id);
}

void Server::onUpstreamMouseWheel(BaseClientProxy *source, int32_t xDelta, int32_t yDelta)
{
  if (!isRelayingController(source)) {
    LOG_DEBUG("ignored upstream mouse wheel: not the controller");
    return;
  }
  onMouseWheel(xDelta, yDelta);
}

void Server::onUpstreamMouseMove(BaseClientProxy *source, int32_t dx, int32_t dy)
{
  if (!isRelayingController(source)) {
    LOG_DEBUG("ignored upstream mouse move: not the controller");
    return;
  }
  if (m_active == m_primaryClient) {
    moveOnPrimaryByUpstream(dx, dy);
  } else {
    // the path of the server operator: M1 first, then M2
    onMouseMoveSecondary(dx, dy);
  }
}

void Server::onUpstreamLocalInputActivity(BaseClientProxy *source)
{
  if (!m_bidirectionalControl || !isConnectedEdgeSource(source)) {
    return;
  }

  // only a session with a secondary controller has a secondary to take back:
  // while S controls in the forward direction the local input of a secondary
  // is used there as it is, and nothing changes
  if (m_controller == nullptr || m_controller == m_primaryClient || source == m_primaryClient) {
    return;
  }
  // only the secondary under control counts
  if (source != m_active || !m_clientSet.contains(source)) {
    LOG_DEBUG("ignored local input activity from \"%s\"", getName(source).c_str());
    return;
  }

  LOG_INFO(
      "local input on \"%s\" ends the session of \"%s\"", getName(source).c_str(), getName(m_controller).c_str()
  );
  endControl(ControlEndReason::Reclaim);
  settleAfterRow();
}

void Server::moveOnPrimaryByUpstream(int32_t dx, int32_t dy)
{
  int32_t ax;
  int32_t ay;
  int32_t aw;
  int32_t ah;
  m_primaryClient->getShape(ax, ay, aw, ah);
  const int32_t xOld = m_x;
  const int32_t yOld = m_y;

  // accumulate motion
  m_x += dx;
  m_y += dy;

  // clamp position to the server
  const int32_t xc = std::clamp(m_x, ax, ax + aw - 1);
  const int32_t yc = std::clamp(m_y, ay, ay + ah - 1);

  using enum Direction;
  Direction dir = NoDirection;
  if (m_x < ax) {
    dir = Left;
  } else if (m_x > ax + aw - 1) {
    dir = Right;
  } else if (m_y < ay) {
    dir = Top;
  } else if (m_y > ay + ah - 1) {
    dir = Bottom;
  }

  BaseClientProxy *neighbour = nullptr;
  bool jump = false;
  if (dir == NoDirection) {
    // what a leave message does to the slot of the controller
    if (m_motionSide != NoDirection && isOffEdge(m_motionSide, m_x, m_y, ax, ay, aw, ah)) {
      leaveMotionEdge(getName(motionController()));
    }
  } else if (isHomeSide(dir)) {
    // M1: the way the controller came in is the way home
    sendControllerHome(dir, m_x, m_y);
    return;
  } else {
    // M2: decided by the slot of the controller
    neighbour = mapToNeighbor(m_active, dir, m_x, m_y);
    jump = decideMotionSwitch(dir, neighbour, xc, yc);
  }

  if (jump) {
    switchByMotion(neighbour, m_x, m_y);
    return;
  }

  // same computer: clamp the cursor to the edge and move it there
  m_x = std::clamp(xOld + dx, ax, ax + aw - 1);
  m_y = std::clamp(yOld + dy, ay, ay + ah - 1);
  if (m_x != xOld || m_y != yOld) {
    LOG_VERBOSE("move on the server to %d,%d", m_x, m_y);
    m_primaryClient->mouseMove(m_x, m_y);
  }
}
