/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "client/Client.h"
#include "client/FileTransferCoreBinding.h"
#include "client/FileTransferIpcBridge.h"
#include "client/ServerProxy1_10.h"
#include "client/ServerProxy1_9.h"
#include "common/Settings.h"
#include "deskflow/Computer.h"
#include "deskflow/filetransfer/FileEncodedMessages.h"
#include "deskflow/ipc/CoreIpcServer.h"
#include "gui/ipc/CoreIpcClient.h"
#include "net/NetworkAddress.h"

#include "ClientTestFakes.h"

#include "../deskflow/FileMessageTestFakes.h"
#include "../deskflow/FileSessionTestFakes.h"
#include "../shared/FileDiskTestUtil.h"
#include "../shared/FileMessageWire.h"
#include "../shared/IpcTestName.h"

#include <arch/Arch.h>
#include <base/Event.h>
#include <base/EventQueue.h>
#include <base/Log.h>

#include <QStringList>
#include <QTest>

#include <atomic>
#include <cstdint>
#include <future>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using deskflow::EventTypes;
using namespace deskflow::filetransfer;
using namespace deskflow::test;

namespace {

namespace client = ::deskflow::client;
namespace core = ::deskflow::core;
namespace payload = ::deskflow::ipc;
using client::FileTransferCoreBinding;
using core::ipc::CoreIpcServer;
using deskflow::gui::ipc::CoreIpcClient;

constexpr int kTimeoutMs = 5000;
//! kRoundMs is how long the pipe is given to carry what one side queued.
constexpr int kRoundMs = 50;
const std::string Body = "abcde";
//! LongBody takes three chunks, so a transfer with credit for one chunk stays on
//! the wire after the first chunk was acknowledged.
const std::string LongBody(20000, 'x');

//! text is what the proxy wrote, as the peer reads it.
std::string text(const QByteArray &bytes)
{
  return std::string(bytes.constData(), static_cast<size_t>(bytes.size()));
}

/**
 * @brief codes lists the code of every message in \p bytes, oldest first and
 * separated by spaces. Each message is decoded to find where the next one
 * starts, as their payloads differ in length. The noop is left out.
 */
std::string codes(const std::string &bytes)
{
  namespace ft = ::deskflow::filetransfer;
  std::string rest = bytes;
  std::string out;
  const auto note = [&out](const std::string &code) {
    if (code != std::string(kMsgCNoop, 4)) {
      if (!out.empty()) {
        out += ' ';
      }
      out += code;
    }
  };
  while (rest.size() >= 4) {
    ft::MessageBytes stream(rest);
    const auto before = static_cast<size_t>(stream.getSize());
    char raw[4];
    stream.read(raw, sizeof(raw));
    const std::string code(raw, sizeof(raw));
    const auto isCode = [&code](const char *known) { return code == std::string(known, 4); };
#define FT_DECODE(CODE, MSG)                                                                                           \
  if (isCode(CODE)) {                                                                                                  \
    MSG msg;                                                                                                           \
    ft::decode(stream, msg);                                                                                           \
  } else
    FT_DECODE(kMsgFFileOffer, FileOfferMsg)
    FT_DECODE(kMsgFFileAccept, FileAcceptMsg)
    FT_DECODE(kMsgFFileQuery, FileQueryMsg)
    FT_DECODE(kMsgFFileList, FileListMsg)
    FT_DECODE(kMsgFSwitchPause, SwitchPauseMsg)
    FT_DECODE(kMsgFWindowUpdate, WindowUpdateMsg)
    FT_DECODE(kMsgFFileCancel, FileCancelMsg)
    FT_DECODE(kMsgFFileChunk, FileChunkMsg)
    FT_DECODE(kMsgFFileAck, FileAckMsg)
    FT_DECODE(kMsgFFileDataEnd, FileDataEndMsg)
    FT_DECODE(kMsgFFileResult, FileResultMsg)
    {
      break;
    }
#undef FT_DECODE
    rest.erase(0, before - static_cast<size_t>(stream.getSize()));
    note(code);
  }
  return out;
}

/**
 * @brief Wire is the whole path on one thread: a real CoreIpcServer with a
 * GUI client over a pipe, a real event queue, and a real ServerProxy1_10 over
 * a fake stream. The threads of the product are not reproduced: the test
 * thread plays the GUI thread and the thread of the event queue in turn.
 */
struct Wire
{
  Wire()
      : platform(new FakePlatform(&events)), // ~Computer deletes the platform
        computer(platform, &events),
        factory(new StubSocketFactory()), // ~Client deletes the factory it was given
        client(&events, "secondary", NetworkAddress(), factory, &computer),
        proxy(std::make_unique<ServerProxy1_10>(&client, &stream, &events)),
        server(nullptr, pipeName),
        gui(nullptr, pipeName)
  {
    binding = std::make_unique<FileTransferCoreBinding>(events, deps());
    binding->manager().setPeerName(QStringLiteral("host"));
    binding->keepBridge(std::make_unique<client::FileTransferIpcBridge>(events, *binding, server));
  }

