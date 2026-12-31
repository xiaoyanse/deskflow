/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "FakeAppUtil.h"
#include "FakeStreams.h"
#include "RealServerFixture.h"

#include "arch/Arch.h"
#include "base/Log.h"
#include "deskflow/ProtocolTypes.h"
#include "deskflow/ProtocolUtil.h"
#include "server/ClientProxy1_0.h"
#include "server/ClientProxy1_10.h"
#include "server/ClientProxy1_11.h" // [1.11-symbols]
#include "server/ClientProxy1_9.h"
#include "server/ClientProxyUnknown.h"

#include "../shared/FileMessageWire.h"
#include "deskflow/filetransfer/FileMessages.h"

#include <QTest>

#include <cstdint>
#include <string>
#include <vector>

namespace {

using deskflow::test::FakeAppUtil;
using deskflow::test::FakeEventQueue;
using deskflow::test::FakeStream;
using deskflow::test::RealServerFixture;
using namespace deskflow::test;
using deskflow::filetransfer::FileCell;
using deskflow::filetransfer::kMsgFFileQuery;

// The 1.4 and later constructors assert a non-null server but only store it.
Server *const kServer = reinterpret_cast<Server *>(1);

std::vector<uint8_t> asBytes(const std::string &text)
{
  return std::vector<uint8_t>(text.begin(), text.end());
}

//! The release message for \p mask as it is on the wire: the code and the two
//! bytes of the mask in network order.
std::vector<uint8_t> releaseBytes(uint16_t mask)
{
  std::vector<uint8_t> bytes = asBytes("CREL");
  bytes.push_back(static_cast<uint8_t>(mask >> 8));
  bytes.push_back(static_cast<uint8_t>(mask & 0xff));
  return bytes;
}

//! Runs the hello of a peer that speaks 1.\p minor through \p unknown and
//! returns the proxy it built; null when the peer was refused.
ClientProxy *helloPeer(ClientProxyUnknown &unknown, FakeStream &stream, FakeEventQueue &events, int minor)
{
  // "Barrier" is the default protocol name of the hello
  const std::string name = "peer";
  const std::string hello = toolMessage(
      (std::string("Barrier") + kMsgHelloBackArgs).c_str(), kProtocolMajorVersion, static_cast<int16_t>(minor), &name
  );
  feedMessage(stream, asBytes(hello), events);
  // the event that reports the outcome is delivered while its proxy lives
  events.pump();
  // the hello was refused: the unknown proxy keeps the stream
  if (unknown.getStream() != nullptr) {
    return nullptr;
  }
  // the proxy has asked for the shape; its answer makes it ready
  feedMessage(stream, asBytes(infoMessage()), events);
  events.pump();
  return unknown.orphanClientProxy();
}

} // namespace

class ClientProxy1_11Tests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  void initTestCase();
  // [1.11-begin]
  void helloMinor11_buildsThe1_11Proxy();
  void helloMinor10_keepsThe1_10ProxyAndIsNotThe1_11Proxy();
  void releaseInput_writesTheCodeAndTheMask();
  void localInputActivity_isConsumedToItsEnd();
  void fileOffer_carriesTheTargetBothWays();
  void fileList_carriesTheCellsBothWays();
  void fileList_withoutCells_staysTheListOf110();
  // [1.11-end]
  void helloMinor11_isAcceptedAndRecordsThePeerVersion();
  void helloMinor10_isAcceptedAsBefore();

private:
  // One of each per test program: the queue needs the arch layer, and the
  // proxies read the keyboard layouts through the app util.  Declared before
  // the slots, so the log, arch and app util outlive every fixture.
  Arch m_arch;
  Log m_log;
  deskflow::test::FakeAppUtil m_appUtil;
};

void ClientProxy1_11Tests::initTestCase()
{
  m_arch.init();
}

// [1.11-begin]
void ClientProxy1_11Tests::helloMinor11_buildsThe1_11Proxy()
{
  RealServerFixture fixture;
  FakeEventQueue &events = fixture.events();
  auto *stream = new FakeStream(&events);
  ClientProxyUnknown unknown(stream, 10.0, &fixture.server(), &events);

  ClientProxy *ready = helloPeer(unknown, *stream, events, 11);
  QVERIFY(ready != nullptr);
  QVERIFY(dynamic_cast<ClientProxy1_11 *>(ready) != nullptr);
  QCOMPARE(dynamic_cast<ClientProxy1_0 *>(ready)->peerMinorVersion(), static_cast<int16_t>(11));
  delete ready;
}

