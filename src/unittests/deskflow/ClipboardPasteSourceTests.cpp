/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "deskflow/clipboardpaste/PasteFileRef.h"
#include "deskflow/clipboardpaste/PasteFeature.h"
#include "deskflow/clipboardpaste/PasteSource.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <optional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace deskflow::clipboardpaste;

namespace {

const Requester kPeer = Requester::fromConnection(11);
constexpr int64_t kJustBeforeEnd = RefLifetimeMs - 1;
constexpr int64_t kAtEnd = RefLifetimeMs;

//! QFile reports by its result, which is checked where no value is returned
bool writeBytes(const QString &path, const QByteArray &bytes)
{
  QFile file(path);
  return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

//! Whether this platform opens a paste file at all; Windows refuses every one
bool opensPasteFiles()
{
#if defined(_WIN32)
  return false;
#else
  return true;
#endif
}

#define REQUIRE_OPENER \
  if (!opensPasteFiles()) { \
    QSKIP("this platform refuses every paste file: it has no safe opener yet"); \
  }

//! The file list of the clipboard, as the test wants it to be
class FakeCopiedFileList final : public CopiedFileList
{
public:
  bool isSupported() const override
  {
    return supported;
  }

  std::vector<PasteSourceFile> read() override
  {
    ++reads;
    return files;
  }

  bool supported = true;
  mutable int reads = 0;
  std::vector<PasteSourceFile> files;
};

//! A private folder with the table reading its own clock
class Fixture
{
public:
  QString writeFile(const QString &name, const QByteArray &bytes = "abc")
  {
    const QString path = dir.filePath(name);
    writeBytes(path, bytes);
    return path;
  }

  //! Puts a link named \p linkName in the folder, to \p target; false when the
  //! account cannot make one
  bool makeLink(const QString &linkName, const QString &target)
  {
    const QString link = dir.filePath(linkName);
    return QFile::link(target, link) && std::filesystem::is_symlink(std::filesystem::u8path(link.toStdString()));
  }

  PasteSourceFile entry(const QString &path, const QString &name)
  {
    return {path.toStdString(), name.toStdString()};
  }

  //! Registers one file of the folder by \p name, and gives its reference
  std::string registerOne(const QString &name, const QByteArray &bytes = "abc")
  {
    const QString path = writeFile(name, bytes);
    const CopyResult copied = source.onCopy(std::vector<PasteSourceFile>{entry(path, name)});
    return copied.reference;
  }

  //! The reference bytes as the token the wire carries
  static std::array<uint8_t, kTokenBytes> tokenOf(const std::string &reference)
  {
    const FileRef ref = decodeFileRef(reference);
    return ref.entries.empty() ? std::array<uint8_t, kTokenBytes>{} : ref.token;
  }

  QTemporaryDir dir;
  int64_t now = 90000;
  PasteRefTable table{[this]() { return now; }};
  PasteSource source{table};
};

} // namespace

class ClipboardPasteSourceTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void init()
  {
    // a new folder for every test, so that a link made by one is not the file of the next
    m_f = std::make_unique<Fixture>();
    QVERIFY(m_f->dir.isValid());
    setEnabled(true);
  }
  void cleanup()
  {
    setEnabled(true);
  }

  // what a copy puts on the clipboard
  void onCopy_givesAReferenceOfTheFirstNameAndSize_andNoPath();
  void onCopy_keepsOnlyTheFirstFile_andReportsTheRest();
  void onCopy_leavesOutFoldersLinksAndMissingFiles_beforeTheFirstFile();
  void onCopy_withOnlyFoldersAndLinks_putsNothingOnTheClipboard();
  void onCopy_withABadName_putsNothingOnTheClipboard();
  void onCopy_whileOff_putsNothingOnTheClipboard();
  void onCopy_onAnUnsupportedPlatform_readsNothingAndRegistersNothing();
  void onCopy_supportedList_registersWhatItReads();
  void onCopy_twice_makesTheFirstCopyExpiredAtOnce();
  void onCopy_tellsWhatWasLeftOut_withoutThePath();

