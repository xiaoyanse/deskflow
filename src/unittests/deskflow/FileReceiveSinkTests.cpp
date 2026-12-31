/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/filetransfer/FileReceiveSink.h"

#include "../shared/FileDiskTestUtil.h"
#include "../shared/LogCapture.h"
#include "FileReceiverTestFakes.h"

#include "arch/Arch.h"
#include "base/Log.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QString>
#include <QStringList>
#include <QTest>

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

using deskflow::filetransfer::AnswerNoSpace;
using deskflow::filetransfer::FileReceiver;
using deskflow::filetransfer::FileReceiveSink;
using deskflow::filetransfer::ReceiverState;
using deskflow::test::LogCapture;
using deskflow::test::TestTempDir;

namespace {

/**
 * @brief digestBytes is the SHA-256 of bytes as the wire carries it.
 */
std::vector<uint8_t> digestBytes(const std::string &bytes)
{
  const QByteArray digest = QCryptographicHash::hash(
      QByteArray(bytes.data(), static_cast<qsizetype>(bytes.size())), QCryptographicHash::Sha256
  );
  std::vector<uint8_t> result;
  for (qsizetype i = 0; i < digest.size(); ++i) {
    result.push_back(static_cast<uint8_t>(digest.at(i)));
  }
  return result;
}

/**
 * @brief write appends to the sink through its ReceiverSink interface.
 */
bool write(const deskflow::filetransfer::ReceiverSink &sink, const char *data)
{
  return sink.write(data, static_cast<uint32_t>(std::strlen(data)));
}

} // namespace

class FileReceiveSinkTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // Tests are run in order top to bottom
  void initTestCase();

  void openTemp_createsOnePartFile();
  void write_goesToTheTempFile();
  void renameTemp_landsTheFileUnderThatName();
  void renameTemp_nameTaken_keepsTheOldFile();
  void renameTemp_targetCreatedInBetween_keepsIt();
  void renameTemp_toAnExistingFile_failsAndRemovesTemp();
  void discardTemp_removesTheTempFile();
  void discardTemp_twice_isHarmless();
  void openTemp_missingFolder_failsAndCreatesNothing();
  void openTemp_missingFolder_logsAWarningWithTheCode();
  void openTemp_fileInsteadOfFolder_fails();
  void openTemp_readOnlyFolder_fails();
  void write_withoutTempFile_fails();
  void renameTemp_withoutTempFile_fails();
  void destructor_removesAnUnlandedTempFile();
  void openTemp_afterDiscard_opensANewTempFile();
  void receiver_landsAFileWithTheRealSink();
  void receiver_openFailure_answersNoSpace();
  void sweep_removesOnlyTheRemainsOfTransfers();

private:
  // ProtocolUtil logs on every read and write and needs the log to exist.
  // The log goes to the console, which needs the arch layer.
  Arch m_arch;
  [[maybe_unused]] Log m_log;
};

void FileReceiveSinkTests::initTestCase()
{
  m_arch.init();
}

void FileReceiveSinkTests::openTemp_createsOnePartFile()
{
  TestTempDir dir{QStringLiteral("FileReceiveSinkTests")};
  QVERIFY(dir.isValid());
  FileReceiveSink files(dir.path());

  QVERIFY(files.sink().openTemp());
  QVERIFY(files.lastError().isEmpty());

  const QStringList names = deskflow::test::entries(dir.path());
  QCOMPARE(names.size(), 1);
  QVERIFY(names.first().endsWith(QStringLiteral(".part")));
  QVERIFY(names.first().startsWith(QStringLiteral(".deskflow-transfer-")));
  QVERIFY(QFileInfo(dir.filePath(names.first())).size() == 0);
}

