/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "common/Instance.h"
#include "common/Settings.h"

#include "EnvGuard.h"

#include <memory>

#include <QDir>
#include <QFile>
#include <QIODevice>
#include <QTest>
#include <QTemporaryDir>

// The settings singleton is created once per process, so the "ignored override"
// case gets its own test program: the variables are set before the first use.
class InstanceFallbackTests : public QObject
{
  Q_OBJECT
private Q_SLOTS:
  void initTestCase();
  void init();
  void relativePathsAreIgnored();

private:
  // The user settings file lives under the home directory, so the test brings its own.
  QTemporaryDir m_home;
  std::unique_ptr<EnvGuard> m_homeEnv;
  std::unique_ptr<EnvGuard> m_configEnv;
  std::unique_ptr<EnvGuard> m_stateEnv;
};

void InstanceFallbackTests::initTestCase()
{
  QVERIFY(m_home.isValid());

  // The home directory decides where the user settings file lives.
#ifdef Q_OS_WIN
  m_homeEnv = std::make_unique<EnvGuard>("USERPROFILE", m_home.path());
#else
  m_homeEnv = std::make_unique<EnvGuard>("HOME", m_home.path());
  m_configEnv = std::make_unique<EnvGuard>("XDG_CONFIG_HOME");
  m_stateEnv = std::make_unique<EnvGuard>("XDG_STATE_HOME");
#endif

  // A user settings file is placed, so the lookup ends at it and not at the system settings
  // file, which exists on some machines only.
  QDir dir;
  QVERIFY(dir.mkpath(Settings::UserDir));
  QFile userSettings(Settings::UserSettingFile);
  QVERIFY(userSettings.open(QFile::WriteOnly | QIODevice::Truncate));
  QVERIFY(userSettings.write("[core]\ncomputerName=fallback-test\n") > 0);
}

void InstanceFallbackTests::init()
{
  qputenv("DESKFLOW_SETTINGS_FILE", "tmp/relative.conf");
  qputenv("DESKFLOW_STATE_FILE", "tmp/relative.state");
}

void InstanceFallbackTests::relativePathsAreIgnored()
{
  QVERIFY(!deskflow::common::settingsFileOverride().has_value());
  QVERIFY(!deskflow::common::stateFileOverride().has_value());

  QCOMPARE(QDir::cleanPath(Settings::settingsFile()), QDir::cleanPath(Settings::UserSettingFile));
#ifdef Q_OS_WIN
  // Windows non-portable mode keeps derived files in the system directory.
  QCOMPARE(Settings::tlsDir(), QStringLiteral("%1/tls").arg(Settings::SystemDir));
#endif
}

QTEST_MAIN(InstanceFallbackTests)

#include "InstanceFallbackTests.moc"
