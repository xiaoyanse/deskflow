/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#pragma once

#include "client/FileTransferConnection.h"
#include "client/FileTransferLedger.h"
#include "client/ServerProxy1_10.h"
#include "deskflow/filetransfer/FileMessageRouter.h"
#include "deskflow/filetransfer/FileMessageSink.h"
#include "deskflow/filetransfer/FileSender.h"
#include "deskflow/filetransfer/FileSettings.h"

#include <QString>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>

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

  /// setPeerName names the server this computer is connected to; it is the
  /// only target a file can be sent to from here.
  void setPeerName(const QString &name);
  /// requestFileTargets tells the GUI the current target list.
  void requestFileTargets();

  /// @name Actions of the GUI
  //@{
  /// sendFile offers a local file to the server. A request that cannot start
  /// is reported as failed at once, under an id of its own.
  void sendFile(const QString &path);
  /// cancel stops the transfer the GUI knows by \p guiId.
  void cancel(quint32 guiId);
  /// setSwitchPause asks the server to pause edge switching for \p seconds,
  /// 0 releases it. It does not depend on the feature switch.
  void setSwitchPause(int seconds);
  //@}

  /// tick advances time for the endpoints; the owner calls it from a timer.
  void tick();

  /// @name Messages of the server that the router leaves to this class
  //@{
  /// fileOffer takes an offer, unless this computer asks first: then the
  /// offer is answered with a refusal and nothing is written.
  void fileOffer(const FileOfferMsg &msg) override;
  /// fileQuery is not expected on this side: only the server asks for a list.
  void fileQuery(const FileQueryMsg &) override;
  /// fileList is not expected on this side; the targets are pushed instead.
  void fileList(const FileListMsg &) override;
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
  void onSendFailed(uint32_t id, filetransfer::FileFailure failure, uint32_t detail);
  //@}

  ManagerDeps m_deps;
  filetransfer::FileSettings m_settings;
  /// m_receiveDirSwept keeps the sweep of the remains of dead transfers to
  /// the first enabled settings that resolve a receive folder.
  bool m_receiveDirSwept = false;
  /// m_switchingOff is set while the endpoints are turned off by the
  /// settings: a transfer they cancel for that reports why.
  bool m_switchingOff = false;
  /// cancelReason is the error of a transfer the settings ended, empty for a
  /// cancel by the user.
  QString cancelReason() const;

  /// m_asking is set while an offer is refused on a computer that asks first;
  /// the report of the endpoint that follows is held back by the rate below.
  bool m_asking = false;
  /// m_refusalReportedAt is when the GUI was last told of a refused offer of
  /// this connection; m_refusalsMerged counts those not told since, and
  /// m_refusalMergedLoggedAt is when that count was last written to the log.
  std::optional<double> m_refusalReportedAt;
  std::optional<double> m_refusalMergedLoggedAt;
  uint32_t m_refusalsMerged = 0;
  QString m_peerName;
  std::unique_ptr<FileTransferConnection> m_connection;
  /// m_reports tells the GUI what the manager itself has to say; the ledger
  /// holds a copy for the transfer states.
  ManagerReports m_reports;
  TransferLedger m_ledger;
};

} // namespace deskflow::client
