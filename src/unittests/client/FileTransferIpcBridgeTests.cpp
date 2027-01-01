/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "client/FileTransferCoreBinding.h"
#include "client/FileTransferIpcBridge.h"
#include "client/ServerProxy1_11.h"
#include "client/ServerProxy1_9.h"
#include "common/Settings.h"
#include "deskflow/clipboardpaste/PasteFeature.h"
#include "deskflow/filetransfer/FileSettings.h"
#include "deskflow/clipboardpaste/PasteProtocol.h"
#include "deskflow/Computer.h"
#include "net/NetworkAddress.h"

#include "ClientTestFakes.h"
#include "FileTransferIpcWire.h"

#include "../shared/FileDiskTestUtil.h"

#include <arch/Arch.h>
#include <base/Log.h>

#include <QLocalServer>
#include <QStringList>
#include <QTest>

#include <cstdint>
#include <future>
#include <memory>
#include <string>
#include <thread>

using deskflow::EventTypes;
using namespace deskflow::filetransfer;
using namespace deskflow::test;

namespace {

namespace client = ::deskflow::client;
namespace payload = ::deskflow::ipc;
namespace paste = ::deskflow::clipboardpaste;
using client::FileTransferCoreBinding;
using deskflow::gui::ipc::CoreIpcClient;

const std::string Body = "abcde";

QString offeredTarget(const std::string &bytes);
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


/**
 * @brief offerTargetOf111 sends a file over a fresh connection to a server
 * of 1.11, whose proxy carries the target of an offer, and gives the
 * computer that offer names in \p onTheWire.
 */
bool offerTargetOf111(const QString &target, QString &onTheWire)
{
  const auto attempt = [&](QString &pipeName) {
    Wire wire;
    pipeName = wire.pipeName;
    if (!wire.open() || !wire.until([&] { return wire.gui.isConnected(); })) {
      return false;
    }
    wire.ready();
    auto proxy = std::make_unique<ServerProxy1_11>(&wire.client, &wire.stream, &wire.events);
    wire.binding->proxyBound(proxy.get());
    wire.handshake(*proxy);
    if (!wire.enable()) {
      return false;
    }
    // A server of 1.11 is asked where the computers are as soon as it is a
    // target; that query is no part of the offer read below.
    if (wire.drain() != std::string(kMsgFFileQuery, 4)) {
      return false;
    }
    std::string raw;
    wire.gui.sendFile(payload::FileSend{target, QStringLiteral("C:/tmp/long.bin")});
    if (!wire.until([&] {
          raw += text(wire.stream.takeWritten());
          return !raw.empty();
        })) {
      return false;
    }
    onTheWire = offeredTarget(raw);
    return true;
  };
  QString pipeName;
  // the wire is gone before its pipe is taken down, as the next one needs a
  // free pipe
  const bool offered = attempt(pipeName);
  QLocalServer::removeServer(pipeName);
  return offered;
}

//! offeredTarget decodes the first message of \p bytes as the offer that a
//! proxy of 1.11 writes, and gives the computer it names.
QString offeredTarget(const std::string &bytes)
{
  MessageBytes stream(bytes);
  stream.read(nullptr, 4);
  FileOfferMsg plain;
  decode(stream, plain);
  if (stream.getSize() == bytes.size()) {
    // the four fields of 1.10: the offer names nobody
    return QString();
  }
  FileTargetedOfferMsg offer;
  MessageBytes again(bytes);
  again.read(nullptr, 4);
  decode(again, offer);
  return QString::fromStdString(offer.targetName);
}

} // namespace

class FileTransferIpcBridgeTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // Tests are run in order top to bottom
  void initTestCase();

  void settings_travelFromTheGuiToTheProxy_andTheTargetsComeBack();
  void incomingFile_landsAndTheGuiIsTold();
  void receiveRequest_goesToTheGui_andItsReplyTakesTheFile();
  void receiveRequest_thatTimesOut_isEndedForTheGui();
  void outgoingFile_isOfferedAndFinishesWhenThePeerReports();
  void cancelFromTheGui_stopsTheOutgoingTransfer();
  void send_offerOf111_namesItsTarget_andTheServerItselfIsLeftOut();
  void switchPause_isSentWhileTheFeatureIsOff();
  void listWithCells_reachesTheGuiAsPlaces();
  void reconnect_releasesTheOldProxyAndBindsTheNewOne();
  void slotsRunningOnTheGuiThread_whileTheBridgeGoesOnAnotherThread_endQuietly();
  void settingsNeverPushed_matchTheSettingsFile_andLaterPushesStillApply();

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

