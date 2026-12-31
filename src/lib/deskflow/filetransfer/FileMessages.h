/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "deskflow/DeskflowException.h"
#include "io/IStream.h"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace deskflow::filetransfer {

/**
 * @brief Message codes and payload formats of the file transfer protocol.
 *
 * The first four bytes are the code; the rest is the payload format used with
 * ProtocolUtil. Multibyte integers are in network byte order and strings carry
 * a four byte length prefix.
 */
/** FTOF: offer a file to the peer. */
extern const char *const kMsgFFileOffer;
/** FTOF: offer a file to a named peer, as the proxies of 1.11 carry it. */
extern const char *const kMsgFFileOfferTargeted;
/** FTAR: answer an offer with a result and a window credit. */
extern const char *const kMsgFFileAccept;
/** FTLQ: request the list of screens; no payload. */
extern const char *const kMsgFFileQuery;
/** FTLI: the list of screens. */
extern const char *const kMsgFFileList;
/** FTLX: the list of screens with their cells, as the proxies of 1.11 carry it. */
extern const char *const kMsgFFileListCells;
/** FSWP: pause edge switching for a lease in seconds. */
extern const char *const kMsgFSwitchPause;
/** FTAU: window credit update for a transfer. */
extern const char *const kMsgFWindowUpdate;
/** FTCL: cancel a transfer with a reason. */
extern const char *const kMsgFFileCancel;
/** FTCH: one data chunk of a transfer. */
extern const char *const kMsgFFileChunk;
/** FTAK: confirm a chunk was received and written. */
extern const char *const kMsgFFileAck;
/** FTEN: end of the data with a digest. */
extern const char *const kMsgFFileDataEnd;
/** FTDN: the result of a transfer with the final name. */
extern const char *const kMsgFFileResult;

/**
 * @brief FileOfferMsg offers a file to the peer; the size is split in two
 * words, high first, so the full 64 bit range is covered.
 *
 * targetName is the screen the file is for: empty for the peer itself. Only
 * the proxies of 1.11 carry it on the wire; a 1.10 offer always leaves it
 * empty, and the endpoints of a connection never look at it.
 */
struct FileOfferMsg
{
  uint32_t transferId = 0;
  uint32_t sizeHigh = 0;
  uint32_t sizeLow = 0;
  std::string fileName;
  std::string targetName;
};

/**
 * @brief FileTargetedOfferMsg offers a file to the computer named by the
 * target, as the proxies of 1.11 carry FTOF. An empty target means the peer
 * itself. The target is a screen name in UTF-8, at most MaxListNameBytes
 * bytes; decode refuses an overlong one as any other broken limit, with the
 * stream left at the start of the next message.
 */
struct FileTargetedOfferMsg
{
  uint32_t transferId = 0;
  uint32_t sizeHigh = 0;
  uint32_t sizeLow = 0;
  std::string fileName;
  std::string targetName;
};

/**
 * @brief FileAcceptMsg answers an offer with a result and a window credit.
 */
struct FileAcceptMsg
{
  uint32_t transferId = 0;
  uint8_t result = 0;
  uint16_t credit = 0;
};

/**
 * @brief FileQueryMsg asks for the list of screens; it has no payload.
 */
struct FileQueryMsg
{
};

/**
 * @brief MaxFileNameBytes is the highest byte length of a file name in an
 * offer.
 */
constexpr uint32_t MaxFileNameBytes = 255;

/**
 * @brief MaxListCount is the highest number of screen names in a file list.
 */
constexpr uint16_t MaxListCount = 64;

/**
 * @brief MaxListNameBytes is the highest byte length of one screen name in a
 * file list.
 */
constexpr uint32_t MaxListNameBytes = 255;

/**
 * @brief MaxCellOffset is the largest distance, in columns or rows, the list
 * of a 1.11 peer names between a computer and the sender's primary.
 */
constexpr uint8_t MaxCellOffset = 8;

/**
 * @brief FileCell is where a computer is in a layout, in columns and rows
 * relative to the primary; located is false when the sender knows no place.
 */
struct FileCell
{
  int8_t col = 0;
  int8_t row = 0;
  bool located = false;

  bool operator==(const FileCell &) const = default;
};

/**
 * @brief FileListMsg answers a query; count must be at most MaxListCount and
 * must equal the number of names, each at most MaxListNameBytes bytes.
 *
 * cells and selfCell are carried by FTLX, the list of 1.11 peers only. cells
 * is empty or has one entry per name; selfCell is where the receiver is.
 */
struct FileListMsg
{
  uint16_t count = 0;
  uint8_t edgeMask = 0;
  std::vector<std::string> names;
  std::vector<FileCell> cells;
  FileCell selfCell;
};

/**
 * @brief SwitchPauseMsg asks the peer to pause edge switching for a number of
 * seconds.
 */
struct SwitchPauseMsg
{
  uint16_t leaseSeconds = 0;
};

/**
 * @brief WindowUpdateMsg updates the window credit of a running transfer.
 */
struct WindowUpdateMsg
{
  uint32_t transferId = 0;
  uint16_t credit = 0;
};

/**
 * @brief FileCancelMsg cancels a transfer with a reason.
 */
struct FileCancelMsg
{
  uint32_t transferId = 0;
  uint8_t reason = 0;
};

/**
 * @brief MaxSkippedListBytes bounds the list names and their length prefixes.
 */
constexpr uint32_t MaxSkippedListBytes = 1024 * 1024;

