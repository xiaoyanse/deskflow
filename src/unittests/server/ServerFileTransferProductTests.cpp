/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "deskflow/filetransfer/FileSendEngine.h"

#include "../deskflow/CoreThreadTestHarness.h"
#include "../deskflow/FileMessageTestFakes.h"
#include "../shared/FileDiskTestUtil.h"
#include "../shared/FileMessageWire.h"
#include "FakeAppUtil.h"
#include "ServerFileTransferProductFakes.h"
#include "arch/Arch.h"
#include "base/Log.h"
#include "common/Settings.h"
#include "net/ReplayStream.h"
#include "server/ClientProxy1_10.h"
#include "server/ServerFileTransferGlue.h"

#include <QByteArray>
#include <QDir>
#include <QString>
#include <QTest>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <exception>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace deskflow::filetransfer;
using namespace deskflow::server;
using namespace deskflow::test;

namespace {

//! The file messages never reach the server of a proxy, as in the proxy tests.
Server *const kServer = reinterpret_cast<Server *>(1);

//! onCore runs \p work on the core thread and returns what it returns.
template <typename Result> Result onCore(Core &core, const std::function<Result()> &work)
{
  auto value = std::make_shared<std::promise<Result>>();
  auto result = value->get_future();
  core.runOnCore([work, value] { value->set_value(work()); });
  return result.get();
}

//! pump waits until the core thread dealt with what it was given before this.
void pump(Core &core)
{
  core.runOnCore([] {});
}

//! contentOf is the file at \p path, empty when there is none.
std::string contentOf(const QString &path)
{
  return readFile(path).toStdString();
}

} // namespace

/**
 * @brief ServerFileTransferProductTests sends and lands a real file through
 * what the product uses: the send engine that reads on a thread of its own
 * and reports back through the event queue, the receive folder on disk, and
 * local files read from disk. The proxy is real, on the thread of the real
 * event queue; the computer at the other end is written into the test.
 */
class ServerFileTransferProductTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // Tests are run in order top to bottom
  void initTestCase();
  void init();
  void cleanup();

  void realFile_isSentThroughTheProductEngine();
  void realFile_isLandedByTheProductSink();
  void fileThatCannotBeRead_isNotOffered();

private:
  //! bind makes the proxy on the core thread and binds it, feature on.
  void bind();
  //! answerAsThePeer replies to every file message the proxy wrote so far,
  //! and keeps a copy of each in m_trace.
  void answerAsThePeer();
  //! messages splits the trace into whole file messages, in order.
  std::vector<std::string> messages() const;
  //! seen is how many file messages with \p code the peer was sent.
  int seen(const char *code) const;

  // One per test program: the queue needs the arch layer, and the log outlives
  // every thread the tests start. Declared before the slots.
  Arch m_arch;
  Log m_log;
  // the proxy of a connection asks the app util for the keyboard layouts
  deskflow::test::FakeAppUtil m_appUtil;

  std::unique_ptr<Core> m_core;
  std::unique_ptr<ServerFileTransferGlue> m_glue;
  ClientProxy1_10 *m_proxy = nullptr;
  PeerWire *m_wire = nullptr;
  GuiLog m_reports;
  TestTempDir m_temp{"product"};
  QString m_local;
  std::string m_body;
  std::string m_trace;
};

void ServerFileTransferProductTests::initTestCase()
{
  m_arch.init();
  // the settings of the real user are not read or written here
  Settings::setSettingsFile(m_temp.filePath(QStringLiteral("Deskflow.conf")));
  Settings::setStateFile(m_temp.filePath(QStringLiteral("Deskflow.state")));
}

void ServerFileTransferProductTests::init()
{
  m_core = std::make_unique<Core>();
  QVERIFY(m_temp.isValid());

  // nothing of the environment is the test's but the reports: files, the
  // engine and the receive folder are the product's
  ServerFileEnvironment environment;
  environment.gui = m_reports.gui();
  m_core->runOnCore([this, &environment] {
    m_glue = std::make_unique<ServerFileTransferGlue>(m_core->events(), QString("s"), environment);
  });

  // a file of three chunks and a tail, on disk
  m_body.clear();
  for (int i = 0; i < 20000; ++i) {
    m_body += static_cast<char>((i * 7 + i / 256) % 251);
  }
  m_local = m_temp.filePath(QStringLiteral("local.bin"));
  QVERIFY(writeFile(m_local, QByteArray(m_body.data(), static_cast<int>(m_body.size()))));
}

