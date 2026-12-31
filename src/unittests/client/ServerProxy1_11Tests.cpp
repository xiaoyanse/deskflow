/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "ClientTestFakes.h"

#include "arch/Arch.h"
#include "base/Event.h"
#include "base/Log.h"
#include "client/Client.h"
#include "client/ServerProxy1_10.h"
#include "client/ServerProxy1_11.h" // [1.11-symbols]
#include "client/ServerProxy1_9.h"
#include "deskflow/Computer.h"
#include "deskflow/ProtocolTypes.h"
#include "deskflow/ProtocolUtil.h"

#include "../shared/FileMessageWire.h"
#include "deskflow/filetransfer/FileMessages.h"

#include <QByteArray>
#include <QTest>

#include <algorithm>
#include <initializer_list>
#include <cstdint>
#include <string>
#include <vector>

namespace {

using deskflow::test::FakeEventQueue;
using deskflow::test::FakePlatform;
using deskflow::test::FakeStream;
using deskflow::test::StubSocketFactory;
using deskflow::test::TestAppUtil;
using deskflow::test::WireStream;
using namespace deskflow::test;
using deskflow::filetransfer::FileCell;

TestAppUtil &testAppUtil()
{
  static TestAppUtil util;
  return util;
}

//! The fake platform with the mouse buttons it was told to press or lift.
class ButtonPlatform : public FakePlatform
{
public:
  using FakePlatform::FakePlatform;

  void fakeMouseButton(ButtonID id, bool) override
  {
    m_buttons.push_back(id);
  }

  std::vector<ButtonID> m_buttons;
};

//! Bytes of one no-op reply per parsed message.
QByteArray replies(int count)
{
  return QByteArray(kMsgCNoop, 4).repeated(count);
}

//! The release message for \p mask, as the server writes it.
std::string releaseMessage(uint16_t mask)
{
  return toolMessage(kMsgCReleaseInput, mask); // [1.11-symbols]
}

//! Whether the only mouse buttons the platform was told about are \p ids.
bool liftedOnly(const ButtonPlatform &platform, std::initializer_list<ButtonID> ids)
{
  return platform.m_buttons == std::vector<ButtonID>(ids);
}

} // namespace

class ServerProxy1_11Tests : public QObject
{
  Q_OBJECT

public:
  //! Runs the hello of a server that speaks 1.\p serverMinor and fills \p minor
  //! with the version of the hello back; false when the client hung up.
  //! Static, so it may reach the private stream and proxy setup of Client.
  static bool helloMinor(int serverMinor, int16_t &minor);
  // [1.11-begin]
  //! Whether the proxy the client built for a server speaking 1.\p serverMinor
  //! is of the 1.11 class; false when the client hung up.
  static bool is1_11Proxy(int serverMinor);
  // [1.11-end]

  //! A client over a fake stream that negotiated 1.\p minor, with the server
  //! handshake completed. Nested, so it may reach the private stream and
  //! proxy setup of Client.
  struct Harness
  {
    explicit Harness(int minor)
        : platform(new ButtonPlatform(&events)), // ~Computer deletes the platform
          computer(platform, &events),
          factory(new StubSocketFactory()), // ~Client deletes the factory it was given
          client(&events, "stub", NetworkAddress(), factory, &computer)
    {
      // normally set while connecting; ~Client deletes the stream it was given
      client.m_stream = stream;
      QVERIFY(client.setupComputer(static_cast<int16_t>(minor)));
      QVERIFY(client.m_server != nullptr);

      // the server answers the hello with its options, which completes the
      // handshake and switches the proxy to the message parser
      stream->push(std::string(kMsgDSetOptions, 4) + toolMessage("%4i", 0));
      QVERIFY(events.dispatchEvent(Event(EventTypes::StreamInputReady, client.m_stream->getEventTarget())));
      stream->takeWritten();
    }

    //! Feeds \p bytes as one arrival; false if the event was not handled.
    //! What the client wrote is left in written.
    bool feed(const std::string &bytes)
    {
      stream->push(bytes);
      const bool handled = events.dispatchEvent(Event(EventTypes::StreamInputReady, client.m_stream->getEventTarget()));
      written = stream->takeWritten();
      return handled;
    }

    //! Puts the client in Watch mode and drops what it wrote getting there.
    bool enterWatch()
    {
      const bool handled = feed(toolMessage(kMsgULocalMode, static_cast<uint32_t>(0)));
      stream->takeWritten();
      return handled && platform->localMode() == LocalMode::Watch;
    }

    QByteArray written;

