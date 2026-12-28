/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: MIT
 */

#include "FakeKeyState.h"

#include "MockEventQueue.h"
#include "arch/Arch.h"
#include "base/Log.h"
#include "deskflow/Computer.h"

#include "../server/FakePlatformComputer.h"

#include <QTest>

#include <algorithm>

using deskflow::test::FakeInputType;
using deskflow::test::FakeKeyState;
using deskflow::test::FakePlatformComputer;

namespace {

constexpr KeyButton kServerA = 3;
constexpr KeyButton kLocalKey = 11;
constexpr uint32_t kClientA = 7;

//! Fake platform computer that records the injected key hold requests.
class RecordingComputer : public FakePlatformComputer
{
public:
  using FakePlatformComputer::FakePlatformComputer;

  void holdInjectedKeys(bool hold) override
  {
    m_holds.push_back(hold);
  }

  std::vector<bool> m_holds;
};

//! Both counts and the server key map are clear for \p button and \p serverID.
bool isClear(const FakeKeyState &keyState, KeyButton button, KeyButton serverID)
{
  return keyState.getKeyState(button) == 0 && keyState.syntheticKeyState(button) == 0 &&
         keyState.serverKey(serverID) == 0;
}

int countStrokes(const FakeKeyState &keyState, KeyButton button, bool press)
{
  using Keystroke = deskflow::KeyMap::Keystroke;
  const auto &strokes = keyState.strokes();
  const auto isStroke = [button, press](const Keystroke &k) {
    return k.m_type == Keystroke::KeyType::Button && k.m_data.m_button.m_button == button &&
           k.m_data.m_button.m_press == press;
  };
  return static_cast<int>(std::count_if(strokes.begin(), strokes.end(), isStroke));
}

} // namespace

class KeyStateHoldTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // Tests are run in order top to bottom
  void initTestCase();
  void refresh_whileHeld_keepsFourTables();
  void keyUp_afterHeldRefresh_releasesAndLeavesNothing();
  void refresh_whileHeld_physicalCountNotBelowSynthetic();
  void release_alignsPhysicalCountToLarger();
  void release_recomputesModifiers();
  void release_keyStillHeldCanBeReleased();
  void refresh_whenNotHeld_clearsInjectedKey();
  void releaseAllInput_releasesKeysAndButtons();
  void holdInjectedKeys_forwardsToPlatformComputer();

private:
  Arch m_arch;
  Log m_log;
};

void KeyStateHoldTests::initTestCase()
{
  // the key state logs, and the log needs the architecture layer
  m_arch.init();
}

void KeyStateHoldTests::refresh_whileHeld_keepsFourTables()
{
  MockEventQueue eventQueue;
  FakeKeyState keyState(eventQueue);
  keyState.holdInjectedKeys(true);
  keyState.fakeKeyDown('a', 0, kServerA, "en");
  QVERIFY(keyState.isKeyDown(FakeKeyState::kButtonA));

  // the platform does not report the injected key
  keyState.setPolledKeys({});
  keyState.updateKeyState();

  QCOMPARE(keyState.getKeyState(FakeKeyState::kButtonA), 1);
  QCOMPARE(keyState.syntheticKeyState(FakeKeyState::kButtonA), 1);
  QCOMPARE(keyState.keyClientData(FakeKeyState::kButtonA), kClientA);
  QCOMPARE(keyState.serverKey(kServerA), FakeKeyState::kButtonA);
}

void KeyStateHoldTests::keyUp_afterHeldRefresh_releasesAndLeavesNothing()
{
  MockEventQueue eventQueue;
  FakeKeyState keyState(eventQueue);
  keyState.holdInjectedKeys(true);
  keyState.fakeKeyDown('a', 0, kServerA, "en");
  keyState.setPolledKeys({});
  keyState.updateKeyState();
  keyState.clearStrokes();

  QVERIFY(keyState.fakeKeyUp(kServerA));

  QVERIFY(isClear(keyState, FakeKeyState::kButtonA, kServerA));
  QCOMPARE(countStrokes(keyState, FakeKeyState::kButtonA, false), 1);
}

void KeyStateHoldTests::refresh_whileHeld_physicalCountNotBelowSynthetic()
{
  MockEventQueue eventQueue;
  FakeKeyState keyState(eventQueue);
  keyState.holdInjectedKeys(true);
  // a second server key that maps to the same local key repeats it
  keyState.fakeKeyDown('a', 0, kServerA, "en");
  keyState.fakeKeyDown('a', 0, kServerA + 1, "en");
  QCOMPARE(keyState.syntheticKeyState(FakeKeyState::kButtonA), 2);

  // polling reports the key as up, on one refresh and then another
  keyState.setPolledKeys({});
  keyState.updateKeyState();
  keyState.updateKeyState();
  QCOMPARE(keyState.getKeyState(FakeKeyState::kButtonA), 2);

  // polling reports it as down once: a poll is worth one, not less
  keyState.setPolledKeys({FakeKeyState::kButtonA});
  keyState.updateKeyState();

  QCOMPARE(keyState.getKeyState(FakeKeyState::kButtonA), 2);
}

