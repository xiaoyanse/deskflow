/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "RealServerFixture.h"

#include "deskflow/Computer.h"
#include "deskflow/ProtocolTypes.h"
#include "net/ReplayStream.h"
#include "server/ClientProxy1_10.h"
#include "server/ClientProxy1_11.h"
#include "server/ClientProxy1_9.h"
#include "server/Config.h"
#include "server/PrimaryClient.h"
#include "server/Server.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>

namespace deskflow::test {

namespace {

const char kPeerA[] = "A";
const char kPeerB[] = "B";

const int32_t kPrimaryWidth = 1920;
const int32_t kPrimaryHeight = 1080;
const int32_t kPeerAWidth = 1024;
const int32_t kPeerAHeight = 768;
const int32_t kPeerBWidth = 800;
const int32_t kPeerBHeight = 600;

constexpr uint32_t kCodeSize = 4;
//! Bytes read at once when a stream is drained.
constexpr uint32_t kDrainSize = 256;

//! A message code and the format of its body, without the code.
struct MessageFormat
{
  const char *code;
  const char *body;
};

//! Every message a proxy of the fixture can send to its peer. A body holds
//! specifiers only: %Ni reads an integer, %4I a list, %s a string.
const MessageFormat kMessageFormats[] = {
    {kMsgCNoop, ""},
    {kMsgCClose, ""},
    {kMsgCEnter, kMsgCEnter + kCodeSize},
    {kMsgCLeave, ""},
    {kMsgCClipboard, kMsgCClipboard + kCodeSize},
    {kMsgCScreenSaver, kMsgCScreenSaver + kCodeSize},
    {kMsgCResetOptions, ""},
    {kMsgCInfoAck, ""},
    {kMsgCKeepAlive, ""},
    {kMsgDSetOptions, kMsgDSetOptions + kCodeSize},
    {kMsgDInfo, kMsgDInfo + kCodeSize},
    {kMsgDKeyDown, kMsgDKeyDown + kCodeSize},
    {kMsgDKeyRepeat, kMsgDKeyRepeat + kCodeSize},
    {kMsgDKeyUp, kMsgDKeyUp + kCodeSize},
    {kMsgDMouseDown, kMsgDMouseDown + kCodeSize},
    {kMsgDMouseUp, kMsgDMouseUp + kCodeSize},
    {kMsgDMouseMove, kMsgDMouseMove + kCodeSize},
    {kMsgDMouseRelMove, kMsgDMouseRelMove + kCodeSize},
    {kMsgDMouseWheel, kMsgDMouseWheel + kCodeSize},
    {kMsgDClipboard, kMsgDClipboard + kCodeSize},
    {kMsgDSecureInputNotification, kMsgDSecureInputNotification + kCodeSize},
    {kMsgDLanguageSynchronisation, kMsgDLanguageSynchronisation + kCodeSize},
    {kMsgULocalMode, kMsgULocalMode + kCodeSize},
    {kMsgCReleaseInput, kMsgCReleaseInput + kCodeSize}
};

const char *findBody(const uint8_t *code)
{
  for (const auto &format : kMessageFormats) {
    if (memcmp(code, format.code, kCodeSize) == 0) {
      return format.body;
    }
  }
  return nullptr;
}

//! Reads an integer of \p count bytes in network order. False when missing.
bool readInt(FakeStream &stream, uint32_t count, int32_t &value)
{
  if (stream.getSize() < count) {
    return false;
  }
  std::array<uint8_t, 4> bytes{};
  stream.read(bytes.data(), count);

  uint32_t raw = 0;
  for (uint32_t i = 0; i < count; ++i) {
    raw = (raw << 8) | bytes.at(i);
  }
  // sign-extend values shorter than four bytes
  const int32_t shift = 32 - static_cast<int32_t>(count * 8);
  value = static_cast<int32_t>(raw << shift) >> shift;
  return true;
}

bool readLength(FakeStream &stream, uint32_t &length)
{
  int32_t value = 0;
  if (!readInt(stream, kCodeSize, value) || value < 0) {
    return false;
  }
  length = static_cast<uint32_t>(value);
  return true;
}

//! Reads the body of a message described by \p fmt, without the code.
bool readBody(FakeStream &stream, const char *fmt, RealServerFixture::ReceivedMessage &message)
{
  for (const char *p = fmt; *p != '\0'; ++p) {
    if (*p != '%') {
      continue;
    }
    ++p;
    uint32_t width = 0;
    while (*p >= '0' && *p <= '9') {
      width = width * 10 + static_cast<uint32_t>(*p - '0');
      ++p;
    }

    int32_t value = 0;
    uint32_t length = 0;
    if (*p == 'i') {
      if (!readInt(stream, width, value)) {
        return false;
      }
      message.values.push_back(value);
    } else if (*p == 'I') {
      if (!readLength(stream, length)) {
        return false;
      }
      for (uint32_t i = 0; i < length; ++i) {
        if (!readInt(stream, width, value)) {
          return false;
        }
        message.values.push_back(value);
      }
    } else if (*p == 's') {
      if (!readLength(stream, length) || stream.getSize() < length) {
        return false;
      }
      message.text.resize(length);
      stream.read(message.text.data(), length);
    }
  }
  return true;
}

} // namespace

RealServerFixture::Options::Options() : primaryPlatform(nullptr)
{
  // do nothing
}

struct RealServerFixture::Secondary
{
  std::unique_ptr<FakeStream> clientSide;
  //! Owned by the proxy; deleted with it.
  FakeStream *proxySide = nullptr;
  //! Owned by the server: deleted when the client is dropped.
  ClientProxy1_9 *proxy = nullptr;
  void *proxyTarget = nullptr;
};

//! FakeEventQueue that tells the fixture when the server drops a client.
//! Both removal paths of the server remove the disconnect handler of the
//! proxy before they delete it, so this is the one place they share.
class RealServerFixture::FixtureEventQueue : public FakeEventQueue
{
public:
  explicit FixtureEventQueue(RealServerFixture &owner) : m_owner(owner)
  {
    // do nothing
  }