void FileTransferIpcBridgeTests::receiveRequest_goesToTheGui_andItsReplyTakesTheFile()
{
  Wire wire;
  QVERIFY(wire.open());
  QTRY_VERIFY_WITH_TIMEOUT(wire.gui.isConnected(), kTimeoutMs);
  wire.ready();
  QVERIFY(wire.enable());
  wire.askFirst();

  // The offer is held: nothing is answered or written, and the GUI is asked.
  QCOMPARE(wire.feed(message(offerOf(1, Body.size()))), std::string());
  QVERIFY(wire.until([&] { return wire.requests.size() == 1; }));
  QCOMPARE(wire.requests.at(0).name, QStringLiteral("notes.txt"));
  QCOMPARE(wire.requests.at(0).size, qint64(Body.size()));
  QCOMPARE(wire.requests.at(0).source, QStringLiteral("host"));
  QCOMPARE(wire.file.factories(), static_cast<size_t>(0));

  // The reply of the GUI reaches the manager over the pipe and the queue,
  // and the file lands.
  const auto id = wire.requests.at(0).id;
  wire.gui.sendFileReceiveReply(id, true);
  QVERIFY(wire.until([&] { return !wire.drain().empty(); }));
  QCOMPARE(wire.feed(message(FileChunkMsg{1, 0, Body})), std::string("FTAK"));
  QCOMPARE(wire.feed(message(endOf(1, 1, Body))), std::string("FTDN"));
  QCOMPARE(wire.file.landed(), QStringLiteral("notes.txt"));
  QVERIFY(wire.until([&] { return !wire.resolved.empty(); }));
  QCOMPARE(wire.resolved.at(0).id, id);
  QCOMPARE(wire.resolved.at(0).reason, payload::ReceiveResolutionReasons::Accepted);
}

