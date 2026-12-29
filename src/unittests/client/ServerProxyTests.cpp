/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "ServerProxyTests.h"

#include "base/Event.h"
#include "base/IEventQueue.h"
#include "client/Client.h"
#include "client/ServerProxy.h"
#include "client/ServerProxy1_10.h"
#include "client/ServerProxy1_8.h"
#include "client/ServerProxy1_9.h"
#include "deskflow/AppUtil.h"
#include "deskflow/Computer.h"
#include "deskflow/IPlatformComputer.h"
#include "deskflow/ProtocolTypes.h"
#include "io/IStream.h"
#include "net/ISocketFactory.h"

#include <QByteArray>
#include <QTest>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace {

class TestAppUtil : public AppUtil
{
public:
  int run() override
  {
    return 0;
  }

  std::vector<std::string> getKeyboardLayoutList() override
  {
    return {"en"};
  }

  std::string getCurrentLanguageCode() override
  {
    return "en";
  }
};

class FakeStream : public deskflow::IStream
{
public:
  void push(const std::string &bytes)
  {
    m_chunks.push_back(bytes);
  }

  void close() override
  {
    m_chunks.clear();
    m_inputShutdown = true;
  }

  uint32_t read(void *buffer, uint32_t size) override
  {
    if (m_inputShutdown || m_chunks.empty() || size == 0) {
      return 0;
    }

    auto &front = m_chunks.front();
    const size_t bytesToRead = std::min(static_cast<size_t>(size), front.size());
    if (buffer != nullptr) {
      std::memcpy(buffer, front.data(), bytesToRead);
    }

    front.erase(0, bytesToRead);
    if (front.empty()) {
      m_chunks.pop_front();
    }
    return static_cast<uint32_t>(bytesToRead);
  }

  void write(const void *buffer, uint32_t size) override
  {
    m_written.append(static_cast<const char *>(buffer), static_cast<qsizetype>(size));
  }

  QByteArray takeWritten()
  {
    QByteArray written = m_written;
    m_written.clear();
    return written;
  }

  void flush() override
  {
  }

  void shutdownInput() override
  {
    close();
  }

  void shutdownOutput() override
  {
  }

  void *getEventTarget() const override
  {
    return const_cast<FakeStream *>(this);
  }

  bool isReady() const override
  {
    return !m_inputShutdown && !m_chunks.empty();
  }

  uint32_t getSize() const override
  {
    size_t total = 0;
    for (const auto &chunk : m_chunks) {
      total += chunk.size();
    }
    return static_cast<uint32_t>(std::min<size_t>(total, UINT32_MAX));
  }

private:
  std::deque<std::string> m_chunks;
  QByteArray m_written;
  bool m_inputShutdown = false;
};

class RecordingEventQueue : public IEventQueue
{
public:
  ~RecordingEventQueue() override
  {
    for (const auto &event : m_addedEvents) {
      Event::deleteData(event);
    }
  }

  int loop() override
  {
    return 0;
  }

  void adoptBuffer(IEventQueueBuffer *) override
  {
  }

  bool getEvent(Event &, double = -1.0) override
  {
    return false;
  }

  bool dispatchEvent(const Event &event) override
  {
    const auto handler = m_handlers.find(HandlerKey{event.getType(), event.getTarget()});
    if (handler == m_handlers.end()) {
      return false;
    }

    const auto callback = handler->second;
    callback(event);
    return true;
  }

  void addEvent(Event &&event) override
  {
    m_addedEvents.emplace_back(std::move(event));
  }

  EventQueueTimer *newTimer(double, void *) override
  {
    return timer();
  }

  EventQueueTimer *newOneShotTimer(double, void *) override
  {
    return timer();
  }

  void deleteTimer(EventQueueTimer *) override
  {
  }

  void addHandler(EventTypes type, void *target, const EventHandler &handler) override
  {
    m_handlers[HandlerKey{type, target}] = handler;
  }

  void removeHandler(EventTypes type, void *target) override
  {
    m_handlers.erase(HandlerKey{type, target});
  }

  void removeHandlers(void *target) override
  {
    for (auto it = m_handlers.begin(); it != m_handlers.end();) {
      if (it->first.target == target) {
        it = m_handlers.erase(it);
      } else {
        ++it;
      }
    }
  }