    // the client owns it, alone or behind the replay filter
    FakeEventQueue events;
    FakeStream *stream = new FakeStream;
    ButtonPlatform *platform;
    deskflow::Computer computer;
    StubSocketFactory *factory;
    Client client;
  };

private Q_SLOTS:
  void initTestCase();
  // [1.11-begin]
  void releaseInput_liftsTheKeysAndOnlyTheMaskedButtons();
  void releaseInput_withAnEmptyMask_liftsTheKeysOnly();
  void releaseInput_withTheAllMask_liftsEveryButton();
  void releaseInput_keepsTheWatchModeAndTheNextMessageParses();
  void localInputActivity_isSentInWatchAndRelay();
  void localInputActivity_isNotSentInOff();
  void helloMinor11_selectsThe1_11Proxy();
  void helloMinor10_keepsThe1_10ProxyAndIsNotThe1_11Proxy();
  // [1.11-end]
  void as1_10_theReleaseIsDiscardedAndNothingIsLifted();
  void helloMinor11_isAnsweredWith11();
  void setupComputer11_buildsAProxy();
  void fileOffer_carriesTheTargetBothWays();
  void fileList_carriesTheCellsBothWays();
  void fileList_withoutCells_staysTheListOf110();

private:
  // One of each per test program: the queue needs the arch layer, and the
  // input module reads the keyboard language through the app util.  Declared
  // before the slots, so the log and arch outlive every harness.
  Arch m_arch;
  Log m_log;
};

void ServerProxy1_11Tests::initTestCase()
{
  m_arch.init();
  (void)testAppUtil();
}

//! Runs the hello of a server that speaks 1.\p serverMinor and fills \p minor
//! with the version of the hello back; false when the client hung up.
bool ServerProxy1_11Tests::helloMinor(int serverMinor, int16_t &minor)
{
  FakeEventQueue events;
  auto *stream = new FakeStream;
  // ~Computer deletes the platform
  auto *platform = new FakePlatform(&events);
  deskflow::Computer computer(platform, &events);
  // ~Client deletes the factory it was given
  auto *factory = new StubSocketFactory();
  Client client(&events, "stub", NetworkAddress(), factory, &computer);
  client.m_stream = stream;
  client.setupConnection();

  // the server greets with its version
  // "Barrier" is the default protocol name of the hello
  const std::string hello = toolMessage(
      (std::string("Barrier") + kMsgHelloArgs).c_str(), kProtocolMajorVersion, static_cast<int16_t>(serverMinor)
  );
  stream->push(hello);
  if (!events.dispatchEvent(Event(EventTypes::StreamInputReady, client.m_stream->getEventTarget()))) {
    return false;
  }
  if (client.m_server == nullptr) {
    return false;
  }

  WireStream back;
  const QByteArray written = stream->takeWritten();
  back.push(std::string(written.constData(), static_cast<size_t>(written.size())));
  std::string protocol;
  int16_t major = 0;
  std::string name;
  if (!ProtocolUtil::readf(&back, kMsgHelloBack, &protocol, &major, &minor, &name)) {
    return false;
  }
  return major == kProtocolMajorVersion && name == "stub";
}

// [1.11-begin]
//! Whether the proxy the client built for a server speaking 1.\p serverMinor
//! is of the 1.11 class; false when the client hung up.
bool ServerProxy1_11Tests::is1_11Proxy(int serverMinor)
{
  FakeEventQueue events;
  auto *stream = new FakeStream;
  // ~Computer deletes the platform
  auto *platform = new FakePlatform(&events);
  deskflow::Computer computer(platform, &events);
  // ~Client deletes the factory it was given
  auto *factory = new StubSocketFactory();
  Client client(&events, "stub", NetworkAddress(), factory, &computer);
  client.m_stream = stream;
  client.setupConnection();
  const std::string hello = toolMessage(
      (std::string("Barrier") + kMsgHelloArgs).c_str(), kProtocolMajorVersion, static_cast<int16_t>(serverMinor)
  );
  stream->push(hello);
  if (!events.dispatchEvent(Event(EventTypes::StreamInputReady, client.m_stream->getEventTarget()))) {
    return false;
  }
  return dynamic_cast<ServerProxy1_11 *>(client.m_server) != nullptr;
}
// [1.11-end]

// [1.11-begin]
void ServerProxy1_11Tests::releaseInput_liftsTheKeysAndOnlyTheMaskedButtons()
{
  Harness harness(11);
  QVERIFY(harness.enterWatch());
  const int keysUp = harness.platform->allKeysUpCount();

  // the mask names the left button only
  QVERIFY(harness.feed(releaseMessage(0x0002)));
  QCOMPARE(harness.platform->allKeysUpCount(), keysUp + 1);
  QVERIFY(liftedOnly(*harness.platform, {1}));
  QCOMPARE(harness.platform->localMode(), LocalMode::Watch);
  QCOMPARE(harness.written, replies(1));
}

