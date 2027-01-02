/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "../shared/ClipboardPasteWire.h"

#include "arch/Arch.h"
#include "base/Log.h"

#include "../common/EnvGuard.h"

#include "arch/Arch.h"
#include "base/Log.h"

#include "common/Settings.h"
#include "deskflow/clipboardpaste/PasteFeature.h"
#include "deskflow/filetransfer/FileSettings.h"
#include "deskflow/clipboardpaste/PasteProtocol.h"

#include <QFile>
#include <QTest>

#include <array>
#include <string>

using namespace deskflow::clipboardpaste;

class ClipboardPasteFeatureTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void init();
  void initTestCase();
  void cleanupTestCase();

// switch, gates on a clipboard, G6, and the bytes of what existed before
  // switch and negotiation
  void switch_offByDefault_andAdvertisesThePreviousVersion();
  void negotiation_isTheSmallerOfRemoteAndAdvertised();
  void gate_readsTheSwitchEachTime();

  // the startup seed reads the paste switch from the settings
  void seed_readsThePasteSwitchFromTheSettings();

  // gates on a clipboard
  void strip_keepsTheOtherFormatsAndTheirBytes();
  void primaryCopy_dropsTheReferenceWhileOffAndKeepsItWhileOn();

  // G6
  void disableAndClear_forgetsReferencesAndPendingMarks();

  // unchanged bytes of what existed before
  void legacy_marshallBytes_areUnchanged();
  void legacy_chunkBytes_areUnchanged();
  void legacy_helloBytes_areUnchanged();

private:
  // One of each per test program: the protocol tools log through the arch layer.
  Arch m_arch;
  Log m_log;
  IsolationEnvGuard *m_isolationEnv = nullptr;

  static const QString &settingsFile()
  {
    static const QString file = QStringLiteral("tmp/ClipboardPasteFeatureTests.conf");
    return file;
  }
};

void ClipboardPasteFeatureTests::init()
{
  m_arch.init();
  setEnabled(false);
}

void ClipboardPasteFeatureTests::initTestCase()
{
  QFile::remove(settingsFile());
  preloadPrivateSettings(settingsFile(), settingsFile() + QStringLiteral(".state"));
  m_isolationEnv = new IsolationEnvGuard;
  Settings::setSettingsFile(settingsFile());
}

void ClipboardPasteFeatureTests::cleanupTestCase()
{
  QFile::remove(settingsFile());
  delete m_isolationEnv;
  m_isolationEnv = nullptr;
}

void ClipboardPasteFeatureTests::seed_readsThePasteSwitchFromTheSettings()
{
  // a settings file without the switch seeds off, without an error
  deskflow::filetransfer::applySettingsSeed();
  QVERIFY(!isEnabled());

  Settings::setValue(Settings::FileTransfer::PasteEnabled, true);
  deskflow::filetransfer::applySettingsSeed();
  QVERIFY(isEnabled());

  Settings::setValue(Settings::FileTransfer::PasteEnabled, false);
  deskflow::filetransfer::applySettingsSeed();
  QVERIFY(!isEnabled());
}

void ClipboardPasteFeatureTests::switch_offByDefault_andAdvertisesThePreviousVersion()
{
  QVERIFY(!isEnabled());
  QCOMPARE(advertisedMinor(), static_cast<int16_t>(11));
  setEnabled(true);
  QCOMPARE(advertisedMinor(), kMinorVersion);
}

void ClipboardPasteFeatureTests::negotiation_isTheSmallerOfRemoteAndAdvertised()
{
  setEnabled(true);
  QCOMPARE(agreedMinor(12), static_cast<int16_t>(12));
  QCOMPARE(agreedMinor(11), static_cast<int16_t>(11));
  QCOMPARE(agreedMinor(10), static_cast<int16_t>(10));
  setEnabled(false);
  // a peer on 1.12 meets a switched-off computer on 1.11
  QCOMPARE(agreedMinor(12), static_cast<int16_t>(11));
  QCOMPARE(agreedMinor(11), static_cast<int16_t>(11));
}

void ClipboardPasteFeatureTests::gate_readsTheSwitchEachTime()
{
  setEnabled(true);
  QVERIFY(wireCarriesPaste(12));
  QVERIFY(!wireCarriesPaste(11));
  QVERIFY(wireCarriesPaste(13));
  QVERIFY(!wireCarriesPaste(-1));
  // switched off in the middle of a connection that negotiated 1.12: closed
  setEnabled(false);
  QVERIFY(!wireCarriesPaste(12));
  setEnabled(true);
  QVERIFY(wireCarriesPaste(12));
}

