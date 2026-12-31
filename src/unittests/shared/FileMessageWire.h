/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "MemoryStream.h"

#include "deskflow/ProtocolTypes.h"
#include "deskflow/ProtocolUtil.h"
#include "deskflow/filetransfer/FileMessages.h"

#include <QTest>

#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <variant>
#include <vector>

//! Test support code; not part of any shipped library.
namespace deskflow::test {

using filetransfer::FileAcceptMsg;
using filetransfer::FileAckMsg;
using filetransfer::FileCancelMsg;
using filetransfer::FileChunkMsg;
using filetransfer::FileDataEndMsg;
using filetransfer::FileListMsg;
using filetransfer::FileOfferMsg;
using filetransfer::FileQueryMsg;
using filetransfer::FileResultMsg;
using filetransfer::MaxChunkBytes;
using filetransfer::MaxFileNameBytes;
using filetransfer::MaxListCount;
using filetransfer::MaxListNameBytes;
using filetransfer::SwitchPauseMsg;
using filetransfer::WindowUpdateMsg;

/**
 * @brief WireStream is a MemoryStream that keeps what is written to it.
 */
class WireStream : public MemoryStream
{
public:
  void write(const void *buffer, uint32_t n) override
  {
    push(std::string(static_cast<const char *>(buffer), n));
  }

