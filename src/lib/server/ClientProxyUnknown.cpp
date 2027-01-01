/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2025 Deskflow Developers
 * SPDX-FileCopyrightText: (C) 2012 - 2016 Synergy App Ltd
 * SPDX-FileCopyrightText: (C) 2004 Chris Schoeneman
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "server/ClientProxyUnknown.h"

#include "base/IEventQueue.h"
#include "base/Log.h"
#include "deskflow/DeskflowException.h"
#include "deskflow/clipboardpaste/PasteFeature.h"
#include "deskflow/ProtocolTypes.h"
#include "deskflow/ProtocolUtil.h"
#include "io/IStream.h"
#include "net/ReplayStream.h"
#include "server/ClientProxy1_0.h"
#include "server/ClientProxy1_1.h"
#include "server/ClientProxy1_10.h"
#include "server/ClientProxy1_11.h"
#include "server/ClientProxy1_12.h"
#include "server/ClientProxy1_2.h"
#include "server/ClientProxy1_3.h"
#include "server/ClientProxy1_4.h"
#include "server/ClientProxy1_5.h"
#include "server/ClientProxy1_6.h"
#include "server/ClientProxy1_7.h"
#include "server/ClientProxy1_8.h"
#include "server/ClientProxy1_9.h"
#include "server/Server.h"

namespace {

//! Whether initProxy() has a proxy for the version
/*!
Must be changed together with the switch in initProxy(): a version that is
missing here gets no replay filter.
*/
bool hasProxyFor(int major, int minor)
{
  return major == 1 && minor >= 0 && minor <= 12;
}

} // namespace

//
// ClientProxyUnknown
//

ClientProxyUnknown::ClientProxyUnknown(deskflow::IStream *stream, double timeout, Server *server, IEventQueue *events)
    : m_stream(stream),
      m_server(server),
      m_events(events)
{
  assert(m_server != nullptr);

  m_events->addHandler(EventTypes::Timer, this, [this](const auto &) { handleTimeout(); });
  m_timer = m_events->newOneShotTimer(timeout, this);

  // the hello reply may arrive in parts, like any other message: parse it
  // through a replay filter, which hands the bytes read so far back when the
  // reply breaks halfway. The filter owns nothing below itself, so on a
  // failure it comes off again and the answer goes out through the stream
  // the listener handed over.
  m_originalStream = m_stream;
  m_replay = new ReplayStream(m_events, m_originalStream, false);
  m_stream = m_replay;
  addStreamHandlers();

  const auto protocol = m_server->protocolString();
  const auto helloMessage = protocol + kMsgHelloArgs;

  // the hello offers 1.12 only while paste-to-send-files is on here
  const int16_t advertisedMinor = deskflow::clipboardpaste::advertisedMinor();
  LOG_INFO("saying hello as %s, protocol v%d.%d", protocol.c_str(), kProtocolMajorVersion, advertisedMinor);
  ProtocolUtil::writef(m_stream, helloMessage.c_str(), kProtocolMajorVersion, advertisedMinor);
}

ClientProxyUnknown::~ClientProxyUnknown()
{
  removeHandlers();
  removeTimer();
  dropHelloFilter();
  delete m_stream;
  delete m_proxy;
}

ClientProxy *ClientProxyUnknown::orphanClientProxy()
{
  if (m_ready) {
    removeHandlers();
    ClientProxy *proxy = m_proxy;
    m_proxy = nullptr;
    return proxy;
  } else {
    return nullptr;
  }
}

void ClientProxyUnknown::sendSuccess()
{
  m_ready = true;
  removeTimer();
  m_events->addEvent(Event(EventTypes::ClientProxyUnknownSuccess, this));
}

void ClientProxyUnknown::sendFailure()
{
  delete m_proxy;
  m_proxy = nullptr;
  m_ready = false;
  removeHandlers();
  removeTimer();
  dropHelloFilter();
  m_events->addEvent(Event(EventTypes::ClientProxyUnknownFailure, this));
}

