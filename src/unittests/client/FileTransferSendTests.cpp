/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "FileTransferManagerFixture.h"

#include "../shared/FileMessageWire.h"
#include "../shared/LogCapture.h"
#include "ClientTestFakes.h"
#include "arch/Arch.h"
#include "base/Log.h"
#include "client/Client.h"
#include "client/ServerProxy1_12.h"
#include "deskflow/Computer.h"
#include "deskflow/clipboardpaste/PasteFeature.h"
#include "deskflow/filetransfer/FileNames.h"
#include "net/NetworkAddress.h"

#include <QTest>

#include <cstdint>
#include <string>

namespace deskflow::test {

namespace {

using client::FileTransferManager;
using client::failureReason;
using filetransfer::AnswerAccept;
using filetransfer::AnswerDenied;
using filetransfer::CancelReason;
using filetransfer::DefaultCredit;
using filetransfer::TransferResultOk;

} // namespace

class FileTransferSendTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void initTestCase();

  void send_offersStreamsAndReportsFinishedWithTheNameOfThePeer();
  void send_finishedWithADirtyName_tellsTheGuiTheCleanedName();
  void send_finishedWithSeparatorsInTheName_tellsTheGuiTheNameWithoutThem();
  void send_declinedByThePeer_isFailedWithTheResultCode();
  void send_cancelledByTheGui_sendsCancelAndReportsCancelled();
  void send_tooLarge_failsBeforeTheOffer();
  void send_whileOneRuns_isRefusedBusy();
  void send_unreadableFile_failsBeforeTheOffer();
  void send_withoutAConnection_isFailedAtOnce();
  void send_withoutResultInTime_isFailedOnTick();
  void send_statesCarryThePeerTheSourceAndTheRole();
  void receivedFile_andSentFile_doNotShareAnId();
  void refusalReason_mapsTheNewAnswers();
  void transferStartAndEnd_areLoggedWithPeerAndReason();
  void pasteRequest_goesOutThroughAProxyOf112();
  void pasteRequest_isNotSentThroughAnOlderProxy();
  void pasteRequest_withoutSuchAProxy_isNotSent();

private:
  // One per test program: the platform layer, and the log the code under test uses.
  [[maybe_unused]] Arch m_arch;
  [[maybe_unused]] Log m_log;
};

void FileTransferSendTests::initTestCase()
{
  m_arch.init();
  // the one platform helper of the process, as the tests of the proxies have it
  static TestAppUtil appUtil;
  (void)appUtil;
}

namespace {

using deskflow::test::FakeEventQueue;
using deskflow::test::FakePlatform;
using deskflow::test::FakeStream;
using deskflow::test::StubSocketFactory;
using deskflow::test::TestAppUtil;
namespace paste = ::deskflow::clipboardpaste;

//! A paste request as the waiter of this computer would make it.
const paste::PasteRequestMsg Request{77, 2, {{1, 2, 3, 4}}};

//! What \p stream holds, as text.
std::string written(FakeStream &stream)
{
  return stream.takeWritten().toStdString();
}

/**
 * @brief ProxyRig is a real proxy of the server, of \p Proxy, over a stream
 * the test reads, with what the proxy takes from its client. The client was
 * never connected: no message is parsed, the proxy only writes.
 */
template <typename Proxy> struct ProxyRig
{
  ProxyRig()
      : platform(new FakePlatform(&events)),
        computer(platform, &events),
        factory(new StubSocketFactory()),
        client(&events, "stub", NetworkAddress(), factory, &computer),
        proxy(&client, &stream, &events)
{
    // do nothing
  }

  FakeEventQueue events;
  FakeStream stream;
  FakePlatform *platform;
  Computer computer;
  StubSocketFactory *factory;
  Client client;
  Proxy proxy;
};

//! The request as it is written for a server of 1.12.
std::string requestOnTheWire()
{
  return std::string(paste::kMsgFPasteRequest, 4) +
         deskflow::test::toolMessage("%4i%4i%4i%4i%4i%4i", 77u, 2u, 1u, 2u, 3u, 4u);
}

} // namespace

