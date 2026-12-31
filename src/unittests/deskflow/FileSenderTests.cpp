/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/filetransfer/FileSender.h"
#include "deskflow/filetransfer/FileSessionTypes.h"

#include "../shared/MemoryStream.h"

#include "base/Log.h"

#include <QByteArrayView>
#include <QCryptographicHash>
#include <QTest>

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

using deskflow::filetransfer::CancelReason;
using deskflow::filetransfer::decode;
using deskflow::filetransfer::DigestBytes;
using deskflow::filetransfer::FileAcceptMsg;
using deskflow::filetransfer::FileAckMsg;
using deskflow::filetransfer::FileCancelMsg;
using deskflow::filetransfer::FileChunkMsg;
using deskflow::filetransfer::FileDataEndMsg;
using deskflow::filetransfer::FileOfferMsg;
using deskflow::filetransfer::FileResultMsg;
using deskflow::filetransfer::FileSender;
using deskflow::filetransfer::kMsgFFileCancel;
using deskflow::filetransfer::kMsgFFileChunk;
using deskflow::filetransfer::kMsgFFileDataEnd;
using deskflow::filetransfer::kMsgFFileOffer;
using deskflow::filetransfer::MaxChunkBytes;
using deskflow::filetransfer::SenderState;
using deskflow::filetransfer::splitFileSize;
using deskflow::filetransfer::WindowUpdateMsg;

namespace {

constexpr uint32_t TransferId = 7;
constexpr uint16_t Credit16 = 16;

const std::string EmptyDigestHex = "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855";
const std::string AbcDigestHex = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";

/**
 * @brief MemorySource is a file in memory; it fails once failed is set, and
 * while blocked it has nothing to give although it is not at its end.
 */
class MemorySource
{
public:
  explicit MemorySource(std::string bytes) : m_bytes(std::move(bytes))
  {
  }

  deskflow::filetransfer::SourceResult read(uint32_t maxBytes)
  {
    m_reads++;
    m_largestRequest = std::max(m_largestRequest, maxBytes);
    if (m_failed) {
      return {std::string(), false, true};
    }
    if (m_blocked) {
      return {};
    }

    deskflow::filetransfer::SourceResult part;
    const size_t remaining = m_bytes.size() - m_offset;
    const size_t wanted = (m_readLimit == 0) ? maxBytes : std::min<size_t>(maxBytes, m_readLimit);
    const size_t take = std::min<size_t>(remaining, wanted);
    part.data = m_bytes.substr(m_offset, take);
    m_offset += take;
    part.endOfData = m_offset == m_bytes.size();
    return part;
  }

  void block(bool blocked)
  {
    m_blocked = blocked;
  }

  void fail()
  {
    m_failed = true;
  }

  /** readLimit caps every read, 0 meaning no cap. */
  void setReadLimit(size_t readLimit)
  {
    m_readLimit = readLimit;
  }

  uint32_t reads() const
  {
    return m_reads;
  }

  uint32_t largestRequest() const
  {
    return m_largestRequest;
  }

private:
  std::string m_bytes;
  size_t m_offset = 0;
  size_t m_readLimit = 0;
  uint32_t m_reads = 0;
  uint32_t m_largestRequest = 0;
  bool m_blocked = false;
  bool m_failed = false;
};

/** codeOf returns the four byte code of a message format. */
std::string codeOf(const char *msg)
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
    decode(stream, msg);
    return msg;
  }

  FileChunkMsg lastChunk() const
  {
    return messageAt<FileChunkMsg>(m_messages.size() - 1);
  }

  FileCancelMsg lastCancel() const
  {
    return messageAt<FileCancelMsg>(m_messages.size() - 1);
  }

  size_t countOf(const std::string &code) const
  {
    return static_cast<size_t>(std::count_if(m_messages.begin(), m_messages.end(), [&code](const std::string &message) {
      return message.compare(0, 4, code) == 0;
    }));
  }

  /** body joins the bodies of every chunk. */
  std::string body() const
  {
    std::string all;
    for (size_t i = 0; i < m_messages.size(); ++i) {
      if (codeAt(i) == codeOf(kMsgFFileChunk)) {
        all += messageAt<FileChunkMsg>(i).data;
      }
    }
    return all;
  }