void ClipboardPasteFeatureTests::strip_keepsTheOtherFormatsAndTheirBytes()
{
  const std::string bitmap("\x00\x01\x02\xfd", 4);
  const auto check = [&](const std::string &text, const std::string &html, const std::string &image) {
    Clipboard original;
    original.open(7);
    original.empty();
    if (!text.empty()) original.add(IClipboard::Format::Text, text);
    if (!html.empty()) original.add(IClipboard::Format::HTML, html);
    if (!image.empty()) original.add(IClipboard::Format::Bitmap, image);
    original.add(IClipboard::Format::FileRef, "ref");
    original.close();

    Clipboard stripped;
    stripped.unmarshall(original.marshall(), 7);
    stripFileRef(stripped);
    stripped.open(0);
    QVERIFY(!stripped.has(IClipboard::Format::FileRef));
    QCOMPARE(stripped.has(IClipboard::Format::Text), !text.empty());
    QCOMPARE(stripped.get(IClipboard::Format::Text), text);
    QCOMPARE(stripped.has(IClipboard::Format::HTML), !html.empty());
    QCOMPARE(stripped.get(IClipboard::Format::HTML), html);
    QCOMPARE(stripped.get(IClipboard::Format::Bitmap), image);
  };
  check("hello", "<b>hi</b>", bitmap);
  check("hello", "", "");
  check("", "<i>x</i>", "");
}

void ClipboardPasteFeatureTests::primaryCopy_dropsTheReferenceWhileOffAndKeepsItWhileOn()
{
  auto source = deskflow::test::paste::makeClipboard("hello", "ref");
  Clipboard spare;
  setEnabled(false);
  const IClipboard *out = forPrimaryClipboard(source.get(), spare);
  QVERIFY(out == &spare);
  spare.open(0);
  QVERIFY(spare.has(IClipboard::Format::Text));
  QVERIFY(!spare.has(IClipboard::Format::FileRef));
  spare.close();
  // on: the very clipboard is passed on, reference included
  setEnabled(true);
  QVERIFY(forPrimaryClipboard(source.get(), spare) == source.get());
}

void ClipboardPasteFeatureTests::disableAndClear_forgetsReferencesAndPendingMarks()
{
  setEnabled(true);
  PasteCache cache;
  cache.contentCached(kClipboardClipboard, true);
  cache.setPending("new-client", kClipboardClipboard, true);
  QVERIFY(cache.hasReference(kClipboardClipboard));
  QVERIFY(cache.isPending("new-client", kClipboardClipboard));

  disableAndClear(cache);
  QVERIFY(!isEnabled());
  QVERIFY(!cache.hasReference(kClipboardClipboard));
  QVERIFY(!cache.isPending("new-client", kClipboardClipboard));
  // and the gate that the secondaries are sent through is closed as well
  QVERIFY(!wireCarriesPaste(12));
}

void ClipboardPasteFeatureTests::legacy_marshallBytes_areUnchanged()
{
  QCOMPARE(deskflow::test::paste::marshalled("hello", ""),
           std::string("\x00\x00\x00\x01\x00\x00\x00\x00\x00\x00\x00\x05hello", 17));
  Clipboard html;
  html.open(7);
  html.empty();
  html.add(IClipboard::Format::Text, "hi");
  html.add(IClipboard::Format::HTML, "<b>x</b>");
  html.close();
  QCOMPARE(html.marshall(),
           std::string("\x00\x00\x00\x02\x00\x00\x00\x00\x00\x00\x00\x02hi\x00\x00\x00\x01\x00\x00\x00\x08"
                       "<b>x</b>",
                       30));
  // an empty clipboard still carries the 4 byte count of its formats, which is 0
  QCOMPARE(deskflow::test::paste::marshalled("", ""), std::string("\x00\x00\x00\x00", 4));
}

void ClipboardPasteFeatureTests::legacy_chunkBytes_areUnchanged()
{
  // one data chunk of a five byte text: code, id, sequence, mark, length, data
  const std::string wire = deskflow::test::paste::clipboardWire(kClipboardClipboard, "hello");
  // of a five byte text: the size chunk, then the data chunk. Each is code,
  // id, sequence, a 1 byte mark (1 is the start, 2 is data), length, body.
  const std::string sizeChunk = std::string("DCLP", 4) + std::string(5, '\0') + "\x01" + std::string("\x00\x00\x00\x01", 4) + "5";
  QCOMPARE(wire.substr(0, sizeChunk.size()), sizeChunk);
  QCOMPARE(wire.substr(sizeChunk.size(), 19),
           std::string("DCLP", 4) + std::string(5, '\0') + "\x02" + std::string("\x00\x00\x00\x05", 4) + "hello");
  QVERIFY(deskflow::test::paste::clipboardPayload(deskflow::test::paste::clipboardWire(kClipboardClipboard, "hello")) ==
          "hello");
}

void ClipboardPasteFeatureTests::legacy_helloBytes_areUnchanged()
{
  QCOMPARE(deskflow::test::toolMessage((std::string("Barrier") + kMsgHelloArgs).c_str(), 1, static_cast<int16_t>(11)),
           std::string("Barrier") + std::string("\x00\x01\x00\x0b", 4));
}

QTEST_MAIN(ClipboardPasteFeatureTests)

#include "ClipboardPasteFeatureTests.moc"
