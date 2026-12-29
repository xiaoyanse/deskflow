/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "net/ReplayStream.h"

#include "../shared/MemoryStream.h"

#include "base/Event.h"
#include "base/IEventQueue.h"

#include <QTest>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace {

using Reason = MessageIncompleteException::Reason;
using deskflow::test::MemoryStream;

//! The queue of a stream that raises no event.
class NullEventQueue : public IEventQueue
{
public:
  int loop() override
  {
    return 0;
  }

  void adoptBuffer(IEventQueueBuffer *) override
  {
  }

  bool getEvent(Event &, double) override
  {
    return false;
  }

  bool dispatchEvent(const Event &) override
  {
    return false;
  }

  void addEvent(Event &&) override
  {
  }

  EventQueueTimer *newTimer(double, void *) override
  {
    return timer();
  }

  EventQueueTimer *newOneShotTimer(double, void *) override
  {
    return timer();
  }

  void deleteTimer(EventQueueTimer *) override
  {
  }

  void addHandler(EventTypes, void *, const EventHandler &) override
  {
  }

  void removeHandler(EventTypes, void *) override
  {
  }

  void removeHandlers(void *) override
  {
  }

  void waitForReady() const override
  {
  }

  void *getSystemTarget() override
  {
    return this;
  }

private:
  EventQueueTimer *timer()
  {
    return reinterpret_cast<EventQueueTimer *>(&m_timerStorage);
  }

  int m_timerStorage = 0;
};

//! A replay stream on a clock a test sets.
class ClockedReplayStream : public ReplayStream
{
public:
  using ReplayStream::ReplayStream;

  double now() const override
  {
    return m_now;
  }

  mutable double m_now = 1000.0;
};

using Outcome = std::optional<Reason>;

//! Reads \p n bytes of \p stream and returns them as text.
std::string readText(deskflow::IStream &stream, uint32_t n)
{
  std::string bytes(n, '\0');
  bytes.resize(stream.read(bytes.data(), n));
  return bytes;
}

//! Why a read of \p n bytes ended without a message; unset if it did not.
Outcome readOutcome(deskflow::IStream &stream, uint32_t n)
{
  try {
    readText(stream, n);
  } catch (const MessageIncompleteException &error) {
    return error.reason();
  }
  return std::nullopt;
}

//! A filter on \p stream that owns it, on a clock the test sets.
std::unique_ptr<ClockedReplayStream> wrap(MemoryStream *stream)
{
  static NullEventQueue events;
  return std::make_unique<ClockedReplayStream>(&events, stream);
}

} // namespace

class ReplayStreamTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void completeMessage_isNotReplayed();
  void emptyReadBetweenMessages_returnsZero();
  void splitCode_throwsAndIsReplayedFromItsFirstByte();
  void shortReadBehindMoreInput_throwsAndIsReplayedAtOnce();
  void consecutiveMessages_onlyTheUnfinishedOneIsKept();
  void messageOverTheTimeLimit_throwsUnrecoverableAndIsForgotten();
  void messageOverTheByteLimit_throwsUnrecoverableAndIsForgotten();
  void closedStream_keepsTheMessageUntilTheConnectionEnds();
  void discardedMessage_isNotReplayed();
};

void ReplayStreamTests::completeMessage_isNotReplayed()
{
  MemoryStream *stream = new MemoryStream;
  auto replayable = wrap(stream);
  stream->push("hello");
  QCOMPARE(readText(*replayable, 5), std::string("hello"));
  replayable->endMessage();
  QCOMPARE(replayable->getSize(), 0u);
  QVERIFY(!replayable->isReady());

  // nothing of it comes back in front of the next message
  stream->push("next");
  QCOMPARE(readText(*replayable, 4), std::string("next"));
  replayable->endMessage();
  QCOMPARE(replayable->getSize(), 0u);
}

void ReplayStreamTests::emptyReadBetweenMessages_returnsZero()
{
  MemoryStream *stream = new MemoryStream;
  auto replayable = wrap(stream);
  // the reader looks for a message code and there is none: nothing is kept
  QCOMPARE(readText(*replayable, 4), std::string());
  QCOMPARE(replayable->getSize(), 0u);
  QVERIFY(!replayable->isReady());
}

void ReplayStreamTests::splitCode_throwsAndIsReplayedFromItsFirstByte()
{
  MemoryStream *stream = new MemoryStream;
  auto replayable = wrap(stream);
  stream->push("C");
  QCOMPARE(readOutcome(*replayable, 4), Outcome(Reason::Starved));
  QCOMPARE(replayable->getSize(), 1u);

  stream->push("NOP");
  QCOMPARE(readText(*replayable, 4), std::string("CNOP"));
  replayable->endMessage();
  QCOMPARE(replayable->getSize(), 0u);
}

void ReplayStreamTests::shortReadBehindMoreInput_throwsAndIsReplayedAtOnce()
{
  MemoryStream *stream = new MemoryStream;
  auto replayable = wrap(stream);
  // two pieces are waiting and the first is shorter than the reader asked for
  stream->push("ab");
  stream->push("cd");
  QCOMPARE(readOutcome(*replayable, 4), Outcome(Reason::Starved));
  QCOMPARE(replayable->getSize(), 4u);
  QVERIFY(replayable->hasNewInput());

  // so the reader does not wait for another event
  QCOMPARE(readText(*replayable, 4), std::string("abcd"));
  replayable->endMessage();
  QVERIFY(!replayable->hasNewInput());
}

