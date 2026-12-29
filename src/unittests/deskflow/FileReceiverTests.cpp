/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/filetransfer/FileReceiver.h"

#include "../shared/MemoryStream.h"

#include "base/Log.h"

#include <QByteArrayView>
#include <QCryptographicHash>
#include <QTest>

#include <algorithm>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

using deskflow::filetransfer::AnswerAccept;
using deskflow::filetransfer::AnswerBusy;
using deskflow::filetransfer::AnswerNoSpace;
using deskflow::filetransfer::decode;
using deskflow::filetransfer::FileAcceptMsg;
using deskflow::filetransfer::FileAckMsg;
using deskflow::filetransfer::FileCancelMsg;
using deskflow::filetransfer::FileChunkMsg;
using deskflow::filetransfer::FileDataEndMsg;
using deskflow::filetransfer::FileOfferMsg;
using deskflow::filetransfer::FileReceiver;
using deskflow::filetransfer::FileResultMsg;
using deskflow::filetransfer::kMsgFFileAccept;
using deskflow::filetransfer::kMsgFFileAck;
using deskflow::filetransfer::kMsgFFileCancel;
using deskflow::filetransfer::kMsgFFileChunk;
using deskflow::filetransfer::kMsgFFileResult;
using deskflow::filetransfer::ReceiverSink;
using deskflow::filetransfer::ReceiverState;
using deskflow::filetransfer::splitFileSize;
using deskflow::filetransfer::TransferResultCancelled;
using deskflow::filetransfer::TransferResultDigest;
using deskflow::filetransfer::TransferResultDisk;
using deskflow::filetransfer::TransferResultOk;
using deskflow::filetransfer::TransferResultPeerGone;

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

ReceiverSink sinkOf(FakeSink &sink)
{
  ReceiverSink result;
  result.openTemp = [&sink]() { return sink.open(); };
  result.write = [&sink](const char *data, uint32_t size) { return sink.write(data, size); };
  result.nameExists = [&sink](const QString &name) { return sink.exists(name); };
  result.renameTemp = [&sink](const QString &name) { return sink.rename(name); };
  result.discardTemp = [&sink]() { sink.discard(); };
  return result;
}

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

  size_t countOf(const std::string &code) const
  {
    return static_cast<size_t>(std::count_if(m_messages.begin(), m_messages.end(), [&code](const std::string &message) {
      return message.compare(0, 4, code) == 0;
    }));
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

FileOfferMsg offerOf(uint32_t transferId, uint64_t size, const std::string &name = "notes.txt")
{
  FileOfferMsg msg;
  msg.transferId = transferId;
  const auto words = splitFileSize(size);
  msg.sizeHigh = words.first;
  msg.sizeLow = words.second;
  msg.fileName = name;
  return msg;
}

FileChunkMsg chunkOf(uint32_t transferId, uint32_t index, const std::string &data)
{
  return {transferId, index, data};
}

/** endOf ends the data with the digest of the body that was sent. */
FileDataEndMsg endOf(uint32_t transferId, uint32_t chunkCount, const std::string &body)
{
  FileDataEndMsg msg;
  msg.transferId = transferId;
  msg.chunkCount = chunkCount;
  const std::string digestHex = digestOf(body);
  for (size_t i = 0; i < digestHex.size(); i += 2) {
    const auto byte = static_cast<uint8_t>(std::stoi(digestHex.substr(i, 2), nullptr, 16));
    msg.digest.push_back(byte);
  }
  return msg;
}

int stateOf(const FileReceiver &receiver)
{
  return static_cast<int>(receiver.state());
}

} // namespace

