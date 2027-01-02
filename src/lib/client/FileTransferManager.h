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
#include "deskflow/clipboardpaste/PasteReceiver.h"
#include "deskflow/clipboardpaste/PasteRefTable.h"
#include "deskflow/clipboardpaste/PasteSource.h"
#include "deskflow/clipboardpaste/PasteWaiter.h"
#include "deskflow/ProtocolTypes.h"
#include "deskflow/filetransfer/FileMessageRouter.h"
#include "deskflow/filetransfer/FileMessageSink.h"
#include "deskflow/filetransfer/FileSender.h"
#include "deskflow/filetransfer/FileSettings.h"

#include <QString>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>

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

//! The one connection a client has: the server. A paste always names it.
inline constexpr char kPasteConnection[] = "server";

/**
 * @brief FilePasteWire carries the two paste messages of a connection to its
 * proxy. A connection that negotiated less than 1.12 carries none.
 */
class FilePasteWire
{
public:
  using Request = clipboardpaste::PasteRequestMsg;
  using Refusal = clipboardpaste::PasteInvalidMsg;

  FilePasteWire() = default;
  FilePasteWire(const FilePasteWire &) = delete;
  FilePasteWire &operator=(const FilePasteWire &) = delete;
  virtual ~FilePasteWire() = default;

  //! Asks the peer for a file of a reference
  virtual void sendRequest(const Request &msg) = 0;
  //! Refuses a request of the peer; no transfer is started
  virtual void sendRefusal(const Refusal &msg) = 0;
  //! Whether the connection negotiated 1.12, so that it carries these at all.
  //! Nothing of the paste is done over a wire that does not: a request is
  //! dropped and an offer is an ordinary one.
  virtual bool carries() const
  {
    return true;
  }
  //! Detaches the proxy: it is about to go and must hold no receiver
  virtual void close() {}
  //! Ends the binding whether or not the proxy is still here: what it was
  //! given reaches nothing from here on
  virtual void detach() {}
};

/**
 * @brief ProxyPasteReceiver is what a proxy of 1.12 holds for a binding: it
 * reaches the owner of the binding only while that lasts. The proxy keeps it
 * alive itself, so an owner that goes, or binds another proxy, without a word
 * to this one is not reached through it any more.
 */
class ProxyPasteReceiver final : public clipboardpaste::ServerProxyPasteMessages
{
public:
  using Request = clipboardpaste::PasteRequestMsg;
  using Refusal = clipboardpaste::PasteInvalidMsg;

  ProxyPasteReceiver(std::function<void(const Request &)> request, std::function<void(const Refusal &)> invalid)
      : m_request(std::move(request)),
        m_invalid(std::move(invalid))
  {
  }
  ProxyPasteReceiver(const ProxyPasteReceiver &) = delete;
  ProxyPasteReceiver &operator=(const ProxyPasteReceiver &) = delete;
  ~ProxyPasteReceiver() override = default;

  void pasteInvalid(const Refusal &msg) override
  {
    if (m_invalid) {
      m_invalid(msg);
    }
  }
  void pasteRequest(const Request &msg) const
  {
    if (m_request) {
      m_request(msg);
    }
  }
  //! Makes the receiver inert; a message that still arrives is dropped
  void detach()
  {
    m_request = nullptr;
    m_invalid = nullptr;
  }

private:
  std::function<void(const Request &)> m_request;
  std::function<void(const Refusal &)> m_invalid;
};