void FileReceiveSinkTests::write_goesToTheTempFile()
{
  TestTempDir dir{QStringLiteral("FileReceiveSinkTests")};
  QVERIFY(dir.isValid());
  FileReceiveSink files(dir.path());
  const auto sink = files.sink();
  QVERIFY(sink.openTemp());

  QVERIFY(write(sink, "alpha"));
  QVERIFY(write(sink, "-beta"));

  const QStringList names = deskflow::test::entries(dir.path());
  QCOMPARE(names.size(), 1);
  // Shown when the file does not read back as written: where the temp file is
  // and whether the test side can open it at all.
  QFile seen(dir.filePath(names.first()));
  const bool readable = seen.open(QIODevice::ReadOnly);
  if (!readable) {
    qInfo(
        "write_goesToTheTempFile: cannot open %s for reading: %s", qPrintable(names.first()),
        qPrintable(seen.errorString())
    );
  }
  seen.close();
  QCOMPARE(deskflow::test::readFile(dir.filePath(names.first())), QByteArray("alpha-beta"));
  // Nothing has landed yet.
  QVERIFY(files.finalPath().isEmpty());
}

void FileReceiveSinkTests::renameTemp_landsTheFileUnderThatName()
{
  TestTempDir dir{QStringLiteral("FileReceiveSinkTests")};
  QVERIFY(dir.isValid());
  FileReceiveSink files(dir.path());
  const auto sink = files.sink();
  QVERIFY(sink.openTemp());
  QVERIFY(write(sink, "abc"));

  QVERIFY(!sink.nameExists(QStringLiteral("notes.txt")));
  QVERIFY(sink.renameTemp(QStringLiteral("notes.txt")));
  QVERIFY(files.lastError().isEmpty());

  // Only the landed file is left; the temp file is gone.
  QCOMPARE(deskflow::test::entries(dir.path()), QStringList{QStringLiteral("notes.txt")});
  QCOMPARE(deskflow::test::readFile(dir.filePath(QStringLiteral("notes.txt"))), QByteArray("abc"));
  QVERIFY(sink.nameExists(QStringLiteral("notes.txt")));
  QCOMPARE(files.directory(), dir.path());
  QCOMPARE(files.finalPath(), dir.filePath(QStringLiteral("notes.txt")));
}

void FileReceiveSinkTests::renameTemp_nameTaken_keepsTheOldFile()
{
  TestTempDir dir{QStringLiteral("FileReceiveSinkTests")};
  QVERIFY(dir.isValid());
  QVERIFY(deskflow::test::writeFile(dir.filePath(QStringLiteral("notes.txt")), QByteArray("old")));
  FileReceiveSink files(dir.path());
  const auto sink = files.sink();
  QVERIFY(sink.openTemp());
  QVERIFY(write(sink, "new"));

  // The name is taken while the temp file is still there, so the next one is
  // picked, as the receiver does.
  QVERIFY(sink.nameExists(QStringLiteral("notes.txt")));
  QVERIFY(!sink.nameExists(QStringLiteral("notes (1).txt")));
  QVERIFY(sink.renameTemp(QStringLiteral("notes (1).txt")));

  QCOMPARE(deskflow::test::readFile(dir.filePath(QStringLiteral("notes.txt"))), QByteArray("old"));
  QCOMPARE(deskflow::test::readFile(dir.filePath(QStringLiteral("notes (1).txt"))), QByteArray("new"));
  QCOMPARE(deskflow::test::entries(dir.path()).size(), 2);
  QCOMPARE(files.finalPath(), dir.filePath(QStringLiteral("notes (1).txt")));
}

void FileReceiveSinkTests::renameTemp_targetCreatedInBetween_keepsIt()
{
  // The name was free when it was checked, but is taken by the time of the
  // rename: the file that got there first stays and the transfer fails.
  TestTempDir dir{QStringLiteral("FileReceiveSinkTests")};
  QVERIFY(dir.isValid());
  FileReceiveSink files(dir.path());
  const auto sink = files.sink();
  QVERIFY(sink.openTemp());
  QVERIFY(write(sink, "new"));
  QVERIFY(!sink.nameExists(QStringLiteral("notes.txt")));
  QVERIFY(deskflow::test::writeFile(dir.filePath(QStringLiteral("notes.txt")), QByteArray("first")));

  QVERIFY(!sink.renameTemp(QStringLiteral("notes.txt")));
  QVERIFY(!files.lastError().isEmpty());

  QCOMPARE(deskflow::test::readFile(dir.filePath(QStringLiteral("notes.txt"))), QByteArray("first"));
  QCOMPARE(deskflow::test::entries(dir.path()), QStringList{QStringLiteral("notes.txt")});
  QVERIFY(files.finalPath().isEmpty());
}