#ifdef FT_HARNESS
#define FT_TEST_LIST(F)                                                                                                \
  F(offer_repliesAcceptWithDefaultCredit)                                                                              \
  F(chunks_areWrittenAndAcked)                                                                                         \
  F(emptyFile_landsWithoutChunks)                                                                                      \
  F(dataEnd_landsWithTheOfferedName)                                                                                   \
  F(finalName_takesTheLastPathElement)                                                                                 \
  F(collision_picksTheNextAvailableName)                                                                               \
  F(collision_allTaken_failsAsDisk)                                                                                    \
  F(digestMismatch_failsAsDigest)                                                                                      \
  F(chunkCountMismatch_failsAsDigest)                                                                                  \
  F(sizeShortfall_failsAsDigest)                                                                                       \
  F(overrunByOneByte_cancelsWithError)                                                                                 \
  F(writeFailure_failsAsDisk)                                                                                          \
  F(openFailure_repliesNoSpaceAndRecovers)                                                                             \
  F(renameFailure_failsAsDisk)                                                                                         \
  F(peerCancel_discardsAndReports)                                                                                     \
  F(cancel_reasonPeerGone_reportsPeerGone)                                                                             \
  F(lateAndForeignMessages_areIgnored)
#define FT_SLOT(name) run(static_cast<void (T::*)()>(&T::name), #name);
#endif

class FileReceiverTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:

  // Test are run in order top to bottom
  void offer_repliesAcceptWithDefaultCredit();
  void chunks_areWrittenAndAcked();
  void emptyFile_landsWithoutChunks();
  void dataEnd_landsWithTheOfferedName();
  void finalName_takesTheLastPathElement();
  void collision_picksTheNextAvailableName();
  void collision_allTaken_failsAsDisk();
  void digestMismatch_failsAsDigest();
  void chunkCountMismatch_failsAsDigest();
  void sizeShortfall_failsAsDigest();
  void overrunByOneByte_cancelsWithError();
  void writeFailure_failsAsDisk();
  void openFailure_repliesNoSpaceAndRecovers();
  void renameFailure_failsAsDisk();
  void peerCancel_discardsAndReports();
  void cancel_reasonPeerGone_reportsPeerGone();
  void lateAndForeignMessages_areIgnored();

private:
  // ProtocolUtil logs on every read and write and needs the log to exist.
  [[maybe_unused]] Log m_log;
};

void FileReceiverTests::offer_repliesAcceptWithDefaultCredit()
{
  FakeSink storage;
  Capture capture;
  FileReceiver receiver(sinkOf(storage), [&capture](const std::string &bytes) { capture.record(bytes); });

  receiver.onOffer(offerOf(TransferId, 10));

  QCOMPARE(stateOf(receiver), static_cast<int>(ReceiverState::Receiving));
  QCOMPARE(storage.opens(), uint32_t(1));
  QCOMPARE(capture.count(), size_t(1));
  QCOMPARE(capture.codeAt(0), codeOf(kMsgFFileAccept));
  const FileAcceptMsg answer = capture.messageAt<FileAcceptMsg>(0);
  QCOMPARE(answer.transferId, TransferId);
  QCOMPARE(answer.result, AnswerAccept);
  QCOMPARE(answer.credit, uint16_t(16));
  // The final name is not looked at before the digest check.
  QCOMPARE(storage.existsCalls(), uint32_t(0));

  // An offer with the invalid id 0 is ignored even when busy.
  receiver.onOffer(offerOf(0, 1));
  QCOMPARE(capture.count(), size_t(1));
  QCOMPARE(stateOf(receiver), static_cast<int>(ReceiverState::Receiving));
}

void FileReceiverTests::chunks_areWrittenAndAcked()
{
  FakeSink storage;
  Capture capture;
  FileReceiver receiver(sinkOf(storage), [&capture](const std::string &bytes) { capture.record(bytes); });
  receiver.onOffer(offerOf(TransferId, 10));

  receiver.onChunk(chunkOf(TransferId, 0, "hello"));
  QCOMPARE(capture.codeAt(1), codeOf(kMsgFFileAck));
  QCOMPARE(capture.messageAt<FileAckMsg>(1).chunkIndex, uint32_t(0));
  QCOMPARE(receiver.receivedBytes(), uint64_t(5));
  QCOMPARE(receiver.receivedChunks(), uint32_t(1));

  receiver.onChunk(chunkOf(TransferId, 1, "world"));
  QCOMPARE(capture.messageAt<FileAckMsg>(2).chunkIndex, uint32_t(1));
  QCOMPARE(receiver.receivedBytes(), uint64_t(10));
  QCOMPARE(receiver.receivedChunks(), uint32_t(2));
  QCOMPARE(storage.body(), std::string("helloworld"));
  QCOMPARE(storage.writes(), uint32_t(2));
}

