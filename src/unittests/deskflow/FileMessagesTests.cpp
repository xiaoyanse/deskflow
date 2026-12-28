/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/filetransfer/FileMessages.h"

#include "../shared/MemoryStream.h"

#include "base/Log.h"
#include "deskflow/DeskflowException.h"
#include "deskflow/ProtocolTypes.h"
#include "io/IOException.h"

#include <QTest>

#include <QString>

using deskflow::filetransfer::decode;
using deskflow::filetransfer::encode;
using deskflow::filetransfer::FileAcceptMsg;
using deskflow::filetransfer::FileCancelMsg;
using deskflow::filetransfer::FileListMsg;
using deskflow::filetransfer::FileOfferMsg;
using deskflow::filetransfer::FileQueryMsg;
using deskflow::filetransfer::joinFileSize;
using deskflow::filetransfer::splitFileSize;
using deskflow::filetransfer::SwitchPauseMsg;
using deskflow::filetransfer::WindowUpdateMsg;

namespace {

/**
 * @brief LoopStream is a MemoryStream that keeps what is written to it, so a
 * message can be encoded and decoded through the same object.
 */
class LoopStream : public deskflow::test::MemoryStream
{
public:
  void write(const void *buffer, uint32_t n) override
  {
    push(std::string(static_cast<const char *>(buffer), n));
  }

  /**
   * @brief consume drops the next n bytes, e.g. the code before a payload.
   */
  void consume(uint32_t n)
  {
    std::string discarded(n, '\0');
    while (n > 0) {
      const uint32_t taken = read(discarded.data(), n);
      if (taken == 0) {
        return;
      }
      n -= taken;
    }
  }

  /**
   * @brief dropLast removes the last n bytes of the queued input.
   */
  void dropLast(uint32_t n)
  {
    std::string all;
    std::string chunk(256, '\0');
    for (uint32_t taken = read(chunk.data(), static_cast<uint32_t>(chunk.size())); taken > 0;
         taken = read(chunk.data(), static_cast<uint32_t>(chunk.size()))) {
      all.append(chunk.data(), taken);
    }
    all.resize(all.size() - n);
    push(all);
  }
};

std::string utf8(const QString &text)
{
  return text.toUtf8().toStdString();
}

/**
 * @brief word returns a 32 bit value in network byte order.
 */
std::string word(uint32_t value)
{
  std::string bytes;
  for (int shift = 24; shift >= 0; shift -= 8) {
    bytes.push_back(static_cast<char>((value >> shift) & 0xffU));
  }
  return bytes;
}

} // namespace

class FileMessagesTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:

  // Test are run in order top to bottom
  void fileOffer_roundTrip();
  void fileAccept_roundTrip();
  void fileQuery_codeOnly();
  void fileList_empty();
  void fileList_threeNames();
  void fileList_countOverLimit_throwsBadClient();
  void fileList_nameOverLimit_throwsBadClient();
  void switchPause_roundTrip();
  void windowUpdate_roundTrip();
  void fileCancel_roundTrip();
  void sizeWords_splitAndJoin();
  void sizeWords_largeSizeRoundTrip();
  void truncated_throwsEndOfStream();
  void string_atLimit_roundTrips();
  void string_overLimitPrefix_throwsEndOfStream();

private:
  // ProtocolUtil logs on every read and write and needs the log to exist.
  Log m_log;
};

void FileMessagesTests::fileOffer_roundTrip()
{
  const std::string name = utf8(QStringLiteral("报告 v2, 最终版.txt"));
  FileOfferMsg sent;
  sent.transferId = 0x11223344U;
  sent.sizeHigh = 0;
  sent.sizeLow = 4096;
  sent.fileName = name;

  LoopStream stream;
  encode(stream, sent);
  QCOMPARE(stream.getSize(), 4U + 4U + 4U + 4U + 4U + static_cast<uint32_t>(name.size()));

  stream.consume(4); // the caller reads the code before the payload
  FileOfferMsg received;
  decode(stream, received);
  QCOMPARE(received.transferId, sent.transferId);
  QCOMPARE(received.sizeHigh, sent.sizeHigh);
  QCOMPARE(received.sizeLow, sent.sizeLow);
  QCOMPARE(received.fileName, name);
}

void FileMessagesTests::fileAccept_roundTrip()
{
  FileAcceptMsg sent;
  sent.transferId = 7;
  sent.result = 1;
  sent.credit = 0xBEEF;

  LoopStream stream;
  encode(stream, sent);

  stream.consume(4); // the caller reads the code before the payload
  FileAcceptMsg received;
  decode(stream, received);
  QCOMPARE(received.transferId, 7U);
  QCOMPARE(received.result, uint8_t{1});
  QCOMPARE(received.credit, uint16_t{0xBEEF});
}