  //! open listens on the pipe and connects the GUI client to it.
  bool open()
  {
    if (!server.listen()) {
      return false;
    }
    QObject::connect(&gui, &CoreIpcClient::commandReceived, &gui, [this](const QString &command, const QString &args) {
      if (command == payload::Commands::FileTransferState) {
        if (const auto state = payload::decodePayload<payload::FileTransferState>(args)) {
          states.push_back(*state);
        }
      } else if (command == payload::Commands::FileTargets) {
        if (const auto targets = payload::decodePayload<payload::FileTargets>(args)) {
          targetLists.push_back(targets->targets);
        }
      }
    });
    gui.connectToServer();
    return true;
  }

  //! ready binds the proxy and puts it in the state it has after the hello.
  void ready()
  {
    binding->proxyBound(proxy.get());
    handshake(*proxy);
  }

  //! handshake answers the hello with the options of the server, which puts
  //! \p proxy in the state that parses messages.
  void handshake(ServerProxy1_10 &fileProxy)
  {
    stream.push(std::string(kMsgDSetOptions, 4) + toolMessage("%4i", 0));
    events.dispatchEvent(Event(EventTypes::StreamInputReady, stream.getEventTarget()));
    drain();
  }

  //! enable pushes the settings of a computer that takes files unasked; true
  //! once the GUI was told the server as the only target.
  bool enable()
  {
    const auto before = targetLists.size();
    // The payload of the GUI carries the switch; the folder is left to the default.
    gui.sendFileSettings(payload::FileSettings{true, QString(), false, kMaxSizeMbDefault});
    return until([&] { return targetLists.size() > before; });
  }

  //! until gives the pipe time and runs the queue until \p done holds.
  template <typename Done> bool until(const Done &done)
  {
    for (int round = 0; round < kTimeoutMs / kRoundMs; round++) {
      QTest::qWait(kRoundMs);
      pump();
      if (done()) {
        return true;
      }
    }
    return false;
  }

  //! pump runs the loop of the event queue until it has dispatched what was
  //! posted before the quit: the commands of the GUI. The queue keeps what is
  //! posted while no loop runs in reserve, so getEvent() alone sees nothing.
  void pump()
  {
    std::atomic<bool> ended{false};
    std::thread loop([this, &ended] {
      events.loop();
      ended.store(true);
    });
    // First in, first out: the quit ends the loop after everything before it.
    // The queue takes over what was posted before its loop runs without one
    // lock over both sides, so the first quit can be left behind: the quit is
    // handed over again until the loop ended, and the loop is joined before
    // the flag it sets goes away.
    for (int attempt = 0; attempt < kAttempts && !ended.load(); attempt++) {
      events.addEvent(Event(EventTypes::Quit));
      for (int tick = 0; tick < kQuitRoundMs / 5 && !ended.load(); tick++) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
      }
    }
    loop.join();
    QVERIFY2(ended.load(), "the loop of the event queue did not end on the quit");
  }

  //! kAttempts is how often the first quit of a loop is handed over again.
  static constexpr int kAttempts = 20;
  //! kQuitRoundMs is how long each of those attempts gives the loop.
  static constexpr int kQuitRoundMs = 1000;

  //! settle pumps until the proxy wrote something; \p out takes it.
  bool settle(std::string &out)
  {
    out.clear();
    return until([&] {
      out += drain();
      return !out.empty();
    });
  }

  //! feed hands \p bytes to the proxy as one arrival; returns its codes.
  std::string feed(const std::string &bytes)
  {
    stream.push(bytes);
    events.dispatchEvent(Event(EventTypes::StreamInputReady, stream.getEventTarget()));
    return drain();
  }

  //! drain is the codes of what the proxy wrote since the last take.
  std::string drain()
  {
    return codes(text(stream.takeWritten()));
  }

  QString lastState() const
  {
    return states.back().state;
  }
  QString lastError() const
  {
    return states.back().error;
  }

