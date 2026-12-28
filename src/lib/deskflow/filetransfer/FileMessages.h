/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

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
/** FTAR: answer an offer with a result and a window credit. */
extern const char *const kMsgFFileAccept;
/** FTLQ: request the list of screens; no payload. */
extern const char *const kMsgFFileQuery;
/** FTLI: the list of screens. */
extern const char *const kMsgFFileList;
/** FSWP: pause edge switching for a lease in seconds. */
extern const char *const kMsgFSwitchPause;
/** FTAU: window credit update for a transfer. */
extern const char *const kMsgFWindowUpdate;
/** FTCL: cancel a transfer with a reason. */
extern const char *const kMsgFFileCancel;

/**
 * @brief FileOfferMsg offers a file to the peer; the size is split in two
 * words, high first, so the full 64 bit range is covered.
 */
struct FileOfferMsg
{
  uint32_t transferId = 0;
  uint32_t sizeHigh = 0;
  uint32_t sizeLow = 0;
  std::string fileName;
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
 * @brief FileListMsg answers a query; count must be at most MaxListCount and
 * must equal the number of names, each at most MaxListNameBytes bytes.
 */
struct FileListMsg
{
  uint16_t count = 0;
  uint8_t edgeMask = 0;
  std::vector<std::string> names;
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
void encode(deskflow::IStream &stream, const FileAcceptMsg &msg);
void encode(deskflow::IStream &stream, const FileQueryMsg &msg);
void encode(deskflow::IStream &stream, const FileListMsg &msg);
void encode(deskflow::IStream &stream, const SwitchPauseMsg &msg);
void encode(deskflow::IStream &stream, const WindowUpdateMsg &msg);
void encode(deskflow::IStream &stream, const FileCancelMsg &msg);

/**
 * @brief decode reads the payload of a message into a struct.
 *
 * The caller has already read the four byte code and matched it, so the stream
 * must be positioned at the first payload byte; decode never reads the code.
 * A payload that ends early throws IOEndOfStreamException and leaves the
 * struct partly filled. A file list that breaks a limit is a bad message and
 * throws BadClientException without reading further: a count above
 * MaxListCount, a list name longer than MaxListNameBytes, or an offered file
 * name longer than MaxFileNameBytes. Other strings are read as the protocol
 * tools do, without a length check. Strings are raw UTF-8 bytes.
 */
/**
 * decode(FileOfferMsg) reads the file name itself so that its length is checked
 * against MaxFileNameBytes; encode writes the name unchecked.
 */
void decode(deskflow::IStream &stream, FileOfferMsg &msg);
void decode(deskflow::IStream &stream, FileAcceptMsg &msg);
void decode(deskflow::IStream &stream, FileQueryMsg &msg);
void decode(deskflow::IStream &stream, FileListMsg &msg);
void decode(deskflow::IStream &stream, SwitchPauseMsg &msg);
void decode(deskflow::IStream &stream, WindowUpdateMsg &msg);
void decode(deskflow::IStream &stream, FileCancelMsg &msg);

} // namespace deskflow::filetransfer
