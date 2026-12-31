/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/filetransfer/FileMessages.h"

#include "../shared/MemoryStream.h"

#include "deskflow/filetransfer/FileSessionTypes.h"

#include "base/Log.h"
#include "deskflow/DeskflowException.h"
#include "deskflow/ProtocolTypes.h"
#include "io/IOException.h"

#include <QTest>

#include <QString>

#include <array>
#include <functional>
#include <utility>
#include <vector>

using deskflow::filetransfer::decode;
using deskflow::filetransfer::DigestBytes;
using deskflow::filetransfer::encode;
using deskflow::filetransfer::FileAcceptMsg;
using deskflow::filetransfer::FileAckMsg;
using deskflow::filetransfer::FileCancelMsg;
using deskflow::filetransfer::FileChunkMsg;
using deskflow::filetransfer::FileDataEndMsg;
using deskflow::filetransfer::FileListMsg;
using deskflow::filetransfer::FileOfferMsg;
using deskflow::filetransfer::FileQueryMsg;
using deskflow::filetransfer::FileResultMsg;
using deskflow::filetransfer::FileTargetedOfferMsg;
using deskflow::filetransfer::joinFileSize;
using deskflow::filetransfer::AnswerAsked;
using deskflow::filetransfer::AnswerDeclined;
using deskflow::filetransfer::AnswerNoTarget;
using deskflow::filetransfer::BadFileMessageException;
using deskflow::filetransfer::MaxChunkBytes;
using deskflow::filetransfer::MaxFileNameBytes;
using deskflow::filetransfer::MaxListCount;
using deskflow::filetransfer::MaxListNameBytes;
using deskflow::filetransfer::MaxSkippedListBytes;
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

/**
 * @brief payload returns a message without its four byte code, as it follows
 * another message on the stream.
 */
template <typename Msg> std::string payload(const Msg &msg)
{
  LoopStream stream;
  encode(stream, msg);
  stream.consume(4);
  std::string bytes;
  std::string chunk(256, '\0');
  for (uint32_t taken = stream.read(chunk.data(), static_cast<uint32_t>(chunk.size())); taken > 0;
       taken = stream.read(chunk.data(), static_cast<uint32_t>(chunk.size()))) {
    bytes.append(chunk.data(), taken);
  }
  return bytes;
}

/**
 * @brief expectThrows runs what and fails the test unless it throws Ex.
 * The exception assertion macro of Qt Test is deprecated by Qt 6.12 and this
 * build treats warnings as errors, so the check is written out here instead.
 */
template <typename Ex> void expectThrows(const std::function<void()> &what, const char *expression)
{
  try {
    what();
  } catch (const Ex &) {
    return;
  } catch (...) {
    QFAIL(qPrintable(QString("exception of another type thrown by %1").arg(expression)));
  }
  QFAIL(qPrintable(QString("no exception thrown by %1").arg(expression)));
}

/**
 * @brief expectRefusedAtOnce runs what and fails the test unless it throws
 * BadClientException of a type other than BadFileMessageException, which means
 * nothing was read for the bad field.
 */
void expectRefusedAtOnce(const std::function<void()> &what, const char *expression)
{
  try {
    what();
  } catch (const BadFileMessageException &) {
    QFAIL(qPrintable(QString("the message was consumed after a hard limit by %1").arg(expression)));
  } catch (const BadClientException &) {
    return;
  } catch (...) {
    QFAIL(qPrintable(QString("exception of another type thrown by %1").arg(expression)));
  }
  QFAIL(qPrintable(QString("no exception thrown by %1").arg(expression)));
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
  void fileOffer_nameAtLimit_roundTrips();
  void fileOffer_nameOverLimit_throwsBadClient();
  void fileChunk_roundTrip();
  void fileChunk_bodySizes_roundTrip();
  void fileChunk_bodyOverLimit_throwsBadClient();
  void fileAck_roundTrip();
  void fileDataEnd_roundTrip();
  void fileDataEnd_digestWrongLength_throwsBadClient();
  void fileResult_roundTrip();
  void fileResult_nameOverLimit_throwsBadClient();
  void overLimit_consumedToMessageEnd_nextMessageDecodes();
  void hardLimit_refusedWhereItStands_nothingRead();
  void fileOfferWithTarget_roundTrip();
  void fileOfferWithTarget_emptyTarget_roundTrips();
  void fileOfferWithTarget_targetAtLimit_roundTrips();
  void fileOfferWithTarget_targetOverLimit_consumedToMessageEnd_nextDecodes();
  void fileOfferWithTarget_targetPastProtocolLimit_refusedWhereItStands();
  void fileAccept_newResultCodes_roundTrip();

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
  expectThrows<BadClientException>([&] { decode(stream, list); }, "decode(stream, list)");
  QVERIFY(list.names.empty());
}