void FileTransferSendTests::pasteRequest_goesOutThroughAProxyOf112()
{
  ProxyRig<ServerProxy1_12> wire;
  ManagerRig rig;
  const bool wasEnabled = paste::isEnabled();
  rig.manager.bind(wire.proxy);
  QVERIFY2(rig.manager.isBound(), "bound");
  QVERIFY2(written(wire.stream).empty(), "nothing written by the bind");

  // the request is the proxy's to write, so it follows the switch of the feature
  paste::setEnabled(true);
  QVERIFY2(paste::isEnabled(), "feature switched on");
  rig.manager.pasteRequest(Request);
  QVERIFY2(true, "request handed over");
  QCOMPARE(written(wire.stream), requestOnTheWire());

  // nothing else is told: not the GUI
  QVERIFY(rig.states.empty());
  paste::setEnabled(wasEnabled);
}

void FileTransferSendTests::pasteRequest_isNotSentThroughAnOlderProxy()
{
  ProxyRig<ServerProxy1_10> wire;
  ManagerRig rig;
  const bool wasEnabled = paste::isEnabled();
  paste::setEnabled(true);
  rig.manager.bind(wire.proxy);
  QVERIFY(rig.manager.isBound());
  QVERIFY(written(wire.stream).empty());

  // a server before 1.12 reads no such message: it is told nothing
  rig.manager.pasteRequest(Request);
  QVERIFY(written(wire.stream).empty());
  paste::setEnabled(wasEnabled);
}

void FileTransferSendTests::pasteRequest_withoutSuchAProxy_isNotSent()
{
  ManagerRig rig;
  const bool wasEnabled = paste::isEnabled();
  paste::setEnabled(true);
  // unbound: nothing to write to
  rig.manager.pasteRequest(Request);

  // the proxy of the tests is not one of 1.12
  rig.connect();
  rig.manager.pasteRequest(Request);
  QCOMPARE(rig.proxy.codes(), std::string(""));
  QVERIFY(rig.states.empty());
  paste::setEnabled(wasEnabled);
}

void FileTransferSendTests::send_offersStreamsAndReportsFinishedWithTheNameOfThePeer()
{
  ManagerRig rig;
  rig.connect();

  rig.manager.sendFile(QStringLiteral("C:/tmp/notes.txt"));
  QCOMPARE(rig.proxy.codes(), std::string("FTOF"));
  const auto offer = rig.proxy.at<FileOfferMsg>(0);
  QCOMPARE(offer.transferId, 1u);
  QCOMPARE(filetransfer::joinFileSize(offer.sizeHigh, offer.sizeLow), uint64_t(Body.size()));
  QCOMPARE(offer.fileName, std::string("notes.txt"));
  QVERIFY(rig.states.empty());

  rig.proxy.arrive(FileAcceptMsg{1, AnswerAccept, DefaultCredit});
  QCOMPARE(rig.proxy.codes(), std::string("FTOF FTCH FTEN"));
  QVERIFY(rig.proxy.at<FileDataEndMsg>(2).digest == digestBytesOf(Body));
  QVERIFY(rig.states.empty());

  rig.proxy.arrive(FileAckMsg{1, 0});
  QCOMPARE(rig.stateTexts(), statesOf(QStringLiteral("1 sending")));
  QCOMPARE(rig.states.back().transferred, qint64(5));
  QCOMPARE(rig.states.back().size, qint64(5));

  rig.proxy.arrive(FileResultMsg{1, TransferResultOk, "notes (1).txt"});
  QCOMPARE(rig.stateTexts(), statesOf(QStringLiteral("1 sending"), QStringLiteral("1 finished")));
  QCOMPARE(rig.states.back().name, QStringLiteral("notes (1).txt"));
  QCOMPARE(rig.lastError(), QString());
}