  client::ManagerDeps deps()
  {
    client::ManagerDeps deps;
    deps.sinkFactory = [this](const QString &) { return file.factory(); };
    deps.engineFactory = fakeEngineFactory([this] { return now; });
    deps.clock = [this] { return now; };
    // Every path is the same file in memory.
    deps.opener = [this](const QString &) {
      client::OpenedFile opened;
      opened.open = true;
      opened.size = LongBody.size();
      opened.source = sourceOf(LongBody);
      return opened;
    };
    return deps;
  }

  const QString pipeName = deskflow::unittest::uniqueIpcName(QStringLiteral("deskflow-file-transfer-wire"));
  EventQueue events;
  FakeStream stream;
  FakePlatform *platform;
  deskflow::Computer computer;
  StubSocketFactory *factory;
  Client client;
  std::unique_ptr<ServerProxy1_10> proxy;
  CoreIpcServer server;
  CoreIpcClient gui;
  MemoryFile file;
  double now = 100.0;
  std::unique_ptr<FileTransferCoreBinding> binding;
  std::vector<payload::FileTransferState> states;
  std::vector<QStringList> targetLists;
};

} // namespace

class FileTransferIpcBridgeTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // Tests are run in order top to bottom
  void initTestCase();

  void settings_travelFromTheGuiToTheProxy_andTheTargetsComeBack();
  void incomingFile_landsAndTheGuiIsTold();
  void outgoingFile_isOfferedAndFinishesWhenThePeerReports();
  void cancelFromTheGui_stopsTheOutgoingTransfer();
  void switchPause_isSentWhileTheFeatureIsOff();
  void reconnect_releasesTheOldProxyAndBindsTheNewOne();
  void slotsRunningOnTheGuiThread_whileTheBridgeGoesOnAnotherThread_endQuietly();

private:
  // The settings of the run live in a scratch folder, so the client never reads
  // the settings of the user who runs the test. Declared before the slots, so
  // the log, the arch and the folder outlive every harness.
  deskflow::test::TestTempDir m_scratch{QStringLiteral("FileTransferIpcBridgeTests")};
  Arch m_arch;
  Log m_log;
};

//! testAppUtil is the app util the input module reads through; one per program.
TestAppUtil &testAppUtil()
{
  static TestAppUtil util;
  return util;
}

void FileTransferIpcBridgeTests::initTestCase()
{
  m_arch.init();

  // The settings of this run live in a scratch folder of their own, a unique
  // sub-folder of PM_TMP_ROOT that goes away with the test object. They are
  // pointed there before anything touches the settings, so the client never
  // reads or writes the settings of the user who runs the test. The folders
  // of the configuration take the environment variables on platforms that
  // honour them; the files take the explicit path everywhere.
  QVERIFY(m_scratch.isValid());
  qputenv("XDG_CONFIG_HOME", m_scratch.path().toUtf8());
  qputenv("XDG_STATE_HOME", m_scratch.path().toUtf8());
  Settings::setSettingsFile(m_scratch.filePath(QStringLiteral("Deskflow.conf")));
  Settings::setStateFile(m_scratch.filePath(QStringLiteral("Deskflow.state")));
  (void)testAppUtil();
}

void FileTransferIpcBridgeTests::settings_travelFromTheGuiToTheProxy_andTheTargetsComeBack()
{
  Wire wire;
  QVERIFY(wire.open());
  QTRY_VERIFY_WITH_TIMEOUT(wire.gui.isConnected(), kTimeoutMs);
  wire.ready();

  // The proxy is bound and its gate is open, but no settings arrived: the
  // endpoint, which is off, refuses the offer and tells the GUI.
  const auto refused = wire.feed(message(offerOf(7, Body.size())));
  QCOMPARE(refused, std::string("FTAR"));
  QCOMPARE(wire.file.factories(), static_cast<size_t>(0));
  wire.pump();
  QTRY_COMPARE_WITH_TIMEOUT(wire.states.size(), static_cast<size_t>(1), kTimeoutMs);
  QCOMPARE(wire.lastState(), payload::TransferStates::Failed);
  QCOMPARE(wire.lastError(), payload::TransferReasons::Disabled);

  QVERIFY(wire.enable());
  QVERIFY(wire.proxy->isFileTransferEnabled());
  QCOMPARE(wire.targetLists.back(), (QStringList{QStringLiteral("host")}));

  // The same offer is taken now.
  const auto taken = wire.feed(message(offerOf(8, Body.size())));
  QCOMPARE(taken, std::string("FTAR"));
  QCOMPARE(wire.file.factories(), static_cast<size_t>(1));
}