private:
  std::vector<std::string> m_messages;
};

std::string hex(const std::vector<uint8_t> &bytes)
{
  static const char *Digits = "0123456789abcdef";
  std::string text;
  for (const auto byte : bytes) {
    text += Digits[byte >> 4];
    text += Digits[byte & 0x0f];
  }
  return text;
}

std::string digestOf(const std::string &bytes)
{
  QCryptographicHash hash(QCryptographicHash::Sha256);
  hash.addData(QByteArrayView(bytes.data(), static_cast<qsizetype>(bytes.size())));
  return hash.result().toHex().toStdString();
}

std::string repeated(size_t count, char first, char last)
{
  std::string bytes;
  for (size_t i = 0; i < count; ++i) {
    bytes.push_back(static_cast<char>(first + static_cast<int>(i % size_t(last - first + 1))));
  }
  return bytes;
}

FileOfferMsg offerOf(uint32_t transferId, uint64_t size)
{
  FileOfferMsg msg;
  msg.transferId = transferId;
  const auto words = splitFileSize(size);
  msg.sizeHigh = words.first;
  msg.sizeLow = words.second;
  msg.fileName = "notes.txt";
  return msg;
}

FileAcceptMsg acceptOf(uint32_t transferId, uint16_t credit)
{
  return {transferId, deskflow::filetransfer::AcceptResultOk, credit};
}

FileAckMsg ackOf(uint32_t transferId, uint32_t chunkIndex)
{
  return {transferId, chunkIndex};
}

WindowUpdateMsg windowOf(uint32_t transferId, uint16_t credit)
{
  return {transferId, credit};
}

int stateOf(const FileSender &sender)
{
  return static_cast<int>(sender.state());
}

int reasonOf(const FileSender &sender)
{
  return static_cast<int>(sender.cancelReason());
}

} // namespace

class FileSenderTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:

  // Test are run in order top to bottom
  void offer_sendsOfferAndWaitsForTheAnswer();
  void accept_creditZero_sendsNothing();
  void accept_credit16_neverMoreThan16InFlight();
  void ack_freesTheWindow();
  void credit_loweredToZero_stopsAndRaised_resumes();
  void dataEnd_carriesChunkCountAndDigest();
  void knownDigest_shortFileInShortChunks();
  void emptyFile_endsAtOnce();
  void idleTimeout_cancelsAsStalled();
  void windowUpdate_keepsTheTransferAlive();
  void cancel_stopsTheSending();
  void declined_sendsNothingMore();
  void asked_isNotTheEnd_theOfferGoesOnWaiting();
  void slowSource_waitsForPump();
  void sourceFailure_cancelsAsError();
  void lateAndForeignMessages_areIgnored();
  void offerTimeout_cancelsAsStalled();
  void peerCancel_sendsNothingBack();
  void result_isRecordedOnlyAfterTheEnd();
  void offer_twice_failsAndTheSenderCanBeReused();

private:
  // ProtocolUtil logs on every read and write and needs the log to exist.
  Log m_log;
};

void FileSenderTests::offer_sendsOfferAndWaitsForTheAnswer()
{
  MemorySource source("abc");
  Capture capture;
  FileSender sender(
      [&source](uint32_t maxBytes) { return source.read(maxBytes); },
      [&capture](const std::string &bytes) { capture.record(bytes); }
  );

  QVERIFY(sender.offer(offerOf(TransferId, 3), 0.0));
  QCOMPARE(stateOf(sender), static_cast<int>(SenderState::Offering));
  QCOMPARE(capture.count(), size_t(1));
  QCOMPARE(capture.codeAt(0), codeOf(kMsgFFileOffer));
  QCOMPARE(capture.messageAt<FileOfferMsg>(0).fileName, std::string("notes.txt"));
  QCOMPARE(sender.sentChunks(), uint32_t(0));
  QCOMPARE(source.reads(), uint32_t(0));
}