void ClientProxyUnknown::dropHelloFilter()
{
  if (m_replay == nullptr) {
    return;
  }
  // the filter owns nothing below itself: take it off, so the failure goes
  // out and the cleanup runs through the stream the listener handed over,
  // exactly as before the hello
  delete m_stream;
  m_stream = m_originalStream;
  m_replay = nullptr;
}

void ClientProxyUnknown::addStreamHandlers()
{
  assert(m_stream != nullptr);
  m_events->addHandler(EventTypes::StreamInputReady, m_stream->getEventTarget(), [this](const auto &) {
    handleData();
  });
  m_events->addHandler(EventTypes::StreamOutputError, m_stream->getEventTarget(), [this](const auto &) {
    handleWriteError();
  });
  m_events->addHandler(EventTypes::StreamInputShutdown, m_stream->getEventTarget(), [this](const auto &) {
    handleDisconnect();
  });
  m_events->addHandler(EventTypes::StreamInputFormatError, m_stream->getEventTarget(), [this](const auto &) {
    handleDisconnect();
  });
  m_events->addHandler(EventTypes::StreamOutputShutdown, m_stream->getEventTarget(), [this](const auto &) {
    handleWriteError();
  });
}

void ClientProxyUnknown::addProxyHandlers()
{
  assert(m_proxy != nullptr);

  m_events->addHandler(EventTypes::ClientProxyReady, m_proxy, [this](const auto &) { sendSuccess(); });
  m_events->addHandler(EventTypes::ClientProxyDisconnected, m_proxy, [this](const auto &) { handleDisconnect(); });
}

void ClientProxyUnknown::removeHandlers()
{
  using enum EventTypes;
  if (m_stream != nullptr) {
    m_events->removeHandler(StreamInputReady, m_stream->getEventTarget());
    m_events->removeHandler(StreamOutputError, m_stream->getEventTarget());
    m_events->removeHandler(StreamInputShutdown, m_stream->getEventTarget());
    m_events->removeHandler(StreamInputFormatError, m_stream->getEventTarget());
    m_events->removeHandler(StreamOutputShutdown, m_stream->getEventTarget());
  }
  if (m_proxy != nullptr) {
    m_events->removeHandler(ClientProxyReady, m_proxy);
    m_events->removeHandler(ClientProxyDisconnected, m_proxy);
  }
}

void ClientProxyUnknown::removeTimer()
{
  if (m_timer != nullptr) {
    m_events->deleteTimer(m_timer);
    m_events->removeHandler(EventTypes::Timer, this);
    m_timer = nullptr;
  }
}

void ClientProxyUnknown::initProxy(const std::string &name, int major, int minor)
{
  if (major == 1) {
    switch (minor) {
    case 0:
      m_proxy = new ClientProxy1_0(name, m_stream, m_events);
      break;

    case 1:
      m_proxy = new ClientProxy1_1(name, m_stream, m_events);
      break;

    case 2:
      m_proxy = new ClientProxy1_2(name, m_stream, m_events);
      break;

    case 3:
      m_proxy = new ClientProxy1_3(name, m_stream, m_events);
      break;

    case 4:
      m_proxy = new ClientProxy1_4(name, m_stream, m_server, m_events);
      break;

    case 5:
      m_proxy = new ClientProxy1_5(name, m_stream, m_server, m_events);
      break;

    case 6:
      m_proxy = new ClientProxy1_6(name, m_stream, m_server, m_events);
      break;

    case 7:
      m_proxy = new ClientProxy1_7(name, m_stream, m_server, m_events);
      break;

    case 8:
      m_proxy = new ClientProxy1_8(name, m_stream, m_server, m_events);
      break;

    case 9:
      m_proxy = new ClientProxy1_9(name, m_stream, m_server, m_events);
      break;

    case 10:
      m_proxy = new ClientProxy1_10(name, m_stream, m_server, m_events);
      break;

    case 11:
      m_proxy = new ClientProxy1_11(name, m_stream, m_server, m_events);
      break;

    case 12:
      m_proxy = new ClientProxy1_12(name, m_stream, m_server, m_events);
      break;

    default:
      break;
    }
  }

  // hangup (with error) if version isn't supported
  if (m_proxy == nullptr) {
    throw IncompatibleClientException(major, minor);
  }

  // every proxy derives from the 1.0 proxy, which keeps the version
  static_cast<ClientProxy1_0 *>(m_proxy)->setPeerVersion(static_cast<int16_t>(minor));
}

