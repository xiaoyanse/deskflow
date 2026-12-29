/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/filetransfer/FileReadSource.h"

#include "../shared/FileDiskTestUtil.h"

#include "base/Log.h"

#include <QDir>
#include <QFile>
#include <QString>
#include <QTest>

#include <cstddef>
#include <cstdint>
#include <string>

using deskflow::filetransfer::AcceptResultOk;
using deskflow::filetransfer::FileReadSource;
using deskflow::filetransfer::FileSender;
using deskflow::filetransfer::openFileSource;
using deskflow::filetransfer::SenderState;
using deskflow::filetransfer::SourceResult;
using deskflow::test::TestTempDir;

class FileReadSourceTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void open_readsInSequence();
  void read_moreThanRest_returnsRestWithEnd();
  void read_exactlyTheRest_reportsEnd();
  void read_zeroBytes_makesNoProgress();
  void read_afterEnd_keepsReportingEnd();
  void open_emptyFile_reportsEndAtOnce();
  void open_missingFile_isNotOpen();
  void open_directory_isRefused();
  void open_nonRegularFile_isRefused();
  void read_fileCutShort_failsWithoutPadding();
  void read_fileGrown_fails();
  void read_afterFailure_staysFailed();
  void sender_readsTheFileAndFinishes();

private:
  // ProtocolUtil logs on every write and needs the log to exist.
  [[maybe_unused]] Log m_log;
};

void FileReadSourceTests::open_readsInSequence()
{
  TestTempDir dir{QStringLiteral("FileReadSourceTests")};
  QVERIFY(dir.isValid());
  const QString path = dir.filePath(QStringLiteral("notes.txt"));
  QVERIFY(deskflow::test::writeFile(path, QByteArray("hello world")));

  const auto source = openFileSource(path);
  QVERIFY(source->isOpen());
  QVERIFY(source->errorString().isEmpty());
  QCOMPARE(source->size(), quint64(11));

  const SourceResult first = source->read(5);
  QVERIFY(!first.failed);
  QCOMPARE(first.data, std::string("hello"));
  QVERIFY(!first.endOfData);

  // "hello world": the second read takes five more, " worl"; one is left.
  const SourceResult second = source->read(5);
  QVERIFY(!second.failed);
  QCOMPARE(second.data, std::string(" worl"));
  QVERIFY(!second.endOfData);

  const SourceResult last = source->read(5);
  QVERIFY(!last.failed);
  QCOMPARE(last.data, std::string("d"));
  QVERIFY(last.endOfData);
}

void FileReadSourceTests::read_moreThanRest_returnsRestWithEnd()
{
  TestTempDir dir{QStringLiteral("FileReadSourceTests")};
  QVERIFY(dir.isValid());
  const QString path = dir.filePath(QStringLiteral("notes.bin"));
  QVERIFY(deskflow::test::writeFile(path, QByteArray(9000, 'x')));

  const auto source = openFileSource(path);
  const SourceResult head = source->read(8192);
  QVERIFY(!head.failed);
  QCOMPARE(head.data.size(), size_t(8192));
  QVERIFY(!head.endOfData);

  const SourceResult rest = source->read(8192);
  QVERIFY(!rest.failed);
  QCOMPARE(rest.data.size(), size_t(808));
  QVERIFY(rest.endOfData);
}

void FileReadSourceTests::read_exactlyTheRest_reportsEnd()
{
  TestTempDir dir{QStringLiteral("FileReadSourceTests")};
  QVERIFY(dir.isValid());
  const QString path = dir.filePath(QStringLiteral("edge.txt"));
  QVERIFY(deskflow::test::writeFile(path, QByteArray("0123456789")));

  const auto source = openFileSource(path);
  QCOMPARE(source->size(), quint64(10));

  // Asked for exactly what is left: all of it, and the end with it.
  const SourceResult exact = source->read(10);
  QVERIFY(!exact.failed);
  QCOMPARE(exact.data, std::string("0123456789"));
  QVERIFY(exact.endOfData);

  // Crossing the end from inside the file: the rest, and the end with it.
  const auto again = openFileSource(path);
  const SourceResult head = again->read(7);
  QVERIFY(!head.failed);
  QVERIFY(!head.endOfData);
  QCOMPARE(head.data, std::string("0123456"));
  const SourceResult tail = again->read(7);
  QVERIFY(!tail.failed);
  QCOMPARE(tail.data, std::string("789"));
  QVERIFY(tail.endOfData);
}

