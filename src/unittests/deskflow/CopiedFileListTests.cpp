/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "deskflow/clipboardpaste/CopiedFileList.h"
#include "deskflow/clipboardpaste/PasteFetchSupport.h"

#include <QTest>

#include <string>
#include <vector>

using namespace deskflow::clipboardpaste;

class CopiedFileListTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  //! A percent escape is decoded, and the name is the last part of the path
  void decodesPercentEscapes()
  {
    const auto files = parseUriList("file:///home/me/%E6%8A%A5%E5%91%8A%20final%20v2.pdf\r\n");

    QCOMPARE(files.size(), std::size_t{1});
    QCOMPARE(files.front().path, std::string("/home/me/报告 final v2.pdf"));
    QCOMPARE(files.front().name, std::string("报告 final v2.pdf"));
  }

  //! Every line is one file, in order, and the line endings differ
  void keepsOrderAcrossLineEndings()
  {
    const auto files = parseUriList("file:///a/one.txt\r\nfile:///a/two.txt\nfile:///a/three.txt");

    QCOMPARE(files.size(), std::size_t{3});
    QCOMPARE(files.at(0).name, std::string("one.txt"));
    QCOMPARE(files.at(1).name, std::string("two.txt"));
    QCOMPARE(files.at(2).name, std::string("three.txt"));
  }

  void ignoresCommentsBlankLinesAndOtherSchemes()
  {
    const auto files = parseUriList(
        "# comment\r\n \t\r\nfile:///a/kept.txt\nhttp://host/page\nFILE:///a/upper.txt\n"
        "file://other-host/a/remote.txt\n"
    );

    QCOMPARE(files.size(), std::size_t{2});
    QCOMPARE(files.at(0).path, std::string("/a/kept.txt"));
    QCOMPARE(files.at(1).path, std::string("/a/upper.txt"));
  }

  void refusesWhatIsNotAFixedPath()
  {
    // a relative path, a broken escape, a percent sign on its own
    QVERIFY(parseUriList("file:a/relative.txt\nfile:///a/broken%zz.txt\nfile:///a/lone%.txt").empty());
  }

  void gnomeCopyIsAccepted()
  {
    const auto files = parseGnomeCopiedFiles("copy\nfile:///a/one.txt\nfile:///a/%E4%B8%AD%20%E6%96%87.txt\n");

    QCOMPARE(files.size(), std::size_t{2});
    QCOMPARE(files.at(0).path, std::string("/a/one.txt"));
    QCOMPARE(files.at(1).name, std::string("中 文.txt"));
  }

  void gnomeCutIsRejected()
  {
    const std::string cut("cut\nfile:///a/one.txt\n");

    QVERIFY(parseGnomeCopiedFiles(cut).empty());
    // an action that is neither copy nor cut is not a copy either
    QVERIFY(parseGnomeCopiedFiles("link\nfile:///a/one.txt\n").empty());
    // and no action at all
    QVERIFY(parseGnomeCopiedFiles("file:///a/one.txt\n").empty());
  }

  void skipsFolders()
  {
    const auto files = parseUriList("file:///a/folder/\nfile:///a/folder%2F\nfile:///a/file.txt\nfile:///");

    QCOMPARE(files.size(), std::size_t{1});
    QCOMPARE(files.front().name, std::string("file.txt"));
    QVERIFY(parseGnomeCopiedFiles("copy\nfile:///a/folder/\n").empty());
  }

  void dropsInvalidUtf8AndNul()
  {
    // a literal carries the NUL byte only with its length
    using namespace std::string_literals; // keeps the NUL byte of the literal
    const std::string text =
        "file:///a/bad\xFF.txt\n"          // not UTF-8
        "file:///a/bad%E4%B8.txt\n"        // cut short in the escape
        "file:///a/with%00nul.txt\n"       // a NUL byte in the escape
        "file:///a/dot\0.txt\n"            // a NUL byte on its own
        "file:///a/good\xE2\x82\xAC.txt\n"s; // the euro sign

    const auto files = parseUriList(text);

    QCOMPARE(files.size(), std::size_t{1});
    QCOMPARE(files.front().name, std::string("good€.txt"));
  }

  //! Whatever was copied, the name never carries a path into the peer
  void namesAreBare()
  {
    const std::string text =
        "file:///a/back%5Cslash.txt\n"  // a back slash in the escape
        "file:///a/%43%3Adrive.txt\n"    // a drive prefix in the escape
        "file:///a/./..\n"              // the parent folder
        "file:///a/./.\n"               // this folder
        "file:///a/./\n"                // nothing after the last separator
        "file:///a/tab%09name.txt\n"    // a control character
        "file:///a/ok.txt\n";

    const auto files = parseUriList(text);

    QCOMPARE(files.size(), std::size_t{1});
    QCOMPARE(files.front().path, std::string("/a/ok.txt"));
    QCOMPARE(files.front().name, std::string("ok.txt"));
    // a raw back slash is refused the same way
    QVERIFY(parseUriList("file:///a/back\\slash.txt\n").empty());
  }

  void emptyTextIsNoFile()
  {
    QVERIFY(parseUriList("").empty());
    QVERIFY(parseUriList("\n\r\n # \n").empty());
    QVERIFY(parseGnomeCopiedFiles("").empty());
    QVERIFY(parseGnomeCopiedFiles("copy\n").empty());
    QVERIFY(parseGnomeCopiedFiles("copy").empty());
  }

  void factoryGivesThePlatformReader()
  {
    const auto reader = makeCopiedFileList();

    QVERIFY(reader != nullptr);
    // the setting is shown only where this reader answers supported
    QCOMPARE(pasteFetchSupported(), reader->isSupported());
#if WINAPI_XWINDOWS
    QVERIFY(reader->isSupported());
#else
    QVERIFY(!reader->isSupported());
    QVERIFY(reader->read().empty());
#endif
  }
};

QTEST_GUILESS_MAIN(CopiedFileListTests)
#include "CopiedFileListTests.moc"