  void waitForReady() const override
  {
  }

  void *getSystemTarget() override
  {
    return this;
  }

  EventQueueTimer *timer()
  {
    return reinterpret_cast<EventQueueTimer *>(&m_timerStorage);
  }

  const std::vector<Event> &addedEvents() const
  {
    return m_addedEvents;
  }

private:
  struct HandlerKey
  {
    EventTypes type;
    void *target;

    bool operator<(const HandlerKey &other) const
    {
      if (type != other.type) {
        return static_cast<uint32_t>(type) < static_cast<uint32_t>(other.type);
      }
      return std::less<void *>{}(target, other.target);
    }
  };

  int m_timerStorage = 0;
  std::map<HandlerKey, EventHandler> m_handlers;
  std::vector<Event> m_addedEvents;
};

class TestServerProxy : public ServerProxy
{
public:
  using ServerProxy::ServerProxy;

  bool parseHandshakeMessageReturnsDisconnect(const uint8_t *code)
  {
    return parseHandshakeMessage(code) == ConnectionResult::Disconnect;
  }
};

Client *undereferenceableClient()
{
  // These paths must queue cleanup without calling through to Client.
  return reinterpret_cast<Client *>(0x1);
}

TestAppUtil &testAppUtil()
{
  static TestAppUtil util;
  return util;
}

const Client::DisconnectRequest *disconnectRequest(const RecordingEventQueue &events)
{
  if (events.addedEvents().size() != 1) {
    return nullptr;
  }
  return static_cast<const Client::DisconnectRequest *>(events.addedEvents().front().getDataObject());
}

//! Minimal platform computer: records the local mode and key releases.
class StubComputer : public IPlatformComputer
{
public:
  explicit StubComputer(const IEventQueue *events) : IPlatformComputer(events)
  {
  }

  LocalMode localMode() const
  {
    return m_mode;
  }

  int allKeysUpCount() const
  {
    return m_allKeysUp;
  }

  void *getEventTarget() const override
  {
    return const_cast<StubComputer *>(this);
  }

  bool getClipboard(ClipboardID, IClipboard *) const override
  {
    return false;
  }

  void getShape(int32_t &x, int32_t &y, int32_t &width, int32_t &height) const override
  {
    x = 0;
    y = 0;
    width = 1920;
    height = 1080;
  }

  void getCursorPos(int32_t &x, int32_t &y) const override
  {
    x = 0;
    y = 0;
  }

  void reconfigure(uint32_t) override
  {
  }

  uint32_t activeSides() override
  {
    return 0;
  }

  void warpCursor(int32_t, int32_t) override
  {
  }

  uint32_t registerHotKey(KeyID, KeyModifierMask) override
  {
    return 0;
  }

  void unregisterHotKey(uint32_t) override
  {
  }

  void fakeInputBegin() override
  {
  }

  void fakeInputEnd() override
  {
  }

  int32_t getJumpZoneSize() const override
  {
    return 0;
  }

  bool isAnyMouseButtonDown(uint32_t &buttonID) const override
  {
    buttonID = 0;
    return false;
  }

  void getCursorCenter(int32_t &x, int32_t &y) const override
  {
    x = 960;
    y = 540;
  }

  void fakeMouseButton(ButtonID, bool) override
  {
  }

  void fakeMouseMove(int32_t, int32_t) override
  {
  }

  void fakeMouseRelativeMove(int32_t, int32_t) const override
  {
  }

  void fakeMouseWheel(ScrollDelta) const override
  {
  }

  void updateKeyMap() override
  {
  }

  void updateKeyState() override
  {
  }

  void setHalfDuplexMask(KeyModifierMask) override
  {
  }

  void fakeKeyDown(KeyID, KeyModifierMask, KeyButton, const std::string &) override
  {
  }

  bool fakeKeyRepeat(KeyID, KeyModifierMask, int32_t, KeyButton, const std::string &) override
  {
    return false;
  }

  bool fakeKeyUp(KeyButton) override
  {
    return false;
  }

  void fakeAllKeysUp() override
  {
    ++m_allKeysUp;
  }

  bool fakeCtrlAltDel() override
  {
    return false;
  }

  bool isKeyDown(KeyButton) const override
  {
    return false;
  }

