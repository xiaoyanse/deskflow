/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2027 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "../shared/LogCapture.h"
#include "base/Log.h"
#include "common/IpcPayload.h"
#include "deskflow/filetransfer/FileReceiver.h"
#include "deskflow/filetransfer/FileSender.h"
#include "deskflow/filetransfer/FileSettings.h"
#include "deskflow/filetransfer/FileTransferWorker.h"
#include "deskflow/filetransfer/SendThrottle.h"

#include <QTest>

#include <atomic>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace deskflow::test {

namespace {

using filetransfer::FileSender;
using filetransfer::FileSettings;
using filetransfer::SendThrottle;

filetransfer::FileOfferMsg offerOf(uint32_t transferId, uint64_t size)
{
  filetransfer::FileOfferMsg msg;
  msg.transferId = transferId;
  msg.sizeHigh = static_cast<uint32_t>(size >> 32);
  msg.sizeLow = static_cast<uint32_t>(size & 0xFFFFFFFFu);
  msg.fileName = "notes.txt";
  return msg;
}

//! MemorySource hands the bytes of a string out in reads.
class MemorySource
{
public:
  explicit MemorySource(std::string bytes) : m_bytes(std::move(bytes))
  {
  }

  deskflow::filetransfer::SourceResult read(uint32_t maxBytes)
  {
    if (m_offset >= m_bytes.size()) {
      return {std::string(), true, false};
    }
    const auto part = m_bytes.substr(m_offset, maxBytes);
    m_offset += part.size();
    return {part, false, false};
  }

private:
  std::string m_bytes;
  size_t m_offset = 0;
};

//! Capture keeps every message the sender emitted, as the wire saw it.
class Capture
{
public:
  void record(const std::string &bytes)
  {
    m_messages.push_back(bytes);
  }

  const std::vector<std::string> &messages() const
  {
    return m_messages;
  }

private:
  std::vector<std::string> m_messages;
};

} // namespace

class SendThrottleTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void initTestCase();

  void unlimited_grantsEverything_andKeepsNoState();
  void capped_neverGivesMoreThanTheRateAllows();
  void idle_doesNotAccumulatePastTheBucket();
  void concurrentAsks_neverGrantMoreThanTheBucketHolds();
  void sender_withoutThrottle_andWithUnlimitedOne_sendTheSameBytes();
  void sender_capped_sendsAboutTheRate();
  void tickMillisecondsFor_keepsTheOriginalTickUnlessLimited();
  void settings_payloadCarriesTheCap_andReadsMissingAsNone();
  void settings_bounds_areRejectedOutsideTheRange();

private:
  // One per test program: the code under test logs through it.
  [[maybe_unused]] Log m_log;
};

void SendThrottleTests::initTestCase()
{
}

void SendThrottleTests::unlimited_grantsEverything_andKeepsNoState()
{
  double now = 100.0;
  SendThrottle throttle([&now] { return now; });
  QVERIFY(!throttle.limited());
  for (int i = 0; i < 1000; ++i) {
    now += 5.0;
    QVERIFY(throttle.acquire(8192));
  }
  // the rate is set and unset again: the state is dropped with the cap
  throttle.configureRateKb(64);
  QVERIFY(throttle.limited());
  throttle.configureRateKb(0);
  QVERIFY(!throttle.limited());
  now += 5.0;
  QVERIFY(throttle.acquire(8192));
}

void SendThrottleTests::capped_neverGivesMoreThanTheRateAllows()
{
  double now = 100.0;
  SendThrottle throttle([&now] { return now; });
  throttle.configureRateKb(64); // 64 KiB/s is 8 chunks of 8 KiB per second

  // the bucket starts full: while time stands still it lets go of one bucket
  int granted = 0;
  while (throttle.acquire(8192)) {
    ++granted;
  }
  QCOMPARE(granted, 8);
  // the bucket is refilled as time goes: the first second lets go of one
  // second of the rate on top of that, which is eight more chunks
  int grantedInFirstSecond = 0;
  // ten seconds are walked in steps of an eighth, the size of one chunk
  for (int step = 0; step < 80; ++step) {
    now += 0.125;
    while (throttle.acquire(8192)) {
      ++granted;
    }
    if (step == 7) {
      grantedInFirstSecond = granted;
    }
  }
  QCOMPARE(grantedInFirstSecond, 16);
  // time does not move, so nothing is refilled: the next ask waits
  QVERIFY(!throttle.acquire(8192));
  // the bucket at the start plus ten seconds of the rate, give or take one chunk
  QVERIFY(granted <= 8 + 80 + 1);
}

