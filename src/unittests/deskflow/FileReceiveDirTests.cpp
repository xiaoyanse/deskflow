/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/filetransfer/FileReceiveDir.h"

#include <QDir>
#include <QStandardPaths>
#include <QString>
#include <QTest>

#include <optional>

using deskflow::filetransfer::resolveReceiveDir;

class FileReceiveDirTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void empty_isDefaultDownloadFolder();
  void absolute_isKept();
  void relative_isRejected();
};

void FileReceiveDirTests::empty_isDefaultDownloadFolder()
{
  const std::optional<QString> resolved = resolveReceiveDir(QString());
  QVERIFY(resolved.has_value());
  QVERIFY(QDir::isAbsolutePath(*resolved));

  const QString download = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
  if (!download.isEmpty()) {
    QCOMPARE(*resolved, download);
  } else {
    QCOMPARE(*resolved, QStandardPaths::writableLocation(QStandardPaths::HomeLocation));
  }
}

void FileReceiveDirTests::absolute_isKept()
{
  const QString home = QDir::homePath();
  const std::optional<QString> resolved = resolveReceiveDir(home);
  QVERIFY(resolved.has_value());
  QCOMPARE(*resolved, home);

  // A folder that does not exist is still a folder: nothing is checked here.
  const QString missing = QDir(home).filePath(QStringLiteral("no-such-folder-ft-test"));
  const std::optional<QString> kept = resolveReceiveDir(missing);
  QVERIFY(kept.has_value());
  QCOMPARE(*kept, missing);
}

void FileReceiveDirTests::relative_isRejected()
{
  QVERIFY(QDir::isAbsolutePath(QDir::homePath()));
  QVERIFY(!resolveReceiveDir(QStringLiteral("relative/dir")).has_value());
  QVERIFY(!resolveReceiveDir(QStringLiteral("downloads")).has_value());
}

QTEST_GUILESS_MAIN(FileReceiveDirTests)

#include "FileReceiveDirTests.moc"
