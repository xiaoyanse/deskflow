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
#include <QTest>
#include <QTemporaryDir>

// The settings singleton is created once per process, so the "XDG config home is honoured"
// case gets its own test program: the variable is set before the first use.
class InstanceXdgTests : public QObject
{
  Q_OBJECT
private Q_SLOTS:
  void initTestCase();
  void xdgConfigHomeIsUsed();

private:
  QTemporaryDir m_config;
  std::unique_ptr<EnvGuard> m_configEnv;
  std::unique_ptr<EnvGuard> m_overrideEnv;
};

void InstanceXdgTests::initTestCase()
{
#ifdef Q_OS_WIN
  QSKIP("XDG_CONFIG_HOME is only read outside Windows");
#endif
  QVERIFY(m_config.isValid());
  m_configEnv = std::make_unique<EnvGuard>("XDG_CONFIG_HOME", m_config.path());
  // The other program (InstanceFallbackTests) covers the case without an XDG config home.
  m_overrideEnv = std::make_unique<EnvGuard>("DESKFLOW_SETTINGS_FILE");
}

void InstanceXdgTests::xdgConfigHomeIsUsed()
{
  QCOMPARE(
      QDir::cleanPath(Settings::settingsFile()),
      QDir::cleanPath(QStringLiteral("%1/%2/%2.conf").arg(m_config.path(), QStringLiteral("Deskflow")))
  );
}

QTEST_MAIN(InstanceXdgTests)

#include "InstanceXdgTests.moc"
