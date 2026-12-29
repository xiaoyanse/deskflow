/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "base/BaseException.h"
#include "io/StreamFilter.h"

#include <cstdint>
#include <vector>

//! Thrown by ReplayStream::read() when a message did not arrive completely
/*!
It does not derive from IOException: the protocol tools swallow those and
report a failed read, which would let the parser go on with half a message.
*/
class MessageIncompleteException : public BaseException
{
public:
  //! Why the message stopped
  enum class Reason : uint8_t
  {
    Starved,  ///< the stream ran empty: parse the message again when more arrives
    TooLarge, ///< the message crossed ReplayStream::MaxMessageBytes
    TimedOut  ///< the message took longer than ReplayStream::MessageTimeout
  };

  explicit MessageIncompleteException(Reason reason);
  MessageIncompleteException(const MessageIncompleteException &) = default;
  ~MessageIncompleteException() noexcept override = default;

  MessageIncompleteException &operator=(const MessageIncompleteException &) = default;

  //! Whether the reader may wait for the rest of the message
  bool canResume() const noexcept;

  Reason reason() const noexcept;

protected:
  QString getWhat() const noexcept override;

private:
  Reason m_reason;
};

//! A stream filter that replays a message that arrived in part
/*!
The reader of a stream learns that a message is incomplete only by a read
returning fewer bytes than asked for, which is also how an empty stream
answers after a whole message. This filter keeps the bytes handed out since
the start of the current message. A read that comes back short throws
MessageIncompleteException and rolls the message back; the next read serves
its bytes again before anything else, so the reader parses the message from
its code once more input is ready.
*/
class ReplayStream : public StreamFilter
{
public:
  //! Most bytes kept for one message; a longer one cannot be replayed
  static constexpr uint32_t MaxMessageBytes = 4 * 1024 * 1024;
  //! Seconds one message may take from its first byte to its last
  static constexpr double MessageTimeout = 10.0;

  ReplayStream(IEventQueue *events, deskflow::IStream *stream, bool adoptStream = true);
  ReplayStream(const ReplayStream &) = delete;
  ReplayStream(ReplayStream &&) = delete;
  ~ReplayStream() override = default;

  ReplayStream &operator=(const ReplayStream &) = delete;
  ReplayStream &operator=(ReplayStream &&) = delete;

  // IStream overrides
  void close() override;
  /*!
  Throws MessageIncompleteException when the stream runs empty before \\p n
  bytes were read, unless nothing of a message was handed out yet.
  */
  uint32_t read(void *buffer, uint32_t n) override;
  void shutdownInput() override;
  bool isReady() const override;
  uint32_t getSize() const override;

  //! Ends the message the reader is done with
  /*!
  A message that was parsed completely is forgotten. One that was rolled
  back is kept, whatever this is called for.
  */
  void endMessage();

  //! Drops the message the reader gave up on
  /*!
  The bytes kept for it are not served again. What the wrapped stream holds
  behind them stays where it is.
  */
  void discardMessage();

  //! Whether the wrapped stream holds input that was not read yet
  /*!
  A rolled back message can be parsed again at once while this is true:
  every attempt then takes at least one more byte from the wrapped stream.
  */
  bool hasNewInput() const;

protected:
  //! Seconds of a clock that never runs backwards
  virtual double now() const;

private:
  uint32_t replayableBytes() const;
  void startMessage();
  void forgetMessage();
  void rollBack();
  MessageIncompleteException::Reason endReason() const;
  void record(const uint8_t *bytes, uint32_t n);

  std::vector<uint8_t> m_message;
  uint32_t m_sent = 0; ///< bytes of m_message already handed out
  double m_startedAt = 0.0;
  bool m_started = false;
  bool m_rolledBack = false;
  bool m_overLimit = false;
};
