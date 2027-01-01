/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "deskflow/clipboardpaste/PasteFileRef.h"
#include "deskflow/clipboardpaste/PasteFeature.h"
#include "deskflow/clipboardpaste/PasteRefTable.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>

#include <array>
#include <filesystem>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

using namespace deskflow::clipboardpaste;

namespace {

const Requester kPeer = Requester::fromConnection(7);
constexpr int64_t kJustBeforeEnd = RefLifetimeMs - 1;
constexpr int64_t kAtEnd = RefLifetimeMs;

//! QFile reports by its result, which is checked where no value is returned
bool writeBytes(const QString &path, const QByteArray &bytes, QIODevice::OpenMode mode = QIODevice::WriteOnly)
{
  QFile file(path);
  return file.open(mode) && file.write(bytes) == bytes.size();
}

//! Moves the modification time of \p path \p aheadSeconds into the future
bool dateAhead(const QString &path, int aheadSeconds)
{
  QFile file(path);
  // Windows sets the time of a file it holds open, not of a name
  return file.open(QIODevice::ReadWrite) &&
         file.setFileTime(QDateTime::currentDateTime().addSecs(aheadSeconds), QFileDevice::FileModificationTime);
}

//! A private folder with the table reading its own clock
class Fixture
{
public:
  //! Makes \p name in the folder of the test and gives its path; a file that
  //! could not be made shows later as one left out
  QString writeFile(const QString &name, const QByteArray &bytes = "x", int aheadSeconds = 0)
  {
    const QString path = dir.filePath(name);
    writeBytes(path, bytes);
    if (aheadSeconds) {
      dateAhead(path, aheadSeconds);
    }
    return path;
  }

  std::string registerOne(const QString &name)
  {
    const auto held = table.registerCopy({{writeFile(name, "abc").toStdString(), name.toStdString()}});
    return held.ref ? tokenToText(held.ref->token) : std::string();
  }

  RefResolution resolve(const std::string &token, uint32_t index = 0)
  {
    return table.resolve(token, index, kPeer);
  }

  QTemporaryDir dir;
  int64_t now = 50000;
  PasteRefTable table{[this]() { return now; }};
};

} // namespace

class ClipboardPasteRefTableTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void init();

  // the reference that is sent
  void register_namesSizesAndBareNames_neverAPath();
  void register_leavesOutWhatIsNotARegularFileWithABareName();
  void register_aboveTheEntryLimit_leavesTheRestOut();
  void register_whileOff_holdsNothing();
  void register_whenNothingIsKept_holdsNothing();
  void register_makesATokenThatIsRandomAndUrlSafe();

  // what a request gets
  void resolve_givesTheLocalPathAndWhatWasCopied();
  void resolve_spendsTheToken_whateverFollows();
  void resolve_withAnotherToken_saysExpiredAndNothingElse();
  void resolve_expiresTenMinutesAfterTheCopy_andChecksEachTime();
  void resolve_afterInvalidate_saysExpired();
  void register_aNewCopy_makesTheOldOneExpired();
  void resolve_whileOff_saysSourceOffAndSpendsNothing();
  void resolve_outsideTheRange_isRefusedAndSpendsNothing();
  void resolve_whenTheFileIsGoneOrChanged_saysChanged();
  void resolve_withHostileInput_isRefusedWithoutThrowing();
  void verify_refusesAPathThatIsNowASymlink();

private:
  Fixture m_f;
};

void ClipboardPasteRefTableTests::init()
{
  QVERIFY(m_f.dir.isValid());
  setEnabled(true);
}

void ClipboardPasteRefTableTests::register_namesSizesAndBareNames_neverAPath()
{
  // the folder of the test is a real absolute path, with a drive on Windows
  const std::string path = m_f.writeFile("报告 final.pdf", "12345").toStdString();

  // Act
  const auto held = m_f.table.registerCopy({{path, "报告 final.pdf"}});

  // Assert
  QVERIFY(held.ref.has_value());
  QVERIFY(held.skipped.empty());
  QCOMPARE(held.ref->entries.size(), size_t(1));
  QCOMPARE(held.ref->entries[0].name, std::string("报告 final.pdf"));
  QCOMPARE(held.ref->entries[0].size, uint64_t(5));
  QVERIFY(isBareFileName(held.ref->entries[0].name));
  QVERIFY(!hasPathPart(held.ref->entries[0].name));
  QVERIFY(!hasPathPart(tokenToText(held.ref->token)));
  // the encoder agrees, and what comes back out is the same reference
  const std::string wire = encodeFileRef(*held.ref);
  QVERIFY(!wire.empty());
  QVERIFY(decodeFileRef(wire) == *held.ref);
  QVERIFY(wire.find(path) == std::string::npos);
}

