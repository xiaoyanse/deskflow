/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

//! Fakes for a test of an engine that sends a file: a file whose read waits
//! for a gate, and what the callbacks of the engine said.

#pragma once

#include "deskflow/filetransfer/FileReceiver.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

using namespace deskflow::filetransfer;

namespace {

constexpr int kTimeoutMs = 5000;

/**
 * @brief GatedSource is a file in memory whose read waits for a gate. It is
 * held through a shared pointer, so the test can tell when the worker that
 * read from it is gone.
 */
class GatedSource
{
public:
  SourceResult read(uint32_t maxBytes)
  {
    std::unique_lock<std::mutex> lock(m_mutex);
    ++m_reads;
    m_gate.wait(lock, [this] { return !m_gated; });
    SourceResult part;
    if (m_offset == m_bytes.size()) {
      part.endOfData = true;
      return part;
    }
    const size_t take = (std::min)((std::min)(static_cast<size_t>(maxBytes), m_bytes.size() - m_offset), size_t(1));
    part.data = m_bytes.substr(m_offset, take);
    m_offset += take;
    part.endOfData = m_offset == m_bytes.size();
    return part;
  }

  bool gateIsClosed() const
  {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_gated;
  }

  void gate(bool gated)
  {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_gated = gated;
    if (!m_gated) {
      m_gate.notify_all();
    }
  }
  size_t reads() const
  {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_reads;
  }

private:
  const std::string m_bytes = "abc";
  mutable std::mutex m_mutex;
  std::condition_variable m_gate;
  size_t m_reads = 0;
  size_t m_offset = 0;
  bool m_gated = false;
};

ReadCallback sourceOf(const std::shared_ptr<GatedSource> &source)
{
  return [source](uint32_t maxBytes) { return source->read(maxBytes); };
}

/**
 * @brief Reports keeps what the callbacks of an engine said, and where. The
 * callbacks run on the core thread while the test reads on its own.
 */
struct Reports
{
  std::function<void(const std::string &)> message()
  {
    return [this](const std::string &bytes) {
      const std::lock_guard<std::mutex> lock(m_mutex);
      m_messages.push_back(bytes);
      m_threads.insert(std::this_thread::get_id());
    };
  }
  std::function<void(uint8_t, uint8_t, uint8_t)> ended()
  {
    return [this](uint8_t state, uint8_t reason, uint8_t result) {
      const std::lock_guard<std::mutex> lock(m_mutex);
      m_ended.emplace_back(state, reason, result);
      m_threads.insert(std::this_thread::get_id());
    };
  }
  std::function<void(uint8_t)> result()
  {
    return [this](uint8_t status) {
      const std::lock_guard<std::mutex> lock(m_mutex);
      m_results.push_back(status);
      m_threads.insert(std::this_thread::get_id());
    };
  }

  std::vector<std::string> messages()
  {
    const std::lock_guard<std::mutex> lock(m_mutex);
    return m_messages;
  }
  std::vector<std::tuple<uint8_t, uint8_t, uint8_t>> ends()
  {
    const std::lock_guard<std::mutex> lock(m_mutex);
    return m_ended;
  }
  std::vector<uint8_t> results()
  {
    const std::lock_guard<std::mutex> lock(m_mutex);
    return m_results;
  }
  size_t count()
  {
    const std::lock_guard<std::mutex> lock(m_mutex);
    return m_messages.size() + m_ended.size() + m_results.size();
  }
  //! threads runs the callbacks: it must be the core thread and no other.
  std::set<std::thread::id> threads()
  {
    const std::lock_guard<std::mutex> lock(m_mutex);
    return m_threads;
  }

private:
  std::mutex m_mutex;
  std::vector<std::string> m_messages;
  std::vector<std::tuple<uint8_t, uint8_t, uint8_t>> m_ended;
  std::vector<uint8_t> m_results;
  std::set<std::thread::id> m_threads;
};

std::string codeOf(const std::string &bytes)
{
  return bytes.substr(0, 4);
}
} // namespace