  void removeHandler(EventTypes type, void *target) override
  {
    if (type == EventTypes::ClientProxyDisconnected && target != nullptr) {
      m_owner.onProxyDropped(target);
    }
    FakeEventQueue::removeHandler(type, target);
  }

private:
  RealServerFixture &m_owner;
};

RealServerFixture::RealServerFixture(const Options &options, Layout layout)
    : m_events(std::make_unique<FixtureEventQueue>(*this)),
      m_config(m_events.get()),
      m_peers(std::make_unique<Secondary[]>(kPeerCount)),
      m_peerMinorVersion(options.peerMinorVersion)
{
  m_config.addComputer(kPrimaryName);
  m_config.addComputer(kPeerA);
  m_config.addComputer(kPeerB);

  // A is right of S and B is below it. A link is one-way, so each pair is
  // connected in both directions.
  m_config.connect(kPrimaryName, Direction::Right, 0.0f, 1.0f, kPeerA, 0.0f, 1.0f);
  m_config.connect(kPeerA, Direction::Left, 0.0f, 1.0f, kPrimaryName, 0.0f, 1.0f);
  if (layout == Layout::Chain) {
    // B is right of A and leads there; A's right edge has no link
    m_config.connect(kPeerB, Direction::Left, 0.0f, 1.0f, kPeerA, 0.0f, 1.0f);
  } else {
    m_config.connect(kPrimaryName, Direction::Bottom, 0.0f, 1.0f, kPeerB, 0.0f, 1.0f);
    m_config.connect(kPeerB, Direction::Top, 0.0f, 1.0f, kPrimaryName, 0.0f, 1.0f);
  }

  for (const auto &[id, value] : options.global) {
    m_config.addOption("", id, value);
  }
  for (const auto &[name, screenOptions] : options.computers) {
    for (const auto &[id, value] : screenOptions) {
      m_config.addOption(name, id, value);
    }
  }

  // the caller's platform keeps its log and settings: only the defaults of the
  // fixture are applied to a built one
  m_primaryPlatform =
      options.primaryPlatform != nullptr ? options.primaryPlatform : new FakePlatformComputer(m_events.get());
  m_primaryPlatform->setShape(0, 0, kPrimaryWidth, kPrimaryHeight);
  m_primaryPlatform->setCursorPos(kPrimaryWidth / 2, kPrimaryHeight / 2);
  m_primaryPlatform->setPrimary(true);

  m_computer = std::make_unique<Computer>(m_primaryPlatform, m_events.get());
  m_primaryClient = std::make_unique<PrimaryClient>(kPrimaryName, m_computer.get());
  m_server = std::make_unique<Server>(m_config, m_primaryClient.get(), m_computer.get(), m_events.get());

  m_events->addHandler(EventTypes::ServerComputerSwitched, m_server.get(), [this](const Event &e) { countSwitch(e); });

  addSecondary(Peer::A, kPeerA, kPeerAWidth, kPeerAHeight);
  addSecondary(Peer::B, kPeerB, kPeerBWidth, kPeerBHeight);
  settle();
}

RealServerFixture::~RealServerFixture()
{
  m_events->removeHandler(EventTypes::ServerComputerSwitched, m_server.get());

  // The peers are declared last and would be destroyed first, but the server
  // writes to them while it closes its clients, so it has to go before them.
  m_server.reset();
  m_primaryClient.reset();
  m_computer.reset();
}

FakeEventQueue &RealServerFixture::events() const
{
  return *m_events;
}

Server &RealServerFixture::server() const
{
  return *m_server;
}

FakePlatformComputer &RealServerFixture::primary() const
{
  return *m_primaryPlatform;
}

ClientProxy1_9 *RealServerFixture::proxy(Peer peer) const
{
  return peerAt(peer).proxy;
}

bool RealServerFixture::isConnected(Peer peer) const
{
  return peerAt(peer).proxy != nullptr;
}

uint32_t RealServerFixture::pendingUpstream(Peer peer) const
{
  const auto *proxySide = peerAt(peer).proxySide;
  return proxySide != nullptr ? proxySide->getSize() : 0;
}

void RealServerFixture::settle()
{
  m_events->pump();
}

void RealServerFixture::movePrimaryCursor(int32_t x, int32_t y)
{
  m_primaryPlatform->setCursorPos(x, y);
  m_events->addEvent(Event(
      EventTypes::PrimaryComputerMotionOnPrimary, m_primaryPlatform->getEventTarget(),
      IPlatformComputer::MotionInfo::alloc(x, y)
  ));
  settle();
}

void RealServerFixture::moveRelative(int32_t dx, int32_t dy)
{
  m_events->addEvent(Event(
      EventTypes::PrimaryComputerMotionOnSecondary, m_primaryPlatform->getEventTarget(),
      IPlatformComputer::MotionInfo::alloc(dx, dy)
  ));
  settle();
}

bool RealServerFixture::moveRelativeInSteps(int32_t dx, int32_t dy)
{
  const int switches = m_switchCount;
  const int32_t steps = std::max(std::abs(dx), std::abs(dy));
  const int32_t stepX = (dx == 0) ? 0 : dx / std::abs(dx);
  const int32_t stepY = (dy == 0) ? 0 : dy / std::abs(dy);
  for (int32_t i = 0; i < steps && m_switchCount == switches; ++i) {
    moveRelative(stepX, stepY);
  }
  return m_switchCount != switches;
}

void RealServerFixture::postLocalEdgeHit(Direction direction, int32_t x, int32_t y)
{
  auto *info = new EdgeHitInfo();
  info->direction = direction;
  info->x = x;
  info->y = y;
  m_events->addEvent(Event(EventTypes::LocalEdgeHit, m_primaryPlatform->getEventTarget(), info));
  settle();
}

void RealServerFixture::postLocalInputActivity()
{
  m_events->addEvent(Event(EventTypes::LocalInputActivity, m_primaryPlatform->getEventTarget()));
  settle();
}

void RealServerFixture::postPrimaryButton(ButtonID button, bool press)
{
  // the server listens for its own input on the target of the input filter
  const auto type = press ? EventTypes::PrimaryComputerButtonDown : EventTypes::PrimaryComputerButtonUp;
  m_events->addEvent(Event(type, m_config.getInputFilter(), IPrimaryComputer::ButtonInfo::alloc(button, 0)));
  settle();
}

void RealServerFixture::postSwitchInDirection(Direction direction)
{
  Server::SwitchInDirectionInfo info(direction);
  postHotkey(EventTypes::ServerSwitchInDirection, &info);
}

void RealServerFixture::postToggleComputer()
{
  postHotkey(EventTypes::ServerToggleComputer, nullptr);
}

void RealServerFixture::postLockToComputer(bool lock)
{
  using State = Server::LockCursorToComputerInfo::State;
  Server::LockCursorToComputerInfo info(lock ? State::kOn : State::kOff);
  postHotkey(EventTypes::ServerLockCursorToComputer, &info);
}

void RealServerFixture::postHotkey(EventTypes type, void *info)
{
  m_events->addEvent(Event(type, m_config.getInputFilter(), info, Event::EventFlags::DontFreeData));
  settle();
}

void RealServerFixture::postScreensaver(bool activated)
{
  const auto type = activated ? EventTypes::PrimaryScreenSaverActivated : EventTypes::PrimaryScreenSaverDeactivated;
  m_events->addEvent(Event(type, m_primaryPlatform->getEventTarget()));
  settle();
}

void RealServerFixture::resendOptions()
{
  deskflow::server::Config layout(m_events.get());
  layout.addComputer(kPrimaryName);
  layout.addComputer(kPeerA);
  layout.addComputer(kPeerB);
  m_server->setConfig(layout);
  settle();
}

FakeStream &RealServerFixture::clientStream(Peer peer) const
{
  return *peerAt(peer).clientSide;
}

void RealServerFixture::disconnectPeer(Peer peer)
{
  auto &secondary = peerAt(peer);
  if (secondary.proxy == nullptr) {
    return;
  }
  secondary.clientSide->close();
  settle();
  secondary.clientSide.reset();
}

void RealServerFixture::reconnectPeer(Peer peer)
{
  auto &secondary = peerAt(peer);
  // a proxy still waiting for its close keeps writing to its stream
  if (secondary.proxy != nullptr) {
    m_retired.push_back(std::move(secondary.clientSide));
  }
  if (peer == Peer::A) {
    addSecondary(peer, kPeerA, kPeerAWidth, kPeerAHeight);
  } else {
    addSecondary(peer, kPeerB, kPeerBWidth, kPeerBHeight);
  }
}

void RealServerFixture::dropPeerFromLayout(Peer peer)
{
  setLayout(peer != Peer::A, peer != Peer::B);
}

void RealServerFixture::restoreLayout()
{
  setLayout(true, true);
}

void RealServerFixture::setLayout(bool withA, bool withB)
{
  deskflow::server::Config layout(m_events.get());
  layout.addComputer(kPrimaryName);
  // a link is one-way, so each pair is connected in both directions
  if (withA) {
    layout.addComputer(kPeerA);
    layout.connect(kPrimaryName, Direction::Right, 0.0f, 1.0f, kPeerA, 0.0f, 1.0f);
    layout.connect(kPeerA, Direction::Left, 0.0f, 1.0f, kPrimaryName, 0.0f, 1.0f);
  }
  if (withB) {
    layout.addComputer(kPeerB);
    layout.connect(kPrimaryName, Direction::Bottom, 0.0f, 1.0f, kPeerB, 0.0f, 1.0f);
    layout.connect(kPeerB, Direction::Top, 0.0f, 1.0f, kPrimaryName, 0.0f, 1.0f);
  }
  m_server->setConfig(layout);
  settle();
}

int RealServerFixture::deliverUpstream(Peer peer)
{
  postInputReady(*peerAt(peer).proxySide, *m_events);
  return m_events->pump();
}

void RealServerFixture::advanceTime(double seconds)
{
  m_events->advanceTime(seconds);
}

bool RealServerFixture::takeMessage(Peer peer, ReceivedMessage &message)
{
  auto &stream = *peerAt(peer).clientSide;

  std::array<uint8_t, kCodeSize> code{};
  if (stream.getSize() < code.size()) {
    discardMessages(peer);
    return false;
  }
  stream.read(code.data(), code.size());

  const char *body = findBody(code.data());
  if (body == nullptr) {
    return false;
  }

  message = ReceivedMessage{};
  message.code.assign(reinterpret_cast<const char *>(code.data()), code.size());
  return readBody(stream, body, message);
}

std::string RealServerFixture::activeComputer() const
{
  return m_activeComputer;
}

int RealServerFixture::switchCount() const
{
  return m_switchCount;
}

int RealServerFixture::sendUpstreamBytes(Peer peer, const std::string &bytes)
{
  if (!isConnected(peer)) {
    return 0;
  }
  clientStream(peer).write(bytes.data(), static_cast<uint32_t>(bytes.size()));
  return deliverUpstream(peer);
}

std::string RealServerFixture::takeWritten(Peer peer)
{
  std::string bytes;
  if (!isConnected(peer)) {
    return bytes;
  }
  auto &stream = clientStream(peer);
  while (stream.isReady()) {
    char buffer[256];
    const auto n = stream.read(buffer, sizeof(buffer));
    bytes.append(buffer, n);
  }
  return bytes;
}

void RealServerFixture::discardMessages(Peer peer)
{
  auto &stream = *peerAt(peer).clientSide;
  while (stream.isReady()) {
    stream.read(nullptr, kDrainSize);
  }
}

bool RealServerFixture::hasUnread(Peer peer) const
{
  const auto *clientSide = peerAt(peer).clientSide.get();
  return clientSide != nullptr && clientSide->getSize() > 0;
}

LocalMode RealServerFixture::primaryMode() const
{
  return m_primaryPlatform->localMode();
}

const std::vector<FakeInput> &RealServerFixture::primaryInput() const
{
  return m_primaryPlatform->inputLog();
}

void RealServerFixture::clearPrimaryInput()
{
  m_primaryPlatform->clearInputLog();
}

void RealServerFixture::addSecondary(Peer peer, const std::string &name, int32_t width, int32_t height)
{
  auto &secondary = peerAt(peer);
  secondary.clientSide = std::make_unique<FakeStream>(m_events.get());
  secondary.proxySide = new FakeStream(m_events.get());
  secondary.clientSide->connectPeer(secondary.proxySide);
  secondary.proxySide->connectPeer(secondary.clientSide.get());

  // the proxy asks for the shape as soon as it exists; the answer completes
  // the handshake, and only then does the server adopt the client.
  // The replay filter is what the unknown proxy puts on the stream of a real
  // connection; the proxy takes it over with the stream.
  auto *const stream = new ReplayStream(m_events.get(), secondary.proxySide);
  if (m_peerMinorVersion >= 11) {
    auto *versioned = new ClientProxy1_11(name, stream, m_server.get(), m_events.get());
    versioned->setPeerVersion(static_cast<int16_t>(m_peerMinorVersion));
    secondary.proxy = versioned;
  } else if (m_peerMinorVersion >= 10) {
    auto *versioned = new ClientProxy1_10(name, stream, m_server.get(), m_events.get());
    versioned->setPeerVersion(static_cast<int16_t>(m_peerMinorVersion));
    secondary.proxy = versioned;
  } else {
    secondary.proxy = new ClientProxy1_9(name, stream, m_server.get(), m_events.get());
  }
  secondary.proxyTarget = secondary.proxy->getEventTarget();
  ProtocolUtil::writef(secondary.clientSide.get(), kMsgDInfo, 0, 0, width, height, 0, width / 2, height / 2);
  deliverUpstream(peer);

  m_server->adoptClient(secondary.proxy);
  settle();
  discardMessages(peer);
}

RealServerFixture::Secondary &RealServerFixture::peerAt(Peer peer) const
{
  return m_peers[static_cast<size_t>(peer)];
}

void RealServerFixture::countSwitch(const Event &event)
{
  const auto *info = static_cast<const Server::SwitchToComputerInfo *>(event.getDataObject());
  m_activeComputer = info->m_computer;
  ++m_switchCount;
}

void RealServerFixture::onProxyDropped(void *target)
{
  if (m_peers == nullptr) {
    return;
  }
  for (int i = 0; i < kPeerCount; ++i) {
    auto &secondary = m_peers[i];
    if (secondary.proxy != nullptr && secondary.proxyTarget == target) {
      secondary.proxy = nullptr;
      secondary.proxySide = nullptr;
      secondary.clientSide->connectPeer(nullptr);
    }
  }
}

} // namespace deskflow::test