void ReplayStreamTests::consecutiveMessages_onlyTheUnfinishedOneIsKept()
{
  MemoryStream *stream = new MemoryStream;
  auto replayable = wrap(stream);

  // two whole messages: each is forgotten when the reader is done with it
  stream->push("abcd");
  stream->push("efgh");
  QCOMPARE(readText(*replayable, 4), std::string("abcd"));
  replayable->endMessage();
  QCOMPARE(readText(*replayable, 4), std::string("efgh"));
  replayable->endMessage();
  QCOMPARE(replayable->getSize(), 0u);

  // a whole one, then one that arrives in two pieces: only the second is kept
  stream->push("ij");
  QCOMPARE(readOutcome(*replayable, 4), Outcome(Reason::Starved));
  // ending the message does not give up on a rolled back one
  replayable->endMessage();
  QCOMPARE(replayable->getSize(), 2u);
  stream->push("kl");
  QCOMPARE(readText(*replayable, 4), std::string("ijkl"));
  replayable->endMessage();
  QCOMPARE(replayable->getSize(), 0u);

  // the cut tail and the next message arrive together
  stream->push("mn");
  QCOMPARE(readOutcome(*replayable, 4), Outcome(Reason::Starved));
  stream->push("op");
  stream->push("qrst");
  QCOMPARE(readText(*replayable, 4), std::string("mnop"));
  replayable->endMessage();
  QCOMPARE(readText(*replayable, 4), std::string("qrst"));
  replayable->endMessage();
  QCOMPARE(readText(*replayable, 4), std::string());
}

void ReplayStreamTests::messageOverTheTimeLimit_throwsUnrecoverableAndIsForgotten()
{
  MemoryStream *stream = new MemoryStream;
  auto replayable = wrap(stream);
  stream->push("ab");
  QCOMPARE(readOutcome(*replayable, 4), Outcome(Reason::Starved));

  // six seconds on, a byte arrives: the message is still within the limit
  replayable->m_now += 6.0;
  stream->push("c");
  QCOMPARE(readOutcome(*replayable, 4), Outcome(Reason::Starved));
  QCOMPARE(replayable->getSize(), 3u);

  // the clock was never restarted: ten seconds after the first byte it is over
  replayable->m_now += 4.5;
  stream->push("d");
  QCOMPARE(readOutcome(*replayable, 5), Outcome(Reason::TimedOut));
  QCOMPARE(replayable->getSize(), 0u);
  QVERIFY(!replayable->isReady());

  // the limit belongs to the message, not to the connection
  stream->push("zz");
  QCOMPARE(readText(*replayable, 2), std::string("zz"));
  replayable->endMessage();
}

void ReplayStreamTests::messageOverTheByteLimit_throwsUnrecoverableAndIsForgotten()
{
  const uint32_t limit = ReplayStream::MaxMessageBytes;
  const std::string body(limit - 4, 'a');
  const std::string rest(8, 'b');

  MemoryStream *stream = new MemoryStream;
  auto replayable = wrap(stream);
  stream->push(body);
  stream->push(rest);
  // the stream holds less than the limit: the message can still be replayed
  QCOMPARE(readOutcome(*replayable, limit + 8), Outcome(Reason::Starved));

  // the replay brings it past the limit with the stream still empty
  QCOMPARE(readOutcome(*replayable, limit + 8), Outcome(Reason::TooLarge));
  QCOMPARE(replayable->getSize(), 0u);

  // a message past the limit that is whole needs no replay
  stream->push(std::string(limit - 2, 'c'));
  stream->push("dddd");
  QCOMPARE(readOutcome(*replayable, limit + 2), Outcome(Reason::Starved));
  QCOMPARE(readText(*replayable, limit + 2).size(), static_cast<size_t>(limit) + 2);
  replayable->endMessage();
  QCOMPARE(replayable->getSize(), 0u);
}

void ReplayStreamTests::closedStream_keepsTheMessageUntilTheConnectionEnds()
{
  MemoryStream *stream = new MemoryStream;
  auto replayable = wrap(stream);
  stream->push("ab");
  QCOMPARE(readOutcome(*replayable, 4), Outcome(Reason::Starved));

  // the peer closed: a closed stream answers like an empty one, and no new
  // input can come of it
  stream->close();
  QCOMPARE(readOutcome(*replayable, 4), Outcome(Reason::Starved));
  QCOMPARE(replayable->getSize(), 2u);
  QVERIFY(!replayable->hasNewInput());

  // the connection ends and takes the half message with it
  replayable->close();
  QCOMPARE(replayable->getSize(), 0u);
  QVERIFY(!replayable->isReady());
  QCOMPARE(readText(*replayable, 4), std::string());

  // the input side alone ends the same way
  MemoryStream *other = new MemoryStream;
  auto second = wrap(other);
  other->push("cd");
  QCOMPARE(readOutcome(*second, 4), Outcome(Reason::Starved));
  second->shutdownInput();
  QCOMPARE(second->getSize(), 0u);
}

void ReplayStreamTests::discardedMessage_isNotReplayed()
{
  MemoryStream *stream = new MemoryStream;
  auto replayable = wrap(stream);
  // a reader that gives up on a message drops it before reading on
  stream->push("zzab");
  QCOMPARE(readOutcome(*replayable, 6), Outcome(Reason::Starved));
  replayable->discardMessage();
  QCOMPARE(replayable->getSize(), 0u);
  QVERIFY(!replayable->isReady());

  // the next message is read where it starts, not behind the dropped one
  stream->push("cdef");
  QCOMPARE(readText(*replayable, 4), std::string("cdef"));
  replayable->endMessage();
  QCOMPARE(readText(*replayable, 4), std::string());
}

QTEST_MAIN(ReplayStreamTests)
#include "ReplayStreamTests.moc"
