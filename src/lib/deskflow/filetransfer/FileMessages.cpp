/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/filetransfer/FileMessages.h"

#include "deskflow/DeskflowException.h"
#include "deskflow/ProtocolUtil.h"
#include "io/IOException.h"

#include <string>
#include <utility>

namespace deskflow::filetransfer {

const char *const kMsgFFileOffer = "FTOF%4i%4i%4i%s";
const char *const kMsgFFileAccept = "FTAR%4i%1i%2i";
const char *const kMsgFFileQuery = "FTLQ";
const char *const kMsgFFileList = "FTLI%2i%1i";
const char *const kMsgFSwitchPause = "FSWP%2i";
const char *const kMsgFWindowUpdate = "FTAU%4i%2i";
const char *const kMsgFFileCancel = "FTCL%4i%1i";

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
 * @brief readShortString reads the length prefix and then the bytes of a string
 * whose length has a limit, refusing an overlong one before any byte is read.
 * The protocol tools have no such check, so the length is read directly.
 */
void readShortString(deskflow::IStream &stream, std::string &text, uint32_t limit, const char *what)
{
  std::string prefix;
  readExact(stream, prefix, 4);
  const auto length = static_cast<uint32_t>(static_cast<uint8_t>(prefix[0])) << 24 |
                      static_cast<uint32_t>(static_cast<uint8_t>(prefix[1])) << 16 |
                      static_cast<uint32_t>(static_cast<uint8_t>(prefix[2])) << 8 |
                      static_cast<uint32_t>(static_cast<uint8_t>(prefix[3]));
  if (length > limit) {
    throw BadClientException(what);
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

void encode(deskflow::IStream &stream, const FileListMsg &msg)
{
  auto names = msg.names;
  ProtocolUtil::writef(&stream, kMsgFFileList, static_cast<uint32_t>(msg.count), static_cast<uint32_t>(msg.edgeMask));
  for (auto &name : names) {
    ProtocolUtil::writef(&stream, "%s", &name);
  }
}

void decode(deskflow::IStream &stream, FileListMsg &msg)
{
  const bool ok = ProtocolUtil::readf(&stream, payload(kMsgFFileList), &msg.count, &msg.edgeMask);
  requireRead(ok);

  if (msg.count > MaxListCount) {
    throw BadClientException("File list count exceeds limit");
  }

  msg.names.clear();
  msg.names.reserve(msg.count);
  for (uint32_t i = 0; i < msg.count; ++i) {
    std::string name;
    readShortString(stream, name, MaxListNameBytes, "File list name exceeds limit");
    msg.names.push_back(std::move(name));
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

} // namespace deskflow::filetransfer