void SendThrottleTests::concurrentAsks_neverGrantMoreThanTheBucketHolds()
{
  // the clock does not move, so nothing is refilled: whatever four senders
  // take at once adds up to the one bucket and not a byte over it
  double now = 100.0;
  SendThrottle throttle([&now] { return now; });
  throttle.configureRateKb(64); // one bucket is eight chunks

  std::atomic<int> granted{0};
  auto drain = [&] {
    while (throttle.acquire(8192)) {
      ++granted;
    }
  };
  std::thread senders[] = {std::thread(drain), std::thread(drain), std::thread(drain), std::thread(drain)};
  for (auto &sender : senders) {
    sender.join();
  }
  QCOMPARE(granted.load(), 8);
}

void SendThrottleTests::idle_doesNotAccumulatePastTheBucket()
{
  double now = 100.0;
  SendThrottle throttle([&now] { return now; });
  throttle.configureRateKb(64);

  // a hundred idle seconds would give a thousand chunks if it accumulated;
  // the bucket holds one second of the rate, which is eight chunks
  now += 100.0;
  int granted = 0;
  while (throttle.acquire(8192)) {
    ++granted;
  }
  QCOMPARE(granted, 8);
}

void SendThrottleTests::sender_withoutThrottle_andWithUnlimitedOne_sendTheSameBytes()
{
  const std::string body(200000, 'a');
  std::vector<std::string> plain;
  {
    MemorySource source(body);
    Capture capture;
    FileSender sender(
        [&source](uint32_t maxBytes) { return source.read(maxBytes); },
        [&plain](const std::string &bytes) { plain.push_back(bytes); }
    );
    const filetransfer::FileAcceptMsg accept{1, filetransfer::AnswerAccept, 64};
    sender.offer(offerOf(1, body.size()), 0.0);
    sender.onAccept(accept, 1.0);
    for (int i = 1; i <= 40; ++i) {
      sender.onAck(filetransfer::FileAckMsg{1, static_cast<uint32_t>(i)}, 1.0 + i * 0.01);
    }
  }
  std::vector<std::string> unlimited;
  {
    double now = 100.0;
    auto throttle = std::make_shared<SendThrottle>([&now] { return now; });
    MemorySource source(body);
    Capture capture;
    [&capture](const std::string &bytes) { (void)bytes; };
    FileSender sender(
        [&source](uint32_t maxBytes) { return source.read(maxBytes); },
        [&unlimited](const std::string &bytes) { unlimited.push_back(bytes); }, throttle
    );
    sender.offer(offerOf(1, body.size()), 0.0);
    sender.onAccept(filetransfer::FileAcceptMsg{1, filetransfer::AnswerAccept, 64}, 1.0);
    for (int i = 1; i <= 40; ++i) {
      now += 0.01;
      sender.onAck(filetransfer::FileAckMsg{1, static_cast<uint32_t>(i)}, now);
    }
  }
  QCOMPARE(plain.size(), unlimited.size());
  QVERIFY(plain.size() > 10);
  QCOMPARE(plain, unlimited);
}