void FileMessagesTests::fileQuery_codeOnly()
{
  LoopStream stream;
  encode(stream, FileQueryMsg{});
  QCOMPARE(stream.getSize(), 4U);

  char code[4] = {};
  QCOMPARE(stream.read(code, 4), 4U);
  QCOMPARE(std::string(code, 4), std::string("FTLQ"));

  FileQueryMsg received;
  decode(stream, received);
}

void FileMessagesTests::fileList_empty()
{
  FileListMsg sent;
  sent.count = 0;
  sent.edgeMask = 0;

  LoopStream stream;
  encode(stream, sent);
  QCOMPARE(stream.getSize(), 7U);

  stream.consume(4); // the caller reads the code before the payload
  FileListMsg received;
  decode(stream, received);
  QCOMPARE(received.count, uint16_t{0});
  QCOMPARE(received.edgeMask, uint8_t{0});
  QVERIFY(received.names.empty());
}

void FileMessagesTests::fileList_threeNames()
{
  const std::vector<std::string> names = {
      utf8(QStringLiteral("客厅, 电视")), std::string(), std::string("work laptop 2")
  };
  FileListMsg sent;
  sent.count = 3;
  sent.edgeMask = 0x0f;
  sent.names = names;

  LoopStream stream;
  encode(stream, sent);
  QCOMPARE(
      stream.getSize(),
      7U + 4U + 4U + 4U + static_cast<uint32_t>(names[0].size()) + static_cast<uint32_t>(names[2].size())
  );

  stream.consume(4); // the caller reads the code before the payload
  FileListMsg received;
  decode(stream, received);
  QCOMPARE(received.count, uint16_t{3});
  QCOMPARE(received.edgeMask, uint8_t{0x0f});
  QCOMPARE(received.names.size(), size_t{3});
  QCOMPARE(received.names[0], names[0]);
  QCOMPARE(received.names[1], names[1]);
  QCOMPARE(received.names[2], names[2]);
}

void FileMessagesTests::fileList_countOverLimit_throwsBadClient()
{
  // Only the header is forged; no names follow, so reading on would fail too.
  LoopStream stream;
  // count is two bytes and the edge mask is one.
  stream.push(word(65).substr(2) + std::string(1, '\0'));

  FileListMsg list;
  QVERIFY_EXCEPTION_THROWN(decode(stream, list), BadClientException);
  QVERIFY(list.names.empty());
}

void FileMessagesTests::fileList_nameOverLimit_throwsBadClient()
{
  // The count is valid; the single name claims 256 bytes and nothing follows.
  LoopStream stream;
  stream.push(word(1).substr(2) + std::string(1, '\0') + word(256));

  FileListMsg list;
  QVERIFY_EXCEPTION_THROWN(decode(stream, list), BadClientException);
  QVERIFY(list.names.empty());
}

void FileMessagesTests::switchPause_roundTrip()
{
  SwitchPauseMsg sent;
  sent.leaseSeconds = 0xffff;

  LoopStream stream;
  encode(stream, sent);
  QCOMPARE(stream.getSize(), 6U);

  stream.consume(4); // the caller reads the code before the payload
  SwitchPauseMsg received;
  decode(stream, received);
  QCOMPARE(received.leaseSeconds, uint16_t{0xffff});
}

void FileMessagesTests::windowUpdate_roundTrip()
{
  WindowUpdateMsg sent;
  sent.transferId = 0xffffffffU;
  sent.credit = 512;

  LoopStream stream;
  encode(stream, sent);
  QCOMPARE(stream.getSize(), 10U);

  stream.consume(4); // the caller reads the code before the payload
  WindowUpdateMsg received;
  decode(stream, received);
  QCOMPARE(received.transferId, 0xffffffffU);
  QCOMPARE(received.credit, uint16_t{512});
}

void FileMessagesTests::fileCancel_roundTrip()
{
  FileCancelMsg sent;
  sent.transferId = 42;
  sent.reason = 3;

  LoopStream stream;
  encode(stream, sent);
  QCOMPARE(stream.getSize(), 9U);

  stream.consume(4); // the caller reads the code before the payload
  FileCancelMsg received;
  decode(stream, received);
  QCOMPARE(received.transferId, 42U);
  QCOMPARE(received.reason, uint8_t{3});
}