void FileSenderTests::accept_creditZero_sendsNothing()
{
  MemorySource source(repeated(200000, 'a', 'z'));
  Capture capture;
  FileSender sender(
      [&source](uint32_t maxBytes) { return source.read(maxBytes); },
      [&capture](const std::string &bytes) { capture.record(bytes); }
  );
  sender.offer(offerOf(TransferId, 200000), 0.0);

  sender.onAccept(acceptOf(TransferId, 0), 1.0);

  QCOMPARE(stateOf(sender), static_cast<int>(SenderState::Sending));
  QCOMPARE(sender.sentChunks(), uint32_t(0));
  QCOMPARE(sender.inFlightChunks(), uint32_t(0));
  // One chunk is read ahead of the window; it is not sent.
  QCOMPARE(source.reads(), uint32_t(1));
  QCOMPARE(capture.countOf(codeOf(kMsgFFileChunk)), size_t(0));
}

void FileSenderTests::accept_credit16_neverMoreThan16InFlight()
{
  const std::string bytes = repeated(500000, 'A', 'Z');
  MemorySource source(bytes);
  Capture capture;
  uint32_t largestInFlight = 0;
  FileSender *watched = nullptr;
  FileSender sender(
      [&source](uint32_t maxBytes) { return source.read(maxBytes); },
      [&capture, &largestInFlight, &watched](const std::string &message) {
        largestInFlight = std::max(largestInFlight, watched->inFlightChunks());
        capture.record(message);
      }
  );
  watched = &sender;
  sender.offer(offerOf(TransferId, bytes.size()), 0.0);

  sender.onAccept(acceptOf(TransferId, Credit16), 1.0);

  QCOMPARE(sender.sentChunks(), uint32_t(Credit16));
  QCOMPARE(sender.inFlightChunks(), uint32_t(Credit16));
  QCOMPARE(largestInFlight, uint32_t(Credit16));
  QCOMPARE(capture.countOf(codeOf(kMsgFFileChunk)), size_t(Credit16));
  QCOMPARE(source.reads(), uint32_t(Credit16) + 1); // one read ahead
  QCOMPARE(source.largestRequest(), MaxChunkBytes);
  for (size_t i = 0; i < Credit16; ++i) {
    const FileChunkMsg chunk = capture.messageAt<FileChunkMsg>(i + 1); // after the offer
    QCOMPARE(chunk.transferId, TransferId);
    QCOMPARE(chunk.chunkIndex, uint32_t(i));
    QCOMPARE(chunk.data.size(), size_t(MaxChunkBytes));
  }
  QCOMPARE(capture.body(), bytes.substr(0, size_t(Credit16) * MaxChunkBytes));
}

void FileSenderTests::ack_freesTheWindow()
{
  MemorySource source(repeated(300000, 'a', 'z'));
  Capture capture;
  FileSender sender(
      [&source](uint32_t maxBytes) { return source.read(maxBytes); },
      [&capture](const std::string &bytes) { capture.record(bytes); }
  );
  sender.offer(offerOf(TransferId, 300000), 0.0);
  sender.onAccept(acceptOf(TransferId, Credit16), 1.0);
  QCOMPARE(sender.sentChunks(), uint32_t(16));

  sender.onAck(ackOf(TransferId, 0), 2.0);

  QCOMPARE(sender.ackedChunks(), uint32_t(1));
  QCOMPARE(sender.sentChunks(), uint32_t(17));
  QCOMPARE(sender.inFlightChunks(), uint32_t(16));
  QCOMPARE(capture.lastChunk().chunkIndex, uint32_t(16));

  for (uint32_t index = 1; index < 17; ++index) {
    sender.onAck(ackOf(TransferId, index), 3.0);
  }

  QCOMPARE(sender.ackedChunks(), uint32_t(17));
  QCOMPARE(sender.sentChunks(), uint32_t(33));
  QCOMPARE(sender.inFlightChunks(), uint32_t(16));
  QCOMPARE(stateOf(sender), static_cast<int>(SenderState::Sending));
}