void FileReceiverTests::emptyFile_landsWithoutChunks()
{
  FakeSink storage;
  Capture capture;
  FileReceiver receiver(sinkOf(storage), [&capture](const std::string &bytes) { capture.record(bytes); });
  receiver.onOffer(offerOf(TransferId, 0));
  QCOMPARE(capture.codeAt(0), codeOf(kMsgFFileAccept));

  receiver.onDataEnd(endOf(TransferId, 0, ""));

  QCOMPARE(stateOf(receiver), static_cast<int>(ReceiverState::Finished));
  QCOMPARE(receiver.finalName(), QString("notes.txt"));
  QCOMPARE(storage.renames(), uint32_t(1));
  QCOMPARE(storage.discards(), uint32_t(0));
  QCOMPARE(capture.countOf(codeOf(kMsgFFileResult)), size_t(1));
  const FileResultMsg result = capture.messageAt<FileResultMsg>(1);
  QCOMPARE(result.transferId, TransferId);
  QCOMPARE(result.status, TransferResultOk);
  QCOMPARE(result.fileName, std::string("notes.txt"));
  QCOMPARE(hex(endOf(TransferId, 0, "").digest), EmptyDigestHex);
}

void FileReceiverTests::dataEnd_landsWithTheOfferedName()
{
  const std::string body = "abc";
  FakeSink storage;
  Capture capture;
  FileReceiver receiver(sinkOf(storage), [&capture](const std::string &bytes) { capture.record(bytes); });
  receiver.onOffer(offerOf(TransferId, 3));
  receiver.onChunk(chunkOf(TransferId, 0, body));
  QCOMPARE(hex(endOf(TransferId, 1, body).digest), AbcDigestHex);

  receiver.onDataEnd(endOf(TransferId, 1, body));

  QCOMPARE(stateOf(receiver), static_cast<int>(ReceiverState::Finished));
  QCOMPARE(storage.final(), QString("notes.txt"));
  QCOMPARE(storage.existsCalls(), uint32_t(1));
  QCOMPARE(storage.discards(), uint32_t(0));
  const FileResultMsg result = capture.messageAt<FileResultMsg>(2);
  QCOMPARE(result.status, TransferResultOk);
  QCOMPARE(result.fileName, std::string("notes.txt"));
}

void FileReceiverTests::finalName_takesTheLastPathElement()
{
  FakeSink storage;
  Capture capture;
  FileReceiver receiver(sinkOf(storage), [&capture](const std::string &bytes) { capture.record(bytes); });
  receiver.onOffer(offerOf(TransferId, 0, "../evil.txt"));
  receiver.onDataEnd(endOf(TransferId, 0, ""));

  QCOMPARE(stateOf(receiver), static_cast<int>(ReceiverState::Finished));
  QCOMPARE(receiver.finalName(), QString("evil.txt"));
}

void FileReceiverTests::collision_picksTheNextAvailableName()
{
  FakeSink storage;
  storage.take("notes.txt");
  Capture capture;
  FileReceiver receiver(sinkOf(storage), [&capture](const std::string &bytes) { capture.record(bytes); });
  receiver.onOffer(offerOf(TransferId, 0));
  receiver.onDataEnd(endOf(TransferId, 0, ""));

  QCOMPARE(stateOf(receiver), static_cast<int>(ReceiverState::Finished));
  QCOMPARE(receiver.finalName(), QString("notes (1).txt"));
  QCOMPARE(storage.final(), QString("notes (1).txt"));
}