void FileMessagesTests::fileList_nameOverLimit_throwsBadClient()
{
  // The count is valid; the single name claims 256 bytes and nothing follows.
  LoopStream stream;
  stream.push(word(1).substr(2) + std::string(1, '\0') + word(256));

  FileListMsg list;
  expectThrows<BadClientException>([&] { decode(stream, list); }, "decode(stream, list)");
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
    expectThrows<IOEndOfStreamException>([&] { decode(stream, offer); }, "decode(stream, offer)");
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
    expectThrows<IOEndOfStreamException>([&] { decode(stream, received); }, "decode(stream, received)");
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
    expectThrows<IOEndOfStreamException>([&] { decode(stream, close); }, "decode(stream, close)");
  }
  {
    LoopStream stream;
    WindowUpdateMsg authorize;
    expectThrows<IOEndOfStreamException>([&] { decode(stream, authorize); }, "decode(stream, authorize)");
  }
  {
    LoopStream stream;
    FileChunkMsg sent;
    sent.data.assign(100, 'b');
    encode(stream, sent);
    stream.consume(4);
    // The body loses its last ten bytes.
    stream.dropLast(10);
    FileChunkMsg chunk;
    expectThrows<IOEndOfStreamException>([&] { decode(stream, chunk); }, "decode(stream, chunk)");
  }
  {
    LoopStream stream;
    FileDataEndMsg sent;
    sent.digest.assign(DigestBytes, static_cast<uint8_t>(1));
    encode(stream, sent);
    stream.consume(4);
    stream.dropLast(1);
    FileDataEndMsg end;
    expectThrows<IOEndOfStreamException>([&] { decode(stream, end); }, "decode(stream, end)");
  }
  {
    LoopStream stream;
    encode(stream, FileResultMsg{});
    stream.consume(4);
    stream.dropLast(1);
    FileResultMsg result;
    expectThrows<IOEndOfStreamException>([&] { decode(stream, result); }, "decode(stream, result)");
  }
}

void FileMessagesTests::fileOffer_nameAtLimit_roundTrips()
{
  FileOfferMsg sent;
  sent.transferId = 9;
  sent.fileName.assign(MaxFileNameBytes, 'n');

  LoopStream stream;
  encode(stream, sent);
  stream.consume(4); // the caller reads the code before the payload

  FileOfferMsg received;
  decode(stream, received);
  QCOMPARE(received.transferId, 9U);
  QCOMPARE(received.fileName.size(), size_t{MaxFileNameBytes});
  QCOMPARE(received.fileName, sent.fileName);
}

void FileMessagesTests::fileOffer_nameOverLimit_throwsBadClient()
{
  // The length prefix is forged; no name follows, so reading on would fail too.
  LoopStream stream;
  stream.push(std::string(12, '\0') + word(MaxFileNameBytes + 1));

  FileOfferMsg offer;
  expectThrows<BadClientException>([&] { decode(stream, offer); }, "decode(stream, offer)");
  QVERIFY(offer.fileName.empty());
}

void FileMessagesTests::fileChunk_roundTrip()
{
  // The body is raw bytes: commas, NUL and high bytes have no meaning here.
  std::string body;
  for (uint32_t i = 0; i < 300; ++i) {
    body.push_back(static_cast<char>((i * 31 + 7) & 0xffU));
  }
  body[5] = ',';
  body[6] = '\0';

  FileChunkMsg sent;
  sent.transferId = 0xdeadbeefU;
  sent.chunkIndex = 123;
  sent.data = body;

  LoopStream stream;
  encode(stream, sent);
  QCOMPARE(stream.getSize(), 4U + 4U + 4U + 2U + static_cast<uint32_t>(body.size()));

  stream.consume(4); // the caller reads the code before the payload
  FileChunkMsg received;
  decode(stream, received);
  QCOMPARE(received.transferId, 0xdeadbeefU);
  QCOMPARE(received.chunkIndex, 123U);
  QCOMPARE(received.data.size(), size_t{300});
  QCOMPARE(received.data, body);
}