void FileSenderTests::credit_loweredToZero_stopsAndRaised_resumes()
{
  MemorySource source(repeated(1000000, 'a', 'z'));
  Capture capture;
  FileSender sender(
      [&source](uint32_t maxBytes) { return source.read(maxBytes); },
      [&capture](const std::string &message) { capture.record(message); }
  );
  sender.offer(offerOf(TransferId, 1000000), 0.0);
  sender.onAccept(acceptOf(TransferId, Credit16), 1.0);
  QCOMPARE(sender.sentChunks(), uint32_t(16));

  sender.onWindowUpdate(windowOf(TransferId, 0), 2.0);

  QCOMPARE(sender.credit(), uint16_t(0));
  QCOMPARE(sender.sentChunks(), uint32_t(16));
  QCOMPARE(sender.inFlightChunks(), uint32_t(16));
  for (uint32_t index = 0; index < 13; ++index) {
    sender.onAck(ackOf(TransferId, index), 3.0);
  }

  QCOMPARE(sender.ackedChunks(), uint32_t(13));
  QCOMPARE(sender.sentChunks(), uint32_t(16));
  QCOMPARE(sender.inFlightChunks(), uint32_t(3));

  sender.onWindowUpdate(windowOf(TransferId, 3), 4.0);

  // Three chunks are in flight already, so nothing goes out before an ack.
  QCOMPARE(sender.sentChunks(), uint32_t(16));
  for (uint32_t index = 13; index < 40; ++index) {
    sender.onAck(ackOf(TransferId, index), 5.0);
    QCOMPARE(sender.inFlightChunks(), uint32_t(3));
  }

  QCOMPARE(sender.ackedChunks(), uint32_t(40));
  QCOMPARE(sender.sentChunks(), uint32_t(43));
  QCOMPARE(sender.inFlightChunks(), uint32_t(3));
  QCOMPARE(stateOf(sender), static_cast<int>(SenderState::Sending));
}

void FileSenderTests::dataEnd_carriesChunkCountAndDigest()
{
  const std::string bytes = repeated(20000, 'a', 'z');
  MemorySource source(bytes);
  Capture capture;
  FileSender sender(
      [&source](uint32_t maxBytes) { return source.read(maxBytes); },
      [&capture](const std::string &message) { capture.record(message); }
  );
  sender.offer(offerOf(TransferId, bytes.size()), 0.0);
  sender.onAccept(acceptOf(TransferId, Credit16), 1.0);

  QCOMPARE(stateOf(sender), static_cast<int>(SenderState::Finished));
  QCOMPARE(sender.sentChunks(), uint32_t(3));
  QCOMPARE(capture.count(), size_t(5));
  QCOMPARE(capture.codeAt(4), codeOf(kMsgFFileDataEnd));

  const FileDataEndMsg end = capture.messageAt<FileDataEndMsg>(4);
  QCOMPARE(end.transferId, TransferId);
  QCOMPARE(end.chunkCount, uint32_t(3));
  QCOMPARE(end.digest.size(), size_t(DigestBytes));
  QCOMPARE(hex(end.digest), digestOf(bytes));
  QCOMPARE(capture.body(), bytes);
  QCOMPARE(capture.messageAt<FileChunkMsg>(3).data.size(), size_t(20000 - 2 * MaxChunkBytes));
  QCOMPARE(source.reads(), uint32_t(3));
}

void FileSenderTests::knownDigest_shortFileInShortChunks()
{
  MemorySource source("abc");
  source.setReadLimit(1);
  Capture capture;
  FileSender sender(
      [&source](uint32_t maxBytes) { return source.read(maxBytes); },
      [&capture](const std::string &message) { capture.record(message); }
  );
  sender.offer(offerOf(TransferId, 3), 0.0);
  sender.onAccept(acceptOf(TransferId, Credit16), 1.0);

  QCOMPARE(sender.sentChunks(), uint32_t(3));
  QCOMPARE(capture.messageAt<FileDataEndMsg>(4).chunkCount, uint32_t(3));
  QCOMPARE(capture.body(), std::string("abc"));
  QCOMPARE(hex(capture.messageAt<FileDataEndMsg>(4).digest), AbcDigestHex);
}