void SendThrottleTests::sender_capped_sendsAboutTheRate()
{
  // one clock for the whole case, and it only moves forward: the product
  // reads a monotonic one
  double now = 0.0;
  auto throttle = std::make_shared<SendThrottle>([&now] { return now; });
  throttle->configureRateKb(64); // 64 KiB/s

  const std::string body(1024 * 1024, 'x');
  MemorySource source(body);
  FileSender sender(
      [&source](uint32_t maxBytes) { return source.read(maxBytes); }, [](const std::string &) {}, throttle
  );
  sender.offer(offerOf(1, body.size()), 0.0);
  sender.onAccept(filetransfer::FileAcceptMsg{1, filetransfer::AnswerAccept, 200}, 1.0);

  // the clock is walked for ten seconds in steps of ten milliseconds; the
  // receiver acks everything, so the window never closes and only the bucket
  // holds the sender back
  for (int step = 0; step < 1000; ++step) {
    now += 0.01; // 10 ms
    sender.onAck(filetransfer::FileAckMsg{1, static_cast<uint32_t>(step + 1)}, now);
    sender.pump(now);
  }
  // 64 KiB/s for ten seconds, plus what the full bucket held at the start,
  // give or take one chunk; the chunks are of the wire size, so the count of
  // chunks is the measure
  const qint64 sentChunks = sender.sentChunks();
  const qint64 sentBytes = sentChunks * 8192;
  const auto counts = qPrintable(QStringLiteral("%1 chunks").arg(sentChunks));
  qDebug("capped sender: %lld chunks, %lld bytes in ten seconds", sentChunks, sentBytes);
  QVERIFY2(sentBytes <= 64 * 1024 * 10 + 64 * 1024 + 8192, counts);
  QVERIFY2(sentBytes >= 64 * 1024 * 8, counts);
}

void SendThrottleTests::tickMillisecondsFor_keepsTheOriginalTickUnlessLimited()
{
  // without a cap the worker keeps the tick of a second it always had; with
  // one, the bucket is asked again shortly after each denial
  QCOMPARE(filetransfer::tickMillisecondsFor(false), filetransfer::WorkerTickMilliseconds);
  QCOMPARE(filetransfer::tickMillisecondsFor(true), filetransfer::WorkerLimitedTickMilliseconds);
}

void SendThrottleTests::settings_payloadCarriesTheCap_andReadsMissingAsNone()
{
  using namespace deskflow::ipc;
  deskflow::ipc::FileSettings capped;
  capped.enabled = true;
  capped.receiveDir = QStringLiteral("D:/downloads");
  capped.sendRateKb = 512;
  const auto wire = deskflow::ipc::encodePayload(capped);
  const auto decoded = deskflow::ipc::decodePayload<deskflow::ipc::FileSettings>(wire);
  QVERIFY(decoded.has_value());
  QCOMPARE(decoded->sendRateKb, qint64(512));

  // a GUI of a version before the cap sends no key: it reads as no cap
  auto object = toJson(capped);
  object.remove(QStringLiteral("sendRateKb"));
  const auto without = deskflow::ipc::decodePayload<deskflow::ipc::FileSettings>(
      deskflow::ipc::encodeBase64Url(QJsonDocument(QJsonObject(object)).toJson(QJsonDocument::Compact))
  );
  QVERIFY(without.has_value());
  QCOMPARE(without->sendRateKb, qint64(0));

  // a key that is not a number is refused, not silently ignored
  object.insert(QStringLiteral("sendRateKb"), QStringLiteral("512"));
  const auto wrong = deskflow::ipc::decodePayload<deskflow::ipc::FileSettings>(
      deskflow::ipc::encodeBase64Url(QJsonDocument(QJsonObject(object)).toJson(QJsonDocument::Compact))
  );
  QVERIFY(!wrong.has_value());
}

void SendThrottleTests::settings_bounds_areRejectedOutsideTheRange()
{
  using filetransfer::isValidSendRateKb;
  QVERIFY(isValidSendRateKb(0));
  QVERIFY(isValidSendRateKb(filetransfer::kSendRateKbMin));
  QVERIFY(isValidSendRateKb(filetransfer::kSendRateKbMax));
  QVERIFY(!isValidSendRateKb(filetransfer::kSendRateKbMin - 1));
  QVERIFY(!isValidSendRateKb(filetransfer::kSendRateKbMax + 1));

  FileSettings settings;
  settings.sendRateKb = filetransfer::kSendRateKbMin - 1;
  QVERIFY(!settings.isValid());
  settings.sendRateKb = filetransfer::kSendRateKbMax + 1;
  QVERIFY(!settings.isValid());
  settings.sendRateKb = 512;
  QVERIFY(settings.isValid());
}

} // namespace deskflow::test

QTEST_GUILESS_MAIN(deskflow::test::SendThrottleTests)

#include "SendThrottleTests.moc"