void FileMessagesTests::sizeWords_splitAndJoin()
{
  const auto zero = splitFileSize(0);
  QCOMPARE(zero.first, 0U);
  QCOMPARE(zero.second, 0U);

  const auto maxWord = splitFileSize(0xffffffffULL);
  QCOMPARE(maxWord.first, 0U);
  QCOMPARE(maxWord.second, 0xffffffffU);

  const auto fourGiB = splitFileSize(0x100000000ULL);
  QCOMPARE(fourGiB.first, 1U);
  QCOMPARE(fourGiB.second, 0U);

  const auto max = splitFileSize(0xffffffffffffffffULL);
  QCOMPARE(max.first, 0xffffffffU);
  QCOMPARE(max.second, 0xffffffffU);

  QCOMPARE(joinFileSize(0, 0), uint64_t{0});
  QCOMPARE(joinFileSize(0, 0xffffffffU), uint64_t{0xffffffffU});
  QCOMPARE(joinFileSize(1, 0), uint64_t{0x100000000U});
  QCOMPARE(joinFileSize(0xffffffffU, 0xffffffffU), uint64_t{0xffffffffffffffffU});
}

void FileMessagesTests::sizeWords_largeSizeRoundTrip()
{
  const std::vector<uint64_t> sizes = {
      0x100000000ULL,        // 4 GiB
      0x0000000200000001ULL, // both words set
      0x80000000ffffffffULL, // top bit of each word set
      0xffffffffffffffffULL, // maximum
  };

  for (const auto size : sizes) {
    FileOfferMsg sent;
    sent.transferId = 5;
    sent.fileName = "big.bin";
    const auto words = splitFileSize(size);
    sent.sizeHigh = words.first;
    sent.sizeLow = words.second;

    LoopStream stream;
    encode(stream, sent);
    stream.consume(4); // the caller reads the code before the payload

    FileOfferMsg received;
    decode(stream, received);
    QCOMPARE(received.sizeHigh, words.first);
    QCOMPARE(received.sizeLow, words.second);
    QCOMPARE(joinFileSize(received.sizeHigh, received.sizeLow), size);
  }
}

void FileMessagesTests::truncated_throwsEndOfStream()
{
  {
    LoopStream stream;
    FileOfferMsg sent;
    sent.fileName = "abcd";
    encode(stream, sent);
    stream.consume(4);
    stream.dropLast(2);
    FileOfferMsg offer;
    QVERIFY_EXCEPTION_THROWN(decode(stream, offer), IOEndOfStreamException);
    QCOMPARE(offer.transferId, 0U);
  }
  {
    LoopStream stream;
    FileListMsg list;
    list.count = 3;
    list.names = {"one", "two", "three"};
    encode(stream, list);
    stream.consume(4);
    // The third name loses all but two of its bytes.
    stream.dropLast(3);
    FileListMsg received;
    QVERIFY_EXCEPTION_THROWN(decode(stream, received), IOEndOfStreamException);
    QCOMPARE(received.count, uint16_t{3});
    QCOMPARE(received.names.size(), size_t{2});
    QCOMPARE(received.names[1], std::string("two"));
  }
  {
    LoopStream stream;
    encode(stream, FileCancelMsg{});
    stream.consume(4);
    stream.dropLast(1);
    FileCancelMsg close;
    QVERIFY_EXCEPTION_THROWN(decode(stream, close), IOEndOfStreamException);
  }
  {
    LoopStream stream;
    WindowUpdateMsg authorize;
    QVERIFY_EXCEPTION_THROWN(decode(stream, authorize), IOEndOfStreamException);
  }
}

void FileMessagesTests::string_atLimit_roundTrips()
{
  // One mebibyte is cheap to build, so the boundary itself is covered.
  FileOfferMsg sent;
  sent.fileName.assign(PROTOCOL_MAX_STRING_LENGTH, 'x');

  LoopStream stream;
  encode(stream, sent);

  stream.consume(4); // the caller reads the code before the payload
  FileOfferMsg received;
  decode(stream, received);
  QCOMPARE(received.fileName.size(), size_t{PROTOCOL_MAX_STRING_LENGTH});
  QCOMPARE(received.fileName.front(), 'x');
}

void FileMessagesTests::string_overLimitPrefix_throwsEndOfStream()
{
  // The protocol tools do not check the wire length of a string against
  // PROTOCOL_MAX_STRING_LENGTH; they go on reading. With no payload behind a
  // forged prefix the read ends at the end of the stream.
  LoopStream stream;
  stream.push(std::string(12, '\0') + word(PROTOCOL_MAX_STRING_LENGTH + 1));

  FileOfferMsg offer;
  QVERIFY_EXCEPTION_THROWN(decode(stream, offer), IOEndOfStreamException);
  QCOMPARE(offer.transferId, 0U);
}

QTEST_MAIN(FileMessagesTests)
#include "FileMessagesTests.moc"