void FileSenderTests::emptyFile_endsAtOnce()
{
  MemorySource source("");
  Capture capture;
  FileSender sender(
      [&source](uint32_t maxBytes) { return source.read(maxBytes); },
      [&capture](const std::string &message) { capture.record(message); }
  );
  QVERIFY(sender.offer(offerOf(TransferId, 0), 0.0));
  sender.onAccept(acceptOf(TransferId, 0), 1.0);

  QCOMPARE(stateOf(sender), static_cast<int>(SenderState::Finished));
  QCOMPARE(sender.sentChunks(), uint32_t(0));
  QCOMPARE(sender.inFlightChunks(), uint32_t(0));
  QCOMPARE(capture.count(), size_t(2));
  QCOMPARE(capture.codeAt(1), codeOf(kMsgFFileDataEnd));

  const FileDataEndMsg end = capture.messageAt<FileDataEndMsg>(1);
  QCOMPARE(end.chunkCount, uint32_t(0));
  QCOMPARE(hex(end.digest), EmptyDigestHex);
}

void FileSenderTests::idleTimeout_cancelsAsStalled()
{
  MemorySource source(repeated(1000000, 'a', 'z'));
  Capture capture;
  FileSender sender(
      [&source](uint32_t maxBytes) { return source.read(maxBytes); },
      [&capture](const std::string &message) { capture.record(message); }
  );
  sender.offer(offerOf(TransferId, 1000000), 0.0);
  sender.onAccept(acceptOf(TransferId, Credit16), 1.0);

  sender.checkTimeout(30.9);
  QCOMPARE(stateOf(sender), static_cast<int>(SenderState::Sending));

  sender.onAck(ackOf(TransferId, 0), 30.9);
  sender.checkTimeout(60.8);
  QCOMPARE(stateOf(sender), static_cast<int>(SenderState::Sending));
  const uint32_t sentBefore = sender.sentChunks();
  const size_t countBefore = capture.count();

  sender.checkTimeout(61.0);

  QCOMPARE(stateOf(sender), static_cast<int>(SenderState::Cancelled));
  QCOMPARE(reasonOf(sender), static_cast<int>(CancelReason::Stalled));
  QCOMPARE(capture.count(), countBefore + 1);
  QCOMPARE(capture.lastCancel().reason, uint8_t(2));

  // Nothing brings a cancelled transfer back.
  sender.onAck(ackOf(TransferId, 1), 61.0);
  sender.onWindowUpdate(windowOf(TransferId, 50), 61.0);
  sender.pump(61.0);
  sender.onAccept(acceptOf(TransferId, 50), 61.0);

  QCOMPARE(sender.sentChunks(), sentBefore);
  QCOMPARE(capture.count(), countBefore + 1);
}

void FileSenderTests::windowUpdate_keepsTheTransferAlive()
{
  MemorySource source(repeated(1000000, 'a', 'z'));
  Capture capture;
  FileSender sender(
      [&source](uint32_t maxBytes) { return source.read(maxBytes); },
      [&capture](const std::string &message) { capture.record(message); }
  );
  sender.offer(offerOf(TransferId, 1000000), 0.0);
  sender.onAccept(acceptOf(TransferId, 0), 1.0);

  sender.onWindowUpdate(windowOf(TransferId, 0), 29.0);
  sender.checkTimeout(58.9);
  QCOMPARE(stateOf(sender), static_cast<int>(SenderState::Sending));

  sender.checkTimeout(59.5);
  QCOMPARE(stateOf(sender), static_cast<int>(SenderState::Cancelled));
  QCOMPARE(reasonOf(sender), static_cast<int>(CancelReason::Stalled));
}