  //! Everything written and not yet read, in arrival order.
  std::string takeWritten()
  {
    std::string bytes;
    while (isReady()) {
      char buffer[64];
      const auto n = read(buffer, sizeof(buffer));
      bytes.append(buffer, n);
    }
    return bytes;
  }
};

/**
 * @brief message returns \p msg as the project's own encoder writes it, code
 * included.  Strings go in unchecked, so a message that breaks a limit is
 * built the same way, as a bad peer would send it.
 */
template <typename Message> std::string message(const Message &msg)
{
  WireStream stream;
  filetransfer::encode(stream, msg);
  return stream.takeWritten();
}

//! A message written with the protocol tools: \p format and its arguments.
template <typename... Args> std::string toolMessage(const char *format, const Args &...args)
{
  WireStream stream;
  ProtocolUtil::writef(&stream, format, args...);
  return stream.takeWritten();
}

//! The shape message, which both sides parse and answer with an event.
inline std::string infoMessage()
{
  return toolMessage(kMsgDInfo, 0, 0, 1024, 768, 0, 512, 384);
}

/**
 * The list of "alpha" and "beta" as it has been on the wire since 1.10, with
 * the mask 5: FTLI, the count of two bytes, the mask, then each name with
 * its length of four bytes. Written out byte by byte, not encoded, so that
 * what a proxy writes is compared with what it wrote before any change.
 */
inline std::string plainListBytes()
{
  return std::string("FTLI\x00\x02\x05", 7) +
         std::string(
             "\x00\x00\x00\x05"
             "alpha",
             9
         ) +
         std::string(
             "\x00\x00\x00\x04"
             "beta",
             8
         );
}

//! One cell of FTLX: the index of its name (the count for the receiver
//! itself), then its column and its row, each by eight.
using WireCell = std::array<uint8_t, 3>;

//! FTLX for \p names with \p cells and \p mask, byte by byte, as above.
inline std::string
listWithCellsBytes(uint8_t mask, const std::vector<WireCell> &cells, const std::vector<std::string> &names)
{
  std::string bytes = "FTLX";
  bytes.push_back('\x00');
  bytes.push_back(static_cast<char>(names.size()));
  bytes.push_back(static_cast<char>(mask));
  bytes.push_back('\x00');
  bytes.push_back(static_cast<char>(cells.size()));
  for (const auto &cell : cells) {
    bytes.append(cell.begin(), cell.end());
  }
  for (const auto &name : names) {
    const uint32_t length = static_cast<uint32_t>(name.size());
    for (int shift = 24; shift >= 0; shift -= 8) {
      bytes.push_back(static_cast<char>((length >> shift) & 0xff));
    }
    bytes += name;
  }
  return bytes;
}

//! One parsed message of any 1.10 code.
using AnyMessage = std::variant<
    FileOfferMsg, FileAcceptMsg, FileQueryMsg, FileListMsg, SwitchPauseMsg, WindowUpdateMsg, FileCancelMsg,
    FileChunkMsg, FileAckMsg, FileDataEndMsg, FileResultMsg>;

//! Position of a message type in AnyMessage.
enum class Kind : size_t
{
  Offer,
  Accept,
  Query,
  List,
  Pause,
  Update,
  Cancel,
  Chunk,
  Ack,
  DataEnd,
  Result
};

/**
 * @brief RecordingMessages is a message receiver that keeps every message it
 * is handed, in order.  \p Messages is the receiver interface of a proxy.
 */
template <typename Messages> class RecordingMessages : public Messages
{
public:
  template <typename Msg> void record(const Msg &msg)
  {
    m_received.emplace_back(msg);
  }

  void fileOffer(const FileOfferMsg &msg) override
  {
    record(msg);
  }
  void fileAccept(const FileAcceptMsg &msg) override
  {
    record(msg);
  }
  void fileQuery(const FileQueryMsg &msg) override
  {
    record(msg);
  }
  void fileList(const FileListMsg &msg) override
  {
    record(msg);
  }
  void switchPause(const SwitchPauseMsg &msg) override
  {
    record(msg);
  }
  void windowUpdate(const WindowUpdateMsg &msg) override
  {
    record(msg);
  }
  void fileCancel(const FileCancelMsg &msg) override
  {
    record(msg);
  }
  void fileChunk(const FileChunkMsg &msg) override
  {
    record(msg);
  }
  void fileAck(const FileAckMsg &msg) override
  {
    record(msg);
  }
  void fileDataEnd(const FileDataEndMsg &msg) override
  {
    record(msg);
  }
  void fileResult(const FileResultMsg &msg) override
  {
    record(msg);
  }

  const std::vector<AnyMessage> &received() const
  {
    return m_received;
  }

  //! The type of message \p i; the test fails when there is none.
  Kind kindOf(size_t i) const
  {
    return static_cast<Kind>(m_received.at(i).index());
  }

  //! Message \p i as type \p Msg, by its fields.
  template <typename Msg> const Msg &as(size_t i) const
  {
    return std::get<Msg>(m_received.at(i));
  }

private:
  std::vector<AnyMessage> m_received;
};

//! \p first immediately followed by \p second, as if they arrived together.
inline std::string followedBy(const std::string &first, const std::string &second)
{
  return first + second;
}

//! Every field of every message of goodMessages(), in order.
template <typename Messages> void checkGoodFields(const Messages &received)
{
  QCOMPARE(received.received().size(), static_cast<size_t>(11));
  QCOMPARE(received.kindOf(0), Kind::Offer);
  const auto &offer = received.template as<FileOfferMsg>(0);
  QCOMPARE(offer.transferId, 7u);
  QCOMPARE(offer.sizeHigh, 2u);
  QCOMPARE(offer.sizeLow, 0x01020304u);
  QCOMPARE(offer.fileName, std::string("notes.txt"));

  QCOMPARE(received.kindOf(1), Kind::Accept);
  const auto &accept = received.template as<FileAcceptMsg>(1);
  QCOMPARE(accept.transferId, 7u);
  QCOMPARE(accept.result, static_cast<uint8_t>(1));
  QCOMPARE(accept.credit, static_cast<uint16_t>(16));

  QCOMPARE(received.kindOf(2), Kind::Query);

  QCOMPARE(received.kindOf(3), Kind::List);
  const auto &list = received.template as<FileListMsg>(3);
  QCOMPARE(list.count, static_cast<uint16_t>(2));
  QCOMPARE(list.edgeMask, static_cast<uint8_t>(0x05));
  QCOMPARE(list.names, std::vector<std::string>({"alpha", "beta"}));

  QCOMPARE(received.kindOf(4), Kind::Pause);
  QCOMPARE(received.template as<SwitchPauseMsg>(4).leaseSeconds, static_cast<uint16_t>(30));

  QCOMPARE(received.kindOf(5), Kind::Update);
  const auto &update = received.template as<WindowUpdateMsg>(5);
  QCOMPARE(update.transferId, 7u);
  QCOMPARE(update.credit, static_cast<uint16_t>(0));

  QCOMPARE(received.kindOf(6), Kind::Cancel);
  const auto &cancel = received.template as<FileCancelMsg>(6);
  QCOMPARE(cancel.transferId, 7u);
  QCOMPARE(cancel.reason, static_cast<uint8_t>(2));

  QCOMPARE(received.kindOf(7), Kind::Chunk);
  const auto &chunk = received.template as<FileChunkMsg>(7);
  QCOMPARE(chunk.transferId, 7u);
  QCOMPARE(chunk.chunkIndex, 3u);
  QCOMPARE(chunk.data, std::string("abcde"));

  QCOMPARE(received.kindOf(8), Kind::Ack);
  const auto &ack = received.template as<FileAckMsg>(8);
  QCOMPARE(ack.transferId, 7u);
  QCOMPARE(ack.chunkIndex, 3u);

  QCOMPARE(received.kindOf(9), Kind::DataEnd);
  const auto &end = received.template as<FileDataEndMsg>(9);
  QCOMPARE(end.transferId, 7u);
  QCOMPARE(end.chunkCount, 4u);
  QCOMPARE(end.digest.size(), filetransfer::DigestBytes);
  QCOMPARE(end.digest.front(), static_cast<uint8_t>(0));
  QCOMPARE(end.digest.back(), static_cast<uint8_t>(31));

  QCOMPARE(received.kindOf(10), Kind::Result);
  const auto &result = received.template as<FileResultMsg>(10);
  QCOMPARE(result.transferId, 7u);
  QCOMPARE(result.status, static_cast<uint8_t>(0));
  QCOMPARE(result.fileName, std::string("notes (1).txt"));
}

//! A message on the wire with the type it must be parsed as.
struct Sample
{
  const char *name; ///< For reports
  std::string bytes;
  Kind kind; ///< Kind::Cancel for a bad message, which is dropped
};

//! A message that breaks a limit of the protocol, as a bad peer sends it.
inline std::string overlong(size_t size)
{
  return std::string(size, 'x');
}

//! One valid message of every 1.10 code.
inline std::vector<Sample> goodMessages()
{
  std::vector<uint8_t> digest(filetransfer::DigestBytes);
  for (size_t i = 0; i < digest.size(); ++i) {
    digest[i] = static_cast<uint8_t>(i);
  }
  return {
      {"offer", message(FileOfferMsg{7, 2, 0x01020304u, "notes.txt"}), Kind::Offer},
      {"accept", message(FileAcceptMsg{7, 1, 16}), Kind::Accept},
      {"query", message(FileQueryMsg{}), Kind::Query},
      {"list", message(FileListMsg{2, 0x05, {"alpha", "beta"}}), Kind::List},
      {"pause", message(SwitchPauseMsg{30}), Kind::Pause},
      {"update", message(WindowUpdateMsg{7, 0}), Kind::Update},
      {"cancel", message(FileCancelMsg{7, 2}), Kind::Cancel},
      {"chunk", message(FileChunkMsg{7, 3, "abcde"}), Kind::Chunk},
      {"ack", message(FileAckMsg{7, 3}), Kind::Ack},
      {"data end", message(FileDataEndMsg{7, 4, digest}), Kind::DataEnd},
      {"result", message(FileResultMsg{7, 0, "notes (1).txt"}), Kind::Result},
  };
}

//! A file message that breaks a limit: the code is known, so it must be
//! consumed to its end and dropped without a disconnect.
inline std::vector<Sample> badMessages()
{
  std::vector<uint8_t> shortDigest(filetransfer::DigestBytes - 1, 0xab);
  std::vector<uint8_t> longDigest(filetransfer::DigestBytes + 1, 0xcd);
  std::string listCount;
  listCount +=
      toolMessage(filetransfer::kMsgFFileList, static_cast<uint32_t>(MaxListCount + 1), static_cast<uint32_t>(0));
  for (int i = 0; i <= MaxListCount; ++i) {
    const std::string name = "peer";
    listCount += toolMessage("%s", &name);
  }
  std::string listName;
  listName += toolMessage(filetransfer::kMsgFFileList, static_cast<uint32_t>(2), static_cast<uint32_t>(0));
  const std::string shortName = "peer";
  listName += toolMessage("%s", &shortName);
  const std::string longName = overlong(MaxListNameBytes + 1);
  listName += toolMessage("%s", &longName);
  return {
      {"overlong file name", message(FileOfferMsg{7, 1, 2, overlong(MaxFileNameBytes + 1)}), Kind::Cancel},
      {"overlong final name", message(FileResultMsg{7, 0, overlong(MaxFileNameBytes + 1)}), Kind::Cancel},
      {"overlong chunk body", message(FileChunkMsg{7, 1, overlong(MaxChunkBytes + 1)}), Kind::Cancel},
      {"list count over the limit", listCount, Kind::Cancel},
      {"overlong list name", listName, Kind::Cancel},
      {"digest one byte short", message(FileDataEndMsg{7, 4, shortDigest}), Kind::Cancel},
      {"digest one byte long", message(FileDataEndMsg{7, 4, longDigest}), Kind::Cancel},
  };
}

} // namespace deskflow::test