void FileMessagesTests::fileChunk_bodySizes_roundTrip()
{
  const std::vector<uint32_t> sizes = {0U, 1U, MaxChunkBytes};
  for (const auto size : sizes) {
    FileChunkMsg sent;
    sent.transferId = 1;
    sent.chunkIndex = size;
    sent.data.assign(size, 'x');

    LoopStream stream;
    encode(stream, sent);
    QCOMPARE(stream.getSize(), 14U + size);

    stream.consume(4); // the caller reads the code before the payload
    FileChunkMsg received;
    decode(stream, received);
    QCOMPARE(received.chunkIndex, size);
    QCOMPARE(received.data.size(), size_t{size});
    QCOMPARE(received.data, sent.data);
  }
}

void FileMessagesTests::fileChunk_bodyOverLimit_throwsBadClient()
{
  // The header is forged: a two byte length of 8193 and no body bytes follow.
  LoopStream stream;
  stream.push(std::string(8, '\0') + word(MaxChunkBytes + 1).substr(2));

  FileChunkMsg chunk;
  expectThrows<BadClientException>([&] { decode(stream, chunk); }, "decode(stream, chunk)");
  QVERIFY(chunk.data.empty());
}

void FileMessagesTests::fileAck_roundTrip()
{
  FileAckMsg sent;
  sent.transferId = 0x10203040U;
  sent.chunkIndex = 0xffffffffU;

  LoopStream stream;
  encode(stream, sent);
  QCOMPARE(stream.getSize(), 12U);

  stream.consume(4); // the caller reads the code before the payload
  FileAckMsg received;
  decode(stream, received);
  QCOMPARE(received.transferId, 0x10203040U);
  QCOMPARE(received.chunkIndex, 0xffffffffU);
}

void FileMessagesTests::fileDataEnd_roundTrip()
{
  FileDataEndMsg sent;
  sent.transferId = 99;
  sent.chunkCount = 17;
  for (uint32_t i = 0; i < DigestBytes; ++i) {
    sent.digest.push_back(static_cast<uint8_t>(i * 7 + 1));
  }

  LoopStream stream;
  encode(stream, sent);
  QCOMPARE(stream.getSize(), 4U + 4U + 4U + 4U + DigestBytes);

  stream.consume(4); // the caller reads the code before the payload
  FileDataEndMsg received;
  decode(stream, received);
  QCOMPARE(received.transferId, 99U);
  QCOMPARE(received.chunkCount, 17U);
  QCOMPARE(received.digest.size(), size_t{DigestBytes});
  QCOMPARE(received.digest, sent.digest);
}

void FileMessagesTests::fileDataEnd_digestWrongLength_throwsBadClient()
{
  // A digest of 31 or 33 bytes is never accepted.
  for (const auto length : {31U, 33U}) {
    FileDataEndMsg sent;
    sent.chunkCount = 3;
    sent.digest.assign(length, static_cast<uint8_t>(0xa5));

    LoopStream stream;
    encode(stream, sent);
    stream.consume(4); // the caller reads the code before the payload

    FileDataEndMsg received;
    expectThrows<BadClientException>([&] { decode(stream, received); }, "decode(stream, received)");
  }
}

void FileMessagesTests::fileResult_roundTrip()
{
  const std::string name = utf8(QStringLiteral("报告, 最终.txt"));
  FileResultMsg sent;
  sent.transferId = 0x55667788U;
  sent.status = 0;
  sent.fileName = name;

  LoopStream stream;
  encode(stream, sent);
  QCOMPARE(stream.getSize(), 4U + 4U + 1U + 4U + static_cast<uint32_t>(name.size()));

  stream.consume(4); // the caller reads the code before the payload
  FileResultMsg received;
  decode(stream, received);
  QCOMPARE(received.transferId, 0x55667788U);
  QCOMPARE(received.status, uint8_t{0});
  QCOMPARE(received.fileName, name);
}

void FileMessagesTests::fileResult_nameOverLimit_throwsBadClient()
{
  // The length prefix is forged; no name follows, so reading on would fail too.
  LoopStream stream;
  stream.push(std::string(5, '\0') + word(MaxFileNameBytes + 1));

  FileResultMsg result;
  expectThrows<BadClientException>([&] { decode(stream, result); }, "decode(stream, result)");
  QVERIFY(result.fileName.empty());
}

