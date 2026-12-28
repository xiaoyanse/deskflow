/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "FakePlatformComputer.h"

#include <QTest>

namespace {

using deskflow::test::FakeInputType;
using deskflow::test::FakePlatformComputer;

constexpr KeyButton kButtonA = 38;
constexpr KeyModifierMask kShift = KeyModifierShift;

} // namespace

class FakePlatformComputerTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // Tests are run in order top to bottom
  void defaults_areNonZeroAndSecondary();
  void keyInput_isRecorded();
  void mouseInput_isRecordedAndMovesCursor();
  void localModeAndPrimary_areReturned();
  void clearInputLog_emptiesLog();
};

void FakePlatformComputerTests::defaults_areNonZeroAndSecondary()
{
  FakePlatformComputer computer(nullptr);

  int32_t x = -1;
  int32_t y = -1;
  int32_t width = -1;
  int32_t height = -1;
  computer.getShape(x, y, width, height);
  QVERIFY(x == 0);
  QVERIFY(y == 0);
  QVERIFY(width == 1920);
  QVERIFY(height == 1080);

  int32_t centerX = 0;
  int32_t centerY = 0;
  computer.getCursorCenter(centerX, centerY);
  QVERIFY(centerX > 0 && centerX < width);
  QVERIFY(centerY > 0 && centerY < height);

  QVERIFY(computer.getJumpZoneSize() == 1);
  QVERIFY(computer.localMode() == LocalMode::Off);
  QVERIFY(!computer.isPrimary());
  QVERIFY(computer.canLeave());
}

void FakePlatformComputerTests::keyInput_isRecorded()
{
  FakePlatformComputer computer(nullptr);

  computer.fakeKeyDown(kKeyDelete, kShift, kButtonA, "en");
  QVERIFY(computer.fakeKeyRepeat(kKeyDelete, kShift, 2, kButtonA, "en"));
  QVERIFY(computer.fakeKeyUp(kButtonA));

  const auto &log = computer.inputLog();
  QVERIFY(log.size() == 3);
  QVERIFY(log[0].type == FakeInputType::KeyDown);
  QVERIFY(log[0].key == kKeyDelete);
  QVERIFY(log[0].mask == kShift);
  QVERIFY(log[0].button == kButtonA);
  QVERIFY(log[1].type == FakeInputType::KeyRepeat);
  QVERIFY(log[1].count == 2);
  QVERIFY(log[2].type == FakeInputType::KeyUp);
  QVERIFY(log[2].button == kButtonA);
  QVERIFY(!computer.isKeyDown(kButtonA));
}

void FakePlatformComputerTests::mouseInput_isRecordedAndMovesCursor()
{
  FakePlatformComputer computer(nullptr);

  computer.fakeMouseMove(1919, 540);
  int32_t x = 0;
  int32_t y = 0;
  computer.getCursorPos(x, y);
  QVERIFY(x == 1919);
  QVERIFY(y == 540);

  computer.fakeMouseButton(kButtonLeft, true);
  uint32_t pressedButton = 0;
  QVERIFY(computer.isAnyMouseButtonDown(pressedButton));
  QVERIFY(pressedButton == kButtonLeft);
  computer.fakeMouseButton(kButtonLeft, false);
  QVERIFY(!computer.isAnyMouseButtonDown(pressedButton));

  computer.fakeMouseRelativeMove(-3, 7);
  computer.fakeMouseWheel({0, 120});

  const auto &log = computer.inputLog();
  QVERIFY(log.size() == 5);
  QVERIFY(log[0].type == FakeInputType::MouseMove);
  QVERIFY(log[0].x == 1919 && log[0].y == 540);
  QVERIFY(log[1].type == FakeInputType::MouseDown);
  QVERIFY(log[1].mouseButton == kButtonLeft);
  QVERIFY(log[2].type == FakeInputType::MouseUp);
  QVERIFY(log[3].type == FakeInputType::MouseRelativeMove);
  QVERIFY(log[3].x == -3 && log[3].y == 7);
  QVERIFY(log[4].type == FakeInputType::MouseWheel);
  QVERIFY(log[4].y == 120);
}

void FakePlatformComputerTests::localModeAndPrimary_areReturned()
{
  FakePlatformComputer computer(nullptr);
  computer.setPrimary(true);
  computer.setLocalMode(LocalMode::Relay);

  QVERIFY(computer.isPrimary());
  QVERIFY(computer.localMode() == LocalMode::Relay);
}

void FakePlatformComputerTests::clearInputLog_emptiesLog()
{
  FakePlatformComputer computer(nullptr);
  computer.fakeAllKeysUp();
  QVERIFY(computer.inputLog().size() == 1);

  computer.clearInputLog();
  QVERIFY(computer.inputLog().empty());
}

QTEST_GUILESS_MAIN(FakePlatformComputerTests)
#include "FakePlatformComputerTests.moc"
