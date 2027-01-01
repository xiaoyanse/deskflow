/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/filetransfer/FileSettings.h"

#include <QDir>
#include <QTest>

namespace {

using deskflow::filetransfer::FileSettings;

} // namespace

class FileSettingsTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void defaults_areAllOffAndValid();
  void maxSizeMb_bounds_areSingleSource();
  void windowAutoHideSeconds_bounds_areSingleSource();
  void isValid_acceptsEmptyReceiveDir();
  void isValid_rejectsNonAbsoluteReceiveDir();
};

void FileSettingsTests::defaults_areAllOffAndValid()
{
  const FileSettings settings;
  QCOMPARE(settings.enabled, false);
  QCOMPARE(settings.askBeforeReceive, false);
  QCOMPARE(settings.pasteEnabled, false);
  QVERIFY(settings.receiveDir.isEmpty());
  QCOMPARE(settings.maxSizeMb, deskflow::filetransfer::kMaxSizeMbDefault);
  QCOMPARE(settings.windowAutoHideSeconds, deskflow::filetransfer::kWindowAutoHideSecondsDefault);
  QVERIFY(settings.isValid());
}

void FileSettingsTests::maxSizeMb_bounds_areSingleSource()
{
  QVERIFY(deskflow::filetransfer::isValidMaxSizeMb(deskflow::filetransfer::kMaxSizeMbMin));
  QVERIFY(deskflow::filetransfer::isValidMaxSizeMb(deskflow::filetransfer::kMaxSizeMbMax));
  QVERIFY(deskflow::filetransfer::isValidMaxSizeMb(deskflow::filetransfer::kMaxSizeMbDefault));
  QVERIFY(!deskflow::filetransfer::isValidMaxSizeMb(deskflow::filetransfer::kMaxSizeMbMin - 1));
  QVERIFY(!deskflow::filetransfer::isValidMaxSizeMb(static_cast<qint64>(deskflow::filetransfer::kMaxSizeMbMax) + 1));
  QVERIFY(!deskflow::filetransfer::isValidMaxSizeMb(0));
  QVERIFY(!deskflow::filetransfer::isValidMaxSizeMb(-512));
}

void FileSettingsTests::windowAutoHideSeconds_bounds_areSingleSource()
{
  QVERIFY(deskflow::filetransfer::isValidWindowAutoHideSeconds(deskflow::filetransfer::kWindowAutoHideSecondsMin));
  QVERIFY(deskflow::filetransfer::isValidWindowAutoHideSeconds(deskflow::filetransfer::kWindowAutoHideSecondsMax));
  QVERIFY(deskflow::filetransfer::isValidWindowAutoHideSeconds(deskflow::filetransfer::kWindowAutoHideSecondsDefault));
  QVERIFY(!deskflow::filetransfer::isValidWindowAutoHideSeconds(deskflow::filetransfer::kWindowAutoHideSecondsMin - 1));
  QVERIFY(!deskflow::filetransfer::isValidWindowAutoHideSeconds(deskflow::filetransfer::kWindowAutoHideSecondsMax + 1));
  QVERIFY(!deskflow::filetransfer::isValidWindowAutoHideSeconds(0));
}

void FileSettingsTests::isValid_acceptsEmptyReceiveDir()
{
  FileSettings settings;
  settings.receiveDir = QString();
  QVERIFY(settings.isValid());

  FileSettings absolute;
  // A drive-letter path is only absolute on Windows; homePath is absolute everywhere.
  absolute.receiveDir = QDir::homePath();
  QVERIFY(absolute.isValid());
}

void FileSettingsTests::isValid_rejectsNonAbsoluteReceiveDir()
{
  FileSettings settings;
  settings.receiveDir = QStringLiteral("relative/dir");
  QVERIFY(!settings.isValid());
}

QTEST_GUILESS_MAIN(FileSettingsTests)

#include "FileSettingsTests.moc"