void ClientProxy1_11Tests::helloMinor10_keepsThe1_10ProxyAndIsNotThe1_11Proxy()
{
  RealServerFixture fixture;
  FakeEventQueue &events = fixture.events();
  auto *stream = new FakeStream(&events);
  ClientProxyUnknown unknown(stream, 10.0, &fixture.server(), &events);

  ClientProxy *ready = helloPeer(unknown, *stream, events, 10);
  QVERIFY(ready != nullptr);
  QVERIFY(dynamic_cast<ClientProxy1_10 *>(ready) != nullptr);
  QVERIFY(dynamic_cast<ClientProxy1_11 *>(ready) == nullptr);
  delete ready;
}

void ClientProxy1_11Tests::releaseInput_writesTheCodeAndTheMask()
{
  FakeEventQueue events;
  // the proxy takes ownership of the stream
  auto *stream = new FakeStream(&events);
  ClientProxy1_11 proxy("client", stream, kServer, &events);
  static_cast<FakeStream *>(proxy.getStream())->takeWritten();

  // the mask is two bytes in network order: one button, none, and all of them
  proxy.sendReleaseInput(0x0002);
  QCOMPARE(static_cast<FakeStream *>(proxy.getStream())->takeWritten(), releaseBytes(0x0002));
  proxy.sendReleaseInput(0x0000);
  QCOMPARE(static_cast<FakeStream *>(proxy.getStream())->takeWritten(), releaseBytes(0x0000));
  proxy.sendReleaseInput(kReleaseAllButtons);
  QCOMPARE(static_cast<FakeStream *>(proxy.getStream())->takeWritten(), releaseBytes(0xffff));
}

void ClientProxy1_11Tests::localInputActivity_isConsumedToItsEnd()
{
  // the message has no body: the message behind it must parse where it starts
  RealServerFixture fixture;
  FakeEventQueue &events = fixture.events();
  auto *stream = new FakeStream(&events);
  ClientProxy1_11 proxy("client", stream, &fixture.server(), &events);
  static_cast<FakeStream *>(proxy.getStream())->takeWritten();
  // the shape message completes the handshake; later messages go to
  // parseMessage, where a shape message raises an event
  feedMessage(*stream, asBytes(infoMessage()), events);
  events.runRound();
  int shapes = 0;
  events.addHandler(EventTypes::ComputerShapeChanged, proxy.getEventTarget(), [&shapes](const auto &) { ++shapes; });

  const std::string bytes = std::string(kMsgULocalInputActivity, 4) + infoMessage();
  QVERIFY(feedMessage(*stream, asBytes(bytes), events) >= 1);
  QCOMPARE(shapes, 1);
  QCOMPARE(events.runRound(), 0);
}
// [1.11-end]

void ClientProxy1_11Tests::helloMinor11_isAcceptedAndRecordsThePeerVersion()
{
  RealServerFixture fixture;
  FakeEventQueue &events = fixture.events();
  auto *stream = new FakeStream(&events);
  ClientProxyUnknown unknown(stream, 10.0, &fixture.server(), &events);

  ClientProxy *ready = helloPeer(unknown, *stream, events, 11);
  QVERIFY2(ready != nullptr, "a peer that speaks 1.11 was refused");
  QCOMPARE(dynamic_cast<ClientProxy1_0 *>(ready)->peerMinorVersion(), static_cast<int16_t>(11));
  delete ready;
}

void ClientProxy1_11Tests::helloMinor10_isAcceptedAsBefore()
{
  RealServerFixture fixture;
  FakeEventQueue &events = fixture.events();
  auto *stream = new FakeStream(&events);
  ClientProxyUnknown unknown(stream, 10.0, &fixture.server(), &events);

  ClientProxy *ready = helloPeer(unknown, *stream, events, 10);
  QVERIFY(ready != nullptr);
  QVERIFY(dynamic_cast<ClientProxy1_10 *>(ready) != nullptr);
  QCOMPARE(dynamic_cast<ClientProxy1_0 *>(ready)->peerMinorVersion(), static_cast<int16_t>(10));
  delete ready;
}

