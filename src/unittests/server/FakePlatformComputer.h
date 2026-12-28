/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "deskflow/IPlatformComputer.h"

#include <cstdint>
#include <set>
#include <string>
#include <vector>

//! Test support code; not part of any shipped library.
namespace deskflow::test {

//! Kind of synthesized input requested from the fake computer.
enum class FakeInputType : uint8_t
{
  KeyDown,
  KeyRepeat,
  KeyUp,
  AllKeysUp,
  CtrlAltDel,
  MouseDown,
  MouseUp,
  MouseMove,
  MouseRelativeMove,
  MouseWheel
};

//! One synthesized input call.
struct FakeInput
{
  FakeInputType type = FakeInputType::KeyDown;
  KeyID key = 0;            ///< KeyDown, KeyRepeat, CtrlAltDel
  KeyModifierMask mask = 0; ///< KeyDown, KeyRepeat
  int32_t count = 0;        ///< KeyRepeat
  KeyButton button = 0;     ///< KeyDown, KeyRepeat, KeyUp
  ButtonID mouseButton = 0; ///< MouseDown, MouseUp
  int32_t x = 0;            ///< Move x, relative dx, wheel x delta
  int32_t y = 0;            ///< Move y, relative dy, wheel y delta
};

/*!
In-memory stand-in for a platform computer. It makes no system calls, reports
a configurable shape and cursor, and records every synthesized input call so
tests can assert what a computer was asked to send. It is also the key state
of the computer, so no separate key state object is needed.
*/
class FakePlatformComputer : public IPlatformComputer
{
public:
  explicit FakePlatformComputer(const IEventQueue *events);
  ~FakePlatformComputer() override = default;

  //! @name test configuration and inspection
  //@{
  void setShape(int32_t x, int32_t y, int32_t width, int32_t height);
  void setCursorPos(int32_t x, int32_t y);
  //! Call before constructing the computer owner, which reads it once.
  void setPrimary(bool isPrimary);

  //! Input calls recorded since the last clearInputLog().
  const std::vector<FakeInput> &inputLog() const;
  void clearInputLog();

  //! The last mode delivered by setLocalMode().
  LocalMode localMode() const;
  //@}

  // IComputer overrides
  void *getEventTarget() const override;
  bool getClipboard(ClipboardID id, IClipboard *clipboard) const override;
  void getShape(int32_t &x, int32_t &y, int32_t &width, int32_t &height) const override;
  void getCursorPos(int32_t &x, int32_t &y) const override;

  // IPrimaryComputer overrides
  void reconfigure(uint32_t activeSides) override;
  uint32_t activeSides() override;
  void warpCursor(int32_t x, int32_t y) override;
  uint32_t registerHotKey(KeyID key, KeyModifierMask mask) override;
  void unregisterHotKey(uint32_t id) override;
  void fakeInputBegin() override;
  void fakeInputEnd() override;
  int32_t getJumpZoneSize() const override;
  bool isAnyMouseButtonDown(uint32_t &buttonID) const override;
  void getCursorCenter(int32_t &x, int32_t &y) const override;

  // ISecondaryComputer overrides
  void fakeMouseButton(ButtonID id, bool press) override;
  void fakeMouseMove(int32_t x, int32_t y) override;
  void fakeMouseRelativeMove(int32_t dx, int32_t dy) const override;
  void fakeMouseWheel(ScrollDelta delta) const override;

  // IKeyState overrides
  void updateKeyMap() override;
  void updateKeyState() override;
  void setHalfDuplexMask(KeyModifierMask mask) override;
  void fakeKeyDown(KeyID id, KeyModifierMask mask, KeyButton button, const std::string &lang) override;
  bool fakeKeyRepeat(KeyID id, KeyModifierMask mask, int32_t count, KeyButton button, const std::string &lang) override;
  bool fakeKeyUp(KeyButton button) override;
  void fakeAllKeysUp() override;
  bool fakeCtrlAltDel() override;
  bool isKeyDown(KeyButton button) const override;
  KeyModifierMask getActiveModifiers() const override;
  KeyModifierMask pollActiveModifiers() const override;
  int32_t pollActiveGroup() const override;
  void pollPressedKeys(KeyButtonSet &pressedKeys) const override;

  // IPlatformComputer overrides
  void enable() override;
  void disable() override;
  void enter() override;
  bool canLeave() override;
  void leave() override;
  bool setClipboard(ClipboardID id, const IClipboard *clipboard) override;
  void checkClipboards() override;
  void openScreensaver(bool notify) override;
  void closeScreensaver() override;
  void screensaver(bool activate) override;
  void resetOptions() override;
  void setOptions(const OptionsList &options) override;
  void setSequenceNumber(uint32_t seqNum) override;
  std::string getSecureInputApp() const override;
  void setLocalMode(LocalMode mode) override;
  bool isPrimary() const override;

protected:
  // IPlatformComputer overrides
  void handleSystemEvent(const Event &event) override;

private:
  FakeInput &logInput(FakeInputType type) const;
  void trackMouseButton(ButtonID id, bool press) const;

  int32_t m_x = 0;
  int32_t m_y = 0;
  int32_t m_width = 1920;
  int32_t m_height = 1080;
  int32_t m_cursorX = 960;
  int32_t m_cursorY = 540;
  uint32_t m_activeSides = 0;
  LocalMode m_localMode = LocalMode::Off;
  bool m_isPrimary = false;

  // Key and mouse button state as seen by the computer being controlled.
  mutable std::set<KeyButton> m_downKeys;
  mutable std::set<ButtonID> m_downButtons;
  mutable std::vector<FakeInput> m_inputLog;
};

} // namespace deskflow::test