void FileTransferIpcBridgeTests::incomingFile_landsAndTheGuiIsTold()
{
  Wire wire;
  QVERIFY(wire.open());
  QTRY_VERIFY_WITH_TIMEOUT(wire.gui.isConnected(), kTimeoutMs);
  wire.ready();
  QVERIFY(wire.enable());

  const auto offered = wire.feed(message(offerOf(1, Body.size())));
  QCOMPARE(offered, std::string("FTAR"));
  const auto chunked = wire.feed(message(FileChunkMsg{1, 0, Body}));
  QCOMPARE(chunked, std::string("FTAK"));
  const auto ended = wire.feed(message(endOf(1, 1, Body)));
  QCOMPARE(ended, std::string("FTDN"));
  QCOMPARE(wire.file.landed(), QStringLiteral("notes.txt"));
  QCOMPARE(wire.file.body(), Body);

  // Every chunk acknowledged is a report, so the count before the end is not fixed.
  QTRY_VERIFY_WITH_TIMEOUT(!wire.states.empty() && wire.lastState() == payload::TransferStates::Received, kTimeoutMs);
  QCOMPARE(wire.states.back().name, QStringLiteral("notes.txt"));
  QCOMPARE(wire.states.back().transferred, qint64(5));
}

void FileTransferIpcBridgeTests::outgoingFile_isOfferedAndFinishesWhenThePeerReports()
{
  Wire wire;
  QVERIFY(wire.open());
  QTRY_VERIFY_WITH_TIMEOUT(wire.gui.isConnected(), kTimeoutMs);
  wire.ready();
  QVERIFY(wire.enable());

  wire.gui.sendFile(payload::FileSend{QStringLiteral("host"), QStringLiteral("C:/tmp/long.bin")});
  std::string out;
  QVERIFY(wire.settle(out));
  QCOMPARE(out, std::string("FTOF"));
  QVERIFY(wire.states.empty());

  // The file is longer than one chunk: the data comes in chunks that end with
  // the digest, whatever their number.
  const auto sent = wire.feed(message(FileAcceptMsg{1, AnswerAccept, DefaultCredit}));
  QVERIFY(sent.rfind("FTCH", 0) == 0);
  QCOMPARE(sent.substr(sent.size() - 4), std::string("FTEN"));
  wire.feed(message(FileAckMsg{1, 0}));
  wire.feed(message(FileResultMsg{1, TransferResultOk, "notes.txt"}));

  QTRY_COMPARE_WITH_TIMEOUT(wire.states.size(), static_cast<size_t>(2), kTimeoutMs);
  QCOMPARE(wire.states.front().state, payload::TransferStates::Sending);
  QCOMPARE(wire.lastState(), payload::TransferStates::Finished);
  QCOMPARE(wire.states.back().name, QStringLiteral("notes.txt"));
  QVERIFY(wire.states.back().error.isEmpty());
}

void FileTransferIpcBridgeTests::cancelFromTheGui_stopsTheOutgoingTransfer()
{
  Wire wire;
  QVERIFY(wire.open());
  QTRY_VERIFY_WITH_TIMEOUT(wire.gui.isConnected(), kTimeoutMs);
  wire.ready();
  QVERIFY(wire.enable());

  wire.gui.sendFile(payload::FileSend{QStringLiteral("host"), QStringLiteral("C:/tmp/long.bin")});
  std::string out;
  QVERIFY(wire.settle(out));
  QCOMPARE(out, std::string("FTOF"));

  // One chunk of credit: the first chunk is out and the rest waits for its
  // acknowledgement, which is the first report and tells the GUI the id.
  QCOMPARE(wire.feed(message(FileAcceptMsg{1, AnswerAccept, 1})), std::string("FTCH"));
  QCOMPARE(wire.feed(message(FileAckMsg{1, 0})), std::string("FTCH"));
  QTRY_COMPARE_WITH_TIMEOUT(wire.states.size(), static_cast<size_t>(1), kTimeoutMs);
  QCOMPARE(wire.lastState(), payload::TransferStates::Sending);

  wire.gui.sendFileCancel(wire.states.back().id);
  QVERIFY(wire.settle(out));
  QCOMPARE(out.substr(0, 4), std::string("FTCL"));
  QTRY_COMPARE_WITH_TIMEOUT(wire.states.size(), static_cast<size_t>(2), kTimeoutMs);
  QCOMPARE(wire.lastState(), payload::TransferStates::Cancelled);
}

void FileTransferIpcBridgeTests::switchPause_isSentWhileTheFeatureIsOff()
{
  Wire wire;
  QVERIFY(wire.open());
  QTRY_VERIFY_WITH_TIMEOUT(wire.gui.isConnected(), kTimeoutMs);
  wire.ready();

  wire.gui.sendSwitchPause(30);
  std::string out;
  QVERIFY(wire.settle(out));
  QCOMPARE(out, std::string("FSWP"));
  QVERIFY(wire.states.empty());
}

