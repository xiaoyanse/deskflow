/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/filetransfer/FileNames.h"

#include <QTest>

#include <QStringList>

using deskflow::filetransfer::baseName;
using deskflow::filetransfer::candidate;
using deskflow::filetransfer::MaxCandidateIndex;
using deskflow::filetransfer::MaxNameBytes;
using deskflow::filetransfer::pickAvailableName;
using deskflow::filetransfer::sanitize;
using deskflow::filetransfer::sanitizeAvailableName;

class FileNamesTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:

  // Test are run in order top to bottom
  void baseName_posixPath_keepsLastElement();
  void baseName_windowsPath_keepsLastElement();
  void baseName_noSeparator_keepsName();
  void sanitize_illegalChars_replaced();
  void sanitize_controlChars_replaced();
  void sanitize_formatChars_replaced();
  void sanitize_formatCharBeforeExtension_replaced();
  void sanitize_nfc_keepsContent();
  void sanitize_nfd_becomesNfc();
  void sanitize_trailingDotsAndSpaces_removed();
  void sanitize_reservedNames_prefixed();
  void sanitize_consoleDeviceNames_prefixed();
  void sanitize_deviceNameWithSpaces_prefixed();
  void sanitize_notReserved_notPrefixed();
  void sanitize_leadingDotOrUnderscore_kept();
  void sanitize_truncatedThenTrimmed();
  void sanitize_truncatedToEmpty_becomesUnnamed();
  void sanitize_atByteLimit_kept();
  void sanitize_multibyteCharNotSplit();
  void sanitize_emptyNames_becomeUnnamed();
  void candidate_noExtension();
  void candidate_withExtension();
  void candidate_dotsInsideName();
  void pick_noCollision();
  void pick_oneCollision();
  void pick_allTaken_fails();
  void sanitizeAndPick();
};

void FileNamesTests::baseName_posixPath_keepsLastElement()
{
  const QString result = baseName(QStringLiteral("/home/alice/report.pdf"));
  QCOMPARE(result, QStringLiteral("report.pdf"));
}

void FileNamesTests::baseName_windowsPath_keepsLastElement()
{
  const QString result = baseName(QStringLiteral("C:\\Users\\alice\\report.pdf"));
  QCOMPARE(result, QStringLiteral("report.pdf"));
}

void FileNamesTests::baseName_noSeparator_keepsName()
{
  QCOMPARE(baseName(QStringLiteral("report.pdf")), QStringLiteral("report.pdf"));
  QCOMPARE(baseName(QStringLiteral("a/b\\c.txt")), QStringLiteral("c.txt"));
  QCOMPARE(baseName(QStringLiteral("/a/b/")), QString());
}

void FileNamesTests::sanitize_illegalChars_replaced()
{
  const QStringList illegal = {"/", "\\", ":", "*", "?", "\"", "<", ">", "|"};
  for (const auto &ch : illegal) {
    QCOMPARE(sanitize(QStringLiteral("a") + ch + QStringLiteral("b")), QStringLiteral("a_b"));
  }
  QCOMPARE(sanitize(QStringLiteral("a<b>c:d|e")), QStringLiteral("a_b_c_d_e"));
}

void FileNamesTests::sanitize_controlChars_replaced()
{
  QCOMPARE(sanitize(QStringLiteral("a") + QChar(0x01) + QStringLiteral("b")), QStringLiteral("a_b"));
  QCOMPARE(sanitize(QStringLiteral("a") + QChar(0x1F) + QStringLiteral("b")), QStringLiteral("a_b"));
  QCOMPARE(sanitize(QStringLiteral("a") + QChar(0x7F) + QStringLiteral("b")), QStringLiteral("a_b"));
  QCOMPARE(sanitize(QStringLiteral("a") + QChar(0x9F) + QStringLiteral("b")), QStringLiteral("a_b"));
}

void FileNamesTests::sanitize_formatChars_replaced()
{
  QCOMPARE(sanitize(QStringLiteral("a") + QChar(0x202E) + QStringLiteral("b")), QStringLiteral("a_b"));
  QCOMPARE(sanitize(QStringLiteral("a") + QChar(0x200E) + QStringLiteral("b")), QStringLiteral("a_b"));
  QCOMPARE(sanitize(QStringLiteral("a") + QChar(0x00AD) + QStringLiteral("b")), QStringLiteral("a_b"));
}