void ServerProxy1_11Tests::releaseInput_withAnEmptyMask_liftsTheKeysOnly()
{
  Harness harness(11);
  QVERIFY(harness.enterWatch());
  const int keysUp = harness.platform->allKeysUpCount();

  QVERIFY(harness.feed(releaseMessage(0x0000)));
  QCOMPARE(harness.platform->allKeysUpCount(), keysUp + 1);
  QVERIFY(liftedOnly(*harness.platform, {}));
}

void ServerProxy1_11Tests::releaseInput_withTheAllMask_liftsEveryButton()
{
  Harness harness(11);
  QVERIFY(harness.enterWatch());

  QVERIFY(harness.feed(releaseMessage(kReleaseAllButtons)));
  QVERIFY(liftedOnly(
      *harness.platform, {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15}
  ));
}

void ServerProxy1_11Tests::releaseInput_keepsTheWatchModeAndTheNextMessageParses()
{
  Harness harness(11);
  QVERIFY(harness.enterWatch());

  // the release leaves the mode alone: the mode message behind it is what
  // changes the mode, and it must parse where it starts. The mask names the
  // middle button, bit 2
  const std::string bytes = releaseMessage(0x0004) + toolMessage(kMsgULocalMode, static_cast<uint32_t>(1));
  QVERIFY(harness.feed(bytes));
  QCOMPARE(harness.platform->localMode(), LocalMode::Relay);
  QVERIFY(liftedOnly(*harness.platform, {2}));
  QCOMPARE(harness.written, replies(2));
}

void ServerProxy1_11Tests::localInputActivity_isSentInWatchAndRelay()
{
  Harness harness(11);
  auto *proxy = dynamic_cast<ServerProxy1_11 *>(harness.client.m_server);
  QVERIFY(proxy != nullptr);

  QVERIFY(harness.enterWatch());
  proxy->sendLocalInputActivity();
  QCOMPARE(harness.stream->takeWritten(), QByteArray(kMsgULocalInputActivity, 4));

  QVERIFY(harness.feed(toolMessage(kMsgULocalMode, static_cast<uint32_t>(1))));
  QCOMPARE(harness.platform->localMode(), LocalMode::Relay);
  proxy->sendLocalInputActivity();
  QCOMPARE(harness.stream->takeWritten(), QByteArray(kMsgULocalInputActivity, 4));
}

void ServerProxy1_11Tests::localInputActivity_isNotSentInOff()
{
  Harness harness(11);
  auto *proxy = dynamic_cast<ServerProxy1_11 *>(harness.client.m_server);
  QVERIFY(proxy != nullptr);
  QCOMPARE(harness.platform->localMode(), LocalMode::Off);

  proxy->sendLocalInputActivity();
  QVERIFY(harness.stream->takeWritten().isEmpty());

  // back in Off the rule is the same as before the first mode message
  QVERIFY(harness.enterWatch());
  QVERIFY(harness.feed(toolMessage(kMsgULocalMode, static_cast<uint32_t>(2))));
  QCOMPARE(harness.platform->localMode(), LocalMode::Off);
  proxy->sendLocalInputActivity();
  QVERIFY(harness.stream->takeWritten().isEmpty());
}

void ServerProxy1_11Tests::helloMinor11_selectsThe1_11Proxy()
{
  int16_t minor = 0;
  QVERIFY(helloMinor(11, minor));
  QCOMPARE(minor, static_cast<int16_t>(11));
  QVERIFY(is1_11Proxy(11));
}

void ServerProxy1_11Tests::helloMinor10_keepsThe1_10ProxyAndIsNotThe1_11Proxy()
{
  int16_t minor = 0;
  QVERIFY(helloMinor(10, minor));
  QCOMPARE(minor, static_cast<int16_t>(10));
  QVERIFY(!is1_11Proxy(10));
}
// [1.11-end]

void ServerProxy1_11Tests::as1_10_theReleaseIsDiscardedAndNothingIsLifted()
{
  // a server that speaks 1.10 never sends the release; were one to arrive,
  // the 1.10 proxy would drop it as an unknown message and lift nothing
  Harness harness(10);
  QVERIFY(dynamic_cast<ServerProxy1_10 *>(harness.client.m_server) != nullptr);
  QVERIFY(harness.enterWatch());
  const int keysUp = harness.platform->allKeysUpCount();

  QVERIFY(harness.feed(toolMessage("CREL%2i", static_cast<uint16_t>(0x0002))));
  QCOMPARE(harness.platform->allKeysUpCount(), keysUp);
  QVERIFY(liftedOnly(*harness.platform, {}));
  QCOMPARE(harness.platform->localMode(), LocalMode::Watch);
}