void FileTransferSendTests::send_finishedWithADirtyName_tellsTheGuiTheCleanedName()
{
  ManagerRig rig;
  rig.connect();
  rig.manager.sendFile(QStringLiteral("C:/tmp/notes.txt"));
  rig.proxy.arrive(FileAcceptMsg{1, AnswerAccept, DefaultCredit});
  rig.proxy.arrive(FileAckMsg{1, 0});

  // The peer ends the transfer with a name of its own that is too long and
  // holds control characters: the GUI gets what is printable of it, cut to
  // the length of a name of the wire.
  const QString dirty = QStringLiteral("a\u0001\u001Fb\u007Fc.txt ") + QString(200, QChar(0x4E2D));
  rig.proxy.arrive(FileResultMsg{1, TransferResultOk, dirty.toStdString()});
  const // 8 bytes of the head leave room for 57 characters of 3 bytes: 179 of 180.
      QString expected = QStringLiteral("abc.txt ") + QString(57, QChar(0x4E2D));

  QCOMPARE(rig.lastState(), TransferStates::Finished);
  QCOMPARE(rig.states.back().name, expected);
  QVERIFY(rig.states.back().name.toUtf8().size() <= filetransfer::MaxNameBytes);
  QCOMPARE(rig.states.back().name.contains(QChar(0x01)), false);

  // Nothing printable is left: the name the request started with stays.
  ManagerRig plain;
  plain.connect();
  plain.manager.sendFile(QStringLiteral("C:/tmp/notes.txt"));
  plain.proxy.arrive(FileAcceptMsg{1, AnswerAccept, DefaultCredit});
  plain.proxy.arrive(FileAckMsg{1, 0});
  plain.proxy.arrive(FileResultMsg{1, TransferResultOk, std::string("\x01\x02")});
  QCOMPARE(plain.states.back().name, QStringLiteral("notes.txt"));
}

void FileTransferSendTests::send_finishedWithSeparatorsInTheName_tellsTheGuiTheNameWithoutThem()
{
  ManagerRig rig;
  rig.connect();
  rig.manager.sendFile(QStringLiteral("C:/tmp/notes.txt"));
  rig.proxy.arrive(FileAcceptMsg{1, AnswerAccept, DefaultCredit});
  rig.proxy.arrive(FileAckMsg{1, 0});

  // The same characters the ask prompt replaces are left out: line and
  // paragraph separators, format characters and control characters.
  const std::string dirty = QStringLiteral("a\u2028b\u2029c\u202Ed\te").toStdString();
  rig.proxy.arrive(FileResultMsg{1, TransferResultOk, dirty});
  QCOMPARE(rig.lastState(), TransferStates::Finished);
  QCOMPARE(rig.states.back().name, QStringLiteral("abcde"));

  // The cut to the length of a name of the wire is before a multi-byte
  // character, not inside it; a separator left out takes no room of it.
  rig.manager.sendFile(QStringLiteral("C:/tmp/notes.txt"));
  rig.proxy.arrive(FileAcceptMsg{2, AnswerAccept, DefaultCredit});
  rig.proxy.arrive(FileAckMsg{2, 0});
  const std::string longName = (QStringLiteral("a\u2028") + QString(100, QChar(0x4E2D))).toStdString();
  rig.proxy.arrive(FileResultMsg{2, TransferResultOk, longName});
  QCOMPARE(rig.lastState(), TransferStates::Finished);
  QCOMPARE(rig.states.back().name, QStringLiteral("a") + QString(59, QChar(0x4E2D)));
  QVERIFY(rig.states.back().name.toUtf8().size() <= filetransfer::MaxNameBytes);

  // a character outside the basic plane is kept whole and counted by its bytes
  rig.manager.sendFile(QStringLiteral("C:/tmp/notes.txt"));
  rig.proxy.arrive(FileAcceptMsg{3, AnswerAccept, DefaultCredit});
  rig.proxy.arrive(FileAckMsg{3, 0});
  const std::string withEmoji = (QStringLiteral("\U0001F4C4") + QString(100, QChar(0x4E2D))).toStdString();
  rig.proxy.arrive(FileResultMsg{3, TransferResultOk, withEmoji});
  QCOMPARE(rig.lastState(), TransferStates::Finished);
  QCOMPARE(rig.states.back().name, QStringLiteral("\U0001F4C4") + QString(58, QChar(0x4E2D)));
}

