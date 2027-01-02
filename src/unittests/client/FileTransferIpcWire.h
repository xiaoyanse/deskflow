/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

//! The whole path on one thread for the tests of the bridge: a server of the
//! IPC with a GUI client over a pipe, an event queue and a proxy over a fake
//! stream.

#pragma once

#include "client/Client.h"
#include "client/FileTransferCoreBinding.h"
#include "client/FileTransferIpcBridge.h"
#include "client/ServerProxy1_10.h"
#include "common/Settings.h"
#include "deskflow/Computer.h"
#include "deskflow/ipc/CoreIpcServer.h"
#include "gui/ipc/CoreIpcClient.h"
#include "net/NetworkAddress.h"

#include "ClientTestFakes.h"

#include "../deskflow/FileMessageTestFakes.h"
#include "../deskflow/FileSessionTestFakes.h"
#include "../shared/FileMessageWire.h"
#include "../shared/IpcTestName.h"

#include <base/Event.h>
#include <base/EventQueue.h>

#include <QStringList>
#include <QTest>

#include <atomic>
#include <chrono>
#include <cstdint>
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
          targetPlaces.push_back(targets->places);
        }
      } else if (command == payload::Commands::FileReceiveRequest) {
        if (const auto request = payload::decodePayload<payload::FileReceiveRequest>(args)) {
          requests.push_back(*request);
        }
      } else if (command == payload::Commands::FileReceiveResolved) {
        if (const auto resolved = payload::decodePayload<payload::FileReceiveResolved>(args)) {
          this->resolved.push_back(*resolved);
        }
      }
    });
    gui.connectToServer();
    return true;
  }

  //! askFirst pushes the settings of a computer that asks before it takes a
  //! file, and gives the pipe time to carry them.
  void askFirst()
  {
    gui.sendFileSettings(payload::FileSettings{true, QString(), true, kMaxSizeMbDefault});
    // a few rounds of the pipe and the queue, for the settings to arrive
    for (int round = 0; round < 5; round++) {
      QTest::qWait(kRoundMs);
      pump();
    }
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
  std::vector<QList<payload::FileTargetPlace>> targetPlaces;
  //! requests are the asks to take a file the GUI got; resolved is how each
  //! ended without its answer.
  std::vector<payload::FileReceiveRequest> requests;
  std::vector<payload::FileReceiveResolved> resolved;
};

/**
 * @brief ScopedProxyBind binds \p proxy to the binding of \p wire for as
 * long as it is here. It is made after the proxy, so it ends before it: the
 * binding is told that the proxy is gone while it can still be told.
 */
class ScopedProxyBind
{
public:
  ScopedProxyBind(Wire &wire, ServerProxy *proxy) : m_wire(&wire)
  {
    m_wire->binding->proxyBound(proxy);
  }
  ScopedProxyBind(const ScopedProxyBind &) = delete;
  ScopedProxyBind &operator=(const ScopedProxyBind &) = delete;
  ~ScopedProxyBind()
  {
    m_wire->binding->proxyBound(nullptr);
  }

private:
  Wire *m_wire;
};

} // namespace