void FileTransferIpcBridgeTests::reconnect_releasesTheOldProxyAndBindsTheNewOne()
{
  Wire wire;
  QVERIFY(wire.open());
  QTRY_VERIFY_WITH_TIMEOUT(wire.gui.isConnected(), kTimeoutMs);
  wire.ready();
  QVERIFY(wire.enable());
  QCOMPARE(wire.feed(message(offerOf(1, Body.size()))), std::string("FTAR"));
  const auto before = wire.states.size();

  // The connection ends: the transfer that ran fails, and the old proxy is
  // left closed, so an offer that arrives on it is dropped unanswered.
  wire.binding->proxyBound(nullptr);
  QVERIFY(!wire.binding->manager().isBound());
  QCOMPARE(wire.feed(message(offerOf(2, Body.size()))), std::string());
  QTRY_COMPARE_WITH_TIMEOUT(wire.states.size(), before + 1, kTimeoutMs);
  QCOMPARE(wire.lastError(), payload::TransferReasons::PeerGone);
  QVERIFY(wire.file.body().empty());

  // The proxy of the ended connection goes away, as the client deletes it.
  wire.proxy.reset();

  // A proxy of a protocol below 1.10 is not bound.
  ServerProxy1_9 old(&wire.client, &wire.stream, &wire.events);
  wire.binding->proxyBound(&old);
  QVERIFY(!wire.binding->manager().isBound());

  // The new connection speaks 1.10. The settings stayed, so its offer is
  // taken although the server counts its ids from 1 again.
  // The client moved on to another of its addresses: the other server is the target now.
  wire.binding->watch(wire.client);
  wire.client.setServerAddress(NetworkAddress("other-host", 24800));
  ServerProxy1_10 fresh(&wire.client, &wire.stream, &wire.events);
  wire.binding->proxyBound(&fresh);
  QVERIFY(fresh.isFileTransferEnabled());
  wire.handshake(fresh);
  // Binding the new proxy tells the GUI the target of this connection.
  const auto lists = wire.targetLists.size();
  QTRY_VERIFY_WITH_TIMEOUT(wire.targetLists.size() > lists, kTimeoutMs);
  QCOMPARE(wire.targetLists.back(), (QStringList{QStringLiteral("other-host")}));
  QCOMPARE(wire.feed(message(offerOf(1, Body.size()))), std::string("FTAR"));
  QCOMPARE(wire.feed(message(FileChunkMsg{1, 0, Body})), std::string("FTAK"));
  QTRY_VERIFY_WITH_TIMEOUT(wire.states.size() > before + 1, kTimeoutMs);
  QCOMPARE(wire.lastState(), payload::TransferStates::Receiving);
}

void FileTransferIpcBridgeTests::slotsRunningOnTheGuiThread_whileTheBridgeGoesOnAnotherThread_endQuietly()
{
  Wire wire;
  QVERIFY(wire.open());
  QTRY_VERIFY_WITH_TIMEOUT(wire.gui.isConnected(), kTimeoutMs);
  const auto before = wire.targetLists.size();

  // Round after round: another thread makes a binding with its bridge, runs the
  // loop of its own queue, and lets both go away on that thread; meanwhile the
  // GUI thread sends commands, so the slots of that bridge run on this thread
  // while their bridge is destroyed on the other.
  constexpr int kRounds = 20;
  for (int round = 0; round < kRounds; round++) {
    EventQueue side;
    std::promise<void> made;
    auto ready = made.get_future();
    std::thread other([&] {
      {
        auto binding = std::make_unique<FileTransferCoreBinding>(side, wire.deps());
        binding->manager().setPeerName(QStringLiteral("host"));
        binding->keepBridge(std::make_unique<client::FileTransferIpcBridge>(side, *binding, wire.server));
        made.set_value();
        // The commands of the GUI are dispatched here, on the thread of the binding.
        side.loop();
      }
    });
    ready.get();

    for (int push = 0; push < 8; push++) {
      wire.gui.requestFileTargets();
      QTest::qWait(5);
    }
    // The loop ends once what was posted before the quit was dispatched.
    side.addEvent(Event(EventTypes::Quit));
    for (int push = 0; push < 6; push++) {
      wire.gui.requestFileTargets();
      QTest::qWait(2);
    }
    other.join();
  }

  QVERIFY(wire.targetLists.size() > before);
}

QTEST_GUILESS_MAIN(FileTransferIpcBridgeTests)

#include "FileTransferIpcBridgeTests.moc"