void KeyStateHoldTests::release_alignsPhysicalCountToLarger()
{
  MockEventQueue eventQueue;
  FakeKeyState keyState(eventQueue);
  keyState.holdInjectedKeys(true);
  keyState.fakeKeyDown('a', 0, kServerA, "en");

  // polling knows another key and reports the injected key as up
  keyState.setPolledKeys({kLocalKey});
  keyState.updateKeyState();

  // the injected key is still down, so its count is the larger one
  keyState.holdInjectedKeys(false);

  QCOMPARE(keyState.getKeyState(FakeKeyState::kButtonA), 1);
  QCOMPARE(keyState.syntheticKeyState(FakeKeyState::kButtonA), 1);
  QCOMPARE(keyState.getKeyState(kLocalKey), 1);
  QCOMPARE(keyState.syntheticKeyState(kLocalKey), 0);
}

void KeyStateHoldTests::release_recomputesModifiers()
{
  MockEventQueue eventQueue;
  FakeKeyState keyState(eventQueue);
  // the platform does not report the injected shift
  keyState.setPolledModifiers(0);
  keyState.holdInjectedKeys(true);
  keyState.fakeKeyDown(kKeyShift_L, 0, 1, "en");
  QVERIFY((keyState.getActiveModifiers() & KeyModifierShift) != 0);

  keyState.updateKeyState();
  QVERIFY((keyState.getActiveModifiers() & KeyModifierShift) != 0);

  keyState.holdInjectedKeys(false);

  QCOMPARE(keyState.getActiveModifiers(), 0);
  QVERIFY(keyState.isKeyDown(FakeKeyState::kButtonShift));
}

void KeyStateHoldTests::release_keyStillHeldCanBeReleased()
{
  MockEventQueue eventQueue;
  FakeKeyState keyState(eventQueue);
  keyState.holdInjectedKeys(true);
  keyState.fakeKeyDown('a', 0, kServerA, "en");
  keyState.setPolledKeys({});
  keyState.updateKeyState();

  // the key up arrives after the hold ended, with no refresh in between
  keyState.holdInjectedKeys(false);
  QVERIFY(keyState.fakeKeyUp(kServerA));

  QVERIFY(isClear(keyState, FakeKeyState::kButtonA, kServerA));
}

void KeyStateHoldTests::refresh_whenNotHeld_clearsInjectedKey()
{
  MockEventQueue eventQueue;
  FakeKeyState keyState(eventQueue);
  keyState.fakeKeyDown('a', 0, kServerA, "en");

  keyState.setPolledKeys({});
  keyState.updateKeyState();

  QVERIFY(isClear(keyState, FakeKeyState::kButtonA, kServerA));
  QVERIFY(!keyState.fakeKeyUp(kServerA));
}

void KeyStateHoldTests::releaseAllInput_releasesKeysAndButtons()
{
  MockEventQueue eventQueue;
  // the computer takes ownership of the platform computer
  auto *platformComputer = new FakePlatformComputer(&eventQueue);
  platformComputer->setPrimary(true);
  deskflow::Computer computer(platformComputer, &eventQueue);
  computer.keyDown('a', 0, kServerA, "en");
  computer.mouseDown(kButtonLeft);
  computer.mouseDown(kButtonRight);
  platformComputer->clearInputLog();

  computer.releaseAllInput();

  using enum FakeInputType;
  const auto &inputLog = platformComputer->inputLog();
  QCOMPARE(static_cast<int>(inputLog.size()), 3);
  QCOMPARE(static_cast<int>(inputLog[0].type), static_cast<int>(AllKeysUp));
  QCOMPARE(static_cast<int>(inputLog[1].type), static_cast<int>(MouseUp));
  QCOMPARE(inputLog[1].mouseButton, kButtonLeft);
  QCOMPARE(static_cast<int>(inputLog[2].type), static_cast<int>(MouseUp));
  QCOMPARE(inputLog[2].mouseButton, kButtonRight);
  QVERIFY(!platformComputer->isKeyDown(kServerA));
  uint32_t buttonID = 0;
  QVERIFY(!platformComputer->isAnyMouseButtonDown(buttonID));
}

void KeyStateHoldTests::holdInjectedKeys_forwardsToPlatformComputer()
{
  MockEventQueue eventQueue;
  auto *platformComputer = new RecordingComputer(&eventQueue);
  platformComputer->setPrimary(true);
  deskflow::Computer computer(platformComputer, &eventQueue);

  computer.holdInjectedKeys(true);
  computer.holdInjectedKeys(false);

  QCOMPARE(static_cast<int>(platformComputer->m_holds.size()), 2);
  QVERIFY(platformComputer->m_holds[0]);
  QVERIFY(!platformComputer->m_holds[1]);
}

QTEST_MAIN(KeyStateHoldTests)

#include "KeyStateHoldTests.moc"
