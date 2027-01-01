/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "deskflow/filetransfer/FileSendEngine.h"

#include "CoreThreadTestHarness.h"
#include "ServerFileTransferManagerFixture.h"
#include "arch/Arch.h"
#include "base/Log.h"
#include "common/IpcPayload.h"
#include "common/Settings.h"
#include "common/VersionInfo.h"
#include "deskflow/clipboardpaste/PasteFeature.h"
#include "deskflow/clipboardpaste/PasteProtocol.h"
#include "deskflow/filetransfer/FileSettings.h"
#include "deskflow/ipc/CoreIpcServer.h"
#include "server/ServerFileTransferGlue.h"
#include "server/ServerFilePeer.h"

#include <QDir>
#include <QLatin1Char>
#include <QLocalServer>
#include <QLocalSocket>
#include <QString>
#include <QStringList>
#include <QTest>

#include <chrono>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>

#include "../shared/FileDiskTestUtil.h"
#include "../shared/IpcTestName.h"

using namespace deskflow::filetransfer;
using namespace deskflow::server;
using namespace deskflow::test;

namespace {

using deskflow::core::ipc::CoreIpcServer;
using deskflow::unittest::uniqueIpcName;
namespace payload = ::deskflow::ipc;
namespace paste = ::deskflow::clipboardpaste;

//! The GUI of a test: a raw socket that completes the hello exchange.
class GuiSocket
{
public:
  explicit GuiSocket(const QString &name)
  {
    m_socket.connectToServer(name);
    m_connected = m_socket.waitForConnected(kTimeoutMs);
  }

  bool isConnected() const
  {
    return m_connected;
  }

  void handshake()
  {
    const auto versionId = QStringLiteral("%1+%2").arg(kVersion, kVersionGitSha);
    write(QStringLiteral("hello=%1").arg(versionId));
  }

  void push(const QString &command, const QString &argument)
  {
    write(command + QLatin1Char('=') + argument);
  }

private:
  void write(const QString &message)
  {
    const auto data = message.toUtf8() + '\n';
    QCOMPARE(m_socket.write(data), qint64(data.size()));
    m_socket.flush();
    QTest::qWait(50);
  }

  QLocalSocket m_socket;
  bool m_connected = false;
};

//! restoreFileTransferSettings puts the settings file and the startup seed back: all off.
void restoreFileTransferSettings()
{
  Settings::setValue(Settings::FileTransfer::Enabled, false);
  Settings::setValue(Settings::FileTransfer::ReceiveDir, QString());
  Settings::setValue(Settings::FileTransfer::AskBeforeReceive, false);
  Settings::setValue(Settings::FileTransfer::MaxSizeMb, kMaxSizeMbDefault);
  Settings::setValue(Settings::FileTransfer::SendRateKb, qint64(0));
  Settings::setValue(Settings::FileTransfer::PasteEnabled, false);
  deskflow::filetransfer::applySettingsSeed();
}


//! enabledSettings is what the GUI pushes when the feature is turned on.
payload::FileSettings enabledSettings()
{
  payload::FileSettings settings;
  settings.enabled = true;
  settings.receiveDir = QDir::homePath() + QStringLiteral("/deskflow-recv");
  settings.askBeforeReceive = false;
  settings.maxSizeMb = 512;
  return settings;
}

/**
 * @brief TargetReports keeps the last report of the target list: what it
 * named, and on which thread it was made.
 */
class TargetReports
{
public:
  void note(const payload::FileTargets &targets)
  {
    const std::lock_guard<std::mutex> lock(m_mutex);
    m_thread = std::this_thread::get_id();
    m_edges = targets.edges;
    m_targets = targets.targets.join(QLatin1Char(' ')).toStdString();
  }

  //! last gives "edges|targets|core" once a report was made, and is empty
  // before; the thread is named as the core thread or as another.
  std::string last(std::thread::id coreThread)
  {
    const std::lock_guard<std::mutex> lock(m_mutex);
    if (m_thread == std::thread::id()) {
      return std::string();
    }
    return std::to_string(m_edges) + "|" + m_targets + "|" + (m_thread == coreThread ? "core" : "other");
  }

private:
  std::mutex m_mutex;
  std::string m_targets;
  int m_edges = 0;
  std::thread::id m_thread;
};

} // namespace

