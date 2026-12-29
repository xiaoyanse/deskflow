/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QByteArray>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>

#include <memory>

namespace deskflow::test {

/**
 * @brief TestTempDir is the scratch folder of one test.
 *
 * With PM_TMP_ROOT set, the folder is a unique sub-folder of that root, named
 * after the test, so no two runs share one. Without it, the folder is a
 * QTemporaryDir in the system temp folder. The folder and its content go away
 * when this object does.
 */
class TestTempDir
{
public:
  explicit TestTempDir(const QString &testName)
  {
    const QString root = qEnvironmentVariable("PM_TMP_ROOT");
    if (root.isEmpty()) {
      m_system = std::make_unique<QTemporaryDir>();
      return;
    }
    const QString stamp = QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd-HHmmss-zzz"));
    const QString name = QStringLiteral("%1-%2-%3").arg(testName).arg(QCoreApplication::applicationPid()).arg(stamp);
    m_path = QDir(root).filePath(QStringLiteral("deskflow-unittests"));
    m_path = QDir(m_path).filePath(name);
    m_valid = QDir().mkpath(m_path);
  }

  TestTempDir(const TestTempDir &) = delete;
  TestTempDir &operator=(const TestTempDir &) = delete;
  ~TestTempDir()
  {
    if (!m_path.isEmpty()) {
      QDir(m_path).removeRecursively();
    }
  }

  /// isValid tells whether the folder exists.
  bool isValid() const
  {
    return m_system ? m_system->isValid() : m_valid;
  }
  /// path is the folder.
  QString path() const
  {
    return m_system ? m_system->path() : m_path;
  }
  /// filePath is the folder joined with name.
  QString filePath(const QString &name) const
  {
    return QDir(path()).filePath(name);
  }

private:
  std::unique_ptr<QTemporaryDir> m_system;
  QString m_path;
  bool m_valid = false;
};

/**
 * @brief writeFile replaces the file at path with content.
 * @return false when the file could not be written.
 */
inline bool writeFile(const QString &path, const QByteArray &content)
{
  QFile file(path);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
    return false;
  }
  return file.write(content) == content.size();
}

/**
 * @brief readFile is the content of the file at path, or empty when it cannot
 * be read.
 */
inline QByteArray readFile(const QString &path)
{
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) {
    return {};
  }
  return file.readAll();
}

/**
 * @brief entries is every name in the folder, hidden and system ones too.
 */
inline QStringList entries(const QString &dir)
{
  return QDir(dir).entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot, QDir::Name);
}

} // namespace deskflow::test
