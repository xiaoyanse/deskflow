/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "../shared/ClipboardPasteWire.h"

#include "arch/Arch.h"
#include "base/Log.h"

#include "deskflow/DeskflowException.h"
#include "deskflow/clipboardpaste/PasteFeature.h"
#include "deskflow/clipboardpaste/PasteProtocol.h"

#include <QTest>

#include <array>
#include <string>

using namespace deskflow::clipboardpaste;
using deskflow::test::WireStream;

namespace {

//! Four bytes in network order, as the fields of the format are written.
std::string be(uint32_t value)
{
  std::string out;
  for (int shift = 24; shift >= 0; shift -= 8) {
    out += static_cast<char>((value >> shift) & 0xff);
  }
  return out;
}

FileRef oneFile(const std::string &name)
{
  FileRef ref;
  ref.token[0] = 9;
  ref.entries.push_back(FileRefEntry{name, 5});
  return ref;
}

//! Whether \p payload makes decode() throw BadFileMessageException.
bool isRefused(const std::string &payload, bool request)
{
  deskflow::test::MemoryStream stream;
  stream.push(payload);
  try {
    if (request) {
      PasteRequestMsg msg;
      decode(stream, msg);
    } else {
      PasteInvalidMsg msg;
      decode(stream, msg);
    }
  } catch (const deskflow::filetransfer::BadFileMessageException &) {
    return true;
  } catch (const IOException &) {
    // a short payload is not the fault this helper is about
  }
  return false;
}

//! Whether \p payload makes decode() throw IOException, and leaves \p empty.
bool isShort(const std::string &payload, bool request)
{
  deskflow::test::MemoryStream stream;
  stream.push(payload);
  try {
    if (request) {
      PasteRequestMsg msg{9, 9, {{9, 9, 9, 9}}};
      decode(stream, msg);
      return msg == PasteRequestMsg{};
    }
    PasteInvalidMsg msg{9, PasteRefusal::Used};
    decode(stream, msg);
    return msg == PasteInvalidMsg{};
  } catch (const IOException &) {
    return true;
  }
}

} // namespace

class ClipboardPasteCodecTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void init();
  void cleanup();

  // file reference
  void ref_roundTripsNamesSizesAndToken();
  void ref_hugeSize_roundTrips();
  void ref_emptyList_isNeitherEncodedNorDecoded();
  void ref_nameThatIsNotBare_refusesTheWholeList();
  void ref_truncatedOrExtended_decodesToEmpty();
  void ref_badCountOrZeroToken_decodesToEmpty();
  void ref_noDecodedNameHoldsAPath();
  void messages_roundTrip();
  void message_sourceBusyTooLargeUnreadable_roundTripOnTheWire();
  void message_withBadValues_isRefusedAndLeftEmpty();
  void message_thatIsShort_isRefusedAndLeftEmpty();


private:
  // One of each per test program: the protocol tools log through the arch layer.
  Arch m_arch;
  Log m_log;
};

void ClipboardPasteCodecTests::init()
{
  m_arch.init();
  setEnabled(false);
}

void ClipboardPasteCodecTests::cleanup()
{
  setEnabled(false);
}

void ClipboardPasteCodecTests::ref_roundTripsNamesSizesAndToken()
{
  FileRef ref;
  for (size_t i = 0; i < ref.token.size() - 1; ++i) {
    ref.token[i] = static_cast<uint32_t>(i + 1);
  }
  ref.token[15] = 0xdeadbeefu;
  ref.entries = {FileRefEntry{"report.txt", 0}, FileRefEntry{"\xe8\xae\xa1\xe5\x88\x92.docx", 4096},
                 FileRefEntry{"emoji \xf0\x9f\x98\x80.png", 1}};
  QCOMPARE(decodeFileRef(encodeFileRef(ref)), ref);
}

void ClipboardPasteCodecTests::ref_hugeSize_roundTrips()
{
  FileRef ref = oneFile("big.iso");
  ref.entries[0].size = ~0ull;
  QCOMPARE(decodeFileRef(encodeFileRef(ref)), ref);
}

void ClipboardPasteCodecTests::ref_emptyList_isNeitherEncodedNorDecoded()
{
  FileRef ref;
  ref.token[0] = 1;
  QVERIFY(encodeFileRef(ref).empty());
  QVERIFY(decodeFileRef("").entries.empty());
}

