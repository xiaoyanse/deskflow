/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#pragma once

#include "client/FileTransferConnection.h"
#include "client/FileTransferLedger.h"
#include "deskflow/filetransfer/FileAskGate.h"
#include "client/ServerProxy1_10.h"
#include "client/ServerProxy1_12.h"
#include "deskflow/clipboardpaste/PasteProtocol.h"
#include "deskflow/filetransfer/FileMessageRouter.h"
#include "deskflow/filetransfer/FileMessageSink.h"
#include "deskflow/filetransfer/FileSender.h"
#include "deskflow/filetransfer/FileSettings.h"

#include <QString>

#include <cstdint>
#include <functional>
#include <memory>

namespace deskflow::client {

/**
 * @brief OpenedFile is a local file that was opened for sending; when it is
 * not open, error tells why and nothing else is set.
 */
struct OpenedFile
{
  bool open{false};
  uint64_t size{0};
  filetransfer::ReadCallback source;
  QString error;
};

/**
 * @brief FileOpener opens a local file for sending. It is called before the
 * offer goes out, so a file that cannot be read never reaches the peer.
 */
using FileOpener = std::function<OpenedFile(const QString &path)>;

/**
 * @brief SinkFactoryMaker makes the sink factory that writes into a folder.
 */
using SinkFactoryMaker = std::function<filetransfer::SinkFactory(const QString &dir)>;

/**
 * @brief ManagerDeps is what the manager cannot make on its own: the file
 * system, the worker thread and the clock. Tests replace all of them.
 */
struct ManagerDeps
{
  SinkFactoryMaker sinkFactory;
  filetransfer::SendEngineFactory engineFactory;
  filetransfer::Clock clock;
  FileOpener opener;
};

/**
 * @brief FileTransferManager runs file transfer between this computer and the
 * server it is connected to.
 *
 * It is the receiver of the file messages a ServerProxy1_10 parsed, hands
 * them to the two endpoints of the connection and sends their answers back
 * through the same proxy. The settings are all off until applySettings is
 * called, whatever arrives. A connection is bound after its proxy was built
 * and unbound before the proxy goes away; unbinding ends the transfers that
 * run. The GUI knows every transfer by an id of TransferLedger.
 *
 * The object is used on one thread. The endpoints report inside the calls of
 * this class, and the GUI is told from there too. A report to the GUI never
 * unbinds: the reports are cleared before an unbind ends the transfers.
 */
class FileTransferManager : public filetransfer::FileMessageRouter<ServerProxyFileMessages>
{
public:
  FileTransferManager(ManagerDeps deps, ManagerReports reports);
  FileTransferManager(const FileTransferManager &) = delete;
  FileTransferManager &operator=(const FileTransferManager &) = delete;
  ~FileTransferManager() override;

  /**
   * @brief bind connects the manager to \p proxy, the 1.10 proxy of the
   * connection that was just built, opens the gate of the proxy and applies
   * the settings to the endpoints. A
   * connection that was bound before is unbound first. The proxy must outlive
   * the binding.
   */
  template <typename Proxy> void bind(Proxy &proxy)
  {
    bindConnection(
        std::make_unique<filetransfer::ProxyFileMessageSink<Proxy>>(proxy),
        [&proxy](ServerProxyFileMessages *messages) { proxy.setFileMessages(messages); },
        [&proxy](bool enabled) { proxy.setFileTransferEnabled(enabled); },
        [&proxy](uint16_t seconds) { proxy.sendSwitchPause(SwitchPauseMsg{seconds}); }
    );
    // only the proxy of 1.12 can write a paste request; another one is left out
    m_pasteProxy = dynamic_cast<ServerProxy1_12 *>(&proxy);
  }

  /// unbind detaches from the proxy: a transfer that runs fails, and the
  /// proxy is left with no receiver and its gate closed.
  void unbind();
  bool isBound() const
  {
    return m_connection != nullptr;
  }

  /// applySettings stores the settings and applies them to the bound
  /// connection; it is safe to call before anything is bound.
  void applySettings(const filetransfer::FileSettings &settings);
  const filetransfer::FileSettings &settings() const
  {
    return m_settings;
  }

  /// setEngineFactory replaces the factory the send endpoint takes its engines
  /// from; for an owner that knows the event queue only once it exists.
  void setEngineFactory(filetransfer::SendEngineFactory engineFactory);

  /// setPeerName names the server this computer is connected to; a file is
  /// sent to it by that name.
  void setPeerName(const QString &name);
  /// setPeerKnowsAsk tells whether the server negotiated 1.11 or later, the
  /// only version whose answers tell a held offer apart from a refusal.
  void setPeerKnowsAsk(bool knows);
  /// requestFileTargets tells the GUI the current target list, with the
  /// places known so far, and asks a server of 1.11 where the computers are;
  /// its answer tells the GUI the targets again, with those places.
  void requestFileTargets();