void FileReceiveSinkTests::renameTemp_toAnExistingFile_failsAndRemovesTemp()
{
  TestTempDir dir{QStringLiteral("FileReceiveSinkTests")};
  QVERIFY(dir.isValid());
  const QString taken = dir.filePath(QStringLiteral("taken.txt"));
  QVERIFY(deskflow::test::writeFile(taken, QByteArray("keep")));
  FileReceiveSink files(dir.path());
  const auto sink = files.sink();
  QVERIFY(sink.openTemp());
  QVERIFY(write(sink, "new"));

  QVERIFY(!sink.renameTemp(QStringLiteral("taken.txt")));

  QCOMPARE(deskflow::test::readFile(taken), QByteArray("keep"));
  QCOMPARE(deskflow::test::entries(dir.path()), QStringList{QStringLiteral("taken.txt")});
}

void FileReceiveSinkTests::discardTemp_removesTheTempFile()
{
  TestTempDir dir{QStringLiteral("FileReceiveSinkTests")};
  QVERIFY(dir.isValid());
  FileReceiveSink files(dir.path());
  const auto sink = files.sink();
  QVERIFY(sink.openTemp());
  QVERIFY(write(sink, "half"));

  sink.discardTemp();

  QVERIFY(deskflow::test::entries(dir.path()).isEmpty());
  QVERIFY(files.finalPath().isEmpty());
  QVERIFY(files.lastError().isEmpty());
}

void FileReceiveSinkTests::discardTemp_twice_isHarmless()
{
  TestTempDir dir{QStringLiteral("FileReceiveSinkTests")};
  QVERIFY(dir.isValid());
  FileReceiveSink files(dir.path());
  const auto sink = files.sink();
  // A discard before any open, as the receiver does when a digest fails.
  sink.discardTemp();
  QVERIFY(sink.openTemp());
  sink.discardTemp();
  sink.discardTemp();

  QVERIFY(deskflow::test::entries(dir.path()).isEmpty());
  QVERIFY(files.lastError().isEmpty());
}

void FileReceiveSinkTests::openTemp_missingFolder_failsAndCreatesNothing()
{
  TestTempDir dir{QStringLiteral("FileReceiveSinkTests")};
  QVERIFY(dir.isValid());
  const QString missing = dir.filePath(QStringLiteral("missing"));

  FileReceiveSink files(missing);
  QVERIFY(!files.sink().openTemp());
  QVERIFY(!files.lastError().isEmpty());

  // A missing folder is not created.
  QVERIFY(!QFileInfo::exists(missing));
  QVERIFY(deskflow::test::entries(dir.path()).isEmpty());
}

void FileReceiveSinkTests::openTemp_missingFolder_logsAWarningWithTheCode()
{
  TestTempDir dir{QStringLiteral("FileReceiveSinkTests")};
  QVERIFY(dir.isValid());
  FileReceiveSink files(dir.filePath(QStringLiteral("missing")));
  LogCapture capture(QStringLiteral("receive folder"));
  Log::getInstance()->insert(&capture);

  QVERIFY(!files.sink().openTemp());

  Log::getInstance()->remove(&capture);
  // One line for the one failure, and it names the code of the error.
  QCOMPARE(capture.count(), 1);
  QVERIFY(!capture.lines().empty());
  QVERIFY(capture.lines().front().contains(QStringLiteral("(error ")));
  QVERIFY(capture.lines().front().contains(files.lastError()));
}

void FileReceiveSinkTests::openTemp_fileInsteadOfFolder_fails()
{
  TestTempDir dir{QStringLiteral("FileReceiveSinkTests")};
  QVERIFY(dir.isValid());
  const QString file = dir.filePath(QStringLiteral("file.txt"));
  QVERIFY(deskflow::test::writeFile(file, QByteArray("x")));

  FileReceiveSink files(file);
  QVERIFY(!files.sink().openTemp());
  QVERIFY(!files.lastError().isEmpty());
  QCOMPARE(deskflow::test::readFile(file), QByteArray("x"));
}