  // what a request gets
  void resolveAndOpen_regularFile_isAvailableAndReadsTheContent();
  void resolveAndOpen_rewrittenOrTruncatedFile_isChanged();
  void resolveAndOpen_fileReplacedByASymlink_isChangedAndReadsNoTarget();
  void resolveAndOpen_secondRequest_isUsed();
  void resolveAndOpen_afterInvalidate_isExpired();
  void resolveAndOpen_atTheEndOfTheLifetime_isExpired();
  void resolveAndOpen_whileOff_isSourceOffAndSpendsNothing();
  void resolveAndOpen_outsideTheRange_isOutOfRangeAndSpendsNothing();
  void resolveAndOpen_withHostileTokens_isRefusedAndSpendsNothing();
  void resolveAndOpen_handleSurvivesANewCopy_whileTheOldTokenIsExpired();

private:
  // made again for every test: QtTest keeps the one object for all of them
  std::unique_ptr<Fixture> m_f;
};

void ClipboardPasteSourceTests::onCopy_givesAReferenceOfTheFirstNameAndSize_andNoPath()
{
  // Arrange: the folder of the test is a real absolute path, with the account in it
  const QString path = m_f->writeFile("first.bin", "0123456789");

  // Act
  const CopyResult copied = m_f->source.onCopy({m_f->entry(path, "first.bin")});

  // Assert: a reference that decodes, to the bare name and the size
  QVERIFY(!copied.reference.empty());
  QVERIFY(copied.skipped.empty());
  const FileRef ref = decodeFileRef(copied.reference);
  QCOMPARE(ref.entries.size(), size_t(1));
  QCOMPARE(ref.entries[0].name, std::string("first.bin"));
  QCOMPARE(ref.entries[0].size, uint64_t(10));
  QVERIFY(isBareFileName(ref.entries[0].name));
  QVERIFY(!hasPathPart(ref.entries[0].name));
  QVERIFY(!ref.token.empty());
  QCOMPARE(ref.token, Fixture::tokenOf(copied.reference));
  // no folder, no account directory and no home is in what is sent
  const std::string wire = copied.reference;
  const std::string folder = m_f->dir.path().toStdString();
  QVERIFY(wire.find(folder) == std::string::npos);
  QVERIFY(wire.find(QDir::homePath().toStdString()) == std::string::npos);
  const QString parent = QFileInfo(m_f->dir.path()).fileName();
  QVERIFY(parent.isEmpty() || wire.find(parent.toStdString()) == std::string::npos);
}

void ClipboardPasteSourceTests::onCopy_keepsOnlyTheFirstFile_andReportsTheRest()
{
  // Arrange
  const QString a = m_f->writeFile("a.txt", "aaaa");
  const QString b = m_f->writeFile("b.txt", "bb");
  const QString c = m_f->writeFile("c.txt", "ccc");

  // Act
  const std::vector<PasteSourceFile> files{m_f->entry(a, "a.txt"), m_f->entry(b, "b.txt"), m_f->entry(c, "c.txt")};
  const CopyResult copied = m_f->source.onCopy(files);

  // Assert: one file in the reference, the other two named as left out
  const FileRef ref = decodeFileRef(copied.reference);
  QCOMPARE(ref.entries.size(), size_t(1));
  QCOMPARE(ref.entries[0].name, std::string("a.txt"));
  QCOMPARE(copied.skipped.size(), size_t(2));
  QCOMPARE(copied.skipped[0].name, std::string("b.txt"));
  QCOMPARE(copied.skipped[0].reason, CopySkip::NotFirst);
  QCOMPARE(copied.skipped[1].name, std::string("c.txt"));
  QCOMPARE(copied.skipped[1].reason, CopySkip::NotFirst);
}