//! FilePasteWire over the \p proxy of a connection; empty unless it is one of
//! 1.12. What the proxy really is is taken once, at the binding, while the
//! proxy is alive: a wire that was made through the type of 1.10 still
//! carries the paste of a proxy of 1.12.
template <typename Proxy> class ProxyPasteWire final : public FilePasteWire
{
public:
  ProxyPasteWire(
      Proxy &proxy, std::function<void(const Request &)> request, std::function<void(const Refusal &)> invalid
  )
      : m_paste(dynamic_cast<ServerProxy1_12 *>(&proxy))
  {
    if (m_paste != nullptr) {
      m_receiver = std::make_shared<ProxyPasteReceiver>(std::move(request), std::move(invalid));
      m_paste->holdPasteMessages(m_receiver);
      m_paste->setPasteRequestHandler([receiver = m_receiver](const Request &msg) { receiver->pasteRequest(msg); });
    }
  }

  bool carries() const override
  {
    return m_paste != nullptr;
  }

  void sendRequest(const Request &msg) override
  {
    if (m_paste != nullptr) {
      m_paste->sendPasteRequest(msg);
    }
  }

  void sendRefusal(const Refusal &msg) override
  {
    if (m_paste != nullptr) {
      m_paste->sendPasteInvalid(msg);
    }
  }

  //! Detaches the proxy: it is about to go and must hold no receiver. Only
  //! for a proxy that is still alive; the caller answers for that.
  void close() override
  {
    if (m_paste != nullptr) {
      m_paste->setPasteMessages(nullptr);
      m_paste->setPasteRequestHandler(nullptr);
    }
  }

  //! The proxy may be gone or still here: its receiver reaches nothing now
  void detach() override
  {
    if (m_receiver) {
      m_receiver->detach();
    }
  }

private:
  ServerProxy1_12 *m_paste;
  std::shared_ptr<ProxyPasteReceiver> m_receiver;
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
class FileTransferManager : public filetransfer::FileMessageRouter<ServerProxyFileMessages>,
                            public clipboardpaste::ServerProxyPasteMessages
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
    // The proxy tells the handshake complete; the query for the places waits
    // for it, as the server would read a file message before then as a broken
    // answer to its hello.
    std::function<void()> forgetHandshake;
    // A ServerProxy may be gone before the binding ends, as when its owner
    // goes first: what touches it again checks its token first. A proxy that
    // is not a ServerProxy, as in tests, is reached as it was.
    const auto whileAlive = [&](auto work) {
      if constexpr (std::is_base_of_v<ServerProxy, Proxy>) {
        return [alive = proxy.aliveToken(), work](auto &&...args) {
          if (const auto keep = alive.lock()) {
            work(std::forward<decltype(args)>(args)...);
          }
        };
      } else {
        return work;
      }
    };
    if constexpr (std::is_base_of_v<ServerProxy, Proxy>) {
      proxy.setHandshakeCompleteHandler([this] { handshakeComplete(); });
      forgetHandshake = whileAlive([&proxy] { proxy.setHandshakeCompleteHandler(nullptr); });
    }
    bindConnection(
        std::make_unique<filetransfer::ProxyFileMessageSink<Proxy>>(proxy),
        whileAlive([&proxy](ServerProxyFileMessages *messages) { proxy.setFileMessages(messages); }),
        whileAlive([&proxy](bool enabled) { proxy.setFileTransferEnabled(enabled); }),
        [&proxy](uint16_t seconds) { proxy.sendSwitchPause(SwitchPauseMsg{seconds}); }, std::move(forgetHandshake)
    );
    // only the proxy of 1.12 carries the paste messages; another one is left
    // out. Whether this connection carries them is what the proxy really is,
    // decided at runtime: the binding of a connection reaches this through the
    // type of 1.10, so a check of the static type would leave a proxy of 1.12
    // without a receiver of its paste.
    m_pasteWire = std::make_unique<ProxyPasteWire<Proxy>>(
        proxy, [this](const clipboardpaste::PasteRequestMsg &msg) { onPasteRequest(msg); },
        [this](const clipboardpaste::PasteInvalidMsg &msg) { pasteInvalid(msg); }
    );
  }

  /**
   * @brief setPasteWire hands over the paste messages of the bound connection
   * another way than bind(); for an owner whose proxy is reached through its
   * own sink. Call it after bind(), as bind() brings the wire of the proxy.
   */
  void setPasteWire(std::unique_ptr<FilePasteWire> wire)
  {
    if (m_pasteWire) {
      m_pasteWire->close();
    }
    m_pasteWire = std::move(wire);
  }

  /// unbind detaches from the proxy: a transfer that runs fails, and the
  /// proxy is left with no receiver and its gate closed. The registration of
  /// the paste is taken out of the proxy only when \p proxyIsLive tells that
  /// it is still alive, as it is on the unbind of a connection that ends: an
  /// unbind that follows the proxy in death must not touch it. What a proxy
  /// that was not told still holds reaches nothing from here on.
  void unbind(bool proxyIsLive = false);
  bool isBound() const
  {
    return m_connection != nullptr;
  }

  /// applySettings stores the settings and applies them to the bound
  /// connection; it is safe to call before anything is bound.
  void applySettings(const filetransfer::FileSettings &settings);

  /// @name Paste-to-send-files
  //@{
  /// pasteSource registers what was copied here, for a paste on the server.
  /// It is the same table that onPasteRequest() answers from.
  clipboardpaste::PasteSource &pasteSource()
  {
    return *m_pasteSource;
  }
  /// setPasteClipboardReader names how the bytes of the file reference on the
  /// local clipboard are read; without one a paste here starts nothing.
  void setPasteClipboardReader(clipboardpaste::PasteReceiver::RefBytesReader read)
  {
    m_pasteReadRefBytes = std::move(read);
  }
  /// setPasteLocalSource tells whether this computer owns the clipboard: then
  /// its own copy is pasted, and no request goes out.
  void setPasteLocalSource(clipboardpaste::PasteReceiver::LocalSource isLocalSource)
  {
    m_pasteIsLocalSource = std::move(isLocalSource);
  }
  /// pasteKeyDown sees a key of the local user: the key itself is never taken.
  /// It answers whether the key started a paste; any other key ends a paste
  /// that waits.
  bool pasteKeyDown(KeyID keyId, KeyModifierMask mask);
  /// setPasteClock names the clock of the paste wait, in milliseconds; the
  /// steady clock of this computer unless one is set. It never goes back.
  void setPasteClock(std::function<uint64_t()> clock)
  {
    m_pasteClock = std::move(clock);
  }
  /// pasteKeyUp notes that \p keyId went up: a later press of it is a new one.
  void pasteKeyUp(KeyID keyId);
  /// onPasteRequest answers the request of the server for a file copied here:
  /// the transfer starts under the number the request gave, or the request is
  /// refused with its reason. Nothing happens while the feature is off here.
  void onPasteRequest(const clipboardpaste::PasteRequestMsg &msg);
  /// pasteInvalid is the refusal of the server to a request of this computer.
  void pasteInvalid(const clipboardpaste::PasteInvalidMsg &msg) override;
  //@}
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
  /// handshakeComplete tells that the handshake with the server is over. The
  /// query for the places is held back until then: written sooner, the server
  /// reads it in place of the answer to its hello and refuses the connection.
  void handshakeComplete();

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
      FileTransferConnection::SetEnabled setEnabled, FileTransferConnection::SendPause sendPause,
      std::function<void()> forgetHandshake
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

  /// @name The paste on this computer
  //@{
  /// onPasteResult files the end of one pasted file that no transfer reports.
  void onPasteResult(const clipboardpaste::PasteResult &result);
  /// readPasteRef is the reader of the waiter: it keeps the names of the
  /// reference for the reports.
  std::string readPasteRef();
  /// sendPasteRequest is the sink of the waiter.
  void sendPasteRequest(const std::string &connection, const clipboardpaste::PasteRequestMsg &msg);
  /// nextPasteId makes up the wire number of a request; never 0.
  uint32_t nextPasteId();
  /// pasteSwitchedOff forgets the copy and ends the paste that waits (S4).
  void pasteSwitchedOff();
  /// advancePasteClock tells the waiter the time of \p m_pasteClock, or of
  /// the steady clock, unless the clock went back.
  void advancePasteClock();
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
  /// m_handshakeDone is set once the handshake of the bound connection is
  /// over; no file message is written on the wire before it.
  bool m_handshakeDone = false;
  /// m_forgetHandshake takes the handler of the handshake complete off the
  /// proxy when the binding goes; empty for a proxy without one.
  std::function<void()> m_forgetHandshake;
  /// m_pasteProxy is the proxy of the bound connection when it is one of 1.12,
  /// which is the only one that writes a paste request; null otherwise. It is
  /// not owned and lives as long as the binding.
  std::unique_ptr<FilePasteWire> m_pasteWire;

  /// @name The paste on this computer
  //@{
  //! m_pasteTable is the copy that can be pasted next; it is memory only
  std::unique_ptr<clipboardpaste::PasteRefTable> m_pasteTable;
  std::unique_ptr<clipboardpaste::PasteSource> m_pasteSource;
  clipboardpaste::PasteWaiter m_pasteWaiter;
  clipboardpaste::PasteReceiver m_pasteReceiver;
  clipboardpaste::PasteReceiver::RefBytesReader m_pasteReadRefBytes;
  clipboardpaste::PasteReceiver::LocalSource m_pasteIsLocalSource;
  //! m_pasteRef is the reference of the last paste key, for the names it holds
  std::optional<clipboardpaste::FileRef> m_pasteRef;
  //! m_pasteNames are the files asked for, by the number of the request
  std::map<uint32_t, QString> m_pasteNames;
  std::function<uint64_t()> m_pasteClock;
  //! m_pasteNowMs is what the waiter was told last; the clock never goes back
  uint64_t m_pasteNowMs = 0;
  //! m_pasteNextId is the number the last request went out with, or 0 before
  //! one did; the next one asks above it and above everything answered here
  uint32_t m_pasteNextId = 0;
  //@}
};

} // namespace deskflow::client
