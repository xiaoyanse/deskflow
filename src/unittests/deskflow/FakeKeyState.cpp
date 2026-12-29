/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: MIT
 */

#include "FakeKeyState.h"

namespace deskflow::test {

namespace {

constexpr uint32_t kClientA = 7;

//! One group, one layout: 'a' and left shift.
void addTestKeys(deskflow::KeyMap &keyMap)
{
  deskflow::KeyMap::KeyItem item;
  item.m_group = 0;

  item.m_id = 'a';
  item.m_button = FakeKeyState::kButtonA;
  item.m_client = kClientA;
  keyMap.addKeyEntry(item);

  item.m_id = kKeyShift_L;
  item.m_button = FakeKeyState::kButtonShift;
  item.m_client = 0;
  deskflow::KeyMap::initModifierKey(item);
  keyMap.addKeyEntry(item);
}

} // namespace

FakeKeyState::FakeKeyState(const IEventQueue &events) : KeyState((IEventQueue *)&events, {"en"}, true)
{
  // loads the key map through getKeyMap(), as the platform key states do
  updateKeyMap();
}

void FakeKeyState::setPolledKeys(const KeyButtonSet &pressedKeys)
{
  m_polledKeys = pressedKeys;
}

void FakeKeyState::setPolledModifiers(KeyModifierMask mask)
{
  m_polledModifiers = mask;
}

void FakeKeyState::setPolledGroup(int32_t group)
{
  m_polledGroup = group;
}

const std::vector<deskflow::KeyMap::Keystroke> &FakeKeyState::strokes() const
{
  return m_strokes;
}

void FakeKeyState::clearStrokes()
{
  m_strokes.clear();
}

int32_t FakeKeyState::syntheticKeyState(KeyButton button) const
{
  return getSyntheticKeyState(button);
}

uint32_t FakeKeyState::keyClientData(KeyButton button) const
{
  return getKeyClientData(button);
}

KeyButton FakeKeyState::serverKey(KeyButton serverID) const
{
  return getServerKey(serverID);
}

int32_t FakeKeyState::pollActiveGroup() const
{
  return m_polledGroup;
}

KeyModifierMask FakeKeyState::pollActiveModifiers() const
{
  return m_polledModifiers;
}

void FakeKeyState::pollPressedKeys(KeyButtonSet &pressedKeys) const
{
  // the platform adds to the set it is given
  pressedKeys.insert(m_polledKeys.begin(), m_polledKeys.end());
}

void FakeKeyState::getKeyMap(deskflow::KeyMap &keyMap)
{
  addTestKeys(keyMap);
}

void FakeKeyState::fakeKey(const Keystroke &keystroke)
{
  m_strokes.push_back(keystroke);
}

bool FakeKeyState::fakeCtrlAltDel()
{
  return false;
}

bool FakeKeyState::fakeMediaKey(KeyID)
{
  return false;
}

} // namespace deskflow::test