void ClipboardPasteSourceTests::onCopy_leavesOutFoldersLinksAndMissingFiles_beforeTheFirstFile()
{
  // Arrange: a folder, a missing file and a link each come first
  const QString good = m_f->writeFile("good.txt", "good bytes");
  QVERIFY(QDir(m_f->dir.path()).mkpath("folder"));
  const QString folder = m_f->dir.filePath("folder");
  const QString missing = m_f->dir.filePath("missing.txt");
  const QString target = m_f->writeFile("target.txt", "do not send");
  const bool linked = m_f->makeLink("link.txt", target);
  // and a file that is reached only through a link in the middle of its path
  QVERIFY(QDir(m_f->dir.path()).mkpath("real/sub"));
  const QString nested = m_f->dir.filePath("real/sub/inside.txt");
  QVERIFY(writeBytes(nested, "nested"));
  const bool aliased = m_f->makeLink("alias", m_f->dir.filePath("real"));

  // Act
  std::vector<PasteSourceFile> files{m_f->entry(folder, "folder"), m_f->entry(missing, "missing.txt")};
  if (linked) {
    files.push_back(m_f->entry(m_f->dir.filePath("link.txt"), "link.txt"));
  }
  if (aliased) {
    files.push_back(m_f->entry(m_f->dir.filePath("alias/sub/inside.txt"), "inside.txt"));
  }
  files.push_back(m_f->entry(good, "good.txt"));
  const CopyResult copied = m_f->source.onCopy(files);

  // Assert: the first regular file is the one that is sent, and it is the only one
  const FileRef ref = decodeFileRef(copied.reference);
  QCOMPARE(ref.entries.size(), size_t(1));
  QCOMPARE(ref.entries[0].name, std::string("good.txt"));
  QCOMPARE(ref.entries[0].size, uint64_t(10));
  QCOMPARE(copied.skipped.size(), size_t(linked + aliased + 2));
  QCOMPARE(copied.skipped[0].name, std::string("folder"));
  QCOMPARE(copied.skipped[1].name, std::string("missing.txt"));
  QVERIFY(std::all_of(copied.skipped.begin(), copied.skipped.end(), [](const CopySkipped &s) {
    return s.reason == CopySkip::NotRegularFile;
  }));
}

void ClipboardPasteSourceTests::onCopy_withOnlyFoldersAndLinks_putsNothingOnTheClipboard()
{
  // Arrange
  const QString target = m_f->writeFile("target.txt", "do not send");
  const bool linked = m_f->makeLink("link.txt", target);
  std::vector<PasteSourceFile> files{m_f->entry(m_f->dir.path(), "folder"),
                                     m_f->entry(m_f->dir.filePath("gone.txt"), "gone.txt")};
  if (linked) {
    files.push_back(m_f->entry(m_f->dir.filePath("link.txt"), "link.txt"));
  }

  // Act
  const CopyResult copied = m_f->source.onCopy(files);

  // Assert: nothing is sent, and the table holds nothing that a later copy could bring back
  QVERIFY(copied.reference.empty());
  QCOMPARE(copied.skipped.size(), size_t(linked ? 3 : 2));
  const std::array<uint8_t, kTokenBytes> zero{};
  QCOMPARE(m_f->source.resolveAndOpen(zero, 0, kPeer).status, PasteRequestStatus::Expired);
  QCOMPARE(m_f->registerOne("later.txt", "later").empty(), false);
}

void ClipboardPasteSourceTests::onCopy_withABadName_putsNothingOnTheClipboard()
{
  // Arrange
  const QString path = m_f->writeFile("a.txt");

  // Act
  const CopyResult copied = m_f->source.onCopy({m_f->entry(path, "../a.txt")});

  // Assert
  QVERIFY(copied.reference.empty());
  QCOMPARE(copied.skipped.size(), size_t(1));
  QCOMPARE(copied.skipped[0].reason, CopySkip::BadName);
}

void ClipboardPasteSourceTests::onCopy_whileOff_putsNothingOnTheClipboard()
{
  // Arrange
  setEnabled(false);
  const QString path = m_f->writeFile("a.txt");

  // Act
  const CopyResult copied = m_f->source.onCopy({m_f->entry(path, "a.txt")});

  // Assert
  QVERIFY(copied.reference.empty());
  QVERIFY(copied.skipped.empty());
}

void ClipboardPasteSourceTests::onCopy_onAnUnsupportedPlatform_readsNothingAndRegistersNothing()
{
  // Arrange
  const QString path = m_f->writeFile("a.txt");
  FakeCopiedFileList list;
  list.supported = false;
  list.files = {m_f->entry(path, "a.txt")};

  // Act
  const CopyResult copied = m_f->source.onCopy(list);

  // Assert: the clipboard was not even asked
  QVERIFY(copied.reference.empty());
  QVERIFY(copied.skipped.empty());
  QCOMPARE(list.reads, 0);
}