/**
 * @brief ServerFileTransferGlueTests drives the glue on the real event queue
 * of a thread of its own, with the real local IPC server on the thread of the
 * test. Nothing is attached: there is no server and no peer, only the
 * commands of the GUI and what becomes of them.
 */
class ServerFileTransferGlueTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // Tests are run in order top to bottom
  void initTestCase();
  void init();
  void cleanup();

  void postedCommand_runsOnTheCoreThread();
  void guiCommands_reachTheManagerThroughTheQueue();
  void settingsPushedBeforeListening_areHandedOver();
  void targetsRequestFromTheGui_isAnsweredOnTheCoreThread();
  void cancelFromTheGui_endsTheTransferOnTheCoreThread();
  void replyFromTheGui_answersTheHeldOfferOnTheCoreThread();
  void settingsNeverPushed_matchTheSettingsFile_andLaterPushesStillApply();
  void keepAlive_endsWhenTheGlueGoes_whileTheSettingsHandoverIsStillQueued();

private:
  //! isEnabled reads the manager where it lives.
  bool isEnabled();
  bool isPaused();
  //! wireHas tells whether the peer was sent a message with \p code.
  bool wireHas(const char *code) const;
  //! bindPeer turns the feature on and binds one peer; runs on the core thread.
  void bindPeer();

  //! onCore runs \p work on the core thread and returns what it returns.
  template <typename Result> Result onCore(const std::function<Result()> &work) const
  {
    // Shared: a command that runs after this call gave up still finds it.
    const auto value = std::make_shared<std::promise<Result>>();
    auto result = value->get_future();
    m_core->postToCore([work, value] { value->set_value(work()); });
    if (result.wait_for(std::chrono::milliseconds(kTimeoutMs)) != std::future_status::ready) {
      QTest::qFail("the core thread did not run the command in time", __FILE__, __LINE__);
      return Result();
    }
    return result.get();
  }

  // What the manager writes is read on the core thread only, where it is
  // written: the port outlives the peer, so it is kept by the test.
  std::shared_ptr<TestFilePeerPort> m_port;
  TargetReports m_targetReports;
  int m_peer = 0;
  const QString m_path = QString("c:/drop/long.bin");
  // One per test program: the queue needs the arch layer, and the log outlives
  // every thread the tests start. Declared before the slots.
  // The settings of the run live in a scratch folder of their own.
  TestTempDir m_scratch{QStringLiteral("ServerFileTransferGlueTests")};
  Arch m_arch;
  Log m_log;

  std::unique_ptr<Core> m_core;
  std::unique_ptr<ServerFileTransferGlue> m_glue;
  ManagerWorld m_world;
  QString m_pipeName;
  std::unique_ptr<CoreIpcServer> m_ipc;
};

void ServerFileTransferGlueTests::initTestCase()
{
  m_arch.init();
  // The client never reads the settings of the user who runs the test.
  QVERIFY(m_scratch.isValid());
  Settings::setSettingsFile(m_scratch.filePath(QStringLiteral("Deskflow.conf")));
  Settings::setStateFile(m_scratch.filePath(QStringLiteral("Deskflow.state")));
}

void ServerFileTransferGlueTests::init()
{
  // the listener is asked first: a failed listen must leave nothing built behind,
  // or the next test replaces the Core under a glue that still holds its queue
  m_pipeName = uniqueIpcName(QStringLiteral("deskflow-server-file-transfer-glue-test"));
  m_ipc = std::make_unique<CoreIpcServer>(nullptr, m_pipeName);
  QVERIFY2(m_ipc->listen(), qPrintable(QStringLiteral("test ipc server could not listen on: %1").arg(m_pipeName)));

  // Core is the shared harness of the core thread: the real queue on its loop.
  m_core = std::make_unique<Core>();
  QVERIFY(m_core->id() != std::this_thread::get_id());
  // the engine of the test answers on the calling thread: the one of the product
  // is exercised by ServerFileTransferProductTests
  auto environment = m_world.environment();
  // the report of the targets is the fixture's, and the test's: it notes
  // where the report was made
  environment.gui.targets = [report = environment.gui.targets, this](const payload::FileTargets &targets) {
    report(targets);
    m_targetReports.note(targets);
  };
  m_core->runOnCore([this, &environment] {
    m_glue = std::make_unique<ServerFileTransferGlue>(m_core->events(), QString("s"), environment);
  });
}

