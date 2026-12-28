/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "client/ServerProxy1_9.h"

#include "base/Log.h"
#include "client/Client.h"
#include "deskflow/ProtocolTypes.h"
#include "deskflow/ProtocolUtil.h"

#include <cstring>

namespace {

// local mode numbers carried by kMsgULocalMode; the LocalMode enum has a
// different order, so the wire values are mapped explicitly
constexpr uint8_t kUctlModeWatch = 0;
constexpr uint8_t kUctlModeRelay = 1;
constexpr uint8_t kUctlModeOff = 2;

} // namespace

ServerProxy1_9::ServerProxy1_9(Client *client, deskflow::IStream *stream, IEventQueue *events)
    : ServerProxy1_8(client, stream, events)
{
}

ServerProxy::ConnectionResult ServerProxy1_9::parseMessage(const uint8_t *code)
{
  auto result = ConnectionResult::Okay;
  if (memcmp(code, kMsgULocalMode, 4) == 0) {
    uint8_t mode = 0;
    ProtocolUtil::readf(getStream(), kMsgULocalMode + 4, &mode);
    LOG_DEBUG("recv local mode %d", mode);

    switch (mode) {
    case kUctlModeWatch:
      localModeReceived(LocalMode::Watch);
      break;
    case kUctlModeRelay:
      localModeReceived(LocalMode::Relay);
      break;
    case kUctlModeOff:
      localModeReceived(LocalMode::Off);
      break;
    default:
      LOG_WARN("unknown local mode %d, ignoring", mode);
      break;
    }
  } else {
    result = ServerProxy1_8::parseMessage(code);
  }
  return result;
}

void ServerProxy1_9::localModeReceived(LocalMode mode)
{
  m_localMode = mode;
  getClient()->setLocalMode(mode);
}

void ServerProxy1_9::sendEdgeHit(Direction direction, int32_t x, int32_t y)
{
  if (!canSend()) {
    return;
  }
  LOG_DEBUG("send edge hit direction=%d at %d,%d", static_cast<int>(direction), x, y);
  ProtocolUtil::writef(
      getStream(), kMsgUEdgeHit, static_cast<uint32_t>(direction), static_cast<uint16_t>(x), static_cast<uint16_t>(y)
  );
}

void ServerProxy1_9::sendMouseRelativeMove(int32_t dx, int32_t dy)
{
  if (!canSend()) {
    return;
  }
  LOG_DEBUG("send mouse relative move %d,%d", dx, dy);
  ProtocolUtil::writef(getStream(), kMsgUMouseMove, static_cast<uint16_t>(dx), static_cast<uint16_t>(dy));
}

void ServerProxy1_9::sendKeyDown(KeyID id, KeyModifierMask mask, KeyButton button, const std::string &lang)
{
  if (!canSend()) {
    return;
  }
  LOG_DEBUG("send key down id=0x%08x, mask=0x%04x", id, mask);
  ProtocolUtil::writef(
      getStream(), kMsgUKeyDown, static_cast<uint16_t>(id), static_cast<uint16_t>(mask), static_cast<uint16_t>(button),
      &lang
  );
}

void ServerProxy1_9::sendKeyUp(KeyID id, KeyModifierMask mask, KeyButton button)
{
  if (!canSend()) {
    return;
  }
  LOG_DEBUG("send key up id=0x%08x, mask=0x%04x", id, mask);
  ProtocolUtil::writef(
      getStream(), kMsgUKeyUp, static_cast<uint16_t>(id), static_cast<uint16_t>(mask), static_cast<uint16_t>(button)
  );
}

void ServerProxy1_9::sendKeyRepeat(
    KeyID id, KeyModifierMask mask, uint16_t count, KeyButton button, const std::string &lang
)
{
  if (!canSend()) {
    return;
  }
  LOG_DEBUG("send key repeat id=0x%08x, mask=0x%04x, count=%d", id, mask, count);
  ProtocolUtil::writef(
      getStream(), kMsgUKeyRepeat, static_cast<uint16_t>(id), static_cast<uint16_t>(mask), static_cast<uint32_t>(count),
      static_cast<uint16_t>(button), &lang
  );
}

void ServerProxy1_9::sendMouseDown(ButtonID button)
{
  if (!canSend()) {
    return;
  }
  LOG_DEBUG("send mouse down button=%d", button);
  ProtocolUtil::writef(getStream(), kMsgUMouseDown, static_cast<uint32_t>(button));
}

void ServerProxy1_9::sendMouseUp(ButtonID button)
{
  if (!canSend()) {
    return;
  }
  LOG_DEBUG("send mouse up button=%d", button);
  ProtocolUtil::writef(getStream(), kMsgUMouseUp, static_cast<uint32_t>(button));
}

void ServerProxy1_9::sendMouseWheel(int32_t xDelta, int32_t yDelta)
{
  if (!canSend()) {
    return;
  }
  LOG_DEBUG("send mouse wheel %+d,%+d", xDelta, yDelta);
  ProtocolUtil::writef(getStream(), kMsgUMouseWheel, static_cast<uint16_t>(xDelta), static_cast<uint16_t>(yDelta));
}