void FileTransferIpcBridgeTests::receiveRequest_thatTimesOut_isEndedForTheGui()
{
  Wire wire;
  QVERIFY(wire.open());
  QTRY_VERIFY_WITH_TIMEOUT(wire.gui.isConnected(), kTimeoutMs);
  wire.ready();
  QVERIFY(wire.enable());
  wire.askFirst();
  QCOMPARE(wire.feed(message(offerOf(1, Body.size()))), std::string());
  QVERIFY(wire.until([&] { return wire.requests.size() == 1; }));

  // The deadline passes: the offer is refused, and the GUI is told how the
  // request ended.
  wire.now += payload::ReceiveAskTimeoutSeconds + 1.0;
  wire.binding->manager().tick();
  QCOMPARE(wire.drain(), std::string("FTAR"));
  QCOMPARE(wire.file.factories(), static_cast<size_t>(0));
  QVERIFY(wire.until([&] { return wire.resolved.size() == 1; }));
  QCOMPARE(wire.resolved.at(0).id, wire.requests.at(0).id);
  QCOMPARE(wire.resolved.at(0).reason, payload::ReceiveResolutionReasons::TimedOut);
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

void FileTransferIpcBridgeTests::send_offerOf111_namesItsTarget_andTheServerItselfIsLeftOut()
{
  // a file for another computer names it: the server relays it
  QString onTheWire;
  QVERIFY(offerTargetOf111(QStringLiteral("beta"), onTheWire));
  QCOMPARE(onTheWire, QStringLiteral("beta"));
  // a file for the server itself is offered without a target, which is how
  // the server reads "for me"; its own name, apart from the case, is the
  // same. (An empty target never reaches the manager: the payload refuses it.)
  QVERIFY(offerTargetOf111(QStringLiteral("host"), onTheWire));
  QCOMPARE(onTheWire, QString());
  QVERIFY(offerTargetOf111(QStringLiteral("HOST"), onTheWire));
  QCOMPARE(onTheWire, QString());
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

void FileTransferIpcBridgeTests::settingsNeverPushed_matchTheSettingsFile_andLaterPushesStillApply()
{
  // Only the settings file says anything; nothing is applied through the API.
  const QString receiveDir = m_scratch.filePath(QStringLiteral("recv"));
  Settings::setValue(Settings::FileTransfer::Enabled, true);
  Settings::setValue(Settings::FileTransfer::ReceiveDir, receiveDir);
  Settings::setValue(Settings::FileTransfer::AskBeforeReceive, true);
  Settings::setValue(Settings::FileTransfer::MaxSizeMb, 7);
  Settings::setValue(Settings::FileTransfer::SendRateKb, 64);
  Settings::setValue(Settings::FileTransfer::PasteEnabled, true);
  deskflow::filetransfer::applySettingsSeed();
  QCOMPARE(paste::advertisedMinor(), paste::kMinorVersion);

  Wire wire;
  QVERIFY(wire.open());
  QTRY_VERIFY_WITH_TIMEOUT(wire.gui.isConnected(), kTimeoutMs);
  wire.ready();

  // Round after round: the handover of the IPC server and what the queue
  // dispatches. No GUI pushed settings, so the seed is what the core holds.
  for (int round = 0; round < 5; round++) {
    QTest::qWait(kRoundMs);
    wire.pump();
  }
  const auto settings = wire.binding->manager().settings();
  const bool pasteOn = paste::isEnabled();
  const auto minor = paste::advertisedMinor();
  // The settings file and the seed are put back whatever holds.
  restoreFileTransferSettings();
  QVERIFY(settings.enabled);
  QCOMPARE(settings.receiveDir, receiveDir);
  QVERIFY(settings.askBeforeReceive);
  QCOMPARE(settings.maxSizeMb, 7);
  QCOMPARE(settings.sendRateKb, qint64(64));
  QVERIFY(settings.pasteEnabled);
  QVERIFY(pasteOn);
  QCOMPARE(minor, paste::kMinorVersion);

  // What the GUI pushes later wins, in both directions: off first, then on.
  payload::FileSettings off;
  off.maxSizeMb = kMaxSizeMbDefault;
  wire.gui.sendFileSettings(off);
  QVERIFY(wire.until([&] { return !wire.binding->manager().settings().enabled; }));
  QVERIFY(!paste::isEnabled());
  QVERIFY(wire.enable());
  QVERIFY(wire.proxy->isFileTransferEnabled());
  QCOMPARE(wire.binding->manager().settings().maxSizeMb, kMaxSizeMbDefault);
}

void FileTransferIpcBridgeTests::listWithCells_reachesTheGuiAsPlaces()
{
  Wire wire;
  QVERIFY(wire.open());
  QTRY_VERIFY_WITH_TIMEOUT(wire.gui.isConnected(), kTimeoutMs);

  // This connection speaks 1.11, and the server "host" is its target once the
  // settings arrive: it is asked where the computers are.
  ServerProxy1_11 modern(&wire.client, &wire.stream, &wire.events);
  wire.binding->proxyBound(&modern);
  wire.handshake(modern);
  const QStringList host{QStringLiteral("host")};
  QVERIFY(wire.enable());
  QVERIFY(wire.until([&] { return wire.targetLists.back() == host; }));
  QCOMPARE(wire.drain(), std::string(kMsgFFileQuery, 4));
  QVERIFY(wire.targetPlaces.back().isEmpty());

  // A list without cells changes nothing: there is still no place.
  const auto lists = wire.targetPlaces.size();
  wire.feed(message(FileListMsg{1, 0x05, {"host"}}));
  QTRY_COMPARE_WITH_TIMEOUT(wire.targetPlaces.size(), lists + 1, kTimeoutMs);
  QVERIFY(wire.targetPlaces.back().isEmpty());

  // The list with cells: the server where it is, another computer up and to
  // the right of it, and this computer to the left of it.
  wire.feed(listWithCellsBytes(0x05, {{0, 8, 8}, {1, 9, 7}, {2, 7, 8}}, {"host", "gamma"}));
  QTRY_COMPARE_WITH_TIMEOUT(wire.targetPlaces.size(), lists + 2, kTimeoutMs);
  const auto places = wire.targetPlaces.back();
  QCOMPARE(places.size(), 3);
  QCOMPARE(places.at(0).name, QStringLiteral("host"));
  QVERIFY(places.at(0).col == 0 && places.at(0).row == 0 && !places.at(0).isSelf);
  QCOMPARE(places.at(1).name, QStringLiteral("gamma"));
  QVERIFY(places.at(1).col == 1 && places.at(1).row == -1 && !places.at(1).isSelf);
  QVERIFY(places.at(2).isSelf && places.at(2).col == -1 && places.at(2).row == 0);

  // The targets are the server alone, as before.
  QCOMPARE(wire.targetLists.back(), host);
}

QTEST_GUILESS_MAIN(FileTransferIpcBridgeTests)

#include "FileTransferIpcBridgeTests.moc"