void FileReceiverTests::collision_allTaken_failsAsDisk()
{
  FakeSink storage;
  for (int index = 0; index <= 9999; ++index) {
    storage.take(std::string("notes") + (index == 0 ? std::string() : " (" + std::to_string(index) + ")") + ".txt");
  }
  Capture capture;
  FileReceiver receiver(sinkOf(storage), [&capture](const std::string &bytes) { capture.record(bytes); });
  receiver.onOffer(offerOf(TransferId, 0));
  receiver.onDataEnd(endOf(TransferId, 0, ""));

  QCOMPARE(stateOf(receiver), static_cast<int>(ReceiverState::Failed));
  QCOMPARE(storage.discards(), uint32_t(1));
  QCOMPARE(storage.renames(), uint32_t(0));
  QCOMPARE(capture.messageAt<FileResultMsg>(1).status, TransferResultDisk);
  QCOMPARE(capture.messageAt<FileResultMsg>(1).fileName, std::string());
}

void FileReceiverTests::digestMismatch_failsAsDigest()
{
  FakeSink storage;
  Capture capture;
  FileReceiver receiver(sinkOf(storage), [&capture](const std::string &bytes) { capture.record(bytes); });
  receiver.onOffer(offerOf(TransferId, 3));
  receiver.onChunk(chunkOf(TransferId, 0, "abc"));

  FileDataEndMsg end = endOf(TransferId, 1, "abc");
  ++end.digest.front();
  receiver.onDataEnd(end);

  QCOMPARE(stateOf(receiver), static_cast<int>(ReceiverState::Failed));
  QCOMPARE(storage.discards(), uint32_t(1));
  QCOMPARE(storage.renames(), uint32_t(0));
  QCOMPARE(capture.messageAt<FileResultMsg>(2).status, TransferResultDigest);
}

void FileReceiverTests::chunkCountMismatch_failsAsDigest()
{
  FakeSink storage;
  Capture capture;
  FileReceiver receiver(sinkOf(storage), [&capture](const std::string &bytes) { capture.record(bytes); });
  receiver.onOffer(offerOf(TransferId, 3));
  receiver.onChunk(chunkOf(TransferId, 0, "abc"));

  receiver.onDataEnd(endOf(TransferId, 2, "abc"));

  QCOMPARE(stateOf(receiver), static_cast<int>(ReceiverState::Failed));
  QCOMPARE(storage.discards(), uint32_t(1));
  QCOMPARE(capture.messageAt<FileResultMsg>(2).status, TransferResultDigest);
}

void FileReceiverTests::sizeShortfall_failsAsDigest()
{
  FakeSink storage;
  Capture capture;
  FileReceiver receiver(sinkOf(storage), [&capture](const std::string &bytes) { capture.record(bytes); });
  receiver.onOffer(offerOf(TransferId, 4));
  receiver.onChunk(chunkOf(TransferId, 0, "abc"));

  receiver.onDataEnd(endOf(TransferId, 1, "abc"));

  QCOMPARE(stateOf(receiver), static_cast<int>(ReceiverState::Failed));
  QCOMPARE(storage.discards(), uint32_t(1));
  QCOMPARE(storage.renames(), uint32_t(0));
  QCOMPARE(capture.messageAt<FileResultMsg>(2).status, TransferResultDigest);
}

void FileReceiverTests::overrunByOneByte_cancelsWithError()
{
  FakeSink storage;
  Capture capture;
  FileReceiver receiver(sinkOf(storage), [&capture](const std::string &bytes) { capture.record(bytes); });
  receiver.onOffer(offerOf(TransferId, 3));
  receiver.onChunk(chunkOf(TransferId, 0, "abc"));

  receiver.onChunk(chunkOf(TransferId, 1, "!"));

  QCOMPARE(stateOf(receiver), static_cast<int>(ReceiverState::Failed));
  QCOMPARE(storage.discards(), uint32_t(1));
  QCOMPARE(capture.countOf(codeOf(kMsgFFileCancel)), size_t(1));
  const FileCancelMsg cancel = capture.messageAt<FileCancelMsg>(2);
  QCOMPARE(cancel.transferId, TransferId);
  QCOMPARE(cancel.reason, uint8_t(1));
  QCOMPARE(capture.countOf(codeOf(kMsgFFileAck)), size_t(1));

  // The transfer is over; further messages are ignored.
  receiver.onDataEnd(endOf(TransferId, 1, "abc"));
  QCOMPARE(capture.count(), size_t(3));
  QCOMPARE(storage.renames(), uint32_t(0));
}