/**
 * @brief BadFileMessageException marks a message that broke a limit of the
 * protocol and has been consumed to its end: the stream is where the next
 * message starts, so the caller drops the message and goes on. A
 * BadClientException of any other type leaves the stream unusable.
 */
class BadFileMessageException : public BadClientException
{
public:
  using BadClientException::BadClientException;
};

/**
 * @brief MaxChunkBytes is the highest byte length of a chunk body.
 */
constexpr uint32_t MaxChunkBytes = 8192;

/**
 * @brief DigestBytes is the exact byte length of the digest that ends the
 * data of a transfer.
 */
constexpr uint32_t DigestBytes = 32;

/**
 * @brief FileChunkMsg carries one chunk of raw file bytes; the body holds at
 * most MaxChunkBytes bytes.
 */
struct FileChunkMsg
{
  uint32_t transferId = 0;
  uint32_t chunkIndex = 0;
  std::string data;
};

/**
 * @brief FileAckMsg confirms that a chunk was received and written.
 */
struct FileAckMsg
{
  uint32_t transferId = 0;
  uint32_t chunkIndex = 0;
};

/**
 * @brief FileDataEndMsg ends the data; the digest holds exactly DigestBytes
 * bytes.
 */
struct FileDataEndMsg
{
  uint32_t transferId = 0;
  uint32_t chunkCount = 0;
  std::vector<uint8_t> digest;
};

/**
 * @brief FileResultMsg reports that the transfer landed with the final name,
 * or that it failed with a status code.
 */
struct FileResultMsg
{
  uint32_t transferId = 0;
  uint8_t status = 0;
  std::string fileName;
};

/**
 * @brief splitFileSize splits a size into its high and low 32 bit words.
 */
constexpr std::pair<uint32_t, uint32_t> splitFileSize(uint64_t size)
{
  return {static_cast<uint32_t>(size >> 32), static_cast<uint32_t>(size)};
}

/**
 * @brief joinFileSize is the inverse of splitFileSize.
 */
constexpr uint64_t joinFileSize(uint32_t high, uint32_t low)
{
  return (static_cast<uint64_t>(high) << 32) | low;
}

/**
 * @brief encode writes the four byte code followed by the payload of a message.
 * Strings are written as raw UTF-8 bytes with their length unchecked.
 */

void encode(deskflow::IStream &stream, const FileOfferMsg &msg);
void encode(deskflow::IStream &stream, const FileTargetedOfferMsg &msg);
void encode(deskflow::IStream &stream, const FileAcceptMsg &msg);
void encode(deskflow::IStream &stream, const FileQueryMsg &msg);
void encode(deskflow::IStream &stream, const FileListMsg &msg);
void encode(deskflow::IStream &stream, const SwitchPauseMsg &msg);
void encode(deskflow::IStream &stream, const WindowUpdateMsg &msg);
void encode(deskflow::IStream &stream, const FileCancelMsg &msg);
void encode(deskflow::IStream &stream, const FileChunkMsg &msg);
void encode(deskflow::IStream &stream, const FileAckMsg &msg);
void encode(deskflow::IStream &stream, const FileDataEndMsg &msg);
void encode(deskflow::IStream &stream, const FileResultMsg &msg);

/**
 * @brief decode reads the payload of a message into a struct.
 *
 * The caller has already read the four byte code and matched it, so the stream
 * must be positioned at the first payload byte; decode never reads the code.
 * A payload that ends early throws IOEndOfStreamException or BadClientException.
 * A payload that breaks a business limit throws BadFileMessageException only
 * after it has been consumed to its end. This includes limits on the list
 * count, list and file name lengths, chunk length, and digest length. A length
 * above PROTOCOL_MAX_STRING_LENGTH or beyond the remaining list budget is
 * rejected with BadClientException before reading the offending body. Strings
 * are raw UTF-8 bytes.
 */
/**
 * decode(FileOfferMsg) reads the file name itself so that its length is checked
 * against MaxFileNameBytes; encode writes the name unchecked.
 * decode(FileResultMsg) reads the final name the same way.
 */
void decode(deskflow::IStream &stream, FileOfferMsg &msg);
void decode(deskflow::IStream &stream, FileTargetedOfferMsg &msg);
void decode(deskflow::IStream &stream, FileAcceptMsg &msg);
void decode(deskflow::IStream &stream, FileQueryMsg &msg);
void decode(deskflow::IStream &stream, FileListMsg &msg);

/**
 * @brief The list with cells, FTLX: after the head of FTLI comes the number of
 * cells, then each as the index of its name (count for the receiver itself)
 * and its column and row, each by MaxCellOffset. Only 1.11 peers write it.
 */
void encodeListWithCells(deskflow::IStream &stream, const FileListMsg &msg);
void decodeListWithCells(deskflow::IStream &stream, FileListMsg &msg);
void decode(deskflow::IStream &stream, SwitchPauseMsg &msg);
void decode(deskflow::IStream &stream, WindowUpdateMsg &msg);
void decode(deskflow::IStream &stream, FileCancelMsg &msg);
void decode(deskflow::IStream &stream, FileChunkMsg &msg);
void decode(deskflow::IStream &stream, FileAckMsg &msg);
void decode(deskflow::IStream &stream, FileDataEndMsg &msg);
void decode(deskflow::IStream &stream, FileResultMsg &msg);

} // namespace deskflow::filetransfer