void ClipboardPasteSourceTests::onCopy_supportedList_registersWhatItReads()
{
  // Arrange
  const QString path = m_f->writeFile("a.txt", "aaaa");
  FakeCopiedFileList list;
  list.files = {m_f->entry(path, "a.txt")};

  // Act
  const CopyResult copied = m_f->source.onCopy(list);

  // Assert
  QCOMPARE(list.reads, 1);
  const FileRef ref = decodeFileRef(copied.reference);
  QCOMPARE(ref.entries.size(), size_t(1));
  QCOMPARE(ref.entries[0].name, std::string("a.txt"));
}

void ClipboardPasteSourceTests::onCopy_twice_makesTheFirstCopyExpiredAtOnce()
{
  // Arrange
  const std::string first = m_f->registerOne("first.txt");
  const std::string second = m_f->registerOne("second.txt");
  QVERIFY(!first.empty() && !second.empty());

  // Act
  const auto oldOne = m_f->source.resolveAndOpen(Fixture::tokenOf(first), 0, kPeer);
  const auto newOne = m_f->source.resolveAndOpen(Fixture::tokenOf(second), 0, kPeer);

  // Assert: the old copy is over whether or not a file can be opened here
  QCOMPARE(oldOne.status, PasteRequestStatus::Expired);
  QVERIFY(!oldOne.opened.isOpen());
  REQUIRE_OPENER
  QCOMPARE(newOne.status, PasteRequestStatus::Available);
}

void ClipboardPasteSourceTests::onCopy_tellsWhatWasLeftOut_withoutThePath()
{
  // Arrange
  const QString a = m_f->writeFile("a.txt", "aaaa");
  const QString b = m_f->writeFile("b.txt", "bb");
  std::vector<std::string> warnings;
  PasteRefTable table;
  PasteSource source(table, [&warnings](const std::string &text) { warnings.push_back(text); });

  // Act
  const CopyResult copied =
      source.onCopy({m_f->entry(a, "a.txt"), m_f->entry(m_f->dir.path(), "folder"), m_f->entry(b, "b.txt")});

  // Assert: the folder and the file past the first are told, by name only
  QVERIFY(!copied.reference.empty());
  QCOMPARE(warnings.size(), size_t(2));
  QVERIFY(warnings[0].find("folder") != std::string::npos);
  QVERIFY(warnings[1].find("b.txt") != std::string::npos);
  for (const std::string &text : warnings) {
    QVERIFY(text.find(m_f->dir.path().toStdString()) == std::string::npos);
  }
}

void ClipboardPasteSourceTests::resolveAndOpen_regularFile_isAvailableAndReadsTheContent()
{
  REQUIRE_OPENER

  // Arrange
  const QString path = m_f->writeFile("a.txt", "content of the copy");
  const std::string reference = m_f->registerOne("a.txt", "content of the copy");

  // Act
  auto answer = m_f->source.resolveAndOpen(Fixture::tokenOf(reference), 0, kPeer);

  // Assert
  QCOMPARE(answer.status, PasteRequestStatus::Available);
  QVERIFY(answer.opened.isOpen());
  QCOMPARE(answer.opened.size(), uint64_t(19));
  QCOMPARE(answer.file.path, path.toStdString());
  const auto bytes = answer.opened.read(1024);
  QVERIFY(bytes.has_value());
  QCOMPARE(*bytes, std::string("content of the copy"));
}

void ClipboardPasteSourceTests::resolveAndOpen_rewrittenOrTruncatedFile_isChanged()
{
  REQUIRE_OPENER

  // Arrange: a file rewritten to another length after the copy
  const QString rewritten = m_f->writeFile("rewritten.txt", "old-and-long");
  const std::string reference = m_f->registerOne("rewritten.txt", "old-and-long");
  QVERIFY(writeBytes(rewritten, "new"));

  // Act / Assert: no handle
  const auto rewrittenAnswer = m_f->source.resolveAndOpen(Fixture::tokenOf(reference), 0, kPeer);
  QCOMPARE(rewrittenAnswer.status, PasteRequestStatus::Changed);
  QVERIFY(!rewrittenAnswer.opened.isOpen());

  // Arrange: a file truncated after another copy
  const QString truncated = m_f->writeFile("truncated.txt", "eight---");
  const std::string second = m_f->registerOne("truncated.txt", "eight---");
  QVERIFY(writeBytes(truncated, "eight"));

  // Act / Assert: no handle either
  const auto truncatedAnswer = m_f->source.resolveAndOpen(Fixture::tokenOf(second), 0, kPeer);
  QCOMPARE(truncatedAnswer.status, PasteRequestStatus::Changed);
  QVERIFY(!truncatedAnswer.opened.isOpen());
}