void FileReceiveSinkTests::openTemp_readOnlyFolder_fails()
{
#ifndef Q_OS_UNIX
  // Folder permissions do not keep an administrator out on Windows.
  QSKIP("Folder permissions are not a barrier on this platform");
#endif
  TestTempDir dir{QStringLiteral("FileReceiveSinkTests")};
  QVERIFY(dir.isValid());
  const QString readOnly = dir.filePath(QStringLiteral("read-only"));
  QVERIFY(QDir().mkpath(readOnly));

  const std::filesystem::path folder = readOnly.toStdString();
  std::error_code code;
  std::filesystem::permissions(
      folder,
      std::filesystem::perms::owner_all | std::filesystem::perms::group_read | std::filesystem::perms::others_read,
      std::filesystem::perm_options::replace, code
  );
  QVERIFY(!code);

  FileReceiveSink files(readOnly);
  const bool opened = files.sink().openTemp();

  // The folder is writable again whatever came out, so it can be removed.
  std::filesystem::permissions(folder, std::filesystem::perms::owner_all, std::filesystem::perm_options::replace, code);
  QVERIFY(!code);

  if (opened) {
    // A root user is let in; the barrier is not one for that account.
    QSKIP("This account can write to a read-only folder");
  }
  QVERIFY(!files.lastError().isEmpty());
  QVERIFY(deskflow::test::entries(readOnly).isEmpty());
}

void FileReceiveSinkTests::write_withoutTempFile_fails()
{
  TestTempDir dir{QStringLiteral("FileReceiveSinkTests")};
  QVERIFY(dir.isValid());
  FileReceiveSink files(dir.path());
  const auto sink = files.sink();

  QVERIFY(!sink.write("abc", 3));
  QVERIFY(!files.lastError().isEmpty());
  QVERIFY(deskflow::test::entries(dir.path()).isEmpty());
}

void FileReceiveSinkTests::renameTemp_withoutTempFile_fails()
{
  TestTempDir dir{QStringLiteral("FileReceiveSinkTests")};
  QVERIFY(dir.isValid());
  FileReceiveSink files(dir.path());
  const auto sink = files.sink();

  QVERIFY(!sink.renameTemp(QStringLiteral("notes.txt")));
  QVERIFY(!files.lastError().isEmpty());
  QVERIFY(deskflow::test::entries(dir.path()).isEmpty());
}

void FileReceiveSinkTests::destructor_removesAnUnlandedTempFile()
{
  TestTempDir dir{QStringLiteral("FileReceiveSinkTests")};
  QVERIFY(dir.isValid());
  {
    FileReceiveSink files(dir.path());
    const auto sink = files.sink();
    QVERIFY(sink.openTemp());
    QVERIFY(write(sink, "unfinished"));
    QCOMPARE(deskflow::test::entries(dir.path()).size(), 1);
  }
  QVERIFY(deskflow::test::entries(dir.path()).isEmpty());
}

void FileReceiveSinkTests::openTemp_afterDiscard_opensANewTempFile()
{
  TestTempDir dir{QStringLiteral("FileReceiveSinkTests")};
  QVERIFY(dir.isValid());
  FileReceiveSink files(dir.path());
  const auto sink = files.sink();
  QVERIFY(sink.openTemp());
  const QString first = deskflow::test::entries(dir.path()).first();
  sink.discardTemp();

  // A second transfer leaves nothing of the first one behind.
  QVERIFY(sink.openTemp());
  const QStringList names = deskflow::test::entries(dir.path());
  QCOMPARE(names.size(), 1);
  QVERIFY(names.first() != first);
  QVERIFY(sink.renameTemp(QStringLiteral("notes.txt")));
  QCOMPARE(deskflow::test::readFile(files.finalPath()), QByteArray());
}