void FileReceiverTests::writeFailure_failsAsDisk()
{
  FakeSink storage;
  storage.failWriteAt(1);
  Capture capture;
  FileReceiver receiver(sinkOf(storage), [&capture](const std::string &bytes) { capture.record(bytes); });
  receiver.onOffer(offerOf(TransferId, 10));
  receiver.onChunk(chunkOf(TransferId, 0, "hello"));

  receiver.onChunk(chunkOf(TransferId, 1, "world"));

  QCOMPARE(stateOf(receiver), static_cast<int>(ReceiverState::Failed));
  QCOMPARE(storage.writes(), uint32_t(1));
  QCOMPARE(storage.discards(), uint32_t(1));
  QCOMPARE(capture.countOf(codeOf(kMsgFFileAck)), size_t(1));
  QCOMPARE(capture.messageAt<FileResultMsg>(2).status, TransferResultDisk);
  QCOMPARE(capture.messageAt<FileResultMsg>(2).fileName, std::string());
}

void FileReceiverTests::openFailure_repliesNoSpaceAndRecovers()
{
  FakeSink storage;
  storage.failOpen(true);
  Capture capture;
  FileReceiver receiver(sinkOf(storage), [&capture](const std::string &bytes) { capture.record(bytes); });

  receiver.onOffer(offerOf(TransferId, 3));

  QCOMPARE(stateOf(receiver), static_cast<int>(ReceiverState::Idle));
  QCOMPARE(capture.codeAt(0), codeOf(kMsgFFileAccept));
  QCOMPARE(capture.messageAt<FileAcceptMsg>(0).result, AnswerNoSpace);
  QCOMPARE(capture.messageAt<FileAcceptMsg>(0).credit, uint16_t(0));

  // A later offer is answered again as if nothing had happened.
  storage.failOpen(false);
  receiver.onOffer(offerOf(TransferId + 1, 3));
  QCOMPARE(stateOf(receiver), static_cast<int>(ReceiverState::Receiving));
  QCOMPARE(capture.messageAt<FileAcceptMsg>(1).result, AnswerAccept);
}

void FileReceiverTests::renameFailure_failsAsDisk()
{
  FakeSink storage;
  storage.failRename(true);
  Capture capture;
  FileReceiver receiver(sinkOf(storage), [&capture](const std::string &bytes) { capture.record(bytes); });
  receiver.onOffer(offerOf(TransferId, 0));
  receiver.onDataEnd(endOf(TransferId, 0, ""));

  QCOMPARE(stateOf(receiver), static_cast<int>(ReceiverState::Failed));
  QCOMPARE(storage.discards(), uint32_t(1));
  QCOMPARE(receiver.finalName().isEmpty(), true);
  QCOMPARE(capture.messageAt<FileResultMsg>(1).status, TransferResultDisk);
}

void FileReceiverTests::peerCancel_discardsAndReports()
{
  FakeSink storage;
  Capture capture;
  FileReceiver receiver(sinkOf(storage), [&capture](const std::string &bytes) { capture.record(bytes); });
  receiver.onOffer(offerOf(TransferId, 10));
  receiver.onChunk(chunkOf(TransferId, 0, "hello"));

  receiver.onCancel({TransferId, 0});

  QCOMPARE(stateOf(receiver), static_cast<int>(ReceiverState::Cancelled));
  QCOMPARE(storage.discards(), uint32_t(1));
  QCOMPARE(storage.renames(), uint32_t(0));
  QCOMPARE(capture.countOf(codeOf(kMsgFFileCancel)), size_t(0));
  QCOMPARE(capture.messageAt<FileResultMsg>(2).status, TransferResultCancelled);
  QCOMPARE(capture.messageAt<FileResultMsg>(2).fileName, std::string());
}

