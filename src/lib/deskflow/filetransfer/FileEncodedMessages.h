/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "deskflow/filetransfer/FileMessageSink.h"
#include "deskflow/filetransfer/FileMessages.h"
#include "io/IStream.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>

namespace deskflow::filetransfer {

/**
 * @brief MessageBytes reads an encoded message, code included, so that decode
 * can parse the payload of a message that is already in memory.
 */
class MessageBytes : public deskflow::IStream
{
public:
  explicit MessageBytes(const std::string &bytes) : m_bytes(bytes)
  {
  }

  void close() override
  {
  }

  uint32_t read(void *buffer, uint32_t n) override
  {
    const auto take = (std::min)(static_cast<size_t>(n), m_bytes.size() - m_at);
    if (buffer != nullptr && take > 0) {
      std::copy(m_bytes.begin() + m_at, m_bytes.begin() + m_at + take, static_cast<char *>(buffer));
    }
    m_at += take;
    return static_cast<uint32_t>(take);
  }

  void write(const void *, uint32_t) override
  {
  }

  void flush() override
  {
  }

  void shutdownInput() override
  {
  }

  void shutdownOutput() override
  {
  }

  void *getEventTarget() const override
  {
    return const_cast<MessageBytes *>(this);
  }

  bool isReady() const override
  {
    return m_at < m_bytes.size();
  }

  uint32_t getSize() const override
  {
    return static_cast<uint32_t>(m_bytes.size() - m_at);
  }

private:
  const std::string &m_bytes;
  size_t m_at = 0;
};

/**
 * @brief isMessage tells whether encoded bytes carry the code \p code. The
 * code is a format string, of which only its first four bytes count.
 */
inline bool isMessage(const char *code, const std::string &bytes)
{
  return bytes.size() >= 4 && bytes.compare(0, 4, code, 4) == 0;
}

/**
 * @brief decodeMessage parses encoded bytes as the message of \p code. It
 * returns nullopt when the code differs; a payload that cannot be parsed
 * throws what decode throws.
 */
template <typename Msg> std::optional<Msg> decodeMessage(const char *code, const std::string &bytes)
{
  if (!isMessage(code, bytes)) {
    return std::nullopt;
  }
  MessageBytes stream(bytes);
  stream.read(nullptr, 4);
  Msg msg;
  decode(stream, msg);
  return msg;
}

/**
 * @brief sendEncoded hands one encoded message, code included, to a sink by
 * its typed method. A code that is no file message is dropped.
 * @return false when the bytes were dropped.
 */
inline bool sendEncoded(const std::string &bytes, FileMessageSink &sink)
{
  if (isMessage(kMsgFFileOffer, bytes)) {
    sink.sendFileOffer(*decodeMessage<FileOfferMsg>(kMsgFFileOffer, bytes));
  } else if (isMessage(kMsgFFileAccept, bytes)) {
    sink.sendFileAccept(*decodeMessage<FileAcceptMsg>(kMsgFFileAccept, bytes));
  } else if (isMessage(kMsgFWindowUpdate, bytes)) {
    sink.sendWindowUpdate(*decodeMessage<WindowUpdateMsg>(kMsgFWindowUpdate, bytes));
  } else if (isMessage(kMsgFFileCancel, bytes)) {
    sink.sendFileCancel(*decodeMessage<FileCancelMsg>(kMsgFFileCancel, bytes));
  } else if (isMessage(kMsgFFileChunk, bytes)) {
    sink.sendFileChunk(*decodeMessage<FileChunkMsg>(kMsgFFileChunk, bytes));
  } else if (isMessage(kMsgFFileAck, bytes)) {
    sink.sendFileAck(*decodeMessage<FileAckMsg>(kMsgFFileAck, bytes));
  } else if (isMessage(kMsgFFileDataEnd, bytes)) {
    sink.sendFileDataEnd(*decodeMessage<FileDataEndMsg>(kMsgFFileDataEnd, bytes));
  } else if (isMessage(kMsgFFileResult, bytes)) {
    sink.sendFileResult(*decodeMessage<FileResultMsg>(kMsgFFileResult, bytes));
  } else if (isMessage(kMsgFFileQuery, bytes)) {
    sink.sendFileQuery(*decodeMessage<FileQueryMsg>(kMsgFFileQuery, bytes));
  } else if (isMessage(kMsgFFileList, bytes)) {
    sink.sendFileList(*decodeMessage<FileListMsg>(kMsgFFileList, bytes));
  } else if (isMessage(kMsgFSwitchPause, bytes)) {
    sink.sendSwitchPause(*decodeMessage<SwitchPauseMsg>(kMsgFSwitchPause, bytes));
  } else {
    return false;
  }
  return true;
}

} // namespace deskflow::filetransfer
