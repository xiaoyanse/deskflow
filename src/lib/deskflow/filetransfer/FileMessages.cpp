/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/filetransfer/FileMessages.h"

#include "deskflow/DeskflowException.h"
#include "deskflow/ProtocolTypes.h"
#include "deskflow/ProtocolUtil.h"
#include "io/IOException.h"

#include <algorithm>
#include <string>
#include <utility>

namespace deskflow::filetransfer {

const char *const kMsgFFileOffer = "FTOF%4i%4i%4i%s";
const char *const kMsgFFileOfferTargeted = "FTOF%4i%4i%4i%s%s";
const char *const kMsgFFileAccept = "FTAR%4i%1i%2i";
const char *const kMsgFFileQuery = "FTLQ";
const char *const kMsgFFileList = "FTLI%2i%1i";
const char *const kMsgFFileListCells = "FTLX%2i%1i%2i";

const char *const kMsgFSwitchPause = "FSWP%2i";
const char *const kMsgFWindowUpdate = "FTAU%4i%2i";
const char *const kMsgFFileCancel = "FTCL%4i%1i";
const char *const kMsgFFileChunk = "FTCH%4i%4i%2i";
const char *const kMsgFFileAck = "FTAK%4i%4i";
const char *const kMsgFFileDataEnd = "FTEN%4i%4i%1I";
const char *const kMsgFFileResult = "FTDN%4i%1i%s";

namespace {

/**
 * @brief payload returns the format of a message without its four byte code.
 */
const char *payload(const char *msg)
{
  return msg + 4;
}

/**
 * @brief requireRead turns a failed ProtocolUtil::readf into an exception.
 */
void requireRead(bool ok)
{
  if (!ok) {
    throw IOEndOfStreamException();
  }
}

/**
 * @brief readExact reads size bytes into buffer, failing at the end of stream.
 */
void readExact(deskflow::IStream &stream, std::string &buffer, uint32_t size)
{
  buffer.assign(size, '\0');
  uint32_t done = 0;
  while (done < size) {
    const uint32_t n = stream.read(buffer.data() + done, size - done);
    if (n == 0) {
      throw IOEndOfStreamException();
    }
    done += n;
  }
}

/**
 * @brief be32 reads a four byte value in network byte order.
 */
uint32_t be32(const std::string &bytes)
{
  return static_cast<uint32_t>(static_cast<uint8_t>(bytes[0])) << 24 |
         static_cast<uint32_t>(static_cast<uint8_t>(bytes[1])) << 16 |
         static_cast<uint32_t>(static_cast<uint8_t>(bytes[2])) << 8 | static_cast<uint8_t>(bytes[3]);
}

/**
 * @brief readHeader reads four bytes; false if the input ends first.
 */
bool readHeader(deskflow::IStream &stream, std::string &bytes, uint32_t size)
{
  try {
    readExact(stream, bytes, size);
  } catch (const IOEndOfStreamException &) {
    return false;
  }
  return true;
}

/**
 * @brief skip discards size bytes; false if the input ends first.
 */
bool skip(deskflow::IStream &stream, uint32_t size)
{
  char buffer[4096];
  while (size > 0) {
    const uint32_t n = stream.read(buffer, std::min(size, static_cast<uint32_t>(sizeof(buffer))));
    if (n == 0) {
      return false;
    }
    size -= n;
  }
  return true;
}

void discard(deskflow::IStream &stream, uint32_t length, const char *what)
{
  if (length > PROTOCOL_MAX_STRING_LENGTH || !skip(stream, length)) {
    throw BadClientException(what);
  }
}

void refuseOverlong(deskflow::IStream &stream, uint32_t length, const char *what)
{
  discard(stream, length, what);
  throw BadFileMessageException(what);
}

uint32_t readListNameLength(deskflow::IStream &stream, uint32_t &budget)
{
  constexpr uint32_t prefixSize = 4;
  std::string prefix;
  if (budget < prefixSize || !readHeader(stream, prefix, prefixSize)) {
    throw BadClientException("Incomplete or over-budget file list");
  }
  budget -= prefixSize;
  const uint32_t length = be32(prefix);
  if (length > PROTOCOL_MAX_STRING_LENGTH || length > budget) {
    throw BadClientException("File list exceeds limit");
  }
  budget -= length;
  return length;
}

/**
 * @brief readShortString reads the length prefix and then the bytes of a string
 * whose length has a limit, refusing an overlong one after it has been consumed.
 * The protocol tools have no such check, so the length is read directly.
 */
void readShortString(deskflow::IStream &stream, std::string &text, uint32_t limit, const char *what)
{
  std::string prefix;
  readExact(stream, prefix, 4);
  const uint32_t length = be32(prefix);
  if (length > limit) {
    refuseOverlong(stream, length, what);
  }

  readExact(stream, text, length);
}

} // namespace

void encode(deskflow::IStream &stream, const FileOfferMsg &msg)
{
  auto fileName = msg.fileName;
  ProtocolUtil::writef(&stream, kMsgFFileOffer, msg.transferId, msg.sizeHigh, msg.sizeLow, &fileName);
}

void decode(deskflow::IStream &stream, FileOfferMsg &msg)
{
  const bool ok = ProtocolUtil::readf(&stream, "%4i%4i%4i", &msg.transferId, &msg.sizeHigh, &msg.sizeLow);
  requireRead(ok);
  readShortString(stream, msg.fileName, MaxFileNameBytes, "File name exceeds limit");
}

void encode(deskflow::IStream &stream, const FileTargetedOfferMsg &msg)
{
  auto fileName = msg.fileName;
  auto targetName = msg.targetName;
  ProtocolUtil::writef(
      &stream, kMsgFFileOfferTargeted, msg.transferId, msg.sizeHigh, msg.sizeLow, &fileName, &targetName
  );
}

void decode(deskflow::IStream &stream, FileTargetedOfferMsg &msg)
{
  const bool ok = ProtocolUtil::readf(&stream, "%4i%4i%4i", &msg.transferId, &msg.sizeHigh, &msg.sizeLow);
  requireRead(ok);
  readShortString(stream, msg.fileName, MaxFileNameBytes, "File name exceeds limit");
  readShortString(stream, msg.targetName, MaxListNameBytes, "Target name exceeds limit");
}

void encode(deskflow::IStream &stream, const FileAcceptMsg &msg)
{
  ProtocolUtil::writef(
      &stream, kMsgFFileAccept, msg.transferId, static_cast<uint32_t>(msg.result), static_cast<uint32_t>(msg.credit)
  );
}

void decode(deskflow::IStream &stream, FileAcceptMsg &msg)
{
  const bool ok = ProtocolUtil::readf(&stream, payload(kMsgFFileAccept), &msg.transferId, &msg.result, &msg.credit);
  requireRead(ok);
}

void encode(deskflow::IStream &stream, const FileQueryMsg &)
{
  ProtocolUtil::writef(&stream, kMsgFFileQuery);
}

void decode(deskflow::IStream &, FileQueryMsg &)
{
}

namespace {

//! One cell of FTLX: the index of its name, then its column and row.
constexpr const char *const kMsgFFileCell = "%1i%1i%1i";

/**
 * @brief writeListNames writes the names of a list, each with its length.
 */
void writeListNames(deskflow::IStream &stream, std::vector<std::string> names)
{
  for (auto &name : names) {
    ProtocolUtil::writef(&stream, "%s", &name);
  }
}

/**
 * @brief readListNames reads the names of a list into msg, to the end of the
 * message; true when the count or a name broke a limit.
 */
bool readListNames(deskflow::IStream &stream, FileListMsg &msg)
{
  bool invalid = msg.count > MaxListCount;
  uint32_t budget = MaxSkippedListBytes;
  msg.names.clear();
  if (!invalid) {
    msg.names.reserve(msg.count);
  }
  for (uint32_t i = 0; i < msg.count; ++i) {
    const uint32_t length = readListNameLength(stream, budget);
    invalid = invalid || length > MaxListNameBytes;
    if (invalid) {
      discard(stream, length, "Incomplete file list name");
    } else {
      std::string name;
      readExact(stream, name, length);
      msg.names.push_back(std::move(name));
    }
  }
  return invalid;
}

} // namespace

void encode(deskflow::IStream &stream, const FileListMsg &msg)
{
  ProtocolUtil::writef(&stream, kMsgFFileList, static_cast<uint32_t>(msg.count), static_cast<uint32_t>(msg.edgeMask));
  writeListNames(stream, msg.names);
}

void decode(deskflow::IStream &stream, FileListMsg &msg)
{
  const bool ok = ProtocolUtil::readf(&stream, payload(kMsgFFileList), &msg.count, &msg.edgeMask);
  requireRead(ok);
  msg.cells.clear();
  msg.selfCell = FileCell();
  if (readListNames(stream, msg)) {
    throw BadFileMessageException("File list count or name exceeds limit");
  }
}

void encodeListWithCells(deskflow::IStream &stream, const FileListMsg &msg)
{
  std::vector<std::pair<uint32_t, FileCell>> cells;
  for (size_t i = 0; i < msg.cells.size() && i < msg.names.size(); ++i) {
    if (msg.cells[i].located) {
      cells.emplace_back(static_cast<uint32_t>(i), msg.cells[i]);
    }
  }
  if (msg.selfCell.located) {
    cells.emplace_back(msg.count, msg.selfCell);
  }
  ProtocolUtil::writef(
      &stream, kMsgFFileListCells, static_cast<uint32_t>(msg.count), static_cast<uint32_t>(msg.edgeMask),
      static_cast<uint32_t>(cells.size())
  );
  for (const auto &cell : cells) {
    // the protocol tools have unsigned bytes only, so the offsets are centred
    ProtocolUtil::writef(
        &stream, kMsgFFileCell, cell.first, static_cast<uint32_t>(cell.second.col + MaxCellOffset),
        static_cast<uint32_t>(cell.second.row + MaxCellOffset)
    );
  }
  writeListNames(stream, msg.names);
}

void decodeListWithCells(deskflow::IStream &stream, FileListMsg &msg)
{
  uint16_t cellCount = 0;
  const bool ok = ProtocolUtil::readf(&stream, payload(kMsgFFileListCells), &msg.count, &msg.edgeMask, &cellCount);
  requireRead(ok);

  bool invalid = msg.count > MaxListCount || cellCount > static_cast<uint32_t>(msg.count) + 1;
  msg.cells.assign(invalid ? 0 : msg.count, FileCell());
  msg.selfCell = FileCell();
  for (uint16_t i = 0; i < cellCount; ++i) {
    uint8_t index = 0;
    uint8_t col = 0;
    uint8_t row = 0;
    requireRead(ProtocolUtil::readf(&stream, kMsgFFileCell, &index, &col, &row));
    const bool beyond = index > msg.count || col > 2 * MaxCellOffset || row > 2 * MaxCellOffset;
    const bool taken = !invalid && !beyond && (index == msg.count ? msg.selfCell.located : msg.cells[index].located);
    if (beyond || taken) {
      invalid = true;
    }
    if (!invalid) {
      FileCell cell{static_cast<int8_t>(col - MaxCellOffset), static_cast<int8_t>(row - MaxCellOffset), true};
      if (index == msg.count) {
        msg.selfCell = cell;
      } else {
        msg.cells[index] = cell;
      }
    }
  }
  invalid = readListNames(stream, msg) || invalid;
  if (invalid) {
    throw BadFileMessageException("File list count, name or cell exceeds limit");
  }
}

void encode(deskflow::IStream &stream, const SwitchPauseMsg &msg)
{
  ProtocolUtil::writef(&stream, kMsgFSwitchPause, static_cast<uint32_t>(msg.leaseSeconds));
}

void decode(deskflow::IStream &stream, SwitchPauseMsg &msg)
{
  const bool ok = ProtocolUtil::readf(&stream, payload(kMsgFSwitchPause), &msg.leaseSeconds);
  requireRead(ok);
}

void encode(deskflow::IStream &stream, const WindowUpdateMsg &msg)
{
  ProtocolUtil::writef(&stream, kMsgFWindowUpdate, msg.transferId, static_cast<uint32_t>(msg.credit));
}

void decode(deskflow::IStream &stream, WindowUpdateMsg &msg)
{
  const bool ok = ProtocolUtil::readf(&stream, payload(kMsgFWindowUpdate), &msg.transferId, &msg.credit);
  requireRead(ok);
}

void encode(deskflow::IStream &stream, const FileCancelMsg &msg)
{
  ProtocolUtil::writef(&stream, kMsgFFileCancel, msg.transferId, static_cast<uint32_t>(msg.reason));
}

void decode(deskflow::IStream &stream, FileCancelMsg &msg)
{
  const bool ok = ProtocolUtil::readf(&stream, payload(kMsgFFileCancel), &msg.transferId, &msg.reason);
  requireRead(ok);
}

void encode(deskflow::IStream &stream, const FileChunkMsg &msg)
{
  // The chunk body has no format of its own; the header carries its length.
  ProtocolUtil::writef(&stream, kMsgFFileChunk, msg.transferId, msg.chunkIndex, static_cast<uint32_t>(msg.data.size()));
  stream.write(msg.data.data(), static_cast<uint32_t>(msg.data.size()));
}

void decode(deskflow::IStream &stream, FileChunkMsg &msg)
{
  uint16_t bodyLength = 0;
  const bool ok = ProtocolUtil::readf(&stream, "%4i%4i%2i", &msg.transferId, &msg.chunkIndex, &bodyLength);
  requireRead(ok);

  if (bodyLength > MaxChunkBytes) {
    refuseOverlong(stream, bodyLength, "Chunk body exceeds limit");
  }

  readExact(stream, msg.data, bodyLength);
}

void encode(deskflow::IStream &stream, const FileAckMsg &msg)
{
  ProtocolUtil::writef(&stream, kMsgFFileAck, msg.transferId, msg.chunkIndex);
}

void decode(deskflow::IStream &stream, FileAckMsg &msg)
{
  const bool ok = ProtocolUtil::readf(&stream, payload(kMsgFFileAck), &msg.transferId, &msg.chunkIndex);
  requireRead(ok);
}

void encode(deskflow::IStream &stream, const FileDataEndMsg &msg)
{
  auto digest = msg.digest;
  ProtocolUtil::writef(&stream, kMsgFFileDataEnd, msg.transferId, msg.chunkCount, &digest);
}

void decode(deskflow::IStream &stream, FileDataEndMsg &msg)
{
  const bool ok =
      ProtocolUtil::readf(&stream, payload(kMsgFFileDataEnd), &msg.transferId, &msg.chunkCount, &msg.digest);
  requireRead(ok);

  if (msg.digest.size() != DigestBytes) {
    throw BadFileMessageException("Digest length is wrong");
  }
}

void encode(deskflow::IStream &stream, const FileResultMsg &msg)
{
  auto fileName = msg.fileName;
  ProtocolUtil::writef(&stream, kMsgFFileResult, msg.transferId, static_cast<uint32_t>(msg.status), &fileName);
}

void decode(deskflow::IStream &stream, FileResultMsg &msg)
{
  // The name is read apart so that its length is checked before any byte.
  const bool ok = ProtocolUtil::readf(&stream, "%4i%1i", &msg.transferId, &msg.status);
  requireRead(ok);
  readShortString(stream, msg.fileName, MaxFileNameBytes, "Final name exceeds limit");
}

} // namespace deskflow::filetransfer