void FileReceiverTests::cancel_reasonPeerGone_reportsPeerGone()
{
  FakeSink storage;
  Capture capture;
  FileReceiver receiver(sinkOf(storage), [&capture](const std::string &bytes) { capture.record(bytes); });
  receiver.onOffer(offerOf(TransferId, 3));

  receiver.onCancel({TransferId, 3});

  QCOMPARE(stateOf(receiver), static_cast<int>(ReceiverState::Cancelled));
  QCOMPARE(storage.discards(), uint32_t(1));
  QCOMPARE(storage.renames(), uint32_t(0));
  QCOMPARE(capture.countOf(codeOf(kMsgFFileCancel)), size_t(0));
  QCOMPARE(capture.messageAt<FileResultMsg>(1).status, TransferResultPeerGone);
  QCOMPARE(capture.messageAt<FileResultMsg>(1).fileName, std::string());
}

void FileReceiverTests::lateAndForeignMessages_areIgnored()
{
  FakeSink storage;
  Capture capture;
  FileReceiver receiver(sinkOf(storage), [&capture](const std::string &bytes) { capture.record(bytes); });

  // Without an offer nothing is written, answered or kept.
  receiver.onChunk(chunkOf(TransferId, 0, "abc"));
  receiver.onDataEnd(endOf(TransferId, 1, "abc"));
  receiver.onCancel({TransferId, 0});
  QCOMPARE(capture.count(), size_t(0));
  QCOMPARE(storage.opens(), uint32_t(0));
  QCOMPARE(stateOf(receiver), static_cast<int>(ReceiverState::Idle));

  // A chunk of another transfer is ignored while one is active.
  receiver.onOffer(offerOf(TransferId, 3));
  receiver.onChunk(chunkOf(TransferId + 5, 0, "xyz"));
  QCOMPARE(storage.writes(), uint32_t(0));
  QCOMPARE(receiver.receivedBytes(), uint64_t(0));
  QCOMPARE(capture.count(), size_t(1));

  receiver.onChunk(chunkOf(TransferId, 0, "abc"));
  // A second offer with another id is refused busy.
  receiver.onOffer(offerOf(TransferId + 1, 3));
  QCOMPARE(capture.count(), size_t(3));
  QCOMPARE(capture.codeAt(1), codeOf(kMsgFFileAck));
  QCOMPARE(capture.codeAt(2), codeOf(kMsgFFileAccept));
  QCOMPARE(capture.messageAt<FileAcceptMsg>(2).result, AnswerBusy);
  QCOMPARE(capture.messageAt<FileAcceptMsg>(2).transferId, TransferId + 1);

  // The active transfer still lands after the busy refusal.
  receiver.onDataEnd(endOf(TransferId, 1, "abc"));
  QCOMPARE(stateOf(receiver), static_cast<int>(ReceiverState::Finished));
  QCOMPARE(receiver.finalName(), QString("notes.txt"));

  // After the end nothing is written, answered or kept.
  receiver.onChunk(chunkOf(TransferId, 1, "def"));
  receiver.onDataEnd(endOf(TransferId, 1, "abc"));
  receiver.onCancel({TransferId, 0});
  QCOMPARE(storage.writes(), uint32_t(1));
  QCOMPARE(storage.discards(), uint32_t(0));
  QCOMPARE(capture.count(), size_t(4));
  QCOMPARE(receiver.receivedChunks(), uint32_t(1));
}

QTEST_MAIN(FileReceiverTests)

#ifndef FT_HARNESS
#include "FileReceiverTests.moc"
#endif