void ClipboardPasteRefTableTests::register_leavesOutWhatIsNotARegularFileWithABareName()
{
  // Arrange
  const std::string kept = m_f.writeFile("kept.txt").toStdString();

  // Act
  const auto held = m_f.table.registerCopy({
      {kept, "kept.txt"},
      {kept, "../kept.txt"},
      {kept, "C:\\kept.txt"},
      {kept, "sub/kept.txt"},
      {kept, "."},
      {(m_f.dir.filePath("missing.txt")).toStdString(), "missing.txt"},
      {m_f.dir.path().toStdString(), "folder"},
  });

  // Assert
  QVERIFY(held.ref.has_value());
  QCOMPARE(held.ref->entries.size(), size_t(1));
  QCOMPARE(held.ref->entries[0].name, std::string("kept.txt"));
  QCOMPARE(held.skipped.size(), size_t(6));
  QCOMPARE(held.skipped[0].reason, RefSkipReason::BadName);
  QCOMPARE(held.skipped[4].reason, RefSkipReason::NotRegularFile);
  QCOMPARE(held.skipped[5].reason, RefSkipReason::NotRegularFile);
  QCOMPARE(held.skipped[5].path, m_f.dir.path().toStdString());
}

void ClipboardPasteRefTableTests::register_aboveTheEntryLimit_leavesTheRestOut()
{
  // Arrange
  // a real file each, so that only the limit can be the reason to leave one out
  const auto write = [this](uint32_t i) { return m_f.writeFile(QString("f%1.txt").arg(i), "x").toStdString(); };
  std::vector<PasteSourceFile> files;
  files.push_back({write(1000000), "first.txt"});
  for (uint32_t i = 0; i < MaxFileRefCount - 1; ++i) {
    files.push_back({write(i), "f" + std::to_string(i)});
  }
  for (uint32_t i = 0; i < 5; ++i) {
    files.push_back({"not-there-" + std::to_string(i), "extra" + std::to_string(i)});
  }

  // Act
  const auto held = m_f.table.registerCopy(files);

  // Assert
  QVERIFY(held.ref.has_value());
  QCOMPARE(held.ref->entries.size(), size_t(MaxFileRefCount));
  QCOMPARE(held.skipped.size(), size_t(5));
  QVERIFY(std::all_of(held.skipped.begin(), held.skipped.end(), [](const SkippedSourceFile &s) {
    return s.reason == RefSkipReason::TooMany;
  }));
}

void ClipboardPasteRefTableTests::register_whileOff_holdsNothing()
{
  // Arrange
  setEnabled(false);

  // Act
  const auto held = m_f.table.registerCopy({{m_f.writeFile("a.txt").toStdString(), "a.txt"}});

  // Assert
  QVERIFY(!held.ref.has_value());
}

void ClipboardPasteRefTableTests::register_whenNothingIsKept_holdsNothing()
{
  // Act
  const auto held = m_f.table.registerCopy({{(m_f.dir.filePath("gone.txt")).toStdString(), "gone.txt"}});
  const auto nothing = m_f.table.registerCopy({});

  // Assert
  QVERIFY(!held.ref.has_value());
  QCOMPARE(held.skipped.size(), size_t(1));
  QVERIFY(!nothing.ref.has_value());
}

void ClipboardPasteRefTableTests::register_makesATokenThatIsRandomAndUrlSafe()
{
  // Act
  const std::string first = m_f.registerOne("a.txt");
  const std::string second = m_f.registerOne("b.txt");

  // Assert: 16 bytes as 22 characters of the URL safe alphabet
  QCOMPARE(first.size(), size_t(22));
  QVERIFY(first != second);
  QVERIFY(first.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_") ==
          std::string::npos);
  QVERIFY(m_f.resolve(first, 0).status == RefResolve::Expired);
  QCOMPARE(m_f.resolve(second, 0).status, RefResolve::Available);
}

void ClipboardPasteRefTableTests::resolve_givesTheLocalPathAndWhatWasCopied()
{
  // Arrange
  const QString path = m_f.writeFile("a.txt", "abcd", 3600);
  const auto held = m_f.table.registerCopy({{path.toStdString(), "a.txt"}});
  QVERIFY(held.ref.has_value());

  // Act
  const auto answer = m_f.resolve(tokenToText(held.ref->token));

  // Assert
  QCOMPARE(answer.status, RefResolve::Available);
  QCOMPARE(answer.file.path, path.toStdString());
  QCOMPARE(answer.file.size, uint64_t(4));
  QCOMPARE(answer.file.modifiedMs, QFileInfo(path).lastModified().toMSecsSinceEpoch());
  QCOMPARE(m_f.table.verify(answer.file), RefCheck::Unchanged);
}

