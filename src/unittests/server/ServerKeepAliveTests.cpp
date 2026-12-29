/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "FakeAppUtil.h"
#include "RealServerFixture.h"

#include "arch/Arch.h"
#include "base/Log.h"
#include "common/Settings.h"
#include "deskflow/OptionTypes.h"
#include "deskflow/ProtocolTypes.h"
#include "deskflow/ProtocolUtil.h"
#include "server/ClientProxy1_8.h"
#include "server/Server.h"

#include <QTest>

#include <cstdint>
#include <string>
#include <vector>

namespace {

using deskflow::test::FakeEventQueue;
using deskflow::test::FakeStream;
using deskflow::test::Peer;
using deskflow::test::postInputReady;
using deskflow::test::RealServerFixture;
using Message = RealServerFixture::ReceivedMessage;

//! Heartbeat the server pins a 1.9 client to, in milliseconds
constexpr uint32_t kPinnedHeartbeatMs = 2000;
//! A heartbeat of the settings, as the layout carries it
constexpr uint32_t kConfiguredHeartbeatMs = 5000;

const std::string kOptions = "DSOP";

//! True when \p options carries the heartbeat \p rate.
bool hasHeartbeat(const OptionsList &options, uint32_t rate)
{
  for (size_t i = 0; i + 1 < options.size(); i += 2) {
    if (options[i] == kOptionHeartbeat && options[i + 1] == rate) {
      return true;
    }
  }
  return false;
}

//! Takes what \p peer got. False when it got no options message; else the
//! options of its last one are in \p options.
bool takeLastOptions(RealServerFixture &fixture, Peer peer, OptionsList &options)
{
  options.clear();
  bool found = false;
  Message message;
  while (fixture.takeMessage(peer, message)) {
    if (message.code == kOptions) {
      found = true;
      options.clear();
      for (const int32_t value : message.values) {
        options.push_back(static_cast<uint32_t>(value));
      }
    }
  }
  return found;
}

/*!
A 1.8 client that takes the place of a peer the fixture dropped. The server
deletes the proxy when this goes away, so build it after the fixture.
*/
class LegacyPeer
{
public:
  LegacyPeer(RealServerFixture &fixture, const std::string &name)
      : m_events(fixture.events()),
        m_clientSide(&m_events),
        m_proxySide(new FakeStream(&m_events)) // owned by the proxy
  {
    m_clientSide.connectPeer(m_proxySide);
    m_proxySide->connectPeer(&m_clientSide);
    // the server owns and deletes the proxy
    auto *proxy = new ClientProxy1_8(name, m_proxySide, &fixture.server(), &m_events);

    // the shape answers the question the proxy asked on construction
    ProtocolUtil::writef(&m_clientSide, kMsgDInfo, 0, 0, 1024, 768, 0, 512, 384);
    postInputReady(*m_proxySide, m_events);
    m_events.pump();
    while (m_clientSide.isReady()) {
      m_clientSide.read(nullptr, m_clientSide.getSize());
    }
    fixture.server().adoptClient(proxy);
    fixture.settle();
  }

  ~LegacyPeer()
  {
    // the client disconnects: the server drops and deletes the proxy
    m_clientSide.close();
    m_events.pump();
  }

  LegacyPeer(const LegacyPeer &) = delete;
  LegacyPeer(LegacyPeer &&) = delete;
  LegacyPeer &operator=(const LegacyPeer &) = delete;
  LegacyPeer &operator=(LegacyPeer &&) = delete;

  //! The options of every options message the client has not read, in
  //! order. The answers to its handshake before them are dropped.
  std::vector<OptionsList> takeOptions()
  {
    std::vector<OptionsList> all;
    while (m_clientSide.getSize() >= 4) {
      char code[4];
      m_clientSide.read(code, 4);
      const std::string name(code, 4);
      if (name == kMsgCNoop || name == kMsgCInfoAck || name == kMsgCResetOptions) {
        continue;
      }
      if (name != kOptions) {
        break;
      }
      OptionsList options;
      if (!ProtocolUtil::readf(&m_clientSide, kMsgDSetOptions + 4, &options)) {
        break;
      }
      all.push_back(options);
    }
    return all;
  }

private:
  FakeEventQueue &m_events;
  FakeStream m_clientSide;
  FakeStream *m_proxySide;
};

} // namespace

class ServerKeepAliveTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  // Tests are run in order top to bottom
  void initTestCase();
  void c6_featureOn_every19ClientGetsThePinnedHeartbeat();
  void c6_featureOn_18ClientGetsTodaysOptions();
  void c6_featureOff_noClientGetsThePinnedHeartbeat();
  void cleanupTestCase();

private:
  // One of each per test program: the queue needs the arch layer, and the
  // proxies read the keyboard layouts through the app util.
  Arch m_arch;
  Log m_log;
  deskflow::test::FakeAppUtil m_appUtil;
};

void ServerKeepAliveTests::initTestCase()
{
  m_arch.init();
}

void ServerKeepAliveTests::cleanupTestCase()
{
  Settings::setValue(Settings::Core::BidirectionalControl);
}

void ServerKeepAliveTests::c6_featureOn_every19ClientGetsThePinnedHeartbeat()
{
  Settings::setValue(Settings::Core::BidirectionalControl, true);
  RealServerFixture fixture;

  // the options go out with every layout, though the settings name no
  // heartbeat
  fixture.restoreLayout();
  OptionsList sent19;
  for (const Peer peer : {Peer::A, Peer::B}) {
    QVERIFY(takeLastOptions(fixture, peer, sent19));
    QVERIFY(hasHeartbeat(sent19, kPinnedHeartbeatMs));
  }
}

void ServerKeepAliveTests::c6_featureOn_18ClientGetsTodaysOptions()
{
  Settings::setValue(Settings::Core::BidirectionalControl, true);

  // the settings put a heartbeat in the layout
  RealServerFixture::Options options;
  options.global.emplace(kOptionHeartbeat, kConfiguredHeartbeatMs);
  RealServerFixture fixture(options);

  // A comes back on protocol 1.8
  fixture.disconnectPeer(Peer::A);
  LegacyPeer legacy(fixture, "A");

  // at adoption, and again with a layout, the 1.8 client gets today's
  // options: the configured rate, never the pinned one
  std::vector<OptionsList> sent = legacy.takeOptions();
  QVERIFY(!sent.empty());
  for (const auto &clientOptions : sent) {
    QVERIFY(!hasHeartbeat(clientOptions, kPinnedHeartbeatMs));
  }
  QVERIFY(hasHeartbeat(sent.back(), kConfiguredHeartbeatMs));

  fixture.restoreLayout();
  sent = legacy.takeOptions();
  QVERIFY(!sent.empty());
  for (const auto &clientOptions : sent) {
    QVERIFY(!hasHeartbeat(clientOptions, kPinnedHeartbeatMs));
  }
  QVERIFY(hasHeartbeat(sent.back(), kConfiguredHeartbeatMs));

  // the 1.9 client of the same server gets the pinned rate
  OptionsList sent19;
  QVERIFY(takeLastOptions(fixture, Peer::B, sent19));
  QVERIFY(hasHeartbeat(sent19, kPinnedHeartbeatMs));
}

void ServerKeepAliveTests::c6_featureOff_noClientGetsThePinnedHeartbeat()
{
  Settings::setValue(Settings::Core::BidirectionalControl, false);

  // the settings put a heartbeat in the layout: it goes out unchanged
  RealServerFixture::Options options;
  options.global.emplace(kOptionHeartbeat, kConfiguredHeartbeatMs);
  RealServerFixture fixture(options);

  fixture.restoreLayout();
  OptionsList sent19;
  for (const Peer peer : {Peer::A, Peer::B}) {
    QVERIFY(takeLastOptions(fixture, peer, sent19));
    QVERIFY(hasHeartbeat(sent19, kConfiguredHeartbeatMs));
    QVERIFY(!hasHeartbeat(sent19, kPinnedHeartbeatMs));
  }

  fixture.disconnectPeer(Peer::A);
  LegacyPeer legacy(fixture, "A");
  const std::vector<OptionsList> sent = legacy.takeOptions();
  QVERIFY(!sent.empty());
  for (const auto &clientOptions : sent) {
    QVERIFY(!hasHeartbeat(clientOptions, kPinnedHeartbeatMs));
  }
  QVERIFY(hasHeartbeat(sent.back(), kConfiguredHeartbeatMs));

  Settings::setValue(Settings::Core::BidirectionalControl, true);
}

QTEST_MAIN(ServerKeepAliveTests)
#include "ServerKeepAliveTests.moc"