void FileNamesTests::sanitize_formatCharBeforeExtension_replaced()
{
  // A right-to-left override would otherwise display "fdp.exe" as "exe.pdf".
  const QString spoofed = QStringLiteral("photo") + QChar(0x202E) + QStringLiteral("fdp.exe");

  QCOMPARE(sanitize(spoofed), QStringLiteral("photo_fdp.exe"));
  QCOMPARE(sanitize(QStringLiteral("report") + QChar(0x202E) + QStringLiteral(".pdf")), QStringLiteral("report_.pdf"));
}

void FileNamesTests::sanitize_nfc_keepsContent()
{
  const QStringList names = {
      QStringLiteral("报告.pdf"), QStringLiteral("résumé.txt"), QStringLiteral("café"), QStringLiteral("naïve.doc"),
      QStringLiteral("photo 😀.png")
  };
  for (const auto &name : names) {
    QCOMPARE(sanitize(name), name);
  }
}

void FileNamesTests::sanitize_nfd_becomesNfc()
{
  const QString nfd = QStringLiteral("e") + QChar(0x0301) + QStringLiteral(".txt");
  QCOMPARE(sanitize(nfd), QStringLiteral("é.txt"));
}

void FileNamesTests::sanitize_trailingDotsAndSpaces_removed()
{
  QCOMPARE(sanitize(QStringLiteral("report.pdf..  ")), QStringLiteral("report.pdf"));
  QCOMPARE(sanitize(QStringLiteral(" a b . ")), QStringLiteral(" a b"));
}

void FileNamesTests::sanitize_reservedNames_prefixed()
{
  const QStringList reserved = {"con", "CON",  "Con.txt", "prn",      "PRN.log", "aux",  "Aux",     "nul",
                                "NUL", "com1", "COM9",    "Com5.sys", "lpt1",    "LPT9", "lpt4.dat"};
  for (const auto &name : reserved) {
    const QString expected = QStringLiteral("_") + name;
    QCOMPARE(sanitize(name), expected);
  }
}

void FileNamesTests::sanitize_consoleDeviceNames_prefixed()
{
  QCOMPARE(sanitize(QStringLiteral("CONIN$")), QStringLiteral("_CONIN$"));
  QCOMPARE(sanitize(QStringLiteral("conout$.txt")), QStringLiteral("_conout$.txt"));
}

void FileNamesTests::sanitize_deviceNameWithSpaces_prefixed()
{
  QCOMPARE(sanitize(QStringLiteral("COM1 .txt")), QStringLiteral("_COM1 .txt"));
  QCOMPARE(sanitize(QStringLiteral("COM1  .txt")), QStringLiteral("_COM1  .txt"));
  QCOMPARE(sanitize(QStringLiteral("COM1.txt")), QStringLiteral("_COM1.txt"));
  QCOMPARE(sanitize(QStringLiteral("com10")), QStringLiteral("com10"));
  QCOMPARE(sanitize(QStringLiteral("con .txt")), QStringLiteral("_con .txt"));
}

void FileNamesTests::sanitize_notReserved_notPrefixed()
{
  const QStringList names = {"console", "com10", "com0", "com", "lpt", "aux1", "nulx"};
  for (const auto &name : names) {
    QCOMPARE(sanitize(name), name);
  }
}

void FileNamesTests::sanitize_leadingDotOrUnderscore_kept()
{
  const QStringList names = {".hidden", "_notes.txt", ".config.json"};
  for (const auto &name : names) {
    QCOMPARE(sanitize(name), name);
  }
}

void FileNamesTests::sanitize_truncatedThenTrimmed()
{
  const QString dotsAndSpaces(QStringLiteral("a").repeated(MaxNameBytes - 1) + QStringLiteral(".b"));
  QCOMPARE(sanitize(dotsAndSpaces), QStringLiteral("a").repeated(MaxNameBytes - 1));

  const QString trailingSpace(QStringLiteral("a").repeated(MaxNameBytes - 1) + QStringLiteral(" b"));
  QCOMPARE(sanitize(trailingSpace), QStringLiteral("a").repeated(MaxNameBytes - 1));

  // The straddling four-byte character is dropped; the name is re-trimmed.
  const QString multibyte(QStringLiteral("a ").repeated(MaxNameBytes / 2) + QChar(0x4E2D));
  QCOMPARE(sanitize(multibyte), QStringLiteral("a ").repeated(MaxNameBytes / 2 - 1) + QStringLiteral("a"));
}

void FileNamesTests::sanitize_truncatedToEmpty_becomesUnnamed()
{
  const QString spaces(MaxNameBytes + 1, QChar(' '));
  QCOMPARE(sanitize(spaces + QStringLiteral("a")), QStringLiteral("unnamed"));
}

