/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "deskflow/filetransfer/FileMessageSink.h"

#include "../shared/MemoryStream.h"

#include <QByteArrayView>
#include <QCryptographicHash>
#include <QString>

#include <cstdint>
#include <string>
#include <type_traits>
#include <vector>

//! Test support code; not part of any shipped library.
namespace deskflow::test {

using filetransfer::FileAcceptMsg;
using filetransfer::FileListMsg;
using filetransfer::FileMessageSink;
using filetransfer::FileOfferMsg;
using filetransfer::FileQueryMsg;
using filetransfer::FileResultMsg;
using filetransfer::SwitchPauseMsg;
using filetransfer::WindowUpdateMsg;

/**
 * @brief KeepStream is a MemoryStream that keeps what is written to it.
 */
class KeepStream : public MemoryStream
{
public:
  void write(const void *buffer, uint32_t n) override
  {
    push(std::string(static_cast<const char *>(buffer), n));
  }

  //! Everything written and not yet read, in order.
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
 * @brief encoded returns @p msg as the encoder writes it, code included.
 */
template <typename Msg> std::string encoded(const Msg &msg)
{
  KeepStream stream;
  filetransfer::encode(stream, msg);
  return stream.takeWritten();
}

/**
 * @brief digestOf returns the SHA-256 of @p bytes.
 */
inline std::string digestOf(const std::string &bytes)
{
  QCryptographicHash hash(QCryptographicHash::Sha256);
  hash.addData(QByteArrayView(bytes.data(), static_cast<qsizetype>(bytes.size())));
  return hash.result().toHex().toStdString();
}

/**
 * @brief digestBytesOf is the SHA-256 of @p bytes as the bytes of an FTEN.
 */
inline std::vector<uint8_t> digestBytesOf(const std::string &bytes)
{
  const std::string hex = digestOf(bytes);
  std::vector<uint8_t> digest;
  for (size_t i = 0; i < hex.size(); i += 2) {
    digest.push_back(static_cast<uint8_t>(std::stoi(hex.substr(i, 2), nullptr, 16)));
  }
  return digest;
}

/**
 * @brief RecordingSink is a message outlet that keeps every message.
 */
class RecordingSink : public FileMessageSink
{
public:
  void sendFileOffer(const FileOfferMsg &msg) override
  {
    keep(msg);
  }
  void sendFileAccept(const FileAcceptMsg &msg) override
  {
    keep(msg);
  }
  void sendFileQuery(const FileQueryMsg &msg) override
  {
    keep(msg);
  }
  void sendFileList(const FileListMsg &msg) override
  {
    keep(msg);
  }
  void sendSwitchPause(const SwitchPauseMsg &msg) override
  {
    keep(msg);
  }
  void sendWindowUpdate(const WindowUpdateMsg &msg) override
  {
    keep(msg);
  }
  void sendFileCancel(const filetransfer::FileCancelMsg &msg) override
  {
    keep(msg);
  }
  void sendFileChunk(const filetransfer::FileChunkMsg &msg) override
  {
    keep(msg);
  }
  void sendFileAck(const filetransfer::FileAckMsg &msg) override
  {
    keep(msg);
  }
  void sendFileDataEnd(const filetransfer::FileDataEndMsg &msg) override
  {
    keep(msg);
  }
  void sendFileResult(const FileResultMsg &msg) override
  {
    keep(msg);
  }

  //! The codes of the messages sent, oldest first, separated by spaces.
  std::string codes() const
  {
    std::string text;
    for (const auto &bytes : m_messages) {
      if (!text.empty()) {
        text += ' ';
      }
      text += bytes.substr(0, 4);
    }
    return text;
  }

  size_t count() const
  {
    return m_messages.size();
  }

  //! Message \p index parsed as @p Msg.
  template <typename Msg> Msg at(size_t index) const
  {
    KeepStream stream;
    stream.push(m_messages.at(index));
    char code[4];
    stream.read(code, sizeof(code));
    Msg msg;
    filetransfer::decode(stream, msg);
    return msg;
  }

  //! Everything sent since the last take, as the peer receives it.
  std::string takeBytes()
  {
    std::string bytes;
    for (const auto &item : m_messages) {
      bytes += item;
    }
    m_messages.clear();
    return bytes;
  }

private:
  template <typename Msg> void keep(const Msg &msg)
  {
    m_messages.push_back(encoded(msg));
  }

  std::vector<std::string> m_messages;
};

//! A file offer of @p size bytes.
inline FileOfferMsg offerOf(uint32_t transferId, uint64_t size, const std::string &name = "notes.txt")
{
  FileOfferMsg msg;
  msg.transferId = transferId;
  const auto words = filetransfer::splitFileSize(size);
  msg.sizeHigh = words.first;
  msg.sizeLow = words.second;
  msg.fileName = name;
  return msg;
}

//! The end of data with the chunk count and the digest of @p body.
inline filetransfer::FileDataEndMsg endOf(uint32_t transferId, uint32_t chunkCount, const std::string &body)
{
  filetransfer::FileDataEndMsg msg;
  msg.transferId = transferId;
  msg.chunkCount = chunkCount;
  const std::string digestHex = digestOf(body);
  for (size_t i = 0; i < digestHex.size(); i += 2) {
    msg.digest.push_back(static_cast<uint8_t>(std::stoi(digestHex.substr(i, 2), nullptr, 16)));
  }
  return msg;
}

/**
 * @brief text joins its arguments with spaces, numbers as decimals and
 * strings as they are, as the reports of a test are written down.
 */
template <typename... Args> std::string text(const Args &...args)
{
  std::string out;
  const auto add = [&out](const auto &value) {
    std::string part;
    if constexpr (std::is_integral_v<std::decay_t<decltype(value)>>) {
      part = std::to_string(value);
    } else {
      part = value;
    }
    out += out.empty() ? "" : " ";
    out += part;
  };
  (add(args), ...);
  return out;
}

} // namespace deskflow::test