void ClientProxy1_11Tests::fileOffer_carriesTheTargetBothWays()
{
  RealServerFixture fixture;
  FakeEventQueue &events = fixture.events();
  auto *stream = new FakeStream(&events);
  ClientProxy1_11 proxy("client", stream, &fixture.server(), &events);
  stream->takeWritten();
  // the shape message completes the handshake; a shape message behind a file
  // message tells that the stream is where the next message starts
  feedMessage(*stream, asBytes(infoMessage()), events);
  events.runRound();
  stream->takeWritten();
  int shapes = 0;
  events.addHandler(EventTypes::ComputerShapeChanged, proxy.getEventTarget(), [&shapes](const auto &) { ++shapes; });
  RecordingMessages<ClientProxyFileMessages> received;
  proxy.setFileMessages(&received);
  proxy.setFileTransferEnabled(true);

  // what it sends is the five field format
  using TargetedOffer = deskflow::filetransfer::FileTargetedOfferMsg;
  proxy.sendFileOffer(FileOfferMsg{7, 2, 0x01020304u, "notes.txt", "gamma"});
  WireStream expected;
  deskflow::filetransfer::encode(expected, TargetedOffer{7, 2, 0x01020304u, "notes.txt", "gamma"});
  QCOMPARE(static_cast<FakeStream *>(proxy.getStream())->takeWritten(), asBytes(expected.takeWritten()));

  // and what it reads carries the target, with the stream left where the
  // next message starts
  WireStream incoming;
  deskflow::filetransfer::encode(incoming, TargetedOffer{9, 0, 5, "a.txt", "beta"});
  QVERIFY(feedMessage(*stream, asBytes(incoming.takeWritten() + infoMessage()), events) >= 1);
  QCOMPARE(received.received().size(), static_cast<size_t>(1));
  QCOMPARE(received.kindOf(0), Kind::Offer);
  const FileOfferMsg &read = received.as<FileOfferMsg>(0);
  QCOMPARE(read.transferId, 9u);
  QCOMPARE(read.fileName, std::string("a.txt"));
  QCOMPARE(read.targetName, std::string("beta"));
  QCOMPARE(shapes, 1);
}

void ClientProxy1_11Tests::fileList_carriesTheCellsBothWays()
{
  RealServerFixture fixture;
  FakeEventQueue &events = fixture.events();
  auto *stream = new FakeStream(&events);
  ClientProxy1_11 proxy("client", stream, &fixture.server(), &events);
  stream->takeWritten();
  feedMessage(*stream, asBytes(infoMessage()), events);
  events.runRound();
  stream->takeWritten();
  RecordingMessages<ClientProxyFileMessages> received;
  proxy.setFileMessages(&received);
  proxy.setFileTransferEnabled(true);

  // a cell for each name that is placed, and one for the peer itself, whose
  // index is the count
  const FileListMsg list{3, 0x05, {"s", "alpha", "beta"}, {{0, 0, true}, FileCell(), {-1, 1, true}}, {-2, 1, true}};
  const std::vector<WireCell> cells{{0, 8, 8}, {2, 7, 9}, {3, 6, 9}};
  const std::string bytes = listWithCellsBytes(0x05, cells, {"s", "alpha", "beta"});
  proxy.sendFileList(list);
  QCOMPARE(stream->takeWritten(), asBytes(bytes));

  // what it reads is that list again; a query behind it tells that the
  // stream is where the next message starts
  feedMessage(*stream, asBytes(bytes + std::string(kMsgFFileQuery, 4)), events);
  events.runRound();
  QCOMPARE(received.received().size(), static_cast<size_t>(2));
  QCOMPARE(received.kindOf(1), Kind::Query);
  const FileListMsg &read = received.as<FileListMsg>(0);
  QCOMPARE(read.count, static_cast<uint16_t>(3));
  QCOMPARE(read.edgeMask, static_cast<uint8_t>(0x05));
  QCOMPARE(read.cells, list.cells);
  QCOMPARE(read.selfCell, list.selfCell);
}

void ClientProxy1_11Tests::fileList_withoutCells_staysTheListOf110()
{
  RealServerFixture fixture;
  FakeEventQueue &events = fixture.events();
  auto *stream = new FakeStream(&events);
  ClientProxy1_11 proxy("client", stream, &fixture.server(), &events);
  stream->takeWritten();

  // nothing to place: the bytes are the ones a peer of 1.10 reads
  proxy.sendFileList(FileListMsg{2, 0x05, {"alpha", "beta"}, {FileCell(), FileCell()}});
  QCOMPARE(stream->takeWritten(), asBytes(plainListBytes()));
}

QTEST_MAIN(ClientProxy1_11Tests)
#include "ClientProxy1_11Tests.moc"