void ClipboardPasteRefTableTests::resolve_spendsTheToken_whateverFollows()
{
  // Arrange: two files, so the second request is for a file never asked for
  const auto held = m_f.table.registerCopy(
      {{m_f.writeFile("a.txt").toStdString(), "a.txt"}, {m_f.writeFile("b.txt").toStdString(), "b.txt"}}
  );
  const std::string token = tokenToText(held.ref->token);

  // Act
  const auto first = m_f.resolve(token, 0);
  const auto again = m_f.resolve(token, 0);
  const auto otherFile = m_f.resolve(token, 1);
  const auto otherPeer = m_f.table.resolve(token, 0, Requester::fromConnection(8));

  // Assert
  QCOMPARE(first.status, RefResolve::Available);
  QCOMPARE(again.status, RefResolve::Used);
  QCOMPARE(otherFile.status, RefResolve::Used);
  QCOMPARE(otherPeer.status, RefResolve::Used);
}

void ClipboardPasteRefTableTests::resolve_withAnotherToken_saysExpiredAndNothingElse()
{
  // Arrange
  const std::string token = m_f.registerOne("a.txt");
  std::array<uint8_t, kTokenBytes> bytes{};
  bytes.fill(0xAB);
  const std::string stranger = tokenToText(bytes);

  // Act / Assert: a token that was never issued and a wrong one after the use
  // read the same, so neither can be told from the other
  QCOMPARE(m_f.resolve(stranger, 0).status, RefResolve::Expired);
  QCOMPARE(m_f.resolve(token, 0).status, RefResolve::Available);
  QCOMPARE(m_f.resolve(stranger, 0).status, RefResolve::Expired);
  // a spent token asked for a file outside the range still says used
  QCOMPARE(m_f.resolve(token, 9).status, RefResolve::Used);
}

void ClipboardPasteRefTableTests::resolve_expiresTenMinutesAfterTheCopy_andChecksEachTime()
{
  // the copy was made at the start; the request arrives just before the end
  const std::string token = m_f.registerOne("a.txt");
  m_f.now += kJustBeforeEnd;
  QCOMPARE(m_f.resolve(token).status, RefResolve::Available);

  // another copy: the request arrives when the lifetime is over
  const std::string late = m_f.registerOne("b.txt");
  m_f.now += kAtEnd;
  QCOMPARE(m_f.resolve(late).status, RefResolve::Expired);
  QCOMPARE(m_f.resolve(late, 999).status, RefResolve::Expired);

  // a copy made after that is not affected by the old one's age
  const std::string fresh = m_f.registerOne("c.txt");
  m_f.now += 1;
  QCOMPARE(m_f.resolve(fresh).status, RefResolve::Available);
}

void ClipboardPasteRefTableTests::resolve_afterInvalidate_saysExpired()
{
  // the resume from sleep is a call to invalidate()
  const auto held = m_f.table.registerCopy(
      {{m_f.writeFile("a.txt").toStdString(), "a.txt"}, {m_f.writeFile("b.txt").toStdString(), "b.txt"}}
  );
  m_f.table.invalidate();

  QCOMPARE(m_f.resolve(tokenToText(held.ref->token), 0).status, RefResolve::Expired);
  QCOMPARE(m_f.resolve(tokenToText(held.ref->token), 1).status, RefResolve::Expired);
  m_f.now -= kAtEnd; // a clock that went back does not bring it back
  QCOMPARE(m_f.resolve(tokenToText(held.ref->token), 0).status, RefResolve::Expired);
}

void ClipboardPasteRefTableTests::register_aNewCopy_makesTheOldOneExpired()
{
  // Act
  const std::string old = m_f.registerOne("a.txt");
  const std::string latest = m_f.registerOne("b.txt");

  // Assert: only the last copy can be pasted
  QCOMPARE(m_f.resolve(old).status, RefResolve::Expired);
  QCOMPARE(m_f.resolve(latest).status, RefResolve::Available);
}

void ClipboardPasteRefTableTests::resolve_whileOff_saysSourceOffAndSpendsNothing()
{
  // Arrange
  const std::string token = m_f.registerOne("a.txt");
  setEnabled(false);

  // Act / Assert: first of all, whatever else is wrong with the request
  QCOMPARE(m_f.resolve(token).status, RefResolve::SourceOff);
  QCOMPARE(m_f.resolve(token, 99).status, RefResolve::SourceOff);
  QCOMPARE(m_f.resolve("").status, RefResolve::SourceOff);

  // the switch back on finds the token unspent
  setEnabled(true);
  QCOMPARE(m_f.resolve(token).status, RefResolve::Available);
}