void FileSenderTests::cancel_stopsTheSending()
{
  MemorySource source(repeated(1000000, 'a', 'z'));
  Capture capture;
  FileSender sender(
      [&source](uint32_t maxBytes) { return source.read(maxBytes); },
      [&capture](const std::string &message) { capture.record(message); }
  );
  sender.offer(offerOf(TransferId, 1000000), 0.0);
  sender.onAccept(acceptOf(TransferId, Credit16), 1.0);
  const uint32_t sentBefore = sender.sentChunks();
  const size_t countBefore = capture.count();

  sender.cancel(CancelReason::User, 2.0);

  QCOMPARE(stateOf(sender), static_cast<int>(SenderState::Cancelled));
  QCOMPARE(reasonOf(sender), static_cast<int>(CancelReason::User));
  QCOMPARE(capture.count(), countBefore + 1);
  QCOMPARE(capture.lastCancel().transferId, TransferId);
  QCOMPARE(capture.lastCancel().reason, uint8_t(0));

  sender.onAck(ackOf(TransferId, 0), 3.0);
  sender.onWindowUpdate(windowOf(TransferId, 100), 3.0);
  sender.pump(3.0);
  sender.cancel(CancelReason::Error, 4.0);

  QCOMPARE(sender.sentChunks(), sentBefore);
  QCOMPARE(capture.countOf(codeOf(kMsgFFileChunk)), size_t(Credit16));
  QCOMPARE(capture.countOf(codeOf(kMsgFFileCancel)), size_t(1));
  QCOMPARE(capture.countOf(codeOf(kMsgFFileDataEnd)), size_t(0));
}

void FileSenderTests::declined_sendsNothingMore()
{
  MemorySource source("abc");
  Capture capture;
  FileSender sender(
      [&source](uint32_t maxBytes) { return source.read(maxBytes); },
      [&capture](const std::string &message) { capture.record(message); }
  );
  sender.offer(offerOf(TransferId, 3), 0.0);

  sender.onAccept({TransferId, 3, Credit16}, 1.0);

  QCOMPARE(stateOf(sender), static_cast<int>(SenderState::Cancelled));
  QCOMPARE(reasonOf(sender), static_cast<int>(CancelReason::Declined));
  QCOMPARE(capture.count(), size_t(1));
  QCOMPARE(source.reads(), uint32_t(0));
  QCOMPARE(capture.codeAt(0), codeOf(kMsgFFileOffer));
}

void FileSenderTests::asked_isNotTheEnd_theOfferGoesOnWaiting()
{
  MemorySource source("abc");
  Capture capture;
  FileSender sender(
      [&source](uint32_t maxBytes) { return source.read(maxBytes); },
      [&capture](const std::string &message) { capture.record(message); }
  );
  sender.offer(offerOf(TransferId, 3), 0.0);

  // the peer asks its user: not a refusal, so the offer is not ended
  sender.onAccept({TransferId, deskflow::filetransfer::AnswerAsked, 0}, 1.0);

  QCOMPARE(stateOf(sender), static_cast<int>(SenderState::Offering));
  QCOMPARE(capture.count(), size_t(1));
  QCOMPARE(source.reads(), uint32_t(0));

  // the final answer ends the wait, as after any acceptance: the small file
  // is read at once and sent to its end
  sender.onAccept({TransferId, deskflow::filetransfer::AnswerAccept, Credit16}, 2.0);
  QCOMPARE(stateOf(sender), static_cast<int>(SenderState::Finished));
  QCOMPARE(source.reads(), uint32_t(1));
  QCOMPARE(capture.countOf(codeOf(kMsgFFileDataEnd)), size_t(1));
}

void FileSenderTests::slowSource_waitsForPump()
{
  MemorySource source(repeated(40000, 'a', 'z'));
  source.block(true);
  Capture capture;
  FileSender sender(
      [&source](uint32_t maxBytes) { return source.read(maxBytes); },
      [&capture](const std::string &message) { capture.record(message); }
  );
  sender.offer(offerOf(TransferId, 40000), 0.0);

  sender.onAccept(acceptOf(TransferId, Credit16), 1.0);

  QCOMPARE(sender.sentChunks(), uint32_t(0));
  QCOMPARE(stateOf(sender), static_cast<int>(SenderState::Sending));

  source.block(false);
  sender.pump(2.0);

  QCOMPARE(sender.sentChunks(), uint32_t(5));
  QCOMPARE(stateOf(sender), static_cast<int>(SenderState::Finished));
  QCOMPARE(capture.body(), repeated(40000, 'a', 'z'));
}