void ServerFileTransferProductTests::cleanup()
{
  // made on the core thread, gone on the core thread, before the loop ends
  m_core->runOnCore([this] {
    m_glue->manager().removeAllPeers();
    delete m_proxy;
    m_proxy = nullptr;
    m_wire = nullptr;
    m_glue.reset();
  });
  m_core->stop();
  m_glue.reset();
  m_core.reset();
}

void ServerFileTransferProductTests::bind()
{
  // the proxy takes over its stream, as on a real connection
  auto *wire = new PeerWire(m_core->events()); // NOSONAR - adopted by the stream of the proxy
  m_wire = wire;
  m_core->runOnCore([this, wire] {
    m_proxy = new ClientProxy1_10( // NOSONAR - deleted in cleanup()
        "peer", new ReplayStream(&m_core->events(), wire), kServer, &m_core->events()
    );
    wire->setReader(m_proxy->getStream());
  });
  // the proxy asks for the shape and sends its keyboard layouts as soon as it
  // exists; the shape is answered and the rest is dropped
  m_wire->feed(infoMessage());
  pump(*m_core);
  m_wire->dealtWith(m_wire->written().size());

  m_core->runOnCore([this] {
    FileSettings settings;
    settings.enabled = true;
    settings.receiveDir = m_temp.filePath(QStringLiteral("receive"));
    m_glue->manager().applySettings(settings);
    m_glue->manager().addPeer(m_proxy, QString("peer"), 10, makeProxyFilePeerPort(*m_proxy));
  });
  QVERIFY(QDir().mkpath(m_temp.filePath(QStringLiteral("receive"))));
}

void ServerFileTransferProductTests::answerAsThePeer()
{
  // the computer at the other end takes every offer, acknowledges every
  // chunk, and reports that the data landed
  const std::string bytes = m_wire->written();
  std::string rest = bytes;
  bool answered = false;
  for (int guard = 0; guard < 64 && !rest.empty(); ++guard) {
    if (isMessage(kMsgQInfo, rest)) {
      rest.erase(0, infoMessage().size());
    } else if (skipLanguageSync(rest)) {
      // the layouts are for the computer at the other end, not for the files
    } else if (auto offer = parse<FileOfferMsg>(kMsgFFileOffer, rest)) {
      m_trace += rest.substr(0, message(*offer).size());
      m_wire->feed(message(FileAcceptMsg{offer->transferId, AnswerAccept, DefaultCredit}));
      rest.erase(0, message(*offer).size());
      answered = true;
    } else if (auto chunk = parse<FileChunkMsg>(kMsgFFileChunk, rest)) {
      m_trace += rest.substr(0, message(*chunk).size());
      m_wire->feed(message(FileAckMsg{chunk->transferId, chunk->chunkIndex}));
      rest.erase(0, message(*chunk).size());
      answered = true;
    } else if (auto end = parse<FileDataEndMsg>(kMsgFFileDataEnd, rest)) {
      m_trace += rest.substr(0, message(*end).size());
      m_wire->feed(message(FileResultMsg{end->transferId, TransferResultOk, "landed.bin"}));
      rest.erase(0, message(*end).size());
      break;
    } else {
      break;
    }
  }
  m_wire->dealtWith(bytes.size() - rest.size());
  if (answered) {
    pump(*m_core);
  }
}

std::vector<std::string> ServerFileTransferProductTests::messages() const
{
  std::vector<std::string> result;
  std::string rest = m_trace;
  while (!rest.empty()) {
    size_t length = 0;
    if (auto offer = parse<FileOfferMsg>(kMsgFFileOffer, rest)) {
      length = message(*offer).size();
    } else if (auto chunk = parse<FileChunkMsg>(kMsgFFileChunk, rest)) {
      length = message(*chunk).size();
    } else if (parse<FileDataEndMsg>(kMsgFFileDataEnd, rest)) {
      length = message(*parse<FileDataEndMsg>(kMsgFFileDataEnd, rest)).size();
    }
    if (length == 0 || length > rest.size()) {
      break;
    }
    result.push_back(rest.substr(0, length));
    rest.erase(0, length);
  }
  return result;
}

int ServerFileTransferProductTests::seen(const char *code) const
{
  int count = 0;
  for (const auto &item : messages()) {
    count += isMessage(code, item) ? 1 : 0;
  }
  return count;
}