void ServerProxy1_11Tests::helloMinor11_isAnsweredWith11()
{
  int16_t minor = 0;
  QVERIFY2(helloMinor(11, minor), "the client hung up on a server that speaks 1.11");
  QCOMPARE(minor, static_cast<int16_t>(11));
}

void ServerProxy1_11Tests::setupComputer11_buildsAProxy()
{
  Harness harness(11);
  QVERIFY(harness.client.m_server != nullptr);
}

void ServerProxy1_11Tests::fileOffer_carriesTheTargetBothWays()
{
  Harness harness(11);
  auto *proxy = dynamic_cast<ServerProxy1_11 *>(harness.client.m_server);
  QVERIFY(proxy != nullptr);
  RecordingMessages<ServerProxyFileMessages> received;
  proxy->setFileMessages(&received);
  proxy->setFileTransferEnabled(true);

  // what it sends is the five field format, target or no target
  proxy->sendFileOffer(FileOfferMsg{7, 2, 0x01020304u, "notes.txt", "gamma"});
  using TargetedOffer = deskflow::filetransfer::FileTargetedOfferMsg;
  QByteArray sent = QByteArray::fromStdString(message(TargetedOffer{7, 2, 0x01020304u, "notes.txt", "gamma"}));
  QCOMPARE(harness.stream->takeWritten(), sent);
  proxy->sendFileOffer(FileOfferMsg{7, 2, 0x01020304u, "notes.txt"});
  sent = QByteArray::fromStdString(message(TargetedOffer{7, 2, 0x01020304u, "notes.txt", ""}));
  QCOMPARE(harness.stream->takeWritten(), sent);

  // and what it reads carries the target
  QVERIFY(harness.feed(followedBy(
      message(TargetedOffer{9, 0, 5, "a.txt", "beta"}), toolMessage(kMsgCNoop)
  )));
  QCOMPARE(received.received().size(), static_cast<size_t>(1));
  QCOMPARE(received.kindOf(0), Kind::Offer);
  const FileOfferMsg &read = received.as<FileOfferMsg>(0);
  QCOMPARE(read.transferId, 9u);
  QCOMPARE(read.fileName, std::string("a.txt"));
  QCOMPARE(read.targetName, std::string("beta"));

  proxy->setFileMessages(nullptr);
}

void ServerProxy1_11Tests::fileList_carriesTheCellsBothWays()
{
  Harness harness(11);
  auto *proxy = dynamic_cast<ServerProxy1_11 *>(harness.client.m_server);
  QVERIFY(proxy != nullptr);
  RecordingMessages<ServerProxyFileMessages> received;
  proxy->setFileMessages(&received);
  proxy->setFileTransferEnabled(true);

  // a cell for each name that is placed, and one for this computer itself,
  // whose index is the count
  const FileListMsg list{3, 0x05, {"s", "alpha", "beta"}, {{0, 0, true}, FileCell(), {-1, 1, true}}, {-2, 1, true}};
  const std::vector<WireCell> cells{{0, 8, 8}, {2, 7, 9}, {3, 6, 9}};
  const std::string bytes = listWithCellsBytes(0x05, cells, {"s", "alpha", "beta"});
  proxy->sendFileList(list);
  QCOMPARE(harness.stream->takeWritten(), QByteArray::fromStdString(bytes));

  // what it reads is that list again, and the message behind it parses
  QVERIFY(harness.feed(followedBy(bytes, toolMessage(kMsgCNoop))));
  QCOMPARE(received.received().size(), static_cast<size_t>(1));
  QCOMPARE(received.kindOf(0), Kind::List);
  const FileListMsg &read = received.as<FileListMsg>(0);
  QCOMPARE(read.count, static_cast<uint16_t>(3));
  QCOMPARE(read.edgeMask, static_cast<uint8_t>(0x05));
  QCOMPARE(read.cells, list.cells);
  QCOMPARE(read.selfCell, list.selfCell);
  QCOMPARE(harness.written, replies(2));
}

void ServerProxy1_11Tests::fileList_withoutCells_staysTheListOf110()
{
  Harness harness(11);
  auto *proxy = dynamic_cast<ServerProxy1_11 *>(harness.client.m_server);
  QVERIFY(proxy != nullptr);

  // nothing to place: the bytes are the ones of 1.10
  proxy->sendFileList(FileListMsg{2, 0x05, {"alpha", "beta"}, {FileCell(), FileCell()}});
  QCOMPARE(harness.stream->takeWritten(), QByteArray::fromStdString(plainListBytes()));
}

QTEST_MAIN(ServerProxy1_11Tests)
#include "ServerProxy1_11Tests.moc"
