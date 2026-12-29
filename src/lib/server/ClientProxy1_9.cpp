/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "server/ClientProxy1_9.h"

#include "base/Log.h"
#include "deskflow/ProtocolUtil.h"
#include "server/Server.h"

#include <cstring>

namespace {

// A relayed session ends by a timer once the connection is gone, so a dead
// link must be noticed long before the configured heartbeat would.
constexpr double kPinnedKeepAliveRate = 3.0;
constexpr double kPinnedKeepAliveAlarm = 6.0;

// Wire values of the local mode message; they are not the values of LocalMode
constexpr int8_t kLocalModeWatch = 0;
constexpr int8_t kLocalModeRelay = 1;
constexpr int8_t kLocalModeOff = 2;

int8_t toWireLocalMode(LocalMode mode)
{
  switch (mode) {
    using enum LocalMode;
  case Watch:
    return kLocalModeWatch;
  case Relay:
    return kLocalModeRelay;
  case Off:
    break;
  case Suppress:
    // only the server uses it
    break;
  }
  return kLocalModeOff;
}

} // namespace

ClientProxy1_9::ClientProxy1_9(
    const std::string &name, deskflow::IStream *adoptedStream, Server *server, IEventQueue *events
)
    : ClientProxy1_8(name, adoptedStream, server, events)
{
  // do nothing
}

void ClientProxy1_9::setKeepAlivePinned(bool pinned)
{
  if (m_keepAlivePinned == pinned) {
    return;
  }
  m_keepAlivePinned = pinned;
  if (pinned) {
    resetHeartbeatRate();
  }
  // off, the next options set the rate and alarm again, as for any proxy
}

void ClientProxy1_9::setHeartbeatRate(double rate, double alarm)
{
  if (!m_keepAlivePinned) {
    ClientProxy1_3::setHeartbeatRate(rate, alarm);
    return;
  }

  // the keep alive timer takes its rate from the 1.3 override, which derives
  // the alarm as rate times three, so the alarm is corrected after it
  ClientProxy1_3::setHeartbeatRate(kPinnedKeepAliveRate, kPinnedKeepAliveAlarm);
  ClientProxy1_0::setHeartbeatRate(kPinnedKeepAliveRate, kPinnedKeepAliveAlarm);
}

void ClientProxy1_9::resetHeartbeatRate()
{
  if (!m_keepAlivePinned) {
    ClientProxy1_3::resetHeartbeatRate();
    return;
  }

  setHeartbeatRate(kPinnedKeepAliveRate, kPinnedKeepAliveAlarm);
  removeHeartbeatTimer();
  addHeartbeatTimer();
}

void ClientProxy1_9::sendLocalMode(LocalMode mode)
{
  LOG_DEBUG("set local mode of \"%s\" to %d", getName().c_str(), static_cast<int>(mode));
  ProtocolUtil::writef(getStream(), kMsgULocalMode, toWireLocalMode(mode));
}

bool ClientProxy1_9::parseMessage(const uint8_t *code)
{
  if (memcmp(code, kMsgUEdgeHit, 4) == 0) {
    edgeHitReceived();
  } else if (memcmp(code, kMsgUMouseMove, 4) == 0) {
    mouseMoveReceived();
  } else if (memcmp(code, kMsgUKeyDown, 4) == 0) {
    keyDownReceived();
  } else if (memcmp(code, kMsgUKeyUp, 4) == 0) {
    keyUpReceived();
  } else if (memcmp(code, kMsgUKeyRepeat, 4) == 0) {
    keyRepeatReceived();
  } else if (memcmp(code, kMsgUMouseDown, 4) == 0) {
    mouseDownReceived();
  } else if (memcmp(code, kMsgUMouseUp, 4) == 0) {
    mouseUpReceived();
  } else if (memcmp(code, kMsgUMouseWheel, 4) == 0) {
    mouseWheelReceived();
  } else {
    return ClientProxy1_8::parseMessage(code);
  }

  return true;
}

void ClientProxy1_9::edgeHitReceived()
{
  int16_t direction = 0;
  int16_t x = 0;
  int16_t y = 0;
  ProtocolUtil::readf(getStream(), kMsgUEdgeHit + 4, &direction, &x, &y);
  LOG_DEBUG("received upstream edge hit from \"%s\" direction=%d at %d,%d", getName().c_str(), direction, x, y);

  m_server->onUpstreamEdgeHit(this, static_cast<Direction>(direction), x, y);
}

void ClientProxy1_9::mouseMoveReceived()
{
  int16_t dx = 0;
  int16_t dy = 0;
  ProtocolUtil::readf(getStream(), kMsgUMouseMove + 4, &dx, &dy);

  m_server->onUpstreamMouseMove(this, dx, dy);
}

void ClientProxy1_9::keyDownReceived()
{
  uint16_t id = 0;
  uint16_t mask = 0;
  uint16_t button = 0;
  std::string lang;
  ProtocolUtil::readf(getStream(), kMsgUKeyDown + 4, &id, &mask, &button, &lang);
  LOG_DEBUG("received upstream key down from \"%s\" id=%d, mask=0x%04x", getName().c_str(), id, mask);

  m_server->onUpstreamKeyDown(this, id, mask, button, lang);
}

void ClientProxy1_9::keyUpReceived()
{
  uint16_t id = 0;
  uint16_t mask = 0;
  uint16_t button = 0;
  ProtocolUtil::readf(getStream(), kMsgUKeyUp + 4, &id, &mask, &button);

  m_server->onUpstreamKeyUp(this, id, mask, button);
}

void ClientProxy1_9::keyRepeatReceived()
{
  uint16_t id = 0;
  uint16_t mask = 0;
  uint16_t count = 0;
  uint16_t button = 0;
  std::string lang;
  ProtocolUtil::readf(getStream(), kMsgUKeyRepeat + 4, &id, &mask, &count, &button, &lang);

  m_server->onUpstreamKeyRepeat(this, id, mask, count, button, lang);
}

void ClientProxy1_9::mouseDownReceived()
{
  int8_t id = 0;
  ProtocolUtil::readf(getStream(), kMsgUMouseDown + 4, &id);

  m_server->onUpstreamMouseDown(this, id);
}

void ClientProxy1_9::mouseUpReceived()
{
  int8_t id = 0;
  ProtocolUtil::readf(getStream(), kMsgUMouseUp + 4, &id);

  m_server->onUpstreamMouseUp(this, id);
}

void ClientProxy1_9::mouseWheelReceived()
{
  int16_t xDelta = 0;
  int16_t yDelta = 0;
  ProtocolUtil::readf(getStream(), kMsgUMouseWheel + 4, &xDelta, &yDelta);

  m_server->onUpstreamMouseWheel(this, xDelta, yDelta);
}