void FileReadSourceTests::read_zeroBytes_makesNoProgress()
{
  TestTempDir dir{QStringLiteral("FileReadSourceTests")};
  QVERIFY(dir.isValid());
  const QString path = dir.filePath(QStringLiteral("notes.txt"));
  QVERIFY(deskflow::test::writeFile(path, QByteArray("abc")));

  const auto source = openFileSource(path);
  const SourceResult none = source->read(0);
  QVERIFY(!none.failed);
  QVERIFY(none.data.empty());
  QVERIFY(!none.endOfData);

  const SourceResult all = source->read(3);
  QCOMPARE(all.data, std::string("abc"));
  QVERIFY(all.endOfData);
}

void FileReadSourceTests::read_afterEnd_keepsReportingEnd()
{
  TestTempDir dir{QStringLiteral("FileReadSourceTests")};
  QVERIFY(dir.isValid());
  const QString path = dir.filePath(QStringLiteral("a.txt"));
  QVERIFY(deskflow::test::writeFile(path, QByteArray("ab")));

  const auto source = openFileSource(path);
  QVERIFY(source->read(8).endOfData);

  const SourceResult again = source->read(8);
  QVERIFY(!again.failed);
  QVERIFY(again.data.empty());
  QVERIFY(again.endOfData);
}

void FileReadSourceTests::open_emptyFile_reportsEndAtOnce()
{
  TestTempDir dir{QStringLiteral("FileReadSourceTests")};
  QVERIFY(dir.isValid());
  const QString path = dir.filePath(QStringLiteral("empty.txt"));
  QVERIFY(deskflow::test::writeFile(path, QByteArray()));

  const auto source = openFileSource(path);
  QVERIFY(source->isOpen());
  QCOMPARE(source->size(), quint64(0));

  const SourceResult result = source->read(8192);
  QVERIFY(!result.failed);
  QVERIFY(result.data.empty());
  QVERIFY(result.endOfData);
}

void FileReadSourceTests::open_missingFile_isNotOpen()
{
  TestTempDir dir{QStringLiteral("FileReadSourceTests")};
  QVERIFY(dir.isValid());
  const QString path = dir.filePath(QStringLiteral("missing.txt"));

  const auto source = openFileSource(path);
  QVERIFY(!source->isOpen());
  QVERIFY(!source->errorString().isEmpty());
  QCOMPARE(source->size(), quint64(0));

  const SourceResult result = source->read(8);
  QVERIFY(result.failed);
  QVERIFY(result.data.empty());
}

void FileReadSourceTests::open_directory_isRefused()
{
  TestTempDir dir{QStringLiteral("FileReadSourceTests")};
  QVERIFY(dir.isValid());
  QVERIFY(deskflow::test::writeFile(dir.filePath(QStringLiteral("a.txt")), QByteArray("a")));

  const auto source = openFileSource(dir.path());
  QVERIFY(!source->isOpen());
  QVERIFY(!source->errorString().isEmpty());
}