void ClipboardPasteSourceTests::resolveAndOpen_fileReplacedByASymlink_isChangedAndReadsNoTarget()
{
  REQUIRE_OPENER

  // Arrange: the copied file goes away, and a link to a secret takes its place
  const QString target = m_f->writeFile("target.txt", "secret");
  const QString path = m_f->writeFile("a.txt", "public");
  const std::string reference = m_f->registerOne("a.txt", "public");
  std::error_code error;
  std::filesystem::rename(std::filesystem::u8path(path.toStdString()),
                           std::filesystem::u8path(m_f->dir.filePath("moved.txt").toStdString()), error);
  QVERIFY(!error);
  if (!QFile::link(target, path)) {
    QSKIP("this account cannot make a symbolic link");
  }

  // Act
  auto answer = m_f->source.resolveAndOpen(Fixture::tokenOf(reference), 0, kPeer);

  // Assert: refused, nothing to read, and the target is as it was
  QCOMPARE(answer.status, PasteRequestStatus::Changed);
  QVERIFY(!answer.opened.isOpen());
  QVERIFY(!answer.opened.read(64).has_value());
  QFile direct(target);
  QVERIFY(direct.open(QIODevice::ReadOnly));
  QCOMPARE(direct.readAll(), QByteArray("secret"));
}

void ClipboardPasteSourceTests::resolveAndOpen_secondRequest_isUsed()
{
  REQUIRE_OPENER

  // Arrange
  const std::string reference = m_f->registerOne("a.txt", "abcdef");
  const auto token = Fixture::tokenOf(reference);
  QCOMPARE(m_f->source.resolveAndOpen(token, 0, kPeer).status, PasteRequestStatus::Available);

  // Act: the same token again, from this computer and from another connection
  const auto again = m_f->source.resolveAndOpen(token, 0, kPeer);
  const auto elsewhere = m_f->source.resolveAndOpen(token, 0, Requester::fromConnection(12));

  // Assert: the table knows the token, not who asks, so both hear the same
  QCOMPARE(again.status, PasteRequestStatus::Used);
  QVERIFY(!again.opened.isOpen());
  QCOMPARE(elsewhere.status, PasteRequestStatus::Used);
  QVERIFY(!elsewhere.opened.isOpen());
  QVERIFY(!elsewhere.opened.isOpen());
}

void ClipboardPasteSourceTests::resolveAndOpen_afterInvalidate_isExpired()
{
  REQUIRE_OPENER

  // Arrange
  const std::string reference = m_f->registerOne("a.txt", "abcdef");
  const auto token = Fixture::tokenOf(reference);

  // Act
  m_f->source.invalidate();
  const auto answer = m_f->source.resolveAndOpen(token, 0, kPeer);

  // Assert
  QCOMPARE(answer.status, PasteRequestStatus::Expired);
  QVERIFY(!answer.opened.isOpen());
}

void ClipboardPasteSourceTests::resolveAndOpen_atTheEndOfTheLifetime_isExpired()
{
  REQUIRE_OPENER

  // Arrange: a copy, and the clock just before its lifetime ends
  const std::string reference = m_f->registerOne("a.txt", "abcdef");
  const auto token = Fixture::tokenOf(reference);
  const int64_t copiedAt = m_f->now;

  // Act
  m_f->now = copiedAt + kJustBeforeEnd;
  QCOMPARE(m_f->source.resolveAndOpen(token, 0, kPeer).status, PasteRequestStatus::Available);

  // Assert: the same token at the end is used, not expired: it was spent a moment ago
  m_f->now = copiedAt + kAtEnd;
  QCOMPARE(m_f->source.resolveAndOpen(token, 0, kPeer).status, PasteRequestStatus::Used);
  // a copy that nobody asked about is expired at the end of its lifetime
  const std::string fresh = m_f->registerOne("b.txt", "x");
  const int64_t freshAt = m_f->now;
  m_f->now = freshAt + kAtEnd;
  QCOMPARE(m_f->source.resolveAndOpen(Fixture::tokenOf(fresh), 0, kPeer).status, PasteRequestStatus::Expired);
  // and just before the end of a lifetime it is still good
  const std::string third = m_f->registerOne("c.txt", "x");
  const int64_t thirdAt = m_f->now;
  m_f->now = thirdAt + kJustBeforeEnd;
  QCOMPARE(m_f->source.resolveAndOpen(Fixture::tokenOf(third), 0, kPeer).status, PasteRequestStatus::Available);
}