void ServerFileTransferProductTests::realFile_isSentThroughTheProductEngine()
{
  bind();

  // the file is read from disk by the engine on a thread of its own, and its
  // messages reach the proxy on the thread of the queue
  QVERIFY((onCore<bool>(*m_core, [this] { return m_glue->manager().sendFile(QString("peer"), m_local); })));
  bool ended = false;
  for (int round = 0; round < 200 && !ended; ++round) {
    // the engine reads on a thread of its own and reports through the thread
    // of the Qt application, whose event loop runs while QTest waits
    QTest::qWait(5);
    pump(*m_core);
    answerAsThePeer();
    ended = seen(kMsgFFileDataEnd) == 1;
  }

  // an offer, the data in three chunks, and the end with the digest of the file
  QVERIFY2(
      ended, qPrintable(QStringLiteral("offers %1, chunks %2, ends %3")
                            .arg(seen(kMsgFFileOffer))
                            .arg(seen(kMsgFFileChunk))
                            .arg(seen(kMsgFFileDataEnd)))
  );
  QCOMPARE(seen(kMsgFFileOffer), 1);
  QCOMPARE(seen(kMsgFFileChunk), 3);
  QCOMPARE(seen(kMsgFFileDataEnd), 1);
  std::string bytes = m_trace;
  const auto offer = parse<FileOfferMsg>(kMsgFFileOffer, bytes);
  QVERIFY(offer.has_value());
  QCOMPARE(joinFileSize(offer->sizeHigh, offer->sizeLow), m_body.size());
  QCOMPARE(offer->fileName, std::string("local.bin"));
  bytes.erase(0, message(*offer).size());
  std::string data;
  for (int chunk = 0; chunk < 3; ++chunk) {
    const auto part = parse<FileChunkMsg>(kMsgFFileChunk, bytes);
    QVERIFY(part.has_value());
    data += part->data;
    bytes.erase(0, message(*part).size());
  }
  const auto end = parse<FileDataEndMsg>(kMsgFFileDataEnd, bytes);
  QVERIFY(end.has_value());
  QVERIFY(end->digest == digestBytesOf(m_body));
  QCOMPARE(data, m_body);

  // the GUI is told on the core thread, and told last that the file landed
  QTRY_VERIFY_WITH_TIMEOUT(!m_reports.lines().empty(), kTimeoutMs);
  QVERIFY(m_reports.thread() == m_core->id());
  QTRY_COMPARE_WITH_TIMEOUT(m_reports.lines().back(), std::string("1 finished 20000 20000 landed.bin"), kTimeoutMs);
}

void ServerFileTransferProductTests::realFile_isLandedByTheProductSink()
{
  bind();
  const std::string body = "abcde";
  const QString landed = m_temp.filePath(QStringLiteral("receive/notes.txt"));

  m_wire->feed(message(offerOf(1, body.size(), "notes.txt")));
  m_wire->feed(message(FileChunkMsg{1, 0, "abc"}) + message(FileChunkMsg{1, 1, "de"}));
  m_wire->feed(message(endOf(1, 2, body)));
  pump(*m_core);
  answerAsThePeer();

  // the temp file became the final file, under the name offered
  QTRY_COMPARE_WITH_TIMEOUT(m_reports.lines().back(), std::string("1 received 5 5 notes.txt"), kTimeoutMs);
  QCOMPARE(contentOf(landed), body);
  QCOMPARE(entries(m_temp.filePath(QStringLiteral("receive"))), (QStringList({QString("notes.txt")})));

  // the same file again lands beside it and replaces nothing
  m_wire->feed(message(offerOf(2, body.size(), "notes.txt")));
  m_wire->feed(message(FileChunkMsg{2, 0, "abc"}) + message(FileChunkMsg{2, 1, "de"}));
  m_wire->feed(message(endOf(2, 2, body)));
  pump(*m_core);
  answerAsThePeer();
  QTRY_COMPARE_WITH_TIMEOUT(m_reports.lines().back(), std::string("2 received 5 5 notes (1).txt"), kTimeoutMs);
  QCOMPARE(contentOf(landed), body);
  QCOMPARE(contentOf(m_temp.filePath(QStringLiteral("receive/notes (1).txt"))), body);
  QCOMPARE(entries(m_temp.filePath(QStringLiteral("receive"))).size(), 2);
}

void ServerFileTransferProductTests::fileThatCannotBeRead_isNotOffered()
{
  bind();

  QVERIFY(!(onCore<bool>(*m_core, [this] {
    return m_glue->manager().sendFile(QString("peer"), m_temp.filePath("missing.bin"));
  })));
  pump(*m_core);
  // nothing went on the wire
  QVERIFY(m_wire->written().empty());
  QTRY_COMPARE_WITH_TIMEOUT(m_reports.lines().back(), std::string("1 failed 0 0 disk"), kTimeoutMs);
}

QTEST_GUILESS_MAIN(ServerFileTransferProductTests)
#include "ServerFileTransferProductTests.moc"
