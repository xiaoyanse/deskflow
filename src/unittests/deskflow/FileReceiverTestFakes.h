/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "deskflow/filetransfer/FileReceiver.h"

#include "../shared/MemoryStream.h"

#include <QByteArrayView>
#include <QCryptographicHash>

#include <algorithm>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

#ifdef FT_HARNESS
/// FT_SLOT enumerates one slot for the harness test runner of QTest.
#define FT_SLOT(name) run(static_cast<void (T::*)()>(&T::name), #name);
#endif

namespace {

constexpr uint32_t TransferId = 7;

const std::string EmptyDigestHex = "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855";
const std::string AbcDigestHex = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";

/**
 * @brief FakeSink is a temp file in memory; every call is counted and the
 * writes are kept, so the landed body can be compared.
 */
class FakeSink
{
public:
  bool open()
  {
    ++m_opens;
    return !m_failOpen;
  }

  bool write(const char *data, uint32_t size)
  {
    if (m_failWriteAt >= 0 && m_writes == static_cast<uint32_t>(m_failWriteAt)) {
      return false;
    }
    m_body.append(data, size);
    ++m_writes;
    return true;
  }

  bool exists(const QString &name)
  {
    ++m_existsCalls;
    return m_taken.count(name.toStdString()) > 0;
  }

  bool rename(const QString &name)
  {
    ++m_renames;
    if (m_failRename) {
      return false;
    }
    m_final = name;
    return true;
  }

  void discard()
  {
    ++m_discards;
    m_discardedBody = m_body;
  }

  /// @name Test controls
  //@{
  void failOpen(bool fail)
  {
    m_failOpen = fail;
  }

  /// failWriteAt makes the write with that ordinal fail; -1 never fails.
  void failWriteAt(int ordinal)
  {
    m_failWriteAt = ordinal;
  }

  void failRename(bool fail)
  {
    m_failRename = fail;
  }

  void take(const std::string &name)
  {
    m_taken.insert(name);
  }
  //@}

  /// @name Observations
  //@{
  uint32_t opens() const
  {
    return m_opens;
  }

  uint32_t writes() const
  {
    return m_writes;
  }

  uint32_t existsCalls() const
  {
    return m_existsCalls;
  }

  uint32_t renames() const
  {
    return m_renames;
  }

  uint32_t discards() const
  {
    return m_discards;
  }

  const std::string &body() const
  {
    return m_body;
  }

  const QString & final() const
  {
    return m_final;
  }
  //@}

private:
  std::set<std::string> m_taken;
  std::string m_body;
  std::string m_discardedBody;
  QString m_final;
  uint32_t m_opens = 0;
  uint32_t m_writes = 0;
  uint32_t m_existsCalls = 0;
  uint32_t m_renames = 0;
  uint32_t m_discards = 0;
  int m_failWriteAt = -1;
  bool m_failOpen = false;
  bool m_failRename = false;
};

inline deskflow::filetransfer::ReceiverSink sinkOf(FakeSink &sink)
{
  deskflow::filetransfer::ReceiverSink result;
  result.openTemp = [&sink]() { return sink.open(); };
  result.write = [&sink](const char *data, uint32_t size) { return sink.write(data, size); };
  result.nameExists = [&sink](const QString &name) { return sink.exists(name); };
  result.renameTemp = [&sink](const QString &name) { return sink.rename(name); };
  result.discardTemp = [&sink]() { sink.discard(); };
  return result;
}

/** codeOf returns the four byte code of a message format. */
inline std::string codeOf(const char *msg)
{
  return std::string(msg, 4);
}

/**
 * @brief Capture keeps every encoded message and decodes them again.
 */
class Capture
{
public:
  void record(const std::string &bytes)
  {
    m_messages.push_back(bytes);
  }

  size_t count() const
  {
    return m_messages.size();
  }

  std::string codeAt(size_t index) const
  {
    return m_messages.at(index).substr(0, 4);
  }

  template <typename Msg> Msg messageAt(size_t index) const
  {
    deskflow::test::MemoryStream stream;
    stream.push(m_messages.at(index));

    char code[4];
    stream.read(code, sizeof(code));

    Msg msg;
    deskflow::filetransfer::decode(stream, msg);
    return msg;
  }

  size_t countOf(const std::string &code) const
  {
    return static_cast<size_t>(std::count_if(m_messages.begin(), m_messages.end(), [&code](const std::string &message) {
      return message.compare(0, 4, code) == 0;
    }));
  }

private:
  std::vector<std::string> m_messages;
};

inline std::string hex(const std::vector<uint8_t> &bytes)
{
  static const char *Digits = "0123456789abcdef";
  std::string text;
  for (const auto byte : bytes) {
    text += Digits[byte >> 4];
    text += Digits[byte & 0x0f];
  }
  return text;
}

inline std::string digestOf(const std::string &bytes)
{
  QCryptographicHash hash(QCryptographicHash::Sha256);
  hash.addData(QByteArrayView(bytes.data(), static_cast<qsizetype>(bytes.size())));
  return hash.result().toHex().toStdString();
}

inline deskflow::filetransfer::FileOfferMsg
offerOf(uint32_t transferId, uint64_t size, const std::string &name = "notes.txt")
{
  deskflow::filetransfer::FileOfferMsg msg;
  msg.transferId = transferId;
  const auto words = deskflow::filetransfer::splitFileSize(size);
  msg.sizeHigh = words.first;
  msg.sizeLow = words.second;
  msg.fileName = name;
  return msg;
}

inline deskflow::filetransfer::FileChunkMsg chunkOf(uint32_t transferId, uint32_t index, const std::string &data)
{
  return {transferId, index, data};
}

/** endOf ends the data with the digest of the body that was sent. */
inline deskflow::filetransfer::FileDataEndMsg endOf(uint32_t transferId, uint32_t chunkCount, const std::string &body)
{
  deskflow::filetransfer::FileDataEndMsg msg;
  msg.transferId = transferId;
  msg.chunkCount = chunkCount;
  const std::string digestHex = digestOf(body);
  for (size_t i = 0; i < digestHex.size(); i += 2) {
    const auto byte = static_cast<uint8_t>(std::stoi(digestHex.substr(i, 2), nullptr, 16));
    msg.digest.push_back(byte);
  }
  return msg;
}

inline int stateOf(const deskflow::filetransfer::FileReceiver &receiver)
{
  return static_cast<int>(receiver.state());
}

} // namespace
