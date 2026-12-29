/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "deskflow/KeyState.h"

#include <vector>

//! Test support code; not part of any shipped library.
namespace deskflow::test {

/*!
KeyState with the platform queries replaced by values the test sets. Every
other method is the real one, so a test drives a key state update through
updateKeyState() and checks what the core keeps or drops.

The key map has one group with two keys: 'a' on kButtonA and left shift on
kButtonShift.
*/
class FakeKeyState : public KeyState
{
public:
  static constexpr KeyButton kButtonA = 10;
  static constexpr KeyButton kButtonShift = 20;

  explicit FakeKeyState(const IEventQueue &events);

  //! @name test configuration and inspection
  //@{
  void setPolledKeys(const KeyButtonSet &pressedKeys);
  void setPolledModifiers(KeyModifierMask mask);
  void setPolledGroup(int32_t group);

  //! Keystrokes synthesized since the last clearStrokes().
  const std::vector<Keystroke> &strokes() const;
  void clearStrokes();

  int32_t syntheticKeyState(KeyButton button) const;
  uint32_t keyClientData(KeyButton button) const;
  KeyButton serverKey(KeyButton serverID) const;
  //@}

  // KeyState overrides
  int32_t pollActiveGroup() const override;
  KeyModifierMask pollActiveModifiers() const override;
  void pollPressedKeys(KeyButtonSet &pressedKeys) const override;

protected:
  // KeyState overrides
  void getKeyMap(deskflow::KeyMap &) override;
  void fakeKey(const Keystroke &keystroke) override;

private:
  bool fakeCtrlAltDel() override;
  bool fakeMediaKey(KeyID) override;

  KeyButtonSet m_polledKeys;
  KeyModifierMask m_polledModifiers = 0;
  int32_t m_polledGroup = 0;
  std::vector<Keystroke> m_strokes;
};

} // namespace deskflow::test