void FileTransferSendTests::send_declinedByThePeer_isFailedWithTheResultCode()
{
  ManagerRig rig;
  rig.connect();
  rig.manager.sendFile(QStringLiteral("C:/tmp/notes.txt"));

  rig.proxy.arrive(FileAcceptMsg{1, AnswerDenied, 0});

  QCOMPARE(rig.proxy.codes(), std::string("FTOF"));
  QCOMPARE(rig.stateTexts(), statesOf(QStringLiteral("1 failed")));
  QCOMPARE(rig.lastError(), QStringLiteral("peer-rejected (2)"));
}

void FileTransferSendTests::send_cancelledByTheGui_sendsCancelAndReportsCancelled()
{
  ManagerRig rig;
  rig.connect();
  rig.manager.sendFile(QStringLiteral("C:/tmp/long.bin"));
  // One chunk of credit: the first chunk is out, the rest waits for an ack.
  rig.proxy.arrive(FileAcceptMsg{1, AnswerAccept, 1});
  QCOMPARE(rig.proxy.codes(), std::string("FTOF FTCH"));

  rig.manager.cancel(1);

  QCOMPARE(rig.proxy.codes(), std::string("FTOF FTCH FTCL"));
  const auto cancel = rig.proxy.at<FileCancelMsg>(2);
  QCOMPARE(cancel.transferId, 1u);
  QCOMPARE(cancel.reason, static_cast<uint8_t>(CancelReason::User));
  QCOMPARE(rig.lastState(), TransferStates::Cancelled);
  // The cancel keeps the count of the last report instead of dropping to zero.
  QCOMPARE(rig.states.back().transferred, rig.states.front().transferred);

  // The transfer is over: a second cancel has nothing to stop.
  rig.manager.cancel(1);
  QCOMPARE(rig.proxy.count(), static_cast<size_t>(3));
  QCOMPARE(rig.states.size(), static_cast<size_t>(1));
}

void FileTransferSendTests::send_tooLarge_failsBeforeTheOffer()
{
  ManagerRig rig;
  auto settings = enabledSettings();
  settings.maxSizeMb = filetransfer::kMaxSizeMbMin;
  rig.manager.bind(rig.proxy);
  rig.manager.applySettings(settings);
  const std::string tooBig(filetransfer::maxBytesOfMb(settings.maxSizeMb) + 1, 'x');
  rig.disk["C:/tmp/big.bin"] = tooBig;

  rig.manager.sendFile(QStringLiteral("C:/tmp/big.bin"));

  QCOMPARE(rig.proxy.count(), static_cast<size_t>(0));
  QCOMPARE(rig.lastState(), TransferStates::Failed);
  QCOMPARE(rig.lastError(), TransferReasons::TooLarge);
}

void FileTransferSendTests::send_whileOneRuns_isRefusedBusy()
{
  ManagerRig rig;
  rig.connect();
  rig.manager.sendFile(QStringLiteral("C:/tmp/long.bin"));
  rig.proxy.arrive(FileAcceptMsg{1, AnswerAccept, 1});

  rig.manager.sendFile(QStringLiteral("C:/tmp/notes.txt"));

  QCOMPARE(rig.proxy.codes(), std::string("FTOF FTCH"));
  QCOMPARE(rig.stateTexts().back(), QStringLiteral("2 failed"));
  QCOMPARE(rig.lastError(), TransferReasons::Busy);
}

void FileTransferSendTests::send_unreadableFile_failsBeforeTheOffer()
{
  ManagerRig rig;
  rig.connect();

  rig.manager.sendFile(QStringLiteral("C:/tmp/missing.txt"));

  QCOMPARE(rig.proxy.count(), static_cast<size_t>(0));
  QCOMPARE(rig.stateTexts(), statesOf(QStringLiteral("1 failed")));
  QCOMPARE(rig.lastError(), TransferReasons::Disk);
  QCOMPARE(rig.states.back().name, QStringLiteral("missing.txt"));
}

