/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "FakePlatformComputer.h"

namespace deskflow::test {

FakePlatformComputer::FakePlatformComputer(const IEventQueue *events) : IPlatformComputer(events)
{
  // do nothing
}

//
// test configuration and inspection
//

void FakePlatformComputer::setShape(int32_t x, int32_t y, int32_t width, int32_t height)
{
  if (width <= 0 || height <= 0) {
    return;
  }
  m_x = x;
  m_y = y;
  m_width = width;
  m_height = height;
}

void FakePlatformComputer::setCursorPos(int32_t x, int32_t y)
{
  m_cursorX = x;
  m_cursorY = y;
}

void FakePlatformComputer::setPrimary(bool isPrimary)
{
  m_isPrimary = isPrimary;
}

const std::vector<FakeInput> &FakePlatformComputer::inputLog() const
{
  return m_inputLog;
}

void FakePlatformComputer::clearInputLog()
{
  m_inputLog.clear();
}

LocalMode FakePlatformComputer::localMode() const
{
  return m_localMode;
}

FakeInput &FakePlatformComputer::logInput(FakeInputType type) const
{
  m_inputLog.emplace_back();
  m_inputLog.back().type = type;
  return m_inputLog.back();
}

void FakePlatformComputer::trackMouseButton(ButtonID id, bool press) const
{
  if (press) {
    m_downButtons.insert(id);
  } else {
    m_downButtons.erase(id);
  }
}

//
// IComputer
//

void *FakePlatformComputer::getEventTarget() const
{
  return const_cast<FakePlatformComputer *>(this);
}

bool FakePlatformComputer::getClipboard(ClipboardID, IClipboard *) const
{
  return false;
}

void FakePlatformComputer::getShape(int32_t &x, int32_t &y, int32_t &width, int32_t &height) const
{
  x = m_x;
  y = m_y;
  width = m_width;
  height = m_height;
}

void FakePlatformComputer::getCursorPos(int32_t &x, int32_t &y) const
{
  x = m_cursorX;
  y = m_cursorY;
}

//
// IPrimaryComputer
//

void FakePlatformComputer::reconfigure(uint32_t activeSides)
{
  m_activeSides = activeSides;
}

uint32_t FakePlatformComputer::activeSides()
{
  return m_activeSides;
}

void FakePlatformComputer::warpCursor(int32_t x, int32_t y)
{
  setCursorPos(x, y);
}

uint32_t FakePlatformComputer::registerHotKey(KeyID, KeyModifierMask)
{
  // The fake never reports hot keys, so registration always fails.
  return 0;
}

void FakePlatformComputer::unregisterHotKey(uint32_t)
{
  // do nothing
}

void FakePlatformComputer::fakeInputBegin()
{
  // do nothing
}

void FakePlatformComputer::fakeInputEnd()
{
  // do nothing
}

int32_t FakePlatformComputer::getJumpZoneSize() const
{
  return 1;
}

bool FakePlatformComputer::isAnyMouseButtonDown(uint32_t &buttonID) const
{
  if (m_downButtons.empty()) {
    return false;
  }
  buttonID = *m_downButtons.begin();
  return true;
}

void FakePlatformComputer::getCursorCenter(int32_t &x, int32_t &y) const
{
  x = m_x + m_width / 2;
  y = m_y + m_height / 2;
}

//
// ISecondaryComputer
//

void FakePlatformComputer::fakeMouseButton(ButtonID id, bool press)
{
  logInput(press ? FakeInputType::MouseDown : FakeInputType::MouseUp).mouseButton = id;
  trackMouseButton(id, press);
}

void FakePlatformComputer::fakeMouseMove(int32_t x, int32_t y)
{
  auto &input = logInput(FakeInputType::MouseMove);
  input.x = x;
  input.y = y;
  setCursorPos(x, y);
}

void FakePlatformComputer::fakeMouseRelativeMove(int32_t dx, int32_t dy) const
{
  auto &input = logInput(FakeInputType::MouseRelativeMove);
  input.x = dx;
  input.y = dy;
}

void FakePlatformComputer::fakeMouseWheel(ScrollDelta delta) const
{
  // The caller already applied the scroll options.
  auto &input = logInput(FakeInputType::MouseWheel);
  input.x = delta.x;
  input.y = delta.y;
}

//
// IKeyState
//

void FakePlatformComputer::updateKeyMap()
{
  // do nothing
}

void FakePlatformComputer::updateKeyState()
{
  // do nothing
}

void FakePlatformComputer::setHalfDuplexMask(KeyModifierMask)
{
  // do nothing
}

void FakePlatformComputer::fakeKeyDown(KeyID id, KeyModifierMask mask, KeyButton button, const std::string &)
{
  auto &input = logInput(FakeInputType::KeyDown);
  input.key = id;
  input.mask = mask;
  input.button = button;
  m_downKeys.insert(button);
}

bool FakePlatformComputer::fakeKeyRepeat(
    KeyID id, KeyModifierMask mask, int32_t count, KeyButton button, const std::string &
)
{
  auto &input = logInput(FakeInputType::KeyRepeat);
  input.key = id;
  input.mask = mask;
  input.count = count;
  input.button = button;
  return m_downKeys.contains(button);
}

bool FakePlatformComputer::fakeKeyUp(KeyButton button)
{
  logInput(FakeInputType::KeyUp).button = button;
  return m_downKeys.erase(button) > 0;
}

void FakePlatformComputer::fakeAllKeysUp()
{
  logInput(FakeInputType::AllKeysUp);
  m_downKeys.clear();
}

bool FakePlatformComputer::fakeCtrlAltDel()
{
  logInput(FakeInputType::CtrlAltDel).key = kKeyDelete;
  // Report as not handled so normal key processing continues.
  return false;
}

bool FakePlatformComputer::isKeyDown(KeyButton button) const
{
  return m_downKeys.contains(button);
}

KeyModifierMask FakePlatformComputer::getActiveModifiers() const
{
  return 0;
}

KeyModifierMask FakePlatformComputer::pollActiveModifiers() const
{
  return 0;
}

int32_t FakePlatformComputer::pollActiveGroup() const
{
  return 0;
}

void FakePlatformComputer::pollPressedKeys(KeyButtonSet &pressedKeys) const
{
  pressedKeys.insert(m_downKeys.begin(), m_downKeys.end());
}

//
// IPlatformComputer
//

void FakePlatformComputer::enable()
{
  // do nothing
}

void FakePlatformComputer::disable()
{
  // do nothing
}

void FakePlatformComputer::enter()
{
  // do nothing
}

bool FakePlatformComputer::canLeave()
{
  return true;
}

void FakePlatformComputer::leave()
{
  // do nothing
}

bool FakePlatformComputer::setClipboard(ClipboardID, const IClipboard *)
{
  return false;
}

void FakePlatformComputer::checkClipboards()
{
  // do nothing
}

void FakePlatformComputer::openScreensaver(bool)
{
  // do nothing
}

void FakePlatformComputer::closeScreensaver()
{
  // do nothing
}

void FakePlatformComputer::screensaver(bool)
{
  // do nothing
}

void FakePlatformComputer::resetOptions()
{
  // do nothing
}

void FakePlatformComputer::setOptions(const OptionsList &)
{
  // do nothing
}

void FakePlatformComputer::setSequenceNumber(uint32_t)
{
  // do nothing
}

std::string FakePlatformComputer::getSecureInputApp() const
{
  return {};
}

void FakePlatformComputer::setLocalMode(LocalMode mode)
{
  m_localMode = mode;
}

bool FakePlatformComputer::isPrimary() const
{
  return m_isPrimary;
}

void FakePlatformComputer::handleSystemEvent(const Event &)
{
  // do nothing
}

} // namespace deskflow::test
