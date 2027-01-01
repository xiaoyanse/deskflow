/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#pragma once

#include "FileSessionTestFakes.h"
#include "deskflow/filetransfer/FileSessionTypes.h"
#include "server/ServerFileTransferManager.h"

#include <QString>

#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

//! Test support code; not part of any shipped library.
namespace deskflow::test {

namespace server = ::deskflow::server;
namespace payload = ::deskflow::ipc;
using filetransfer::ReceiverSink;

/**
 * @brief TestFilePeerPort is the connection of a peer without a proxy: it
 * notes whether the router is attached and keeps everything this end sends.
 */
class TestFilePeerPort : public server::FilePeerPort
{
public:
  void attach(ClientProxyFileMessages &receiver) override
  {
    attached = true;
    router = &receiver;
  }

  void detach() override
  {
    attached = false;
    router = nullptr;
  }

  FileMessageSink &out() override
  {
    return sink;
  }

  // the messages of a paste go out only when the test says the connection
  // carries them; each one is kept
  bool pasteRequest(const ::deskflow::clipboardpaste::PasteRequestMsg &msg) override
  {
    if (!carriesPaste) {
      return false;
    }
    pasteRequests.push_back(msg);
    return true;
  }

  bool pasteInvalid(const ::deskflow::clipboardpaste::PasteInvalidMsg &msg) override
  {
    if (!carriesPaste) {
      return false;
    }
    pasteRefusals.push_back(msg);
    return true;
  }

  RecordingSink sink;
  bool carriesPaste = false;
  std::vector<::deskflow::clipboardpaste::PasteRequestMsg> pasteRequests;
  std::vector<::deskflow::clipboardpaste::PasteInvalidMsg> pasteRefusals;
  ClientProxyFileMessages *router = nullptr;
  bool attached = false;
};

/**
 * @brief KeptPort hands a test port to the manager without giving it up: the
 * manager owns the KeptPort, the test keeps the TestFilePeerPort and may read
 * it after the peer was removed.
 */
class KeptPort : public server::FilePeerPort
{
public:
  explicit KeptPort(std::shared_ptr<TestFilePeerPort> port) : m_port(std::move(port))
  {
    // do nothing
  }

  void attach(ClientProxyFileMessages &receiver) override
  {
    m_port->attach(receiver);
  }
  void detach() override
  {
    m_port->detach();
  }
  FileMessageSink &out() override
  {
    return m_port->out();
  }

  // the messages of a paste reach the port the test reads
  bool pasteRequest(const ::deskflow::clipboardpaste::PasteRequestMsg &msg) override
  {
    return m_port->pasteRequest(msg);
  }
  bool pasteInvalid(const ::deskflow::clipboardpaste::PasteInvalidMsg &msg) override
  {
    return m_port->pasteInvalid(msg);
  }

private:
  std::shared_ptr<TestFilePeerPort> m_port;
};

/**
 * @brief ManagerWorld is a manager on everything it takes from its owner, with
 * files in memory and a clock the test turns. The receive folder is one
 * folder in memory: what landed is kept by name, a temp file that was dropped
 * is counted. Every report to the GUI is one line in gui: "ask id name size
 * source" for a request to take a file and "resolved id reason" for its end.
 */
struct ManagerWorld
{
  ManagerWorld();

  server::ServerFileEnvironment environment();
  ReceiverSink sink();
  std::optional<server::OpenedFile> open(const QString &path);

  //! connect adds a peer called @p name that negotiated @p minor. The port
  //! stays readable after the peer is removed.
  TestFilePeerPort *connect(const void *key, const QString &name, int minor = 10);
  //! asks is how many requests to take a file wait for an answer.
  size_t asks() const;
  //! enable turns the feature on, with a receive folder and a limit.
  void enable(int maxSizeMb = filetransfer::kMaxSizeMbDefault, bool ask = false);

  double now = 100.0;
  uint32_t sides = 0;
  size_t factories = 0;
  size_t engines = 0;
  size_t discards = 0;
  std::set<std::string> landed;
  std::map<std::string, std::string> contents;
  std::map<QString, std::string> files;
  std::vector<double> pauses;
  std::vector<std::string> gui;
  /// guiStates is every state the GUI was told, whole; the lines of gui are
  /// the text of the parts that are not empty.
  std::vector<payload::FileTransferState> guiStates;
  /// layout is what the manager is told of the layout: a computer that is
  /// asked for and named here gets that place.
  QList<payload::FileTargetPlace> layout;
  /// guiPlaces is what came with every "targets" line of gui, in that order.
  std::vector<QList<payload::FileTargetPlace>> guiPlaces;
  std::unique_ptr<server::ServerFileTransferManager> manager;
  std::vector<std::shared_ptr<TestFilePeerPort>> ports;

  int a = 0;
  int b = 0;
  int c = 0;
  TestFilePeerPort *portA = nullptr;
  TestFilePeerPort *portB = nullptr;
  TestFilePeerPort *portC = nullptr;
};

/**
 * @brief receiveAll hands a whole file to the peer's router as the proxy
 * would, in two chunks, and ends the data.
 */
inline void receiveAll(ClientProxyFileMessages &messages, uint32_t id, const std::string &body)
{
  messages.fileOffer(offerOf(id, body.size()));
  const auto half = static_cast<uint32_t>(body.size() / 2);
  messages.fileChunk(filetransfer::FileChunkMsg{id, 0, body.substr(0, half)});
  messages.fileChunk(filetransfer::FileChunkMsg{id, 1, body.substr(half)});
  messages.fileDataEnd(endOf(id, 2, body));
}

} // namespace deskflow::test