void ServerFileTransferGlueTests::cleanup()
{
  // the glue goes where it was made, before the loop of the queue ends;
  // nothing was built when init() stopped at a failed listen
  if (m_core) {
    m_core->runOnCore([this] {
      m_glue.reset();
      paste::setEnabled(false);
    });
    m_core->stop();
  }
  m_glue.reset();
  m_core.reset();
  m_ipc.reset();
  m_port.reset();
  m_world.ports.clear();
  QLocalServer::removeServer(m_pipeName);
  m_world.pauses.clear();
}

bool ServerFileTransferGlueTests::isEnabled()
{
  auto enabled = std::make_shared<std::promise<bool>>();
  auto result = enabled->get_future();
  // the test thread never touches the manager: it is asked on the core thread
  m_core->runOnCore([this, enabled] { enabled->set_value(m_glue->manager().isEnabled()); });
  return result.get();
}

bool ServerFileTransferGlueTests::isPaused()
{
  auto paused = std::make_shared<std::promise<bool>>();
  auto result = paused->get_future();
  m_core->runOnCore([this, paused] { paused->set_value(m_glue->manager().switchPauseState().paused); });
  return result.get();
}

void ServerFileTransferGlueTests::postedCommand_runsOnTheCoreThread()
{
  std::thread::id ranOn;
  auto done = std::make_shared<std::promise<void>>();
  auto finished = done->get_future();

  m_glue->post([&, done] {
    ranOn = std::this_thread::get_id();
    done->set_value();
  });
  QVERIFY(finished.wait_for(std::chrono::milliseconds(kTimeoutMs)) == std::future_status::ready);

  QVERIFY(ranOn == m_core->id());
  QVERIFY(ranOn != std::this_thread::get_id());
}

void ServerFileTransferGlueTests::guiCommands_reachTheManagerThroughTheQueue()
{
  m_core->runOnCore([this] { m_glue->connectCommands(*m_ipc); });
  GuiSocket gui(m_pipeName);
  QVERIFY(gui.isConnected());
  gui.handshake();
  QVERIFY(!isEnabled());

  // the command is raised on the thread of the IPC server, this one
  gui.push(payload::Commands::FileSettings, payload::encodePayload(enabledSettings()));
  QTRY_VERIFY_WITH_TIMEOUT(isEnabled(), kTimeoutMs);

  gui.push(payload::Commands::SwitchPause, payload::encodePayload(payload::SwitchPause{20}));
  QTRY_VERIFY_WITH_TIMEOUT(isPaused(), kTimeoutMs);

  payload::FileSettings off;
  off.maxSizeMb = 7;
  gui.push(payload::Commands::FileSettings, payload::encodePayload(off));
  QTRY_VERIFY_WITH_TIMEOUT(!isEnabled(), kTimeoutMs);
}

void ServerFileTransferGlueTests::settingsPushedBeforeListening_areHandedOver()
{
  // the GUI pushed its settings before the glue listened to it
  GuiSocket gui(m_pipeName);
  QVERIFY(gui.isConnected());
  gui.handshake();
  gui.push(payload::Commands::FileSettings, payload::encodePayload(enabledSettings()));
  QCOMPARE(m_ipc->fileSettings().enabled, true);

  m_core->runOnCore([this] { m_glue->connectCommands(*m_ipc); });

  // The IPC server reads them out on its own thread, the thread of this test,
  // which runs a Qt event loop only while QTest waits.
  QTRY_VERIFY_WITH_TIMEOUT(isEnabled(), kTimeoutMs);
}

bool ServerFileTransferGlueTests::wireHas(const char *code) const
{
  // the port is read where the manager writes it
  return onCore<std::string>([this] { return m_port->sink.codes(); }).find(code) != std::string::npos;
}

void ServerFileTransferGlueTests::bindPeer()
{
  // the port stays the test's, so it can be read after the transfer ended
  m_port = std::make_shared<TestFilePeerPort>();
  m_glue->manager().addPeer(&m_peer, QString("peer"), 10, std::make_unique<KeptPort>(m_port));
}