void ClipboardPasteSourceTests::resolveAndOpen_whileOff_isSourceOffAndSpendsNothing()
{
  REQUIRE_OPENER

  // Arrange
  const std::string reference = m_f->registerOne("a.txt", "abcdef");
  const auto token = Fixture::tokenOf(reference);

  // Act
  setEnabled(false);
  const auto off = m_f->source.resolveAndOpen(token, 0, kPeer);
  setEnabled(true);
  const auto back = m_f->source.resolveAndOpen(token, 0, kPeer);

  // Assert
  QCOMPARE(off.status, PasteRequestStatus::SourceOff);
  QVERIFY(!off.opened.isOpen());
  QCOMPARE(back.status, PasteRequestStatus::Available);
}

void ClipboardPasteSourceTests::resolveAndOpen_outsideTheRange_isOutOfRangeAndSpendsNothing()
{
  REQUIRE_OPENER

  // Arrange
  const std::string reference = m_f->registerOne("a.txt", "abcdef");
  const auto token = Fixture::tokenOf(reference);

  // Act: a reference of the first version names one file, and a wrong index is not a paste
  const auto out = m_f->source.resolveAndOpen(token, 1, kPeer);
  const auto later = m_f->source.resolveAndOpen(token, 0, kPeer);

  // Assert: the table spends nothing on it, so the real index still works
  QCOMPARE(out.status, PasteRequestStatus::OutOfRange);
  QVERIFY(!out.opened.isOpen());
  QCOMPARE(later.status, PasteRequestStatus::Available);
}

void ClipboardPasteSourceTests::resolveAndOpen_withHostileTokens_isRefusedAndSpendsNothing()
{
  REQUIRE_OPENER

  // Arrange
  const std::string reference = m_f->registerOne("a.txt", "abcdef");
  const auto token = Fixture::tokenOf(reference);

  // Act: all zero, all ones, the token with one byte turned, and indexes at the ends
  std::array<uint8_t, kTokenBytes> zero{};
  std::array<uint8_t, kTokenBytes> ones{};
  ones.fill(0xFF);
  auto nearIt = token;
  nearIt[kTokenBytes - 1] ^= 0x01;
  const uint32_t wild[] = {1, 1024, std::numeric_limits<uint32_t>::max()};
  for (const auto &bad : {zero, ones, nearIt}) {
    for (const uint32_t index : wild) {
      const auto answer = m_f->source.resolveAndOpen(bad, index, kPeer);
      QVERIFY(answer.status == PasteRequestStatus::Expired);
      QVERIFY(!answer.opened.isOpen());
    }
  }

  // Assert: the real token was not touched by any of it
  QCOMPARE(m_f->source.resolveAndOpen(token, 0, kPeer).status, PasteRequestStatus::Available);
}

void ClipboardPasteSourceTests::resolveAndOpen_handleSurvivesANewCopy_whileTheOldTokenIsExpired()
{
  REQUIRE_OPENER

  // Arrange: a transfer is reading a file when the user copies something else
  const std::string reference = m_f->registerOne("a.txt", "abcd");
  auto answer = m_f->source.resolveAndOpen(Fixture::tokenOf(reference), 0, kPeer);
  QCOMPARE(answer.status, PasteRequestStatus::Available);
  QCOMPARE(*(answer.opened.read(2)), std::string("ab"));

  // Act
  m_f->source.onCopy({m_f->entry(m_f->writeFile("b.txt", "zz"), "b.txt")});
  const auto oldOne = m_f->source.resolveAndOpen(Fixture::tokenOf(reference), 0, kPeer);

  // Assert: the transfer keeps its handle, and the old reference is gone
  QCOMPARE(*(answer.opened.read(2)), std::string("cd"));
  QCOMPARE(oldOne.status, PasteRequestStatus::Expired);
}

QTEST_GUILESS_MAIN(ClipboardPasteSourceTests)
#include "ClipboardPasteSourceTests.moc"