void ClipboardPasteRefTableTests::resolve_outsideTheRange_isRefusedAndSpendsNothing()
{
  // Arrange
  const std::string token = m_f.registerOne("a.txt");

  // Act / Assert
  QCOMPARE(m_f.resolve(token, 1).status, RefResolve::OutOfRange);
  QCOMPARE(m_f.resolve(token, 0xFFFFFFFFu).status, RefResolve::OutOfRange);
  QCOMPARE(m_f.resolve(token, 0x80000000u).status, RefResolve::OutOfRange);
  QCOMPARE(m_f.resolve(token).status, RefResolve::Available);
}

void ClipboardPasteRefTableTests::resolve_whenTheFileIsGoneOrChanged_saysChanged()
{
  // Arrange: one table per file, since a request spends the token
  const QString removed = m_f.writeFile("removed.txt", "abc");
  const QString grown = m_f.writeFile("grown.txt", "abc");
  const QString rewritten = m_f.writeFile("rewritten.txt", "abc");
  const QString kept = m_f.writeFile("kept.txt", "abc");
  struct Case
  {
    QString path;
    RefResolve want;
  };
  const Case cases[] = {{removed, RefResolve::Changed}, {grown, RefResolve::Changed},
                        {rewritten, RefResolve::Changed}, {kept, RefResolve::Available}};
  // a table of its own for each file: a registration ends the one before it
  std::vector<std::unique_ptr<PasteRefTable>> tables;
  std::vector<std::string> tokens;
  for (const Case &item : cases) {
    tables.push_back(std::make_unique<PasteRefTable>([this]() { return m_f.now; }));
    const auto held = tables.back()->registerCopy({{item.path.toStdString(), "x.txt"}});
    QVERIFY(held.ref.has_value());
    tokens.push_back(tokenToText(held.ref->token));
  }
  QVERIFY(QFile::remove(removed));
  QVERIFY(writeBytes(grown, "defg", QIODevice::Append));
  QVERIFY(writeBytes(rewritten, "abd"));
  QVERIFY(dateAhead(rewritten, 7200));

  // Act / Assert
  for (size_t i = 0; i < std::size(cases); ++i) {
    QCOMPARE(tables[i]->resolve(tokens[i], 0, kPeer).status, cases[i].want);
  }
  // what was handed out is refused by verify() once the file moves on
  const auto answer = m_f.resolve(m_f.registerOne("later.txt"));
  QCOMPARE(answer.status, RefResolve::Available);
  QVERIFY(writeBytes(QString::fromStdString(answer.file.path), "zzzzzzz"));
  QCOMPARE(m_f.table.verify(answer.file), RefCheck::Changed);
}

void ClipboardPasteRefTableTests::resolve_withHostileInput_isRefusedWithoutThrowing()
{
  // Arrange
  const std::string token = m_f.registerOne("a.txt");
  const std::string lengthy(100000, 'A');
  const std::vector<std::string> bad = {"",           "A",           "!@#", "AAAAAAAAAAAAAAAAAAAAAAx",
                                       "++++++++++", "AAAAAAAAAAAAAAAAAAAAAA==", "\0AAAAAAAAAAAAAAAAAAAAAA"};

  // Act / Assert
  for (const std::string &text : bad) {
    QCOMPARE(m_f.resolve(text, 0xFFFFFFFFu).status, RefResolve::Expired);
  }
  QCOMPARE(m_f.resolve(lengthy, 0xFFFFFFFFu).status, RefResolve::Expired);
  const ResolvedRefFile nothing;
  QCOMPARE(m_f.table.verify(nothing), RefCheck::Changed);
  // none of it reached the copy
  QCOMPARE(m_f.resolve(token).status, RefResolve::Available);
}

void ClipboardPasteRefTableTests::verify_refusesAPathThatIsNowASymlink()
{
  // Arrange: the copied file is moved away and a link put in its place
  const QString path = m_f.writeFile("link.txt", "secret");
  const auto held = m_f.table.registerCopy({{path.toStdString(), "link.txt"}});
  QVERIFY(held.ref.has_value());
  const auto answer = m_f.resolve(tokenToText(held.ref->token));
  QCOMPARE(answer.status, RefResolve::Available);
  const std::filesystem::path file(path.toStdWString());
  const std::filesystem::path moved(file.string() + ".moved");
  std::error_code error;
  std::filesystem::rename(file, moved, error);
  QVERIFY(!error);
  std::filesystem::create_symlink(moved, file, error);
  if (error) {
    std::filesystem::rename(moved, file, error);
    QSKIP("this account cannot make a symbolic link");
  }

  // Act / Assert: the same bytes are behind the link, and still it is refused
  QVERIFY(std::filesystem::is_symlink(file));
  QCOMPARE(qint64(std::filesystem::file_size(moved)), qint64(6));
  QCOMPARE(m_f.table.verify(answer.file), RefCheck::Changed);
}

QTEST_GUILESS_MAIN(ClipboardPasteRefTableTests)
#include "ClipboardPasteRefTableTests.moc"
