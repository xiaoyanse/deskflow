/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#pragma once

#include "client/FileTransferManager.h"
#include "client/FileTransferReporter.h"
#include "client/ServerProxy1_10.h"

#include "../deskflow/FileMessageTestFakes.h"
#include "../deskflow/FileSessionTestFakes.h"

#include <QDir>
#include <QStringList>

#include <cstdint>
#include <map>
#include <string>
#include <type_traits>
#include <vector>

//! Test support code; not part of any shipped library.
namespace deskflow::test {

namespace payload = ::deskflow::ipc;

using client::FileTransferManager;
using client::ManagerDeps;
using client::OpenedFile;
using filetransfer::FileSettings;
using payload::FileTransferState;
using payload::TransferReasons;
using payload::TransferStates;

constexpr uint32_t OfferId = 7;
const std::string Body = "abcde";
//! Longer than the window of one chunk, so a transfer stays on the wire.
const std::string LongBody(9000, 'x');

//! The settings of a computer that takes files unasked.
inline FileSettings enabledSettings()
{
  FileSettings settings;
  settings.enabled = true;
  // absolute on every platform: QDir::tempPath() follows the private TMP of the run
  settings.receiveDir = QDir::tempPath() + "/downloads";
  return settings;
}

//! statesOf lists the states the GUI was told, "id state", for one or two.
inline std::vector<QString> statesOf(const QString &first, const QString &second = QString())
{
  std::vector<QString> texts{first};
  if (!second.isEmpty()) {
    texts.push_back(second);
  }
  return texts;
}

/**
 * @brief FakeProxy has what FileTransferManager needs from a ServerProxy1_10:
 * the gate, the receiver of the parsed messages and the send methods. Like
 * the proxy, it drops a file message while the gate is closed.
 */
class FakeProxy : public RecordingSink
{
public:
  void setFileMessages(ServerProxyFileMessages *messages)
  {
    m_messages = messages;
  }
  void setFileTransferEnabled(bool enabled)
  {
    m_enabled = enabled;
  }
  bool gateIsOpen() const
  {
    return m_enabled;
  }
  ServerProxyFileMessages *receiver() const
  {
    return m_messages;
  }

  /// arrive hands \p msg over the way the proxy would after parsing it.
  template <typename Msg> void arrive(const Msg &msg)
  {
    deliver(&ServerProxyFileMessages::fileOffer, msg);
    deliver(&ServerProxyFileMessages::fileAccept, msg);
    deliver(&ServerProxyFileMessages::fileQuery, msg);
    deliver(&ServerProxyFileMessages::fileList, msg);
    deliver(&ServerProxyFileMessages::windowUpdate, msg);
    deliver(&ServerProxyFileMessages::fileCancel, msg);
    deliver(&ServerProxyFileMessages::fileChunk, msg);
    deliver(&ServerProxyFileMessages::fileAck, msg);
    deliver(&ServerProxyFileMessages::fileDataEnd, msg);
    deliver(&ServerProxyFileMessages::fileResult, msg);
  }

private:
  /// deliver calls \p receive with \p msg when their types match; for every
  /// other type of \p msg it does nothing.
  template <typename Msg, typename Member> void deliver(Member receive, const Msg &msg)
  {
    if constexpr (std::is_same_v<Member, void (ServerProxyFileMessages::*)(const Msg &)>) {
      if (m_enabled && m_messages != nullptr) {
        (m_messages->*receive)(msg);
      }
    }
  }

  ServerProxyFileMessages *m_messages = nullptr;
  bool m_enabled = false;
};

/**
 * @brief ManagerRig is a manager over a fake proxy, with the files in
 * memory, an engine on the calling thread and a clock the test turns. The
 * server is taken for a 1.10 one, which cannot tell a held offer from a
 * refusal, until askKnowingServer() is called.
 */
struct ManagerRig
{
  ManagerRig() : manager(makeDeps(), makeReports())
  {
    disk["C:/tmp/notes.txt"] = Body;
    disk["C:/tmp/long.bin"] = LongBody;
    manager.setPeerName(QStringLiteral("server"));
  }

  ManagerDeps makeDeps()
  {
    ManagerDeps deps;
    deps.sinkFactory = [this](const QString &) { return file.factory(); };
    deps.engineFactory = fakeEngineFactory([this] { return now; });
    deps.clock = [this] { return now; };
    deps.opener = [this](const QString &path) {
      OpenedFile opened;
      const auto found = disk.find(path.toStdString());
      if (found == disk.end()) {
        opened.error = QStringLiteral("No such file");
        return opened;
      }
      opened.open = true;
      opened.size = found->second.size();
      opened.source = sourceOf(found->second);
      return opened;
    };
    return deps;
  }

  client::ManagerReports makeReports()
  {
    client::ManagerReports reports;
    reports.transfer = [this](const FileTransferState &state) { states.push_back(state); };
    reports.targets = [this](const QStringList &targets, const QList<payload::FileTargetPlace> &places) {
      targetLists.push_back(targets);
      targetPlaces.push_back(places);
    };
    reports.receiveRequest = [this](const payload::FileReceiveRequest &request) { asks.push_back(request); };
    reports.receiveResolved = [this](const payload::FileReceiveResolved &end) { resolved.push_back(end); };
    return reports;
  }

  /// connect binds the proxy and pushes the settings of an enabled computer.
  void connect()
  {
    manager.bind(proxy);
    manager.applySettings(enabledSettings());
    targetLists.clear();
    targetPlaces.clear();
  }

  //! receive starts an incoming transfer of \p body and delivers its first chunk.
  void receive(const std::string &body)
  {
    proxy.arrive(offerOf(OfferId, body.size()));
    proxy.arrive(FileChunkMsg{OfferId, 0, body});
  }

  //! askFirst pushes the settings of a computer that asks before it takes.
  void askFirst()
  {
    auto asking = enabledSettings();
    asking.askBeforeReceive = true;
    manager.applySettings(asking);
    asks.clear();
  }

  //! askKnowingServer marks the server as one of 1.11, whose answers tell a
  //! held offer apart from a refusal.
  void askKnowingServer()
  {
    manager.setPeerKnowsAsk(true);
  }

  QString lastState() const
  {
    return states.back().state;
  }
  QString lastError() const
  {
    return states.back().error;
  }

  //! statesOf the GUI, oldest first, as "id state".
  std::vector<QString> stateTexts() const
  {
    std::vector<QString> texts;
    for (const auto &state : states) {
      texts.push_back(QStringLiteral("%1 %2").arg(QString::number(state.id)).arg(state.state));
    }
    return texts;
  }

  double now = 100.0;
  MemoryFile file;
  std::map<std::string, std::string> disk;
  std::vector<FileTransferState> states;
  std::vector<QStringList> targetLists;
  std::vector<QList<payload::FileTargetPlace>> targetPlaces;
  //! asks are the requests to take a file the GUI was asked; resolved is how
  //! each ended without its answer.
  std::vector<payload::FileReceiveRequest> asks;
  std::vector<payload::FileReceiveResolved> resolved;
  FakeProxy proxy;
  FileTransferManager manager;
};

} // namespace deskflow::test