void FileMessagesTests::overLimit_consumedToMessageEnd_nextMessageDecodes()
{
  FileDataEndMsg shortDigest;
  shortDigest.digest.assign(DigestBytes - 1, 0xa5);
  const auto check = [](auto bad, const char *label) {
    const auto following = payload(FileAcceptMsg{7, 1, 16});
    LoopStream stream;
    stream.push(payload(bad));
    stream.push(following);

    decltype(bad) discarded;
    expectThrows<BadFileMessageException>([&] { decode(stream, discarded); }, label);
    QCOMPARE(stream.getSize(), static_cast<uint32_t>(following.size()));
    FileAcceptMsg received;
    decode(stream, received);
    QCOMPARE(received.transferId, 7U);
    QCOMPARE(received.result, uint8_t{1});
    QCOMPARE(received.credit, uint16_t{16});
    QCOMPARE(stream.getSize(), 0U);
  };
  check(FileOfferMsg{7, 1, 2, std::string(MaxFileNameBytes + 1, 'x')}, "offered name");
  check(FileResultMsg{7, 0, std::string(MaxFileNameBytes + 1, 'x')}, "final name");
  check(FileChunkMsg{7, 1, std::string(MaxChunkBytes + 1, 'x')}, "chunk body");
  check(FileListMsg{MaxListCount + 1, 0, std::vector<std::string>(MaxListCount + 1, "peer")}, "list count");
  const std::string oversized(MaxListNameBytes + 1, 'x');
  check(FileListMsg{2, 0, {oversized, "peer"}}, "first list name");
  check(FileListMsg{3, 0, {"peer", oversized, "tail"}}, "middle list name");
  check(shortDigest, "digest length");

  LoopStream truncated;
  auto incomplete = payload(FileListMsg{2, 0, {oversized, "tail"}});
  incomplete.pop_back();
  truncated.push(incomplete);
  FileListMsg list;
  expectRefusedAtOnce([&] { decode(truncated, list); }, "truncated file list after an oversized name");
}

void FileMessagesTests::hardLimit_refusedWhereItStands_nothingRead()
{
  const FileAcceptMsg next{7, 2, 0};
  const auto following = static_cast<uint32_t>(payload(next).size());
  {
    // an offered name claims more than the protocol tools ever read
    LoopStream stream;
    stream.push(std::string(12, '\0') + word(PROTOCOL_MAX_STRING_LENGTH + 1));
    stream.push(payload(next));

    FileOfferMsg offer;
    expectRefusedAtOnce([&] { decode(stream, offer); }, "decode(stream, offer)");
    QCOMPARE(offer.fileName, std::string());
    QCOMPARE(stream.getSize(), following);
  }
  {
    // a list count over the limit whose first name claims more than that
    LoopStream stream;
    stream.push(word(MaxListCount + 1).substr(2) + std::string(1, '\0') + word(PROTOCOL_MAX_STRING_LENGTH + 1));
    stream.push(payload(next));

    FileListMsg list;
    expectRefusedAtOnce([&] { decode(stream, list); }, "decode(stream, list)");
    QCOMPARE(list.names, std::vector<std::string>());
    QCOMPARE(stream.getSize(), following);
  }
  {
    // the skipped names of a list would take more than MaxSkippedListBytes
    LoopStream stream;
    stream.push(word(MaxListCount + 1).substr(2) + std::string(1, '\0'));
    for (int i = 0; i < 2; ++i) {
      const std::string name(MaxSkippedListBytes / 2 + 1, 'x');
      stream.push(word(static_cast<uint32_t>(name.size())) + name);
    }
    stream.push(payload(next));

    FileListMsg list;
    expectRefusedAtOnce([&] { decode(stream, list); }, "decode(stream, list)");
    // the first name was skipped, the second was refused by its length prefix
    QCOMPARE(stream.getSize(), following + MaxSkippedListBytes / 2 + 1);
  }
}