void ClientProxyUnknown::handleData()
{
  LOG_VERBOSE("parsing hello reply");

  std::string name("<unknown>");

  try {
    // limit the maximum length of the hello
    if (uint32_t n = m_stream->getSize(); n > kMaxHelloLength) {
      LOG_VERBOSE("hello reply too long");
      throw BadClientException();
    }

    // parse the reply to hello
    int16_t major;
    int16_t minor;
    if (std::string protocolName; !ProtocolUtil::readf(m_stream, kMsgHelloBack, &protocolName, &major, &minor, &name)) {
      throw BadClientException();
    }

    // disallow invalid version numbers
    if (major <= 0 || minor < 0) {
      throw IncompatibleClientException(major, minor);
    }

    // remove stream event handlers.  the proxy we're about to create
    // may install its own handlers and we don't want to accidentally
    // remove those later.
    removeHandlers();

    // create client proxy for highest version supported by the client
    // From here on a message may arrive in parts: the proxy reads through a
    // replay filter, which takes the stream over and is taken over by the
    // proxy. The filter cannot give the stream back, so it is not put on for
    // a version that gets no proxy: that failure is reported through the
    // stream the listener knows, as before.
    if (hasProxyFor(major, minor)) {
      // a peer may answer above the version this hello offered: it then gets the
      // proxy of the lower one, as any peer that answered that version would
      minor = minor > deskflow::clipboardpaste::advertisedMinor() ? deskflow::clipboardpaste::advertisedMinor() : minor;
      // the reply is parsed: the hello filter comes off and the proxy reads
      // through its own filter on the stream the listener handed over; the
      // bytes behind the reply are still waiting there
      delete m_replay;
      m_replay = nullptr;
      m_stream = new ReplayStream(m_events, m_originalStream);
    }
    initProxy(name, major, minor);

    // the proxy is created and now proxy now owns the stream
    LOG_VERBOSE("created proxy for client \"%s\" version %d.%d", name.c_str(), major, minor);
    m_stream = nullptr;

    // wait until the proxy signals that it's ready or has disconnected
    addProxyHandlers();
    return;
  } catch (IncompatibleClientException &e) {
    // client is incompatible
    LOG_WARN("client \"%s\" has incompatible version %d.%d)", name.c_str(), e.getMajor(), e.getMinor());
    ProtocolUtil::writef(m_stream, kMsgEIncompatible, kProtocolMajorVersion, kProtocolMinorVersion);
  } catch (BadClientException &) {
    // client not behaving
    LOG_WARN("protocol error from client \"%s\"", name.c_str());
    ProtocolUtil::writef(m_stream, kMsgEBad);
  } catch (MessageIncompleteException &e) {
    if (!e.canResume()) {
      // a limit of the filter ended the reply
      LOG_WARN("hello reply did not arrive completely: %s", e.what());
      sendFailure();
      return;
    }
    // the reply arrived in parts: the filter serves the bytes read so far
    // again, so the parse starts over from the first byte once more input is
    // ready; until then the input handler stays installed
    if (static_cast<ReplayStream *>(m_stream)->hasNewInput()) {
      handleData();
    }
    return;
  } catch (BaseException &e) {
    // misc error
    LOG_WARN("error communicating with client \"%s\": %s", name.c_str(), e.what());
  }
  sendFailure();
}

void ClientProxyUnknown::handleWriteError()
{
  LOG_INFO("error communicating with new client");
  sendFailure();
}

void ClientProxyUnknown::handleTimeout()
{
  LOG_INFO("new client is unresponsive");
  sendFailure();
}

void ClientProxyUnknown::handleDisconnect()
{
  LOG_INFO("new client disconnected");
  sendFailure();
}
