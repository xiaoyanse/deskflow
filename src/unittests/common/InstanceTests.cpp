/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "common/Instance.h"

#include "common/Constants.h"
#include "common/Settings.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>

namespace {

// Restores the variable to its previous state, so later tests see the real environment.
class EnvGuard
{
public:
  EnvGuard(const char *name, const QString &value) : m_name(name)
  {
    m_wasSet = qEnvironmentVariableIsSet(name);
    m_oldValue = qgetenv(name);
    qputenv(name, value.toUtf8());
  }
  ~EnvGuard()
  {
    if (m_wasSet)
      qputenv(m_name, m_oldValue);
    else
      qunsetenv(m_name);
  }
  EnvGuard(const EnvGuard &) = delete;
  EnvGuard &operator=(const EnvGuard &) = delete;

private:
  const char *m_name;
  bool m_wasSet = false;
  QByteArray m_oldValue;
};

QString sameSlash(const QString &path)
{
  return QDir::cleanPath(QDir::fromNativeSeparators(path));
}

} // namespace

class InstanceTests : public QObject
{
  Q_OBJECT
private Q_SLOTS:
  // Pure name helpers; these run before the settings singleton is first used.
  void instanceName_data();
  void instanceName();
  void ipcNames();
  void closeEventName();
  void filePathOverrides();
  // The settings singleton is created lazily, so the override must be set before first use.
  void settingsFromEnvironment();
};

void InstanceTests::instanceName_data()
{
  QTest::addColumn<QString>("label");
  QTest::addColumn<QString>("expected");

  QTest::newRow("no label") << QString() << QStringLiteral("deskflow-core");
  QTest::newRow("simple label") << QStringLiteral("e2etest") << QStringLiteral("deskflow-core-e2etest");
  QTest::newRow("mixed allowed characters")
      << QStringLiteral("Team-1_test") << QStringLiteral("deskflow-core-Team-1_test");
  QTest::newRow("32 characters") << QString(32, QLatin1Char('a'))
                                 << QStringLiteral("deskflow-core-") + QString(32, QLatin1Char('a'));

  // Malformed labels are treated as not set, so they never reach a pipe or shared memory name.
  QTest::newRow("empty") << QString(QStringLiteral("")) << QStringLiteral("deskflow-core");
  QTest::newRow("space") << QStringLiteral("a b") << QStringLiteral("deskflow-core");
  QTest::newRow("leading space") << QStringLiteral(" e2etest") << QStringLiteral("deskflow-core");
  QTest::newRow("trailing space") << QStringLiteral("e2etest ") << QStringLiteral("deskflow-core");
  QTest::newRow("slash") << QStringLiteral("a/b") << QStringLiteral("deskflow-core");
  QTest::newRow("backslash") << QStringLiteral("a\\b") << QStringLiteral("deskflow-core");
  QTest::newRow("dot") << QStringLiteral("a.b") << QStringLiteral("deskflow-core");
  QTest::newRow("colon") << QStringLiteral("a:b") << QStringLiteral("deskflow-core");
  QTest::newRow("newline") << QStringLiteral("a\nb") << QStringLiteral("deskflow-core");
  QTest::newRow("trailing newline") << QStringLiteral("e2etest\n") << QStringLiteral("deskflow-core");
  QTest::newRow("non ascii") << QString::fromUtf8("标签") << QStringLiteral("deskflow-core");
  QTest::newRow("33 characters") << QString(33, QLatin1Char('a')) << QStringLiteral("deskflow-core");
}

void InstanceTests::instanceName()
{
  QFETCH(QString, label);
  QFETCH(QString, expected);

  const EnvGuard guard("DESKFLOW_INSTANCE", label);
  QCOMPARE(deskflow::common::instanceName(QStringLiteral("deskflow-core")), expected);
}

void InstanceTests::ipcNames()
{
  QCOMPARE(deskflow::common::coreIpcName(), kCoreIpcName);
  QCOMPARE(deskflow::common::daemonIpcName(), kDaemonIpcName);

  const EnvGuard guard("DESKFLOW_INSTANCE", QStringLiteral("e2etest"));
  QCOMPARE(deskflow::common::coreIpcName(), QStringLiteral("%1-e2etest").arg(kCoreIpcName));
  QCOMPARE(deskflow::common::daemonIpcName(), QStringLiteral("%1-e2etest").arg(kDaemonIpcName));
}

void InstanceTests::closeEventName()
{
#ifdef Q_OS_WIN
  QCOMPARE(deskflow::common::closeEventName(), std::wstring(kCloseEventName));

  const EnvGuard guard("DESKFLOW_INSTANCE", QStringLiteral("e2etest"));
  QCOMPARE(deskflow::common::closeEventName(), std::wstring(kCloseEventName) + L"-e2etest");
#else
  QSKIP("the close event only exists on Windows");
#endif
}

void InstanceTests::filePathOverrides()
{
  const QTemporaryDir tempDir;
  QVERIFY(tempDir.isValid());
  const auto absolutePath = tempDir.filePath(QStringLiteral("Deskflow.conf"));

  QVERIFY(!deskflow::common::settingsFileOverride().has_value());
  QVERIFY(!deskflow::common::stateFileOverride().has_value());

  {
    const EnvGuard guard("DESKFLOW_SETTINGS_FILE", absolutePath);
    QCOMPARE(*deskflow::common::settingsFileOverride(), absolutePath);
    QVERIFY(!deskflow::common::stateFileOverride().has_value());
  }
  {
    const EnvGuard guard("DESKFLOW_STATE_FILE", absolutePath);
    QCOMPARE(*deskflow::common::stateFileOverride(), absolutePath);
    QVERIFY(!deskflow::common::settingsFileOverride().has_value());
  }
  {
    const EnvGuard guard("DESKFLOW_SETTINGS_FILE", QStringLiteral("tmp/relative.conf"));
    QVERIFY(!deskflow::common::settingsFileOverride().has_value());
  }
  {
    const EnvGuard guard("DESKFLOW_SETTINGS_FILE", QStringLiteral(" C:/not-absolute.conf"));
    QVERIFY(!deskflow::common::settingsFileOverride().has_value());
  }
}

void InstanceTests::settingsFromEnvironment()
{
  const QTemporaryDir tempDir;
  QVERIFY(tempDir.isValid());
  const auto settingsPath = tempDir.filePath(QStringLiteral("isolated/Deskflow.conf"));
  const auto statePath = tempDir.filePath(QStringLiteral("isolated/Deskflow.state"));
  QVERIFY(QDir().mkpath(QFileInfo(settingsPath).absolutePath()));

  const EnvGuard settingsGuard("DESKFLOW_SETTINGS_FILE", settingsPath);
  const EnvGuard stateGuard("DESKFLOW_STATE_FILE", statePath);

  QCOMPARE(sameSlash(Settings::settingsFile()), sameSlash(settingsPath));
  QCOMPARE(sameSlash(Settings::settingsPath()), sameSlash(QFileInfo(settingsPath).absolutePath()));
  QCOMPARE(sameSlash(Settings::tlsDir()), sameSlash(QFileInfo(settingsPath).absolutePath() + QStringLiteral("/tls")));

  // State keys are routed to the state file, so a write proves which file is in use.
  Settings::setValue(Settings::Gui::WindowGeometry, QRect(1, 2, 3, 4));
  QFile stateFile(statePath);
  QVERIFY(stateFile.exists());
}

QTEST_MAIN(InstanceTests)

#include "InstanceTests.moc"