  /// @name Actions of the GUI
  //@{
  /// sendFile offers a local file to the computer named \p target, which is
  /// the server when \p target is empty or its name; another name goes on
  /// the wire for the server to relay. A request that cannot start is
  /// reported as failed at once, under an id of its own.
  void sendFile(const QString &path, const QString &target = QString());
  /// pasteRequest asks the server for the file of \p msg, by the transfer
  /// number this computer made up. A server that negotiated less than 1.12,
  /// or no connection, is told nothing. The answer is nobody's here: nothing
  /// is filed, the one who waits handles it.
  void pasteRequest(const clipboardpaste::PasteRequestMsg &msg);
  /// cancel stops the transfer the GUI knows by \p guiId.
  void cancel(quint32 guiId);
  /// replyFileReceive answers the receive request the GUI knows as \p
  /// guiId. A request that ended meanwhile is dropped with a log line.
  void replyFileReceive(quint32 guiId, bool accept);
  /// setSwitchPause asks the server to pause edge switching for \p seconds,
  /// 0 releases it. It does not depend on the feature switch.
  void setSwitchPause(int seconds);
  //@}

  /// tick advances time for the endpoints; the owner calls it from a timer.
  void tick();

  /// @name Messages of the server that the router leaves to this class
  //@{
  /// fileOffer takes an offer, or holds it until the user agreed while the
  /// settings ask first. Nothing is written before that.
  void fileOffer(const FileOfferMsg &msg) override;
  /// fileCancel ends the transfer the server cancelled, or the receive
  /// request of an offer it withdrew.
  void fileCancel(const FileCancelMsg &msg) override;
  /// fileQuery is not expected on this side: only the server asks for a list.
  void fileQuery(const FileQueryMsg &) override;
  /// fileList is the answer of the server to a query: it says where the
  /// computers are. The targets themselves are known on this side.
  void fileList(const FileListMsg &msg) override;
  /// switchPause is a pause the server asked for. This computer has no edge
  /// of its own to switch, so it is noted and nothing else is done.
  void switchPause(const SwitchPauseMsg &msg) override;
  //@}

private:
  void bindConnection(
      std::unique_ptr<FileMessageSink> out, FileTransferConnection::SetMessages setMessages,
      FileTransferConnection::SetEnabled setEnabled, FileTransferConnection::SendPause sendPause
  );
  /// applyToConnection opens the gate and the endpoints as the settings say.
  void applyToConnection();
  /// installReports wires the reports of the endpoints to this class.
  void installReports();

  /// @name offers held for an answer of the user
  //@{
  /// holdOffer keeps \p msg back and asks the GUI.
  void holdOffer(const FileOfferMsg &msg);
  /// takeOffer hands an offer to the endpoint of the connection.
  void takeOffer(const FileOfferMsg &msg);
  /// rejectAsk answers \p request with the FTAR result \p answer.
  void rejectAsk(const filetransfer::AskRequest &request, uint8_t answer);
  /// resolveAsk ends \p request for the GUI, with the reason \p reason.
  void resolveAsk(const filetransfer::AskRequest &request, const QString &reason);
  /// expireAsks ends the requests whose deadline passed.
  void expireAsks();
  /// dropAsks ends the requests of the connection, which went away.
  void dropAsks();
  //@}

  /// @name The reports of the endpoints
  //@{
  void onReceiveProgress(uint32_t id, uint64_t done, uint64_t total);
  void onReceiveFinished(uint32_t id, const QString &name);
  void onReceiveCancelled(uint32_t id);
  void onReceiveFailed(uint32_t id, filetransfer::FileFailure failure, uint32_t detail);
  void onOfferRefused(uint32_t id, uint8_t answer, const QString &name);
  void onSendProgress(uint32_t id, uint64_t done, uint64_t total);
  void onSendFinished(uint32_t id, const QString &name);
  void onSendCancelled(uint32_t id);
  void onSendAsked(uint32_t id);
  void onSendFailed(uint32_t id, filetransfer::FileFailure failure, uint32_t detail);
  //@}

  ManagerDeps m_deps;
  filetransfer::FileSettings m_settings;
  /// m_sweptReceiveDirs are the receive folders whose remains of dead
  /// transfers were swept: a folder the settings name later is swept too.
  QStringList m_sweptReceiveDirs;
  /// m_switchingOff is set while the endpoints are turned off by the
  /// settings: a transfer they cancel for that reports why.
  bool m_switchingOff = false;
  /// cancelReason is the error of a transfer the settings ended, empty for a
  /// cancel by the user.
  QString cancelReason() const;
  /// reportTargets tells the GUI the targets that can be reached now, with
  /// their places while there are any.
  void reportTargets();

  /// m_asking is set while the endpoint answers an offer whose receive
  /// request ended without a yes; the report it raises is held back, as
  /// the GUI was told by receiveResolved.
  bool m_asking = false;
  QString m_peerName;
  std::unique_ptr<FileTransferConnection> m_connection;
  /// m_places is where the computers of the last list of the server are,
  /// this one included; empty until the server answered with cells.
  QList<payload::FileTargetPlace> m_places;
  /// m_reports tells the GUI what the manager itself has to say; the ledger
  /// holds a copy for the transfer states.
  ManagerReports m_reports;
  TransferLedger m_ledger;
  /// m_ask holds the offers that wait for an answer of the user.
  filetransfer::FileAskGate m_ask;
  /// m_peerKnowsAsk tells whether the server's answers tell a held offer
  /// apart from a refusal; it is so from 1.11 on.
  bool m_peerKnowsAsk = false;
  /// m_pasteProxy is the proxy of the bound connection when it is one of 1.12,
  /// which is the only one that writes a paste request; null otherwise. It is
  /// not owned and lives as long as the binding.
  ServerProxy1_12 *m_pasteProxy = nullptr;
};

} // namespace deskflow::client