void FileTransferSendTests::send_withoutAConnection_isFailedAtOnce()
{
  ManagerRig rig;

  rig.manager.sendFile(QStringLiteral("C:/tmp/notes.txt"));

  QVERIFY(!rig.manager.isBound());
  QCOMPARE(rig.stateTexts(), statesOf(QStringLiteral("1 failed")));
  QCOMPARE(rig.lastError(), TransferReasons::NoTarget);
}

void FileTransferSendTests::send_withoutResultInTime_isFailedOnTick()
{
  ManagerRig rig;
  rig.connect();
  rig.manager.sendFile(QStringLiteral("C:/tmp/notes.txt"));
  rig.proxy.arrive(FileAcceptMsg{1, AnswerAccept, DefaultCredit});
  QVERIFY(rig.states.empty());

  rig.now += filetransfer::StallTimeoutSeconds + 1.0;
  rig.manager.tick();

  QCOMPARE(rig.lastState(), TransferStates::Failed);
  QCOMPARE(rig.lastError(), failureReason(filetransfer::FileFailure::NoResult, 0));
}

void FileTransferSendTests::receivedFile_andSentFile_doNotShareAnId()
{
  ManagerRig rig;
  rig.connect();

  // Both directions count their ids on the wire from 1.
  rig.manager.sendFile(QStringLiteral("C:/tmp/notes.txt"));
  rig.proxy.arrive(offerOf(1, Body.size()));
  rig.proxy.arrive(FileChunkMsg{1, 0, Body});
  rig.proxy.arrive(endOf(1, 1, Body));

  QCOMPARE(rig.lastState(), TransferStates::Received);
  QCOMPARE(rig.states.back().id, quint32(2));

  // The cancel reaches the sent transfer, and only that one.
  rig.manager.cancel(1);
  rig.manager.cancel(2);
  QCOMPARE(rig.proxy.codes(), std::string("FTOF FTAR FTAK FTDN FTCL"));
  QCOMPARE((rig.proxy.at<FileCancelMsg>(4).transferId), 1u);
  QCOMPARE(rig.stateTexts().back(), QStringLiteral("1 cancelled"));
}

void FileTransferSendTests::refusalReason_mapsTheNewAnswers()
{
  using client::refusalReason;
  // the wire values of the new answers of the protocol: 6 the relay found no
  // target, 7 the peer declined, 8 the peer is asking its user
  QCOMPARE(refusalReason(6), TransferReasons::NoTarget);
  QCOMPARE(refusalReason(7), TransferReasons::PeerRejected);
  QCOMPARE(refusalReason(8), TransferReasons::Asked);
  // 5 is the ask timeout: the peer never answered, not a refusal of the offer
  QCOMPARE(refusalReason(5), TransferReasons::Unanswered);
}

void FileTransferSendTests::transferStartAndEnd_areLoggedWithPeerAndReason()
{
  ManagerRig rig;
  rig.connect();

  LogCapture capture(QStringLiteral("file transfer with"));
  Log::getInstance()->insert(&capture);

  // a send that the peer refuses: the start and the failure with its reason
  rig.manager.sendFile(QStringLiteral("C:/tmp/notes.txt"));
  rig.proxy.arrive(FileAcceptMsg{1, AnswerDenied, 0});

  // a send that lands: the start and the end with the final name
  rig.manager.sendFile(QStringLiteral("C:/tmp/notes.txt"));
  rig.proxy.arrive(FileAcceptMsg{2, AnswerAccept, DefaultCredit});
  rig.proxy.arrive(FileAckMsg{2, 0});
  rig.proxy.arrive(FileResultMsg{2, TransferResultOk, "notes (1).txt"});

  Log::getInstance()->remove(&capture);
  QCOMPARE(capture.count(), 4);
  QVERIFY(capture.lines().at(0).contains(QStringLiteral("sending")));
  QVERIFY(capture.lines().at(0).contains(QStringLiteral("server")));
  QVERIFY(capture.lines().at(0).contains(QStringLiteral("notes.txt")));
  QVERIFY(capture.lines().at(1).contains(QStringLiteral("failed")));
  QVERIFY(capture.lines().at(1).contains(QStringLiteral("peer-rejected")));
  QVERIFY(capture.lines().at(2).contains(QStringLiteral("sending")));
  QVERIFY(capture.lines().at(3).contains(QStringLiteral("finished")));
  QVERIFY(capture.lines().at(3).contains(QStringLiteral("notes (1).txt")));
}