  KeyModifierMask getActiveModifiers() const override
  {
    return 0;
  }

  KeyModifierMask pollActiveModifiers() const override
  {
    return 0;
  }

  int32_t pollActiveGroup() const override
  {
    return 0;
  }

  void pollPressedKeys(KeyButtonSet &pressedKeys) const override
  {
    pressedKeys.clear();
  }

  void enable() override
  {
  }

  void disable() override
  {
  }

  void enter() override
  {
  }

  bool canLeave() override
  {
    return true;
  }

  void leave() override
  {
  }

  bool setClipboard(ClipboardID, const IClipboard *) override
  {
    return true;
  }

  void checkClipboards() override
  {
  }

  void openScreensaver(bool) override
  {
  }

  void closeScreensaver() override
  {
  }

  void screensaver(bool) override
  {
  }

  void resetOptions() override
  {
  }

  void setOptions(const OptionsList &) override
  {
  }

  void setSequenceNumber(uint32_t) override
  {
  }

  std::string getSecureInputApp() const override
  {
    return {};
  }

  void setLocalMode(LocalMode mode) override
  {
    m_mode = mode;
  }

  bool isPrimary() const override
  {
    return false;
  }

protected:
  void handleSystemEvent(const Event &) override
  {
  }

private:
  LocalMode m_mode = LocalMode::Off;
  int m_allKeysUp = 0;
};

class StubSocketFactory : public ISocketFactory
{
public:
  IDataSocket *create(IArchNetwork::AddressFamily, SecurityLevel) const override
  {
    return nullptr;
  }

  IListenSocket *createListen(IArchNetwork::AddressFamily, SecurityLevel) const override
  {
    return nullptr;
  }
};

//! A client over a fake stream with a stub platform computer.
struct TestHarness
{
  TestHarness()
      : platform(new StubComputer(&events)),
        computer(platform, &events),
        client(&events, "stub", NetworkAddress(), factory, &computer)
  {
  }

  RecordingEventQueue events;
  FakeStream stream;
  // heap allocated and owned by the computer: ~Computer deletes the platform it was given
  StubComputer *platform;
  deskflow::Computer computer;
  // heap allocated and owned by the client: ~Client deletes the factory it was given
  StubSocketFactory *factory = new StubSocketFactory;
  Client client;
};

//! Exposes the protected message parsing of the 1.9 proxy.
class TestServerProxy1_9 : public ServerProxy1_9
{
public:
  using ServerProxy1_9::ServerProxy1_9;

  bool parse(const uint8_t *code)
  {
    return parseMessage(code) == ConnectionResult::Okay;
  }
};

} // namespace

void ServerProxyTests::initTestCase()
{
  (void)testAppUtil();
  m_log.setFilter(LogLevel::Level::Debug);
}

void ServerProxyTests::handleKeepAliveAlarm_timeout_queuesDisconnectRequest()
{
  RecordingEventQueue events;
  FakeStream stream;
  ServerProxy proxy(undereferenceableClient(), &stream, &events);

  QVERIFY(events.dispatchEvent(Event(EventTypes::Timer, events.timer())));

  QCOMPARE(events.addedEvents().size(), static_cast<size_t>(1));
  const auto &event = events.addedEvents().front();
  QVERIFY(event.getType() == EventTypes::ClientDisconnectRequested);
  QCOMPARE(event.getTarget(), stream.getEventTarget());

  const auto *request = disconnectRequest(events);
  QVERIFY(request != nullptr);
  QVERIFY(request->kind() == Client::DisconnectRequest::Kind::Disconnect);
  QCOMPARE(QString::fromUtf8(request->message()), QStringLiteral("server is not responding"));
}

void ServerProxyTests::handleData_incompleteMessage_queuesDisconnectRequest()
{
  RecordingEventQueue events;
  FakeStream stream;
  stream.push("DF");
  ServerProxy proxy(undereferenceableClient(), &stream, &events);

  QVERIFY(events.dispatchEvent(Event(EventTypes::StreamInputReady, stream.getEventTarget())));

  QCOMPARE(events.addedEvents().size(), static_cast<size_t>(1));
  const auto &event = events.addedEvents().front();
  QVERIFY(event.getType() == EventTypes::ClientDisconnectRequested);
  QCOMPARE(event.getTarget(), stream.getEventTarget());

  const auto *request = disconnectRequest(events);
  QVERIFY(request != nullptr);
  QVERIFY(request->kind() == Client::DisconnectRequest::Kind::Disconnect);
  QCOMPARE(QString::fromUtf8(request->message()), QStringLiteral("incomplete message from server"));
}

