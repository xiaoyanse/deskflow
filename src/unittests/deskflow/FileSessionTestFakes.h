/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "deskflow/filetransfer/FileReceiver.h"
#include "deskflow/filetransfer/FileSendEngine.h"
#include "deskflow/filetransfer/FileTransferWorker.h"

#include "FileMessageTestFakes.h"

#include <QString>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <set>
#include <string>
#include <utility>

//! Test support code; not part of any shipped library.
namespace deskflow::test {

using filetransfer::ReadCallback;
using filetransfer::ReceiverSink;
using filetransfer::SendEngineEvents;
using filetransfer::SendEngineFactory;
using filetransfer::SourceResult;

/**
 * @brief MemoryFile is the temp file of a receiver in memory; every call is
 * counted and the writes are kept, so the landed body can be compared.
 */
class MemoryFile
{
public:
  //! The sink of the next transfer.
  ReceiverSink sink()
  {
    ReceiverSink result;
    result.openTemp = [this] { return open(); };
    result.write = [this](const char *data, uint32_t size) { return write(data, size); };
    result.nameExists = [this](const QString &name) { return exists(name); };
    result.renameTemp = [this](const QString &name) { return rename(name); };
    result.discardTemp = [this] { discard(); };
    return result;
  }

  //! factory returns a sink factory on this file that counts its calls.
  std::function<ReceiverSink()> factory()
  {
    return [this] {
      ++m_factories;
      return sink();
    };
  }

  //! take makes a final name taken, as a file of that name would.
  void take(const std::string &name)
  {
    m_taken.insert(name);
  }

  void failOpen(bool fail)
  {
    m_failOpen = fail;
  }

  //! body is what the temp file holds right now.
  const std::string &body() const
  {
    return m_body;
  }

  //! landed is the name the file was renamed to, empty when it never was.
  const QString &landed() const
  {
    return m_final;
  }

  size_t factories() const
  {
    return m_factories;
  }
  uint32_t opens() const
  {
    return m_opens;
  }
  uint32_t discards() const
  {
    return m_discards;
  }
  uint32_t renames() const
  {
    return m_renames;
  }

private:
  bool open()
  {
    ++m_opens;
    return !m_failOpen;
  }

  bool write(const char *data, uint32_t size)
  {
    m_body.append(data, size);
    return true;
  }

  bool exists(const QString &name)
  {
    return m_taken.count(name.toStdString()) > 0;
  }

  bool rename(const QString &name)
  {
    ++m_renames;
    m_final = name;
    return true;
  }

  void discard()
  {
    ++m_discards;
    m_body.clear();
  }

  std::set<std::string> m_taken;
  std::string m_body;
  QString m_final;
  size_t m_factories = 0;
  uint32_t m_opens = 0;
  uint32_t m_discards = 0;
  uint32_t m_renames = 0;
  bool m_failOpen = false;
};

/**
 * @brief sourceOf reads @p body in pieces of at most @p piece bytes, as a
 * file on disk comes back in reads.
 */
inline ReadCallback sourceOf(const std::string &body, uint32_t piece = filetransfer::MaxChunkBytes)
{
  auto at = std::make_shared<size_t>(0);
  return [body, piece, at](uint32_t maxBytes) {
    SourceResult part;
    if (*at >= body.size()) {
      part.endOfData = true;
      return part;
    }
    const size_t count =
        (std::min)((std::min)(static_cast<size_t>(piece), static_cast<size_t>(maxBytes)), body.size() - *at);
    part.data = body.substr(*at, count);
    *at += count;
    part.endOfData = *at == body.size();
    return part;
  };
}

/**
 * @brief failingSource is a file that cannot be read.
 */
inline ReadCallback failingSource()
{
  return [](uint32_t) {
    SourceResult part;
    part.failed = true;
    return part;
  };
}

/**
 * @brief FakeSendEngine is a send engine that runs a FileSender on the
 * calling thread, so a test drives a transfer step by step. It reports the
 * way FileTransferWorker does and, like it, is through with its work when it
 * reports from an input.
 */
class FakeSendEngine : public filetransfer::FileSendEngine
{
public:
  FakeSendEngine(ReadCallback source, const SendEngineEvents &events, filetransfer::Clock clock)
      : m_events(events),
        m_clock(std::move(clock)),
        m_sender(std::move(source), [this](const std::string &bytes) { m_events.messageReady(bytes); })
  {
  }

  void offer(const FileOfferMsg &msg) override
  {
    run([&] { m_sender.offer(msg, m_clock()); });
  }
  void onAccept(const FileAcceptMsg &msg) override
  {
    run([&] { m_sender.onAccept(msg, m_clock()); });
  }
  void onWindowUpdate(const WindowUpdateMsg &msg) override
  {
    run([&] { m_sender.onWindowUpdate(msg, m_clock()); });
  }
  void onAck(const filetransfer::FileAckMsg &msg) override
  {
    run([&] { m_sender.onAck(msg, m_clock()); });
  }
  void onResult(const FileResultMsg &msg) override
  {
    run([&] { m_sender.onResult(msg); });
  }
  void onCancel(const filetransfer::FileCancelMsg &msg) override
  {
    run([&] { m_sender.onCancel(msg); });
  }
  void cancel(filetransfer::CancelReason reason) override
  {
    run([&] { m_sender.cancel(reason, m_clock()); });
  }

private:
  template <typename Work> void run(Work work)
  {
    work();
    report();
  }

  /**
   * @brief report raises what the sender has to say, as the worker does. It
   * is the last thing an input does: a report may release this engine.
   */
  void report()
  {
    // What there is to say is read first: the endpoint may release this
    // engine inside the first event, so nothing of it is read after.
    const SendEngineEvents events = m_events;
    const auto state = static_cast<uint8_t>(m_sender.state());
    const auto ended = state == static_cast<uint8_t>(filetransfer::SenderState::Finished) ||
                       state == static_cast<uint8_t>(filetransfer::SenderState::Cancelled);
    const bool resultIsNews =
        m_sender.resultStatus() != m_reportedResult && m_sender.resultStatus() != filetransfer::NoResult;
    const auto result = m_sender.resultStatus();
    const bool endIsNews = ended && state != m_reportedState;
    const auto reason = static_cast<uint8_t>(m_sender.cancelReason());

    m_reportedResult = result;
    m_reportedState = state;
    if (resultIsNews) {
      events.resultReceived(result);
    }
    if (endIsNews) {
      events.transferEnded(state, reason, result);
    }
  }

  const SendEngineEvents m_events;
  const filetransfer::Clock m_clock;
  filetransfer::FileSender m_sender;
  uint8_t m_reportedState = static_cast<uint8_t>(filetransfer::SenderState::Idle);
  uint8_t m_reportedResult = filetransfer::NoResult;
};

/**
 * @brief fakeEngineFactory makes FakeSendEngines on @p clock and counts them
 * when @p creations is set.
 */
inline SendEngineFactory fakeEngineFactory(filetransfer::Clock clock, size_t *creations = nullptr)
{
  return [clock = std::move(clock), creations](ReadCallback source, const SendEngineEvents &events) {
    if (creations != nullptr) {
      ++*creations;
    }
    return std::make_unique<FakeSendEngine>(std::move(source), events, clock);
  };
}

} // namespace deskflow::test