void FileMessagesTests::fileOfferWithTarget_roundTrip()
{
  const std::string name = utf8(QStringLiteral("报告 v2, 最终版.txt"));
  const std::string target = utf8(QStringLiteral("客厅电脑"));
  FileTargetedOfferMsg sent;
  sent.transferId = 0x11223344U;
  sent.sizeHigh = 0;
  sent.sizeLow = 4096;
  sent.fileName = name;
  sent.targetName = target;

  LoopStream stream;
  encode(stream, sent);
  QCOMPARE(stream.getSize(), 24U + static_cast<uint32_t>(name.size() + target.size()));

  stream.consume(4); // the caller reads the code before the payload
  FileTargetedOfferMsg received;
  decode(stream, received);
  QCOMPARE(received.transferId, sent.transferId);
  QCOMPARE(received.sizeHigh, sent.sizeHigh);
  QCOMPARE(received.sizeLow, sent.sizeLow);
  QCOMPARE(received.fileName, name);
  QCOMPARE(received.targetName, target);
}

void FileMessagesTests::fileOfferWithTarget_emptyTarget_roundTrips()
{
  // a server that sends to the peer it picked leaves the target name empty
  const std::string name = utf8(QStringLiteral("notes.txt"));
  FileTargetedOfferMsg sent;
  sent.transferId = 3;
  sent.sizeLow = 5;
  sent.fileName = name;

  LoopStream stream;
  encode(stream, sent);
  stream.consume(4);

  FileTargetedOfferMsg received;
  decode(stream, received);
  QCOMPARE(received.transferId, 3U);
  QCOMPARE(received.fileName, name);
  QVERIFY(received.targetName.empty());
}

void FileMessagesTests::fileOfferWithTarget_targetAtLimit_roundTrips()
{
  FileTargetedOfferMsg sent;
  sent.transferId = 9;
  sent.fileName = "doc.bin";
  sent.targetName.assign(MaxListNameBytes, 't');

  LoopStream stream;
  encode(stream, sent);
  stream.consume(4);

  FileTargetedOfferMsg received;
  decode(stream, received);
  QCOMPARE(received.fileName, sent.fileName);
  QCOMPARE(received.targetName.size(), size_t{MaxListNameBytes});
  QCOMPARE(received.targetName, sent.targetName);
}

void FileMessagesTests::fileOfferWithTarget_targetOverLimit_consumedToMessageEnd_nextDecodes()
{
  const auto following = payload(FileAcceptMsg{7, 1, 16});
  LoopStream stream;
  stream.push(payload(FileTargetedOfferMsg{7, 1, 2, "ok", std::string(MaxListNameBytes + 1, 'x')}));
  stream.push(following);

  FileTargetedOfferMsg discarded;
  expectThrows<BadFileMessageException>([&] { decode(stream, discarded); }, "decode(stream, discarded)");
  // the overlong target was consumed to its end; the next message decodes
  QCOMPARE(stream.getSize(), static_cast<uint32_t>(following.size()));
  FileAcceptMsg received;
  decode(stream, received);
  QCOMPARE(received.transferId, 7U);
  QCOMPARE(received.result, uint8_t{1});
  QCOMPARE(stream.getSize(), 0U);
}

void FileMessagesTests::fileOfferWithTarget_targetPastProtocolLimit_refusedWhereItStands()
{
  // a target that claims more than the protocol tools ever read is refused
  // before its body, and the stream is left unusable for this message
  LoopStream stream;
  stream.push(std::string(16, '\0') + word(PROTOCOL_MAX_STRING_LENGTH + 1));
  stream.push(payload(FileAcceptMsg{7, 2, 0}));

  FileTargetedOfferMsg offer;
  expectRefusedAtOnce([&] { decode(stream, offer); }, "decode(stream, offer)");
  QVERIFY(offer.targetName.empty());
}

void FileMessagesTests::fileAccept_newResultCodes_roundTrip()
{
  // 6 no-target, 7 declined, 8 asked: same format, one byte of result each
  for (const uint8_t result : {AnswerNoTarget, AnswerDeclined, AnswerAsked}) {
    FileAcceptMsg sent;
    sent.transferId = 9;
    sent.result = result;
    sent.credit = 16;

    LoopStream stream;
    encode(stream, sent);
    QCOMPARE(stream.getSize(), 4U + 4U + 1U + 2U);

    stream.consume(4); // the caller reads the code before the payload
    FileAcceptMsg received;
    decode(stream, received);
    QCOMPARE(received.transferId, 9U);
    QCOMPARE(received.result, result);
    QCOMPARE(received.credit, uint16_t{16});
  }
}

QTEST_MAIN(FileMessagesTests)
#include "FileMessagesTests.moc"