void FileSenderTests::sourceFailure_cancelsAsError()
{
  MemorySource source(repeated(40000, 'a', 'z'));
  Capture capture;
  FileSender sender(
      [&source](uint32_t maxBytes) { return source.read(maxBytes); },
      [&capture](const std::string &message) { capture.record(message); }
  );
  sender.offer(offerOf(TransferId, 40000), 0.0);

  // One chunk is sent and one is read ahead of a window of one.
  sender.onAccept(acceptOf(TransferId, 1), 1.0);
  QCOMPARE(sender.sentChunks(), uint32_t(1));
  source.fail();

  // The acknowledged window lets the chunk that was read ahead go out first.
  sender.onAck(ackOf(TransferId, 0), 2.0);

  QCOMPARE(stateOf(sender), static_cast<int>(SenderState::Cancelled));
  QCOMPARE(reasonOf(sender), static_cast<int>(CancelReason::Error));
  QCOMPARE(sender.sentChunks(), uint32_t(2));
  QCOMPARE(capture.lastCancel().reason, uint8_t(1));
}

void FileSenderTests::lateAndForeignMessages_areIgnored()
{
  MemorySource source(repeated(100000, 'a', 'z'));
  Capture capture;
  FileSender sender(
      [&source](uint32_t maxBytes) { return source.read(maxBytes); },
      [&capture](const std::string &message) { capture.record(message); }
  );
  sender.offer(offerOf(TransferId, 100000), 0.0);
  sender.onAccept(acceptOf(TransferId, 1), 1.0);
  QCOMPARE(sender.sentChunks(), uint32_t(1));

  // Another transfer: no state, no window, no timer.
  sender.onAck(ackOf(TransferId + 1, 0), 29.0);
  sender.onWindowUpdate(windowOf(TransferId + 1, 50), 29.0);
  sender.onCancel({TransferId + 1, 0});
  sender.checkTimeout(31.0);
  QCOMPARE(stateOf(sender), static_cast<int>(SenderState::Cancelled));
  QCOMPARE(reasonOf(sender), static_cast<int>(CancelReason::Stalled));
  QCOMPARE(capture.countOf(codeOf(kMsgFFileCancel)), size_t(1));

  // The same transfer again, this time with acks that free nothing.
  Capture second;
  FileSender again(
      [&source](uint32_t maxBytes) { return source.read(maxBytes); },
      [&second](const std::string &message) { second.record(message); }
  );
  again.offer(offerOf(TransferId, 100000), 0.0);
  again.onAccept(acceptOf(TransferId, 1), 1.0);

  again.onAck(ackOf(TransferId, 5), 2.0);
  QCOMPARE(again.ackedChunks(), uint32_t(0));
  QCOMPARE(again.sentChunks(), uint32_t(1));
  again.onAck(ackOf(TransferId, 0), 3.0);
  QCOMPARE(again.ackedChunks(), uint32_t(1));
  QCOMPARE(again.sentChunks(), uint32_t(2));
  again.onAck(ackOf(TransferId, 0), 4.0);
  QCOMPARE(again.ackedChunks(), uint32_t(1));
  QCOMPARE(again.sentChunks(), uint32_t(2));
}

void FileSenderTests::offerTimeout_cancelsAsStalled()
{
  MemorySource source("abc");
  Capture capture;
  FileSender sender(
      [&source](uint32_t maxBytes) { return source.read(maxBytes); },
      [&capture](const std::string &message) { capture.record(message); }
  );
  sender.offer(offerOf(TransferId, 3), 0.0);

  sender.checkTimeout(29.9);
  QCOMPARE(stateOf(sender), static_cast<int>(SenderState::Offering));

  sender.checkTimeout(30.0);
  QCOMPARE(stateOf(sender), static_cast<int>(SenderState::Cancelled));
  QCOMPARE(reasonOf(sender), static_cast<int>(CancelReason::Stalled));
  QCOMPARE(capture.lastCancel().reason, uint8_t(2));

  sender.onAccept(acceptOf(TransferId, Credit16), 30.0);
  QCOMPARE(capture.countOf(codeOf(kMsgFFileChunk)), size_t(0));
  QCOMPARE(capture.count(), size_t(2));
}

