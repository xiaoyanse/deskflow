/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "common/Instance.h"

#include "common/Settings.h"

#include <QDir>
#include <QTest>

// The settings singleton is created once per process, so the "ignored override"
// case gets its own test program: the variables are set before the first use.
class InstanceFallbackTests : public QObject
{
  Q_OBJECT
private Q_SLOTS:
  void init();
  void relativePathsAreIgnored();
};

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