void ClipboardPasteCodecTests::ref_nameThatIsNotBare_refusesTheWholeList()
{
  const std::string names[] = {
      "dir/report.txt",      "C:\\Users\\someone\\a.txt", "/etc/passwd",
      "..",                  ".",                        "C:report.txt",
      "",                    std::string("a\0b", 3),      std::string(256, 'a'),
      "line\nbreak.txt",     std::string("\xff\xfe", 2)
  };
  for (const auto &name : names) {
    FileRef ref = oneFile("keep.txt");
    ref.entries.push_back(FileRefEntry{name, 2});
    const std::string body = encodeFileRef(ref);
    QVERIFY2(body.empty(), name.c_str());
    QVERIFY(!isBareFileName(name));
  }
  QVERIFY(isBareFileName("keep.txt"));
  QVERIFY(isBareFileName("\xe8\xae\xa1\xe5\x88\x92.docx"));
}

void ClipboardPasteCodecTests::ref_truncatedOrExtended_decodesToEmpty()
{
  const std::string body = encodeFileRef(oneFile("report.txt"));
  QVERIFY(!body.empty());
  for (size_t cut = 0; cut < body.size(); ++cut) {
    QVERIFY2(decodeFileRef(body.substr(0, cut)).entries.empty(), std::to_string(cut).c_str());
  }
  QVERIFY(decodeFileRef(body + "x").entries.empty());
  QVERIFY(decodeFileRef(std::string(MaxFileRefBytes + 1, 'a')).entries.empty());
}

void ClipboardPasteCodecTests::ref_badCountOrZeroToken_decodesToEmpty()
{
  const std::string token(16, '\x01');
  const std::string file = be(10) + "report.txt" + be(0) + be(5);

  // the count names more files than the data holds
  QVERIFY(decodeFileRef(be(2) + token + file).entries.empty());
  // a negative count, and one above the limit
  QVERIFY(decodeFileRef(be(0xffffffffu) + token + file).entries.empty());
  QVERIFY(decodeFileRef(be(MaxFileRefCount + 1) + token + file).entries.empty());
  // a zero token, whatever else is right
  QVERIFY(decodeFileRef(be(1) + std::string(16, '\0') + file).entries.empty());
  // a name length above the limit and beyond the data
  QVERIFY(decodeFileRef(be(1) + token + be(256) + file).entries.empty());
  QVERIFY(decodeFileRef(be(1) + token + be(5000) + file).entries.empty());
  // a size that is cut short
  QVERIFY(decodeFileRef(be(1) + token + be(10) + "report.txt" + be(0)).entries.empty());
}

void ClipboardPasteCodecTests::ref_noDecodedNameHoldsAPath()
{
  // a body is built with the name \p name; if it decodes at all, the name it
  // gives must hold no path
  const auto check = [](const std::string &name) {
    for (const std::string &body : {encodeFileRef(oneFile(name)),
                                    be(1) + std::string(16, '\x01') + be(static_cast<uint32_t>(name.size())) +
                                        name + be(0) + be(5)}) {
      for (const auto &entry : decodeFileRef(body).entries) {
        QVERIFY2(!hasPathPart(entry.name), entry.name.c_str());
        QVERIFY2(isBareFileName(entry.name), entry.name.c_str());
      }
    }
  };
  const std::string names[] = {"a/b", "a\\b", "C:\\x", "/x", "\\\\server\\share", "..\\x", "..", ".", "C:x", "c:",
                               std::string("a\0b", 3), "..//..//etc/passwd", "\xff/./x", std::string(300, '/') + "x"};
  for (const auto &name : names) {
    check(name);
    check("n" + name + "t.txt");
  }

  // deterministic noise: no input makes a name with a path
  uint32_t seed = 12345;
  const auto next = [&seed]() {
    seed = seed * 1103515245u + 12345u;
    return static_cast<uint8_t>((seed >> 16) & 0xff);
  };
  int decoded = 0;
  for (int round = 0; round < 20000; ++round) {
    std::string data(static_cast<size_t>(next()) + 1, '\0');
    for (auto &c : data) {
      c = static_cast<char>(next());
    }
    if (round % 3 == 0) {
      // a well formed file whose name is noise made of letters: it decodes,
      // and the names it gives are checked like any other
      std::string name;
      for (int i = 0, n = static_cast<int>(next() % 40); i < n; ++i) {
        name += static_cast<char>('a' + next() % 26);
      }
      data = be(1) + std::string(16, '\x02') + be(static_cast<uint32_t>(name.size())) + name + be(0) + be(5);
    }
    for (const auto &entry : decodeFileRef(data).entries) {
      ++decoded;
      QVERIFY2(!hasPathPart(entry.name), entry.name.c_str());
    }
  }
  QVERIFY(decoded > 0);
  QVERIFY(hasPathPart("a/b"));
  QVERIFY(hasPathPart("C:\\x"));
  QVERIFY(!hasPathPart("a.txt"));
}