void FileSenderTests::peerCancel_sendsNothingBack()
{
  MemorySource source(repeated(1000000, 'a', 'z'));
  Capture capture;
  FileSender sender(
      [&source](uint32_t maxBytes) { return source.read(maxBytes); },
      [&capture](const std::string &message) { capture.record(message); }
  );
  sender.offer(offerOf(TransferId, 100000), 0.0);
  sender.onAccept(acceptOf(TransferId, Credit16), 1.0);
  const size_t countBefore = capture.count();

  sender.onCancel({TransferId, 3});

  QCOMPARE(stateOf(sender), static_cast<int>(SenderState::Cancelled));
  QCOMPARE(reasonOf(sender), static_cast<int>(CancelReason::PeerGone));
  QCOMPARE(capture.count(), countBefore);
}

void FileSenderTests::result_isRecordedOnlyAfterTheEnd()
{
  MemorySource source("abc");
  Capture capture;
  FileSender sender(
      [&source](uint32_t maxBytes) { return source.read(maxBytes); },
      [&capture](const std::string &message) { capture.record(message); }
  );
  FileResultMsg result{TransferId, 0, "abc.txt"};
  QCOMPARE(sender.resultStatus(), deskflow::filetransfer::NoResult);

  sender.offer(offerOf(TransferId, 3), 0.0);
  sender.onResult(result);
  QCOMPARE(sender.resultStatus(), deskflow::filetransfer::NoResult);

  sender.onAccept(acceptOf(TransferId, Credit16), 1.0);
  sender.onResult(FileResultMsg{TransferId + 1, 0, "abc.txt"});
  QCOMPARE(sender.resultStatus(), deskflow::filetransfer::NoResult);

  sender.onResult(result);
  QCOMPARE(sender.resultStatus(), uint8_t(0));
  QCOMPARE(stateOf(sender), static_cast<int>(SenderState::Finished));
}

void FileSenderTests::offer_twice_failsAndTheSenderCanBeReused()
{
  MemorySource source("abc");
  Capture capture;
  FileSender sender(
      [&source](uint32_t maxBytes) { return source.read(maxBytes); },
      [&capture](const std::string &message) { capture.record(message); }
  );
  QVERIFY(sender.offer(offerOf(TransferId, 3), 0.0));

  QVERIFY(!sender.offer(offerOf(TransferId + 1, 3), 1.0));
  QVERIFY(!sender.offer(offerOf(0, 3), 1.0));
  QCOMPARE(capture.count(), size_t(1));
  QCOMPARE(sender.transferId(), TransferId);
  sender.cancel(CancelReason::User, 2.0);

  QVERIFY(sender.offer(offerOf(TransferId + 1, 3), 3.0));

  QCOMPARE(sender.transferId(), TransferId + 1);
  QCOMPARE(sender.sentChunks(), uint32_t(0));
  QCOMPARE(sender.ackedChunks(), uint32_t(0));
  sender.onAccept(acceptOf(TransferId + 1, 1), 4.0);
  sender.onAck(ackOf(TransferId + 1, 0), 5.0);
  QCOMPARE(sender.sentChunks(), uint32_t(1));
  QCOMPARE(stateOf(sender), static_cast<int>(SenderState::Finished));
  QCOMPARE(capture.messageAt<FileDataEndMsg>(4).chunkCount, uint32_t(1));
  QCOMPARE(hex(capture.messageAt<FileDataEndMsg>(4).digest), AbcDigestHex);
}

QTEST_MAIN(FileSenderTests)
#include "FileSenderTests.moc"
