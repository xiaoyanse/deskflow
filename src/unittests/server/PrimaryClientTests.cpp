/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "server/PrimaryClient.h"

#include "arch/Arch.h"
#include "base/Log.h"
#include "deskflow/Computer.h"

#include "FakeStreams.h"

#include "FakePlatformComputer.h"

#include <QTest>

#include <algorithm>
#include <string>
#include <vector>

using deskflow::test::FakeEventQueue;
using deskflow::test::FakeInputType;
using deskflow::test::FakePlatformComputer;

namespace {

constexpr KeyID kKeyA = 'a';
constexpr KeyButton kButtonA = 38;
constexpr KeyModifierMask kShift = KeyModifierShift;

//! Fake platform computer that also records the language of key input.
class RecordingComputer : public FakePlatformComputer
{
public:
  using FakePlatformComputer::FakePlatformComputer;

  void fakeKeyDown(KeyID id, KeyModifierMask mask, KeyButton button, const std::string &lang) override
  {
    m_languages.push_back(lang);
    FakePlatformComputer::fakeKeyDown(id, mask, button, lang);
  }

  bool fakeKeyRepeat(KeyID id, KeyModifierMask mask, int32_t count, KeyButton button, const std::string &lang) override
  {
    m_languages.push_back(lang);
    return FakePlatformComputer::fakeKeyRepeat(id, mask, count, button, lang);
  }

  void holdInjectedKeys(bool hold) override
  {
    m_holds.push_back(hold);
  }

  std::vector<std::string> m_languages;
  std::vector<bool> m_holds;
};

int countInput(const FakePlatformComputer &computer, FakeInputType type)
{
  return static_cast<int>(std::count_if(
      computer.inputLog().begin(), computer.inputLog().end(), [type](const auto &input) { return input.type == type; }
  ));
}

} // namespace

class PrimaryClientTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // Tests are run in order top to bottom
  void initTestCase();
  void keyDown_whileSuppressed_reachesPlatformWithLanguage();
  void keyRepeat_whileSuppressed_reachesPlatformWithLanguage();
  void keyUp_whileSuppressed_reachesPlatform();
  void mouseButtonsAndWheelAndMotion_whileSuppressed_reachPlatform();
  void releaseAllInput_reachesPlatform();
  void setLocalMode_isHandedToPlatform();
  void holdInjectedKeys_isHandedToPlatform();
  void input_whileNotSuppressed_isIgnored();
  void mouseMove_warpsCursorInEveryMode();

private:
  Arch m_arch;
  Log m_log;
};

void PrimaryClientTests::initTestCase()
{
  // the computer logs, and the log needs the architecture layer
  m_arch.init();
}

void PrimaryClientTests::keyDown_whileSuppressed_reachesPlatformWithLanguage()
{
  FakeEventQueue eventQueue;
  // the computer takes ownership of the platform computer
  auto *platformComputer = new RecordingComputer(&eventQueue);
  platformComputer->setPrimary(true);
  deskflow::Computer computer(platformComputer, &eventQueue);
  PrimaryClient primary("primary", &computer);
  primary.setLocalMode(LocalMode::Suppress);

  primary.keyDown(kKeyA, kShift, kButtonA, "de");

  QCOMPARE(countInput(*platformComputer, FakeInputType::KeyDown), 1);
  const auto &input = platformComputer->inputLog().back();
  QCOMPARE(input.key, kKeyA);
  QCOMPARE(input.mask, kShift);
  QCOMPARE(input.button, kButtonA);
  QCOMPARE(platformComputer->m_languages, std::vector<std::string>{"de"});
}