void ServerFileTransferGlueTests::targetsRequestFromTheGui_isAnsweredOnTheCoreThread()
{
  m_core->runOnCore([this] { m_glue->connectCommands(*m_ipc); });
  // one peer is bound, so the list has something to name once the feature is on
  m_core->runOnCore([this] { bindPeer(); });
  QVERIFY(m_targetReports.last(m_core->id()).empty());
  GuiSocket gui(m_pipeName);
  QVERIFY(gui.isConnected());
  gui.handshake();
  // The settings the GUI pushed before are handed over while the socket
  // connects, and they ended with the feature off: it is turned on here.
  gui.push(payload::Commands::FileSettings, payload::encodePayload(enabledSettings()));
  QTRY_VERIFY_WITH_TIMEOUT(isEnabled(), kTimeoutMs);
  QVERIFY(m_targetReports.last(m_core->id()).empty());

  // the request is raised on the thread of the IPC server and has to reach
  // the manager on the core thread, with no Qt event loop in between
  gui.push(payload::Commands::FileTargetsRequest, QString());
  QTRY_VERIFY_WITH_TIMEOUT(!m_targetReports.last(m_core->id()).empty(), kTimeoutMs);
  QCOMPARE(m_targetReports.last(m_core->id()), std::string("0|peer|core"));
}

void ServerFileTransferGlueTests::cancelFromTheGui_endsTheTransferOnTheCoreThread()
{
  m_core->runOnCore([this] { m_glue->connectCommands(*m_ipc); });
  // a peer that takes the offer and then acknowledges nothing: the transfer
  // stays in flight until it is cancelled
  const std::string body(300 * MaxChunkBytes, 'x');
  m_world.files[m_path] = body;
  m_core->runOnCore([this] { bindPeer(); });
  GuiSocket gui(m_pipeName);
  QVERIFY(gui.isConnected());
  gui.handshake();
  // the feature is turned on by the GUI, as it is in the product
  gui.push(payload::Commands::FileSettings, payload::encodePayload(enabledSettings()));
  QTRY_VERIFY_WITH_TIMEOUT(isEnabled(), kTimeoutMs);
  QVERIFY2(
      onCore<bool>([this] { return m_glue->manager().sendFile(QString("peer"), m_path); }), "the offer was not made"
  );
  QVERIFY(wireHas("FTOF"));
  m_core->runOnCore([this] {
    m_glue->manager().peerMessages(&m_peer)->fileAccept(FileAcceptMsg{kPrimaryFirstWireId, AnswerAccept, 2});
  });
  QVERIFY(wireHas("FTCH"));
  QVERIFY(!wireHas("FTCL"));
  // the GUI knows the transfer as 1, and it is not over yet
  QCOMPARE(onCore<std::string>([this] { return m_world.gui.back(); }), "1 sending 0 " + std::to_string(body.size()));

  gui.push(payload::Commands::FileCancel, payload::encodePayload(payload::FileCancel{1}));
  QTRY_VERIFY_WITH_TIMEOUT(wireHas("FTCL"), kTimeoutMs);
  // the cancel is what ended it, and the GUI is told on the core thread
  const auto codes = onCore<std::string>([this] { return m_port->sink.codes(); });
  QVERIFY2(
      codes.ends_with("FTCL"),
      qPrintable(QStringLiteral("the cancel is not the last message: %1").arg(QString::fromStdString(codes)))
  );
  const auto lastReport = onCore<std::string>([this] { return m_world.gui.back(); });
  QVERIFY2(
      lastReport.rfind("1 cancelled", 0) == 0,
      qPrintable(QStringLiteral("the GUI was not told of the cancel: %1").arg(QString::fromStdString(lastReport)))
  );
}

void ServerFileTransferGlueTests::replyFromTheGui_answersTheHeldOfferOnTheCoreThread()
{
  m_core->runOnCore([this] { m_glue->connectCommands(*m_ipc); });
  m_core->runOnCore([this] { bindPeer(); });
  GuiSocket gui(m_pipeName);
  QVERIFY(gui.isConnected());
  gui.handshake();
  // the feature is on and this computer asks before it takes a file
  auto asking = enabledSettings();
  asking.askBeforeReceive = true;
  gui.push(payload::Commands::FileSettings, payload::encodePayload(asking));
  QTRY_VERIFY_WITH_TIMEOUT(isEnabled(), kTimeoutMs);

  // the offer is held, and the GUI is asked under the number 1
  m_core->runOnCore([this] { m_glue->manager().peerMessages(&m_peer)->fileOffer(offerOf(1, 5)); });
  QCOMPARE(onCore<size_t>([this] { return m_world.asks(); }), size_t(1));
  QVERIFY(!wireHas("FTAR"));
  QCOMPARE(onCore<std::string>([this] { return m_world.gui.back(); }), std::string("ask 1 notes.txt 5 peer"));

  // the reply is raised on the thread of the IPC server and reaches the
  // manager on the core thread: the offer is taken there
  gui.push(payload::Commands::FileReceiveReply, payload::encodePayload(payload::FileReceiveReply{1, true}));
  QTRY_VERIFY_WITH_TIMEOUT(wireHas("FTAR"), kTimeoutMs);
  QCOMPARE(onCore<std::string>([this] { return m_world.gui.back(); }), std::string("resolved 1 accepted"));
  QVERIFY(!wireHas("FTCL"));
}

