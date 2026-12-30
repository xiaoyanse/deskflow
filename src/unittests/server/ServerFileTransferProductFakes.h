/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#pragma once

#include "../deskflow/FileSessionTestFakes.h"
#include "base/Event.h"
#include "base/EventTypes.h"
#include "deskflow/ProtocolUtil.h"
#include "deskflow/filetransfer/FileEncodedMessages.h"
#include "deskflow/filetransfer/FileMessages.h"
#include "io/IStream.h"
#include "server/ServerFileTransferManager.h"

#include <QString>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <exception>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>

//! Test support code; not part of any shipped library.
namespace deskflow::test {

using deskflow::IStream;
using deskflow::filetransfer::FileAcceptMsg;
using deskflow::filetransfer::FileChunkMsg;
using deskflow::filetransfer::FileDataEndMsg;
using deskflow::filetransfer::FileOfferMsg;

/**
 * @brief PeerWire is the connection under a proxy, for two threads: the
 * test feeds what the peer sends and takes what the proxy wrote, the core
 * thread reads and writes for the proxy. One lock is over both directions.
 */
class PeerWire : public IStream
{
public:
  explicit PeerWire(IEventQueue &events) : m_events(events)
  {
    // do nothing
  }
  PeerWire(const PeerWire &) = delete;
  PeerWire &operator=(const PeerWire &) = delete;

  /// setReader names the stream of the proxy that reads here.
  void setReader(IStream *reader)
  {
    m_reader = reader;
  }

  //! feed hands \p bytes over as the peer sent them, and says so.
  void feed(const std::string &bytes)
  {
    {
      const std::lock_guard<std::mutex> lock(m_mutex);
      m_in += bytes;
    }
    m_events.addEvent(Event(EventTypes::StreamInputReady, m_reader->getEventTarget()));
  }

  //! written is everything the proxy wrote and the peer has not dealt with.
  std::string written() const
  {
    const std::lock_guard<std::mutex> lock(m_mutex);
    return m_out;
  }

  //! dealtWith forgets the first \p count bytes of what was written. A message
  //! that is only half written stays until the rest of it is.
  void dealtWith(size_t count)
  {
    const std::lock_guard<std::mutex> lock(m_mutex);
    m_out.erase(0, count);
  }

  void close() override
  {
  }
  uint32_t read(void *buffer, uint32_t n) override
  {
    const std::lock_guard<std::mutex> lock(m_mutex);
    const auto take = (std::min)(static_cast<size_t>(n), m_in.size());
    if (buffer != nullptr && take > 0) {
      std::memcpy(buffer, m_in.data(), take);
    }
    m_in.erase(0, take);
    return static_cast<uint32_t>(take);
  }
  void write(const void *buffer, uint32_t n) override
  {
    const std::lock_guard<std::mutex> lock(m_mutex);
    m_out.append(static_cast<const char *>(buffer), n);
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
    return const_cast<PeerWire *>(this);
  }
  bool isReady() const override
  {
    const std::lock_guard<std::mutex> lock(m_mutex);
    return !m_in.empty();
  }
  uint32_t getSize() const override
  {
    const std::lock_guard<std::mutex> lock(m_mutex);
    return static_cast<uint32_t>(m_in.size());
  }

private:
  IEventQueue &m_events;
  IStream *m_reader = nullptr;
  mutable std::mutex m_mutex;
  std::string m_in;
  mutable std::string m_out;
};

/**
 * @brief GuiLog keeps what the GUI is told, from the thread it is told on.
 */
class GuiLog
{
public:
  deskflow::server::GuiReports gui()
  {
    deskflow::server::GuiReports result;
    result.transfer = [this](const deskflow::ipc::FileTransferState &state) {
      const std::lock_guard<std::mutex> lock(m_mutex);
      m_thread = std::this_thread::get_id();
      m_lines.push_back(text(
          state.id, state.state.toStdString(), state.transferred, state.size, state.error.toStdString(),
          state.name.toStdString()
      ));
    };
    return result;
  }

  std::vector<std::string> lines() const
  {
    const std::lock_guard<std::mutex> lock(m_mutex);
    std::vector<std::string> result;
    for (auto line : m_lines) {
      // the fields are joined with one space, whatever was empty
      while (line.find("  ") != std::string::npos) {
        line.erase(line.find("  "), 1);
      }
      while (!line.empty() && line.back() == ' ') {
        line.pop_back();
      }
      result.push_back(line);
    }
    return result;
  }
  std::thread::id thread() const
  {
    const std::lock_guard<std::mutex> lock(m_mutex);
    return m_thread;
  }

private:
  mutable std::mutex m_mutex;
  std::vector<std::string> m_lines;
  std::thread::id m_thread;
};

//! parse reads the message of \p code at the start of \p bytes. Nothing is
//! read when another message is there, or only part of one: a proxy writes a
//! chunk as two writes.
template <typename Msg> std::optional<Msg> parse(const char *code, const std::string &bytes) noexcept
{
  try {
    return decodeMessage<Msg>(code, bytes);
  } catch (const std::exception &) {
    return std::nullopt;
  }
}

//! skipLanguageSync drops the keyboard layouts a proxy sends when it is built
//! from the front of \p bytes; false when that is not what is there.
bool skipLanguageSync(std::string &bytes)
{
  if (!isMessage(kMsgDLanguageSynchronisation, bytes)) {
    return false;
  }
  MessageBytes stream(bytes);
  stream.read(nullptr, 4);
  std::string layouts;
  ProtocolUtil::readf(&stream, "%s", &layouts);
  bytes.erase(0, bytes.size() - stream.getSize());
  return true;
}

} // namespace deskflow::test
