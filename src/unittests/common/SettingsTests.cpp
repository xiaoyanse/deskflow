/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2025 Chris Rizzitello <sithlord48@gmail.com>
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "SettingsTests.h"

#include "EnvGuard.h"

#include <QFile>
#include <QFileInfo>
#include <QSignalSpy>

namespace {
//! The path written the way the settings write theirs, so a comparison does not depend on how a path was built.
QString asAbsoluteFilePath(const QString &path)
{
  return QFileInfo(path).absoluteFilePath();
}
} // namespace

void SettingsTests::initTestCase()
{
  preloadPrivateSettings(m_settingsFile, m_stateFile);
  delete m_isolationEnv;
  m_isolationEnv = new IsolationEnvGuard;

  QFile oldSettings(m_settingsFile);
  if (oldSettings.exists())
    oldSettings.remove();
}

void SettingsTests::cleanupTestCase()
{
  delete m_isolationEnv;
  m_isolationEnv = nullptr;
}

void SettingsTests::setSettingsFile()
{
  Settings::setSettingsFile(m_settingsFile);
}

void SettingsTests::setStateFile()
{
  Settings::setStateFile(m_stateFile);
}

void SettingsTests::settingsFile()
{
  QVERIFY(Settings::settingsFile().endsWith(m_settingsFile));
}

void SettingsTests::settingsPath()
{
  QVERIFY(Settings::settingsPath().endsWith(m_settingsPath));
}

void SettingsTests::tlsDir()
{
  QVERIFY(Settings::tlsDir().endsWith(m_expectedTlsDir));
}

void SettingsTests::tlsTrustedServersDb()
{
  QVERIFY(Settings::tlsTrustedServersDb().endsWith(asAbsoluteFilePath(m_expectedTlsServerDB)));
}

void SettingsTests::tlsTrustedClientsDb()
{
  QVERIFY(Settings::tlsTrustedClientsDb().endsWith(asAbsoluteFilePath(m_expectedTlsClientDB)));
}

void SettingsTests::checkValidSettings()
{
  QSignalSpy spy(Settings::instance(), &Settings::settingsChanged);
  QVERIFY(spy.isValid());

  const auto keysToCheck = QRegularExpression(QLatin1String("[^%1]").arg(Settings::Core::ComputerName));
  const auto validKeys = Settings::validKeys().filter(keysToCheck);
  for (const auto &setting : validKeys) {
    const auto value = Settings::value(setting).toString();
    QCOMPARE(Settings::defaultValue(setting).toString(), value);

    Settings::setValue(setting, "NEW_VALUE");
    QCOMPARE(spy.count(), 1);
    QCOMPARE(qvariant_cast<QString>(spy.first().at(0)), setting);
    QCOMPARE(Settings::value(setting).toString(), "NEW_VALUE");

    Settings::setValue(setting);
    QCOMPARE(spy.count(), 2);
    QCOMPARE(Settings::value(setting).toString(), value);

    // Reset the spy for the next loop
    spy.clear();
    QCOMPARE(spy.count(), 0);
  }
}

void SettingsTests::checkBidirectionalControlDefault()
{
  QCOMPARE(Settings::defaultValue(Settings::Core::BidirectionalControl).toBool(), false);
  QCOMPARE(Settings::value(Settings::Core::BidirectionalControl).toBool(), false);
}

void SettingsTests::checkBidirectionalControl()
{
  Settings::setValue(Settings::Core::BidirectionalControl, true);
  QCOMPARE(Settings::value(Settings::Core::BidirectionalControl).toBool(), true);

  Settings::setValue(Settings::Core::BidirectionalControl);
  QCOMPARE(Settings::value(Settings::Core::BidirectionalControl).toBool(), false);
}