void FileNamesTests::sanitize_atByteLimit_kept()
{
  const QString name(MaxNameBytes / 3, QChar(0x4E2D)); // three-byte chars, 180 bytes
  QCOMPARE(name.toUtf8().size(), MaxNameBytes);
  QCOMPARE(sanitize(name), name);
}

void FileNamesTests::sanitize_multibyteCharNotSplit()
{
  const QString prefix(MaxNameBytes - 4, QChar('a'));
  const QString emoji = QString(QChar(0xD83D)) + QChar(0xDE00);
  QCOMPARE(sanitize(prefix + emoji).toUtf8().size(), MaxNameBytes);

  const QString straddle(MaxNameBytes - 3, QChar('a'));
  const QString result = sanitize(straddle + emoji);
  QCOMPARE(result.toUtf8().size(), MaxNameBytes - 3);
  QCOMPARE(result, straddle);
}

void FileNamesTests::sanitize_emptyNames_becomeUnnamed()
{
  QCOMPARE(sanitize(QString()), QStringLiteral("unnamed"));
  QCOMPARE(sanitize(QStringLiteral("///")), QStringLiteral("unnamed"));
  QCOMPARE(sanitize(QStringLiteral("...")), QStringLiteral("unnamed"));
  QCOMPARE(sanitize(QStringLiteral("***")), QStringLiteral("unnamed"));
}

void FileNamesTests::candidate_noExtension()
{
  QCOMPARE(candidate(QStringLiteral("report"), 0), QStringLiteral("report"));
  QCOMPARE(candidate(QStringLiteral("report"), 1), QStringLiteral("report (1)"));
  QCOMPARE(candidate(QStringLiteral("报告"), 12), QStringLiteral("报告 (12)"));
}

void FileNamesTests::candidate_withExtension()
{
  QCOMPARE(candidate(QStringLiteral("report.pdf"), 0), QStringLiteral("report.pdf"));
  QCOMPARE(candidate(QStringLiteral("report.pdf"), 1), QStringLiteral("report (1).pdf"));
}

void FileNamesTests::candidate_dotsInsideName()
{
  QCOMPARE(candidate(QStringLiteral("a.b.c"), 2), QStringLiteral("a.b (2).c"));
  QCOMPARE(candidate(QStringLiteral(".hidden"), 3), QStringLiteral(".hidden (3)"));
}

void FileNamesTests::pick_noCollision()
{
  QStringList checked;
  const auto exists = [&checked](const QString &name) {
    checked.append(name);
    return false;
  };

  const auto result = pickAvailableName(QStringLiteral("a.txt"), exists);

  QVERIFY(result.has_value());
  QCOMPARE(*result, QStringLiteral("a.txt"));
  QCOMPARE(checked, (QStringList{QStringLiteral("a.txt")}));
}

void FileNamesTests::pick_oneCollision()
{
  QStringList checked;
  const auto exists = [&checked](const QString &name) {
    checked.append(name);
    return name == QStringLiteral("a.txt");
  };

  const auto result = pickAvailableName(QStringLiteral("a.txt"), exists);

  QVERIFY(result.has_value());
  QCOMPARE(*result, QStringLiteral("a (1).txt"));
  QCOMPARE(checked, (QStringList{QStringLiteral("a.txt"), QStringLiteral("a (1).txt")}));
}

void FileNamesTests::pick_allTaken_fails()
{
  int calls = 0;
  QString last;
  const auto exists = [&calls, &last](const QString &name) {
    ++calls;
    last = name;
    return true;
  };

  const auto result = pickAvailableName(QStringLiteral("a"), exists);

  QVERIFY(!result.has_value());
  QCOMPARE(calls, MaxCandidateIndex + 1);
  QCOMPARE(last, QStringLiteral("a (9999)"));
}

void FileNamesTests::sanitizeAndPick()
{
  QStringList checked;
  const auto exists = [&checked](const QString &name) {
    checked.append(name);
    return true;
  };

  // The caller takes the base name first; sanitizing never strips a path.
  const QString rawName = baseName(QStringLiteral("C:\\dir\\a:b.txt"));

  QVERIFY(!sanitizeAvailableName(rawName, exists).has_value());
  QCOMPARE(checked.first(), QStringLiteral("a_b.txt"));

  const auto free = sanitizeAvailableName(QStringLiteral("a:b.txt"), [](const QString &) { return false; });
  QVERIFY(free.has_value());
  QCOMPARE(*free, QStringLiteral("a_b.txt"));
}

QTEST_MAIN(FileNamesTests)
#include "FileNamesTests.moc"