void PrimaryClientTests::keyRepeat_whileSuppressed_reachesPlatformWithLanguage()
{
  FakeEventQueue eventQueue;
  auto *platformComputer = new RecordingComputer(&eventQueue);
  platformComputer->setPrimary(true);
  deskflow::Computer computer(platformComputer, &eventQueue);
  PrimaryClient primary("primary", &computer);
  primary.setLocalMode(LocalMode::Suppress);
  primary.keyDown(kKeyA, kShift, kButtonA, "de");

  primary.keyRepeat(kKeyA, kShift, 3, kButtonA, "fr");

  QCOMPARE(countInput(*platformComputer, FakeInputType::KeyRepeat), 1);
  const auto &input = platformComputer->inputLog().back();
  QCOMPARE(input.key, kKeyA);
  QCOMPARE(input.mask, kShift);
  QCOMPARE(input.count, 3);
  QCOMPARE(input.button, kButtonA);
  QCOMPARE(platformComputer->m_languages, (std::vector<std::string>{"de", "fr"}));
}

void PrimaryClientTests::keyUp_whileSuppressed_reachesPlatform()
{
  FakeEventQueue eventQueue;
  auto *platformComputer = new FakePlatformComputer(&eventQueue);
  platformComputer->setPrimary(true);
  deskflow::Computer computer(platformComputer, &eventQueue);
  PrimaryClient primary("primary", &computer);
  primary.setLocalMode(LocalMode::Suppress);
  primary.keyDown(kKeyA, 0, kButtonA, "en");

  primary.keyUp(kKeyA, 0, kButtonA);

  QCOMPARE(countInput(*platformComputer, FakeInputType::KeyUp), 1);
  QCOMPARE(platformComputer->inputLog().back().button, kButtonA);
  QVERIFY(!platformComputer->isKeyDown(kButtonA));
}

void PrimaryClientTests::mouseButtonsAndWheelAndMotion_whileSuppressed_reachPlatform()
{
  FakeEventQueue eventQueue;
  auto *platformComputer = new FakePlatformComputer(&eventQueue);
  platformComputer->setPrimary(true);
  deskflow::Computer computer(platformComputer, &eventQueue);
  PrimaryClient primary("primary", &computer);
  primary.setLocalMode(LocalMode::Suppress);

  primary.mouseDown(kButtonLeft);
  primary.mouseUp(kButtonLeft);
  primary.mouseWheel(-120, 240);
  primary.mouseRelativeMove(15, -25);

  using enum FakeInputType;
  const auto &inputLog = platformComputer->inputLog();
  QCOMPARE(static_cast<int>(inputLog.size()), 4);
  QCOMPARE(static_cast<int>(inputLog[0].type), static_cast<int>(MouseDown));
  QCOMPARE(inputLog[0].mouseButton, kButtonLeft);
  QCOMPARE(static_cast<int>(inputLog[1].type), static_cast<int>(MouseUp));
  QCOMPARE(inputLog[1].mouseButton, kButtonLeft);
  QCOMPARE(static_cast<int>(inputLog[2].type), static_cast<int>(MouseWheel));
  QCOMPARE(inputLog[2].x, -120);
  QCOMPARE(inputLog[2].y, 240);
  QCOMPARE(static_cast<int>(inputLog[3].type), static_cast<int>(MouseRelativeMove));
  QCOMPARE(inputLog[3].x, 15);
  QCOMPARE(inputLog[3].y, -25);
}

void PrimaryClientTests::releaseAllInput_reachesPlatform()
{
  FakeEventQueue eventQueue;
  auto *platformComputer = new FakePlatformComputer(&eventQueue);
  platformComputer->setPrimary(true);
  deskflow::Computer computer(platformComputer, &eventQueue);
  PrimaryClient primary("primary", &computer);
  primary.setLocalMode(LocalMode::Suppress);
  primary.keyDown(kKeyA, 0, kButtonA, "en");
  primary.mouseDown(kButtonLeft);
  primary.mouseDown(kButtonRight);
  platformComputer->clearInputLog();

  primary.releaseAllInput();

  using enum FakeInputType;
  const auto &inputLog = platformComputer->inputLog();
  QCOMPARE(static_cast<int>(inputLog.size()), 3);
  QCOMPARE(static_cast<int>(inputLog[0].type), static_cast<int>(AllKeysUp));
  QCOMPARE(static_cast<int>(inputLog[1].type), static_cast<int>(MouseUp));
  QCOMPARE(inputLog[1].mouseButton, kButtonLeft);
  QCOMPARE(static_cast<int>(inputLog[2].type), static_cast<int>(MouseUp));
  QCOMPARE(inputLog[2].mouseButton, kButtonRight);
  QVERIFY(!platformComputer->isKeyDown(kButtonA));
}