void FileTransferSendTests::send_statesCarryThePeerTheSourceAndTheRole()
{
  // A send without a connection: it fails at once, but it says the peer it
  // was meant for and the file it was.
  ManagerRig unbound;
  unbound.manager.sendFile(QStringLiteral("C:/tmp/notes.txt"));
  QCOMPARE(unbound.states.back().state, TransferStates::Failed);
  QCOMPARE(unbound.states.back().peer, QStringLiteral("server"));
  QCOMPARE(unbound.states.back().path, QStringLiteral("C:/tmp/notes.txt"));
  QCOMPARE(unbound.states.back().role, TransferStates::Sending);

  ManagerRig rig;
  rig.connect();

  // A file that cannot be read fails before the offer, with the same fields.
  rig.manager.sendFile(QStringLiteral("C:/tmp/missing.txt"));
  QCOMPARE(rig.states.back().state, TransferStates::Failed);
  QCOMPARE(rig.states.back().peer, QStringLiteral("server"));
  QCOMPARE(rig.states.back().path, QStringLiteral("C:/tmp/missing.txt"));
  QCOMPARE(rig.states.back().role, TransferStates::Sending);

  // A send that runs carries the peer, the source file and the direction in
  // every report; a refusal by the peer keeps them.
  rig.manager.sendFile(QStringLiteral("C:/tmp/notes.txt"));
  rig.proxy.arrive(FileAcceptMsg{1, AnswerAccept, DefaultCredit});
  rig.proxy.arrive(FileAckMsg{1, 0});
  QCOMPARE(rig.states.back().peer, QStringLiteral("server"));
  QCOMPARE(rig.states.back().path, QStringLiteral("C:/tmp/notes.txt"));
  QCOMPARE(rig.states.back().role, TransferStates::Sending);
  rig.proxy.arrive(FileResultMsg{1, TransferResultOk, "notes (1).txt"});
  QCOMPARE(rig.states.back().state, TransferStates::Finished);
  QCOMPARE(rig.states.back().peer, QStringLiteral("server"));
  QCOMPARE(rig.states.back().path, QStringLiteral("C:/tmp/notes.txt"));
  QCOMPARE(rig.states.back().role, TransferStates::Sending);

  rig.manager.sendFile(QStringLiteral("C:/tmp/notes.txt"));
  rig.proxy.arrive(FileAcceptMsg{2, AnswerDenied, 0});
  QCOMPARE(rig.states.back().state, TransferStates::Failed);
  QCOMPARE(rig.states.back().peer, QStringLiteral("server"));
  QCOMPARE(rig.states.back().path, QStringLiteral("C:/tmp/notes.txt"));
  QCOMPARE(rig.states.back().role, TransferStates::Sending);

  // A second send while one runs cannot start; it still says its file. The
  // transfer that runs first took one chunk of credit, so it is on the wire;
  // after a refusal alone nothing runs and a next send would only start.
  rig.manager.sendFile(QStringLiteral("C:/tmp/long.bin"));
  rig.proxy.arrive(FileAcceptMsg{3, AnswerAccept, 1});
  rig.manager.sendFile(QStringLiteral("C:/tmp/notes.txt"));
  QCOMPARE(rig.states.back().state, TransferStates::Failed);
  QCOMPARE(rig.states.back().error, TransferReasons::Busy);
  QCOMPARE(rig.states.back().peer, QStringLiteral("server"));
  QCOMPARE(rig.states.back().path, QStringLiteral("C:/tmp/notes.txt"));
  QCOMPARE(rig.states.back().role, TransferStates::Sending);
}

} // namespace deskflow::test

QTEST_GUILESS_MAIN(deskflow::test::FileTransferSendTests)

#include "FileTransferSendTests.moc"