void ServerProxyTests::parseHandshakeMessage_protocolError_queuesRefusalRequest()
{
  RecordingEventQueue events;
  FakeStream stream;
  TestServerProxy proxy(undereferenceableClient(), &stream, &events);

  QVERIFY(proxy.parseHandshakeMessageReturnsDisconnect(reinterpret_cast<const uint8_t *>(kMsgEBad)));
  QCOMPARE(events.addedEvents().size(), static_cast<size_t>(1));
  const auto *request = disconnectRequest(events);
  QVERIFY(request != nullptr);
  QVERIFY(request->kind() == Client::DisconnectRequest::Kind::Refuse);
  QVERIFY(request->refusalReason() == deskflow::core::ConnectionRefusal::ProtocolError);
  QCOMPARE(QString::fromUtf8(request->message()), QStringLiteral("server reported a protocol error"));
}

void ServerProxyTests::setupComputer_selectsProxyByMinorVersion()
{
  {
    TestHarness harness;
    // normally set while connecting; the client deletes it on teardown, so
    // hand it back before the harness stream is destroyed
    harness.client.m_stream = &harness.stream;

    QVERIFY(harness.client.setupComputer(kProtocolMinorVersion));
    QVERIFY(dynamic_cast<ServerProxy1_10 *>(harness.client.m_server) != nullptr);

    harness.client.m_stream = nullptr;
  }
  {
    TestHarness harness;
    harness.client.m_stream = &harness.stream;

    QVERIFY(harness.client.setupComputer(8));
    QVERIFY(dynamic_cast<ServerProxy1_8 *>(harness.client.m_server) != nullptr);
    QVERIFY(dynamic_cast<ServerProxy1_9 *>(harness.client.m_server) == nullptr);

    harness.client.m_stream = nullptr;
  }
}

void ServerProxyTests::localMode_offAfterHandshake()
{
  TestHarness harness;
  QVERIFY(harness.platform->localMode() == LocalMode::Off);

  harness.client.setLocalMode(LocalMode::Relay);
  QVERIFY(harness.platform->localMode() == LocalMode::Relay);

  harness.client.handshakeComplete();
  QVERIFY(harness.platform->localMode() == LocalMode::Off);
}

void ServerProxyTests::localMode_uctlDeliversMode()
{
  TestHarness harness;
  TestServerProxy1_9 proxy(&harness.client, &harness.stream, &harness.events);
  QVERIFY(harness.platform->localMode() == LocalMode::Off);

  harness.stream.push(std::string(1, '\x00')); // watch
  QVERIFY(proxy.parse(reinterpret_cast<const uint8_t *>("UCTL")));
  QVERIFY(harness.platform->localMode() == LocalMode::Watch);

  harness.stream.push(std::string(1, '\x01')); // relay
  QVERIFY(proxy.parse(reinterpret_cast<const uint8_t *>("UCTL")));
  QVERIFY(harness.platform->localMode() == LocalMode::Relay);

  harness.stream.push(std::string(1, '\x02')); // off
  QVERIFY(proxy.parse(reinterpret_cast<const uint8_t *>("UCTL")));
  QVERIFY(harness.platform->localMode() == LocalMode::Off);

  harness.stream.push(std::string(1, '\x07')); // unknown modes are dropped
  QVERIFY(proxy.parse(reinterpret_cast<const uint8_t *>("UCTL")));
  QVERIFY(harness.platform->localMode() == LocalMode::Off);
}