void ServerFileTransferGlueTests::settingsNeverPushed_matchTheSettingsFile_andLaterPushesStillApply()
{
  // Only the settings file says anything; nothing is applied through the API.
  const QString receiveDir = m_scratch.filePath(QStringLiteral("recv"));
  QVERIFY(QDir().mkpath(receiveDir));
  Settings::setValue(Settings::FileTransfer::Enabled, true);
  Settings::setValue(Settings::FileTransfer::ReceiveDir, receiveDir);
  Settings::setValue(Settings::FileTransfer::AskBeforeReceive, true);
  Settings::setValue(Settings::FileTransfer::MaxSizeMb, 7);
  Settings::setValue(Settings::FileTransfer::SendRateKb, 64);
  Settings::setValue(Settings::FileTransfer::PasteEnabled, true);
  deskflow::filetransfer::applySettingsSeed();
  QCOMPARE(paste::advertisedMinor(), paste::kMinorVersion);
  m_core->runOnCore([this] { m_glue->connectCommands(*m_ipc); });

  // Round after round: the thread of the IPC server hands over what it has, and
  // the queue dispatches it. No GUI pushed settings, so the seed is applied.
  for (int round = 0; round < 5; round++) {
    QTest::qWait(50);
    m_core->runOnCore([] {});
  }
  const bool transferOn = isEnabled();
  const bool pasteOn = paste::isEnabled();
  const auto minor = paste::advertisedMinor();
  // the rest of what the manager holds is read where it lives
  const QString dir = onCore<QString>([this] { return m_glue->manager().settings().receiveDir; });
  const int maxSizeMb = onCore<int>([this] { return m_glue->manager().settings().maxSizeMb; });
  const qint64 sendRateKb = onCore<qint64>([this] { return m_glue->manager().settings().sendRateKb; });
  // The settings file and the seed are put back whatever holds.
  restoreFileTransferSettings();
  QVERIFY(transferOn);
  QVERIFY(pasteOn);
  QCOMPARE(minor, paste::kMinorVersion);
  QCOMPARE(dir, receiveDir);
  QCOMPARE(maxSizeMb, 7);
  QCOMPARE(sendRateKb, qint64(64));

  // What the GUI pushes later wins, in both directions.
  GuiSocket gui(m_pipeName);
  QVERIFY(gui.isConnected());
  gui.handshake();
  auto off = enabledSettings();
  off.enabled = false;
  gui.push(payload::Commands::FileSettings, payload::encodePayload(off));
  QTRY_VERIFY_WITH_TIMEOUT(!isEnabled() && !paste::isEnabled(), kTimeoutMs);
  auto on = enabledSettings();
  on.pasteEnabled = true;
  gui.push(payload::Commands::FileSettings, payload::encodePayload(on));
  QTRY_VERIFY_WITH_TIMEOUT(isEnabled() && paste::isEnabled(), kTimeoutMs);
}

void ServerFileTransferGlueTests::keepAlive_endsWhenTheGlueGoes_whileTheSettingsHandoverIsStillQueued()
{
  m_core->runOnCore([this] { m_glue->connectCommands(*m_ipc); });
  // the handover of the earlier settings waits on this thread, which runs its
  // Qt event loop only while QTest waits: it is queued, not run
  // the probe is one more holder; it outlives the glue
  std::shared_ptr<int> probe;
  m_core->runOnCore([this, &probe] { probe = m_glue->alive(); });

  m_core->runOnCore([this] { m_glue.reset(); });

  // nothing may hold the keep-alive once the glue is gone: a command that is
  // still queued must find it expired, whatever it was meant for
  QCOMPARE(probe.use_count(), 1);
  QTest::qWait(100);
  m_core->runOnCore([] {});
  QCOMPARE(probe.use_count(), 1);
}

QTEST_GUILESS_MAIN(ServerFileTransferGlueTests)
#include "ServerFileTransferGlueTests.moc"