void SettingsTests::checkFileTransferDefault()
{
  QCOMPARE(Settings::defaultValue(Settings::FileTransfer::Enabled).toBool(), false);
  QCOMPARE(Settings::value(Settings::FileTransfer::Enabled).toBool(), false);

  QCOMPARE(Settings::defaultValue(Settings::FileTransfer::ReceiveDir).toString(), QString());
  QCOMPARE(Settings::value(Settings::FileTransfer::ReceiveDir).toString(), QString());

  QCOMPARE(Settings::defaultValue(Settings::FileTransfer::AskBeforeReceive).toBool(), false);
  QCOMPARE(Settings::value(Settings::FileTransfer::AskBeforeReceive).toBool(), false);

  QCOMPARE(Settings::defaultValue(Settings::FileTransfer::MaxSizeMb).toInt(), 2048);
  QCOMPARE(Settings::value(Settings::FileTransfer::MaxSizeMb).toInt(), 2048);

  QCOMPARE(Settings::defaultValue(Settings::FileTransfer::WindowAutoHideSeconds).toInt(), 10);
  QCOMPARE(Settings::value(Settings::FileTransfer::WindowAutoHideSeconds).toInt(), 10);

  QCOMPARE(Settings::defaultValue(Settings::FileTransfer::PasteEnabled).toBool(), false);
  QCOMPARE(Settings::value(Settings::FileTransfer::PasteEnabled).toBool(), false);
}

void SettingsTests::checkFileTransfer()
{
  Settings::setValue(Settings::FileTransfer::Enabled, true);
  Settings::setValue(Settings::FileTransfer::ReceiveDir, QStringLiteral("C:/temp/received"));
  Settings::setValue(Settings::FileTransfer::AskBeforeReceive, true);
  Settings::setValue(Settings::FileTransfer::MaxSizeMb, 100);
  Settings::setValue(Settings::FileTransfer::WindowAutoHideSeconds, 30);
  Settings::setValue(Settings::FileTransfer::PasteEnabled, true);

  QCOMPARE(Settings::value(Settings::FileTransfer::Enabled).toBool(), true);
  QCOMPARE(Settings::value(Settings::FileTransfer::ReceiveDir).toString(), QStringLiteral("C:/temp/received"));
  QCOMPARE(Settings::value(Settings::FileTransfer::AskBeforeReceive).toBool(), true);
  QCOMPARE(Settings::value(Settings::FileTransfer::MaxSizeMb).toInt(), 100);
  QCOMPARE(Settings::value(Settings::FileTransfer::WindowAutoHideSeconds).toInt(), 30);
  QCOMPARE(Settings::value(Settings::FileTransfer::PasteEnabled).toBool(), true);

  Settings::setValue(Settings::FileTransfer::Enabled);
  Settings::setValue(Settings::FileTransfer::ReceiveDir);
  Settings::setValue(Settings::FileTransfer::AskBeforeReceive);
  Settings::setValue(Settings::FileTransfer::MaxSizeMb);
  Settings::setValue(Settings::FileTransfer::WindowAutoHideSeconds);
  Settings::setValue(Settings::FileTransfer::PasteEnabled);

  QCOMPARE(Settings::value(Settings::FileTransfer::Enabled).toBool(), false);
  QCOMPARE(Settings::value(Settings::FileTransfer::ReceiveDir).toString(), QString());
  QCOMPARE(Settings::value(Settings::FileTransfer::AskBeforeReceive).toBool(), false);
  QCOMPARE(Settings::value(Settings::FileTransfer::MaxSizeMb).toInt(), 2048);
  QCOMPARE(Settings::value(Settings::FileTransfer::WindowAutoHideSeconds).toInt(), 10);
  QCOMPARE(Settings::value(Settings::FileTransfer::PasteEnabled).toBool(), false);
}

void SettingsTests::checkCleanComputerName()
{
  const auto input = QStringLiteral("--!_ _-C@o#mpu$t%e^&*(r)= +Name\n[1]2|3?4--5>6<,7`~/8*90\\.lan--..    ..");
  const auto expected = QStringLiteral("Computer_Name_1234--567890.lan");

  Settings::setValue(Settings::Core::ComputerName, input);

  QCOMPARE(Settings::value(Settings::Core::ComputerName).toString(), expected);
}

void SettingsTests::checkCleanComputerName_LongName()
{
  QString input;
  input.fill('f', 300);
  input.prepend('.');

  QString expected;
  expected.fill('f', 255);

  Settings::setValue(Settings::Core::ComputerName, input);

  QCOMPARE(Settings::value(Settings::Core::ComputerName).toString(), expected);
}

void SettingsTests::checkClearState()
{
  Settings::setValue(Settings::Gui::WindowGeometry, QRect(1, 2, 3, 4));
  QVERIFY(Settings::value(Settings::Gui::WindowGeometry).toRect().isValid());

  Settings::clearState();

  QVERIFY(!Settings::value(Settings::Gui::WindowGeometry).toRect().isValid());
}

QTEST_MAIN(SettingsTests)
