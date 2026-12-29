/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "net/ReplayStream.h"

#include <algorithm>
#include <chrono>

namespace {

//! Bytes a read that discards its data takes at a time
constexpr uint32_t DiscardBytes = 256;

} // namespace

MessageIncompleteException::MessageIncompleteException(Reason reason)
    : BaseException("message did not arrive completely"),
      m_reason(reason)
{
  // do nothing
}

bool MessageIncompleteException::canResume() const noexcept
{
  return m_reason == Reason::Starved;
}

MessageIncompleteException::Reason MessageIncompleteException::reason() const noexcept
{
  return m_reason;
}

QString MessageIncompleteException::getWhat() const noexcept
{
  return format("MessageIncompleteException", "message did not arrive completely");
}

ReplayStream::ReplayStream(IEventQueue *events, deskflow::IStream *stream, bool adoptStream)
    : StreamFilter(events, stream, adoptStream)
{
  // do nothing
}

void ReplayStream::close()
{
  forgetMessage();
  StreamFilter::close();
}

uint32_t ReplayStream::read(void *buffer, uint32_t n)
{
  uint32_t done = 0;
  while (done < n) {
    // a message held for replay comes first, in the order it arrived in
    const uint32_t kept = replayableBytes();
    if (kept > 0) {
      const uint32_t take = std::min(kept, n - done);
      if (buffer != nullptr) {
        std::copy_n(m_message.begin() + m_sent, take, static_cast<uint8_t *>(buffer) + done);
      }
      m_sent += take;
      done += take;
      if (replayableBytes() == 0) {
        // the held bytes are out again: from here on the message is new
        m_rolledBack = false;
      }
      continue;
    }

    uint8_t discarded[DiscardBytes];
    // a read that discards its data still goes on record, in small pieces
    const bool keeps = buffer != nullptr;
    uint8_t *out = keeps ? static_cast<uint8_t *>(buffer) + done : discarded;
    const uint32_t room = keeps ? n - done : sizeof(discarded);
    const uint32_t got = getStream()->read(out, room);
    if (!m_started && got == 0) {
      // nothing of a message is out: the reader is between two messages
      break;
    }
    if (!m_started) {
      startMessage();
    }
    record(out, got);
    if (got < room) {
      // the reader must not go on with part of a message
      rollBack();
      // the limits belong to the message, so progress does not extend them
      const auto reason = endReason();
      if (reason != MessageIncompleteException::Reason::Starved) {
        forgetMessage();
      }
      throw MessageIncompleteException(reason);
    }
    done += got;
  }
  return done;
}

void ReplayStream::shutdownInput()
{
  forgetMessage();
  StreamFilter::shutdownInput();
}

bool ReplayStream::isReady() const
{
  return replayableBytes() > 0 || getStream()->isReady();
}

uint32_t ReplayStream::getSize() const
{
  return replayableBytes() + getStream()->getSize();
}

void ReplayStream::endMessage()
{
  // only a message the reader got completely is over
  if (!m_rolledBack) {
    forgetMessage();
  }
}

void ReplayStream::discardMessage()
{
  forgetMessage();
}

bool ReplayStream::hasNewInput() const
{
  return getStream()->isReady();
}

double ReplayStream::now() const
{
  using clock = std::chrono::steady_clock;
  return std::chrono::duration<double>(clock::now().time_since_epoch()).count();
}

uint32_t ReplayStream::replayableBytes() const
{
  return static_cast<uint32_t>(m_message.size()) - m_sent;
}

void ReplayStream::startMessage()
{
  m_started = true;
  m_startedAt = now();
}

void ReplayStream::forgetMessage()
{
  m_message.clear();
  m_sent = 0;
  m_started = false;
  m_rolledBack = false;
  m_overLimit = false;
}

//! Why the message cannot be parsed to its end; it was rolled back already.
MessageIncompleteException::Reason ReplayStream::endReason() const
{
  if (m_overLimit) {
    return MessageIncompleteException::Reason::TooLarge;
  }
  if (now() - m_startedAt > MessageTimeout) {
    return MessageIncompleteException::Reason::TimedOut;
  }
  return MessageIncompleteException::Reason::Starved;
}

void ReplayStream::rollBack()
{
  m_sent = 0;
  m_rolledBack = true;
}

void ReplayStream::record(const uint8_t *bytes, uint32_t n)
{
  m_sent += n;
  if (m_overLimit) {
    return;
  }
  if (m_message.size() + n > MaxMessageBytes) {
    // the bytes that do not fit are not kept: the message cannot be replayed
    m_overLimit = true;
    return;
  }
  m_message.insert(m_message.end(), bytes, bytes + n);
}