void FileReadSourceTests::open_nonRegularFile_isRefused()
{
#ifndef Q_OS_UNIX
  // A character device or a pipe is not at hand as a portable path.
  QSKIP("Only Unix has a device file to offer");
#endif
  const auto device = openFileSource(QStringLiteral("/dev/null"));
  QVERIFY(!device->isOpen());
  QVERIFY(!device->errorString().isEmpty());

  TestTempDir dir{QStringLiteral("FileReadSourceTests")};
  QVERIFY(dir.isValid());
  const QString folder = dir.filePath(QStringLiteral("folder"));
  QVERIFY(QDir().mkpath(folder));
  const QString link = dir.filePath(QStringLiteral("link"));
  QVERIFY(QFile::link(folder, link));

  // A link is followed: what it points at decides, and a folder is refused.
  const auto viaLink = openFileSource(link);
  QVERIFY(!viaLink->isOpen());
}

void FileReadSourceTests::read_fileCutShort_failsWithoutPadding()
{
  TestTempDir dir{QStringLiteral("FileReadSourceTests")};
  QVERIFY(dir.isValid());
  const QString path = dir.filePath(QStringLiteral("notes.txt"));
  QVERIFY(deskflow::test::writeFile(path, QByteArray("0123456789")));

  const auto source = openFileSource(path);
  QVERIFY(source->isOpen());
  QCOMPARE(source->size(), quint64(10));

  QVERIFY(deskflow::test::writeFile(path, QByteArray("0123")));
  const SourceResult result = source->read(20);
  QVERIFY(result.failed);
  QVERIFY(result.data.empty());
  QVERIFY(!result.endOfData);
  QVERIFY(!source->errorString().isEmpty());
}

void FileReadSourceTests::read_fileGrown_fails()
{
  TestTempDir dir{QStringLiteral("FileReadSourceTests")};
  QVERIFY(dir.isValid());
  const QString path = dir.filePath(QStringLiteral("notes.txt"));
  QVERIFY(deskflow::test::writeFile(path, QByteArray("0123456789")));

  const auto source = openFileSource(path);
  QVERIFY(source->isOpen());

  QVERIFY(deskflow::test::writeFile(path, QByteArray("0123456789abc")));
  const SourceResult result = source->read(20);
  QVERIFY(result.failed);
  QVERIFY(result.data.empty());
  QVERIFY(!result.endOfData);
}

void FileReadSourceTests::read_afterFailure_staysFailed()
{
  TestTempDir dir{QStringLiteral("FileReadSourceTests")};
  QVERIFY(dir.isValid());
  const QString path = dir.filePath(QStringLiteral("notes.txt"));
  QVERIFY(deskflow::test::writeFile(path, QByteArray("0123456789")));

  const auto source = openFileSource(path);
  QVERIFY(deskflow::test::writeFile(path, QByteArray()));

  QVERIFY(source->read(20).failed);
  const SourceResult again = source->read(20);
  QVERIFY(again.failed);
  QVERIFY(again.data.empty());
  QVERIFY(!again.endOfData);
}

void FileReadSourceTests::sender_readsTheFileAndFinishes()
{
  TestTempDir dir{QStringLiteral("FileReadSourceTests")};
  QVERIFY(dir.isValid());
  const QString path = dir.filePath(QStringLiteral("notes.txt"));
  QVERIFY(deskflow::test::writeFile(path, QByteArray(20000, 'q')));

  const auto source = openFileSource(path);
  QVERIFY2(source->isOpen(), qPrintable(source->errorString()));
  // The callback keeps the source alive on its own.
  const auto callback = deskflow::filetransfer::sourceCallback(source);

  int messages = 0;
  FileSender sender(callback, [&messages](const std::string &) { ++messages; });

  deskflow::filetransfer::FileOfferMsg offer;
  offer.transferId = 7;
  QVERIFY(sender.offer(offer, 0.0));
  QCOMPARE(messages, 1);

  sender.onAccept({7, AcceptResultOk, 16}, 1.0);
  QCOMPARE(sender.state(), SenderState::Finished);
  // 20000 bytes are two full chunks, one of 3616 bytes, then the end message.
  QCOMPARE(sender.sentChunks(), 3u);
  QCOMPARE(messages, 5);
}

QTEST_MAIN(FileReadSourceTests)

#include "FileReadSourceTests.moc"