void ServerProxyTests::localMode_returnToWatchReleasesKeys()
{
  TestHarness harness;
  TestServerProxy1_9 proxy(&harness.client, &harness.stream, &harness.events);

  harness.stream.push(std::string(1, '\x01')); // relay
  QVERIFY(proxy.parse(reinterpret_cast<const uint8_t *>("UCTL")));
  QVERIFY(harness.platform->allKeysUpCount() == 0);

  harness.stream.push(std::string(1, '\x00')); // back to watch
  QVERIFY(proxy.parse(reinterpret_cast<const uint8_t *>("UCTL")));
  QVERIFY(harness.platform->localMode() == LocalMode::Watch);
  QVERIFY(harness.platform->allKeysUpCount() == 1);

  harness.stream.push(std::string(1, '\x00')); // no reset while already watching
  QVERIFY(proxy.parse(reinterpret_cast<const uint8_t *>("UCTL")));
  QVERIFY(harness.platform->allKeysUpCount() == 1);
}

void ServerProxyTests::senders_nothingSentWhileOff()
{
  TestHarness harness;
  TestServerProxy1_9 proxy(&harness.client, &harness.stream, &harness.events);

  proxy.sendEdgeHit(Direction::Left, 0, 0);
  proxy.sendMouseRelativeMove(1, 1);
  proxy.sendKeyDown(0x61, 0, 0x1e, "en");
  proxy.sendKeyUp(0x61, 0, 0x1e);
  proxy.sendKeyRepeat(0x61, 0, 1, 0x1e, "en");
  proxy.sendMouseDown(1);
  proxy.sendMouseUp(1);
  proxy.sendMouseWheel(1, 1);
  QVERIFY(harness.stream.takeWritten().isEmpty());

  harness.stream.push(std::string(1, '\x02')); // an explicit off changes nothing
  QVERIFY(proxy.parse(reinterpret_cast<const uint8_t *>("UCTL")));
  proxy.sendKeyDown(0x61, 0, 0x1e, "en");
  QVERIFY(harness.stream.takeWritten().isEmpty());
}

void ServerProxyTests::senders_wireFormats()
{
  TestHarness harness;
  TestServerProxy1_9 proxy(&harness.client, &harness.stream, &harness.events);

  harness.stream.push(std::string(1, '\x00')); // watch, so the senders write
  QVERIFY(proxy.parse(reinterpret_cast<const uint8_t *>("UCTL")));
  QVERIFY(harness.stream.takeWritten().isEmpty());

  const std::string lang = "en";

  proxy.sendEdgeHit(Direction::Right, 0x0102, 0x0304);
  QCOMPARE(harness.stream.takeWritten(), QByteArray("UEDG") + QByteArray::fromHex("000201020304"));

  proxy.sendEdgeHit(Direction::NoDirection, 0, 0);
  QCOMPARE(harness.stream.takeWritten(), QByteArray("UEDG") + QByteArray::fromHex("000000000000"));

  proxy.sendMouseRelativeMove(0x0102, 0x0304);
  QCOMPARE(harness.stream.takeWritten(), QByteArray("UMVR") + QByteArray::fromHex("01020304"));

  proxy.sendMouseRelativeMove(-1, -2);
  QCOMPARE(harness.stream.takeWritten(), QByteArray("UMVR") + QByteArray::fromHex("fffffffe"));

  proxy.sendKeyDown(0x61, 0x04, 0x1e, lang);
  QCOMPARE(
      harness.stream.takeWritten(), QByteArray("UKEY") +
                                        QByteArray::fromHex(
                                            "00610004"
                                            "001e"
                                            "00000002"
                                        ) +
                                        QByteArray(lang.c_str())
  );

  proxy.sendKeyUp(0x61, 0x04, 0x1e);
  QCOMPARE(harness.stream.takeWritten(), QByteArray("UKUP") + QByteArray::fromHex("00610004001e"));

  proxy.sendKeyRepeat(0x61, 0x04, 3, 0x1e, lang);
  QCOMPARE(
      harness.stream.takeWritten(),
      QByteArray("UKRP") + QByteArray::fromHex("006100040003001e00000002") + QByteArray(lang.c_str())
  );

  proxy.sendMouseDown(4);
  QCOMPARE(harness.stream.takeWritten(), QByteArray("UMBD") + QByteArray::fromHex("04"));

  proxy.sendMouseUp(4);
  QCOMPARE(harness.stream.takeWritten(), QByteArray("UMBU") + QByteArray::fromHex("04"));

  proxy.sendMouseWheel(0x0102, 0x0304);
  QCOMPARE(harness.stream.takeWritten(), QByteArray("UMWL") + QByteArray::fromHex("01020304"));
}

QTEST_MAIN(ServerProxyTests)