void PrimaryClientTests::setLocalMode_isHandedToPlatform()
{
  FakeEventQueue eventQueue;
  auto *platformComputer = new FakePlatformComputer(&eventQueue);
  platformComputer->setPrimary(true);
  deskflow::Computer computer(platformComputer, &eventQueue);
  PrimaryClient primary("primary", &computer);

  primary.setLocalMode(LocalMode::Suppress);
  QCOMPARE(static_cast<int>(platformComputer->localMode()), static_cast<int>(LocalMode::Suppress));

  primary.setLocalMode(LocalMode::Watch);
  QCOMPARE(static_cast<int>(platformComputer->localMode()), static_cast<int>(LocalMode::Watch));
}

void PrimaryClientTests::holdInjectedKeys_isHandedToPlatform()
{
  FakeEventQueue eventQueue;
  auto *platformComputer = new RecordingComputer(&eventQueue);
  platformComputer->setPrimary(true);
  deskflow::Computer computer(platformComputer, &eventQueue);
  PrimaryClient primary("primary", &computer);

  primary.holdInjectedKeys(true);
  primary.holdInjectedKeys(false);

  QCOMPARE(static_cast<int>(platformComputer->m_holds.size()), 2);
  QVERIFY(platformComputer->m_holds[0]);
  QVERIFY(!platformComputer->m_holds[1]);
}

void PrimaryClientTests::input_whileNotSuppressed_isIgnored()
{
  FakeEventQueue eventQueue;
  auto *platformComputer = new FakePlatformComputer(&eventQueue);
  platformComputer->setPrimary(true);
  deskflow::Computer computer(platformComputer, &eventQueue);
  PrimaryClient primary("primary", &computer);

  // Off is the mode of a server without reverse control; Watch is its mode
  // between sessions, with the cursor on it
  for (const auto mode : {LocalMode::Off, LocalMode::Watch, LocalMode::Relay}) {
    primary.setLocalMode(mode);
    primary.keyDown(kKeyA, kShift, kButtonA, "de");
    primary.keyRepeat(kKeyA, kShift, 2, kButtonA, "de");
    primary.keyUp(kKeyA, kShift, kButtonA);
    primary.mouseDown(kButtonLeft);
    primary.mouseUp(kButtonLeft);
    primary.mouseWheel(120, 0);
    primary.mouseRelativeMove(10, 10);
  }

  QVERIFY(platformComputer->inputLog().empty());
}

void PrimaryClientTests::mouseMove_warpsCursorInEveryMode()
{
  FakeEventQueue eventQueue;
  auto *platformComputer = new FakePlatformComputer(&eventQueue);
  platformComputer->setPrimary(true);
  deskflow::Computer computer(platformComputer, &eventQueue);
  PrimaryClient primary("primary", &computer);

  primary.mouseMove(100, 200);
  int32_t x = 0;
  int32_t y = 0;
  platformComputer->getCursorPos(x, y);
  QCOMPARE(x, 100);
  QCOMPARE(y, 200);

  primary.setLocalMode(LocalMode::Suppress);
  primary.mouseMove(300, 400);
  platformComputer->getCursorPos(x, y);
  QCOMPARE(x, 300);
  QCOMPARE(y, 400);
}

QTEST_MAIN(PrimaryClientTests)

#include "PrimaryClientTests.moc"