void FileReceiveSinkTests::receiver_landsAFileWithTheRealSink()
{
  TestTempDir dir{QStringLiteral("FileReceiveSinkTests")};
  QVERIFY(dir.isValid());
  // The name is taken from the start, so the landed file gets the next one.
  QVERIFY(deskflow::test::writeFile(dir.filePath(QStringLiteral("notes.txt")), QByteArray("old")));

  FileReceiveSink files(dir.path());
  FileReceiver receiver(files.sink(), [](const std::string &) {});

  const std::string body(9000, 'z');
  const auto words = deskflow::filetransfer::splitFileSize(body.size());
  receiver.onOffer({7, words.first, words.second, "../../notes.txt"});

  QCOMPARE(receiver.state(), ReceiverState::Receiving);
  QCOMPARE(deskflow::test::entries(dir.path()).size(), 2);

  receiver.onChunk({7, 0, body.substr(0, 8192)});
  QCOMPARE(deskflow::test::entries(dir.path()).size(), 2);
  QVERIFY(files.finalPath().isEmpty());

  receiver.onChunk({7, 1, body.substr(8192)});
  QCOMPARE(deskflow::test::entries(dir.path()).size(), 2);

  receiver.onDataEnd({7, 2, digestBytes(body)});

  QCOMPARE(receiver.state(), ReceiverState::Finished);
  // The offered path is cut to its name, and the taken name is left alone.
  QCOMPARE(receiver.finalName(), QStringLiteral("notes (1).txt"));
  QCOMPARE(deskflow::test::readFile(dir.filePath(QStringLiteral("notes.txt"))), QByteArray("old"));
  QCOMPARE(deskflow::test::readFile(files.finalPath()), QByteArray(body.data(), 9000));
  QCOMPARE(files.finalPath(), dir.filePath(QStringLiteral("notes (1).txt")));
  QCOMPARE(deskflow::test::entries(dir.path()).size(), 2);
}

void FileReceiveSinkTests::receiver_openFailure_answersNoSpace()
{
  TestTempDir dir{QStringLiteral("FileReceiveSinkTests")};
  QVERIFY(dir.isValid());
  FileReceiveSink files(dir.filePath(QStringLiteral("missing")));

  Capture capture;
  FileReceiver receiver(files.sink(), [&capture](const std::string &bytes) { capture.record(bytes); });

  receiver.onOffer({9, 0, 3, "notes.txt"});

  QCOMPARE(receiver.state(), ReceiverState::Idle);
  QCOMPARE(capture.count(), size_t(1));
  // The one message is the answer: its code is the first four bytes.
  QCOMPARE(capture.codeAt(0), std::string("FTAR"));
  const auto answer = capture.messageAt<deskflow::filetransfer::FileAcceptMsg>(0);
  QCOMPARE(answer.transferId, 9u);
  QCOMPARE(answer.result, AnswerNoSpace);
  QCOMPARE(answer.credit, uint16_t(0));
  QVERIFY(!files.lastError().isEmpty());
  // The missing folder is not created and nothing is left anywhere near it.
  QVERIFY(!QFileInfo::exists(dir.filePath(QStringLiteral("missing"))));
  QVERIFY(deskflow::test::entries(dir.path()).isEmpty());
  QVERIFY(files.finalPath().isEmpty());
}

void FileReceiveSinkTests::sweep_removesOnlyTheRemainsOfTransfers()
{
  using deskflow::filetransfer::sweepOrphanTempFiles;
  TestTempDir dir{QStringLiteral("FileReceiveSinkTests")};
  QVERIFY(dir.isValid());
  // remains of transfers that died with their core, a landed file and a file
  // of another name that only looks close
  QVERIFY(deskflow::test::writeFile(
      dir.filePath(QStringLiteral(".deskflow-transfer-1e41d235-fad3-4f6a-a9b5-64d1a1e11fd1.part")), QByteArray("half")
  ));
  QVERIFY(deskflow::test::writeFile(dir.filePath(QStringLiteral(".deskflow-transfer-older.part")), QByteArray("half")));
  QVERIFY(deskflow::test::writeFile(dir.filePath(QStringLiteral("notes.txt")), QByteArray("landed")));
  QVERIFY(deskflow::test::writeFile(dir.filePath(QStringLiteral(".deskflow-transfer-not.txt")), QByteArray("mine")));

  sweepOrphanTempFiles(dir.path());

  QCOMPARE(
      deskflow::test::entries(dir.path()), (QStringList{QStringLiteral(".deskflow-transfer-not.txt"),
                                                        QStringLiteral("notes.txt")})
  );
}

QTEST_MAIN(FileReceiveSinkTests)

#include "FileReceiveSinkTests.moc"