void ClipboardPasteCodecTests::messages_roundTrip()
{
  const PasteRequestMsg request{77, 2, {{0x11223344, 0x55667788, 0x99aabbcc, 0xddeeff00}}};
  WireStream out;
  encode(out, request);
  QCOMPARE(out.takeWritten(), std::string("FPRQ", 4) + be(77) + be(2) + be(0x11223344) + be(0x55667788) +
                                        be(0x99aabbcc) + be(0xddeeff00));
  WireStream written;
  encode(written, request);
  const std::string bytes = written.takeWritten();
  deskflow::test::MemoryStream back;
  back.push(bytes.substr(4));
  PasteRequestMsg read;
  decode(back, read);
  QCOMPARE(read, request);

  for (const auto reason : {PasteRefusal::Expired, PasteRefusal::Used, PasteRefusal::Changed, PasteRefusal::SourceOff}) {
    const PasteInvalidMsg refusal{77, reason};
    WireStream refuseStream;
    encode(refuseStream, refusal);
    const std::string refusalBytes = refuseStream.takeWritten();
    QCOMPARE(refusalBytes, std::string("FPIV", 4) + be(77) + std::string(1, static_cast<char>(reason)));
    deskflow::test::MemoryStream refusalBack;
    refusalBack.push(refusalBytes.substr(4));
    PasteInvalidMsg refusalRead;
    decode(refusalBack, refusalRead);
    QCOMPARE(refusalRead, refusal);
  }
}

void ClipboardPasteCodecTests::message_sourceBusyTooLargeUnreadable_roundTripOnTheWire()
{
  // every reason a source may write, 1 to 7, as the digit on the wire
  for (const int digit : {1, 2, 3, 4, 5, 6, 7}) {
    const std::string wire = std::string("FPIV", 4) + be(77) + std::string(1, static_cast<char>(digit));
    deskflow::test::MemoryStream stream;
    stream.push(wire.substr(4));
    PasteInvalidMsg read;
    bool decoded = true;
    try {
      decode(stream, read);
    } catch (const deskflow::filetransfer::BadFileMessageException &) {
      decoded = false;
    }
    QVERIFY2(decoded, std::to_string(digit).c_str());
    QCOMPARE(read.transferId, 77u);
    QCOMPARE(static_cast<int>(read.reason), digit);
    // and back: what this side writes is what the source wrote
    WireStream out;
    encode(out, read);
    QCOMPARE(out.takeWritten(), wire);
  }
  // the next ones are nobody's: 0, 8 and 9 are refused once read to their end
  for (const int digit : {0, 8, 9}) {
    QVERIFY2(isRefused(be(77) + std::string(1, static_cast<char>(digit)), false), std::to_string(digit).c_str());
  }
}

void ClipboardPasteCodecTests::message_withBadValues_isRefusedAndLeftEmpty()
{
  const std::string token(16, '\x01');
  // a request: id 0; token 0; both
  QVERIFY(isRefused(be(0) + be(1) + token, true));
  QVERIFY(isRefused(be(7) + be(1) + std::string(16, '\0'), true));
  QVERIFY(isRefused(be(0) + be(0) + std::string(16, '\0'), true));
  QVERIFY(!isRefused(be(7) + be(1) + token, true));
  // a refusal: id 0; reason 0; reason 8; both id and reason bad
  QVERIFY(isRefused(be(0) + "\x02", false));
  QVERIFY(isRefused(be(7) + std::string(1, '\0'), false));
  QVERIFY(isRefused(be(7) + "\x08", false));
  QVERIFY(isRefused(be(0) + "\xff", false));
  QVERIFY(!isRefused(be(7) + "\x04", false));
}

void ClipboardPasteCodecTests::message_thatIsShort_isRefusedAndLeftEmpty()
{
  const std::string request = be(7) + be(1) + std::string(16, '\x01');
  for (size_t cut = 0; cut < request.size(); ++cut) {
    QVERIFY2(isShort(request.substr(0, cut), true), std::to_string(cut).c_str());
  }
  QVERIFY(isShort(be(7), false));
  QVERIFY(!isShort(be(7) + "\x01", false));
}

QTEST_MAIN(ClipboardPasteCodecTests)

#include "ClipboardPasteCodecTests.moc"
