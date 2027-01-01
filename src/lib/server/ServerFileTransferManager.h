/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "common/IpcPayload.h"
#include "deskflow/filetransfer/FileAskGate.h"
#include "deskflow/filetransfer/FileReceiveEndpoint.h"
#include "deskflow/filetransfer/FileSendEndpoint.h"
#include "deskflow/KeyTypes.h"
#include "deskflow/clipboardpaste/PasteFileRef.h"
#include "deskflow/clipboardpaste/PasteProtocol.h"
#include "deskflow/clipboardpaste/PasteReceiver.h"
#include "deskflow/clipboardpaste/PasteRefTable.h"
#include "deskflow/filetransfer/FileSettings.h"
#include "server/ClientProxy1_10.h"
#include "server/ServerFileRelay.h"

#include <QString>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <tuple>
#include <utility>
#include <vector>

namespace deskflow::clipboardpaste {
class PasteSource;
}

//! Where the file transfer of the primary computer meets the outside world.
namespace deskflow::server {

namespace proto = ::deskflow::filetransfer;
namespace payload = ::deskflow::ipc;
namespace paste = ::deskflow::clipboardpaste;

/**
 * @brief FilePeerPort is the connection of one peer, as the owner of the proxy
 * provides it: the proxy itself is not named here, so the manager can be
 * driven without one. The port is owned by the manager once it is handed over.
 */
class FilePeerPort
{
public:
  FilePeerPort() = default;
  FilePeerPort(const FilePeerPort &) = delete;
  FilePeerPort(FilePeerPort &&) = delete;
  virtual ~FilePeerPort() = default;

  FilePeerPort &operator=(const FilePeerPort &) = delete;
  FilePeerPort &operator=(FilePeerPort &&) = delete;

  /// attach hands \p router over as the receiver of parsed file messages and
  /// opens the gate of the proxy, whether or not the feature is on.
  virtual void attach(ClientProxyFileMessages &router) = 0;
  /// detach takes the receiver back and closes the gate; called before the
  /// router goes away.
  virtual void detach() = 0;
  /// out is where the messages of this end go; it lives as long as the port.
  virtual proto::FileMessageSink &out() = 0;

  /// @name the messages of a paste, which only a 1.12 connection carries
  /// Each answers whether the message went out; a port of another connection,
  /// or one that carries nothing of a paste, writes nothing.
  //@{
  virtual bool pasteRequest(const paste::PasteRequestMsg &)
  {
    return false;
  }
  virtual bool pasteInvalid(const paste::PasteInvalidMsg &)
  {
    return false;
  }
  //@}
};

/**
 * @brief OpenedFile is a local file ready to be offered: its length and the
 * callback that reads it. A file that is not regular or cannot be read gives
 * std::nullopt.
 */
struct OpenedFile
{
  uint64_t size = 0;
  proto::ReadCallback source;
};

/**
 * @brief GuiReports is how the manager tells the GUI of this computer what
 * happened. A report that is not set is not made.
 */
struct GuiReports
{
  std::function<void(const payload::FileTransferState &state)> transfer;
  std::function<void(const payload::FileTargets &targets)> targets;
  std::function<void(const payload::SwitchPauseState &state)> pause;
  /// receiveRequest asks the user to take a file; receiveResolved ends
  /// such a request that ended without the user's answer.
  std::function<void(const payload::FileReceiveRequest &request)> receiveRequest;
  std::function<void(const payload::FileReceiveResolved &resolved)> receiveResolved;
};

/**
 * @brief ServerFileEnvironment holds what the manager takes from its owner.
 * Nothing here is set in a default-constructed environment, which leaves the
 * manager able to refuse offers and nothing more.
 */
struct ServerFileEnvironment
{
  using SinkFactories = std::function<proto::SinkFactory(const QString &receiveDir)>;
  using SourceOpeners = std::function<std::optional<OpenedFile>(const QString &path)>;

  /// clock tells the seconds of a monotonic clock to both endpoints.
  proto::Clock clock = proto::steadyNow;
  /// sinkFactory makes the sink factory for a configured receive folder; a
  /// null result makes every accepted offer fail as out of space.
  SinkFactories sinkFactory;
  /// engineFactory makes the send engine of a transfer.
  proto::SendEngineFactory engineFactory;
  /// openSource opens a local file for sending.
  SourceOpeners openSource;
  /// neighbourSides tells the sides of the primary that have a neighbour, as
  /// DirectionMask bits, whether or not switching is paused.
  std::function<uint32_t()> neighbourSides;
  /// placesOf gives the place in the layout of each computer named that has
  /// one, under the name it was given; one without a place is left out. A
  /// callback that is not set knows no layout. Same thread as the manager.
  std::function<QList<payload::FileTargetPlace>(const QStringList &names)> placesOf;
  /// localPlacesOf is for local GUI reports only, and may include non-target places.
  std::function<QList<payload::FileTargetPlace>(const QStringList &targets)> localPlacesOf;
  /// setSwitchPaused pauses edge switching for a number of seconds; zero or
  /// less releases it at once. Same thread as the manager.
  std::function<void(double seconds)> setSwitchPaused;
  /// gui receives what the GUI of this computer is told.
  GuiReports gui;
  /// @name what a paste of the local user reads of the cached clipboards
  /// Neither is set in a default-constructed environment, which leaves every
  /// paste to the applications. Same thread as the manager.
  //@{
  /// clipboardReference gives the bytes of the file reference of the cached
  /// clipboard \p id; empty when it holds none.
  std::function<std::string(ClipboardID id)> clipboardReference;
  /// clipboardOwner gives the name of the computer that owns the cached
  /// clipboard \p id: the primary itself, or the connection of a secondary.
  std::function<std::string(ClipboardID id)> clipboardOwner;
  //@}
};

class ServerFilePeer;

//! How often one peer's offers refused because the feature is off are
//! reported to the GUI.
constexpr double kPolicyRefusalReportSeconds = 1.0;
//! The minor version from which a peer knows the answers of the ask flow.
constexpr int kAskMinorVersion = 11;

/**
 * @brief ServerFileTransferManager runs file transfer on the primary: it owns
 * the endpoints of every peer that speaks 1.10, answers the target list, sends
 * local files and lands the files the peers send.
 *
 * Every peer is one connection, known by an opaque key that must not be
 * reused while the peer is known to the manager: the pointer of its proxy.
 * Names are looked up, never used as keys, because a new connection may take
 * the name of an old one before the old one is gone.
 *
 * The manager is used on one thread, the event thread of the server, and
 * calls back on that thread. Nothing is on until settings arrive; then the
 * settings are applied to every peer, and to each peer that connects later.
 * The gate of a bound proxy is open from the binding on, so a peer is answered
 * at once while the feature is off: an empty list, a refusal. The switch
 * pause of a peer is honoured whether or not the feature is on.
 *
 * The numbers reported to the GUI are the manager's own, one per transfer,
 * because wire numbers repeat on every connection and in both directions.
 *
 * An offer a peer makes for another peer is relayed to that peer by
 * ServerFileRelay, message by message. Nothing of it is written here and the
 * GUI of this computer is told nothing; it needs the feature to be on no
 * more than a switch pause does.
 *
 * An offer for this computer that arrives while the settings ask first is
 * held by FileAskGate: the GUI of this computer is asked, and the offer
 * goes to the endpoint only once the user agreed. Nobody's answer by the
 * deadline, a cancel of the sender or the connection going away ends the
 * request, and the offer is then refused.
 */
class ServerFileTransferManager
{
public:
  /**
   * @param primaryName is the name of this computer as the GUI knows it.
   */
  ServerFileTransferManager(QString primaryName, ServerFileEnvironment environment = {});
  ServerFileTransferManager(const ServerFileTransferManager &) = delete;
  ServerFileTransferManager &operator=(const ServerFileTransferManager &) = delete;
  ~ServerFileTransferManager();

  /// @name peers
  //@{
  /**
   * @brief addPeer notes a peer that connected. \p key is the proxy, \p name
   * its canonical name and \p minorVersion the minor version it negotiated.
   * \p port is taken only for 1.10 and later; for an older peer it is null
   * and the peer is known by name alone. A key that is known is ignored.
   */
  void addPeer(const void *key, const QString &name, int minorVersion, std::unique_ptr<FilePeerPort> port);
  /// removePeer forgets a peer: its transfers end without a message to the
  /// peer, and a switch pause it asked for is released.
  void removePeer(const void *key);
  /// removeAllPeers forgets every peer at once, as when the owner goes away.
  void removeAllPeers();
  /// peerMessages is the receiver of the parsed file messages of a bound
  /// peer, or null. The pointer is valid until removePeer.
  ClientProxyFileMessages *peerMessages(const void *key) const;
  /// peerPasteMessages is where the paste requests of the bound peer \p key
  /// go, or null for a peer that has no endpoints. The pointer is valid until
  /// removePeer.
  paste::ClientProxyPasteMessages *peerPasteMessages(const void *key) const;
  /// peerNames lists the known peers in the order they connected.
  QStringList peerNames() const;
  //@}

  /// @name the GUI of this computer
  //@{
  /// applySettings stores the settings and applies them to every peer.
  void applySettings(const proto::FileSettings &settings);
  /// isEnabled tells whether the feature is on.
  bool isEnabled() const;

  /// settings is what the core holds: what the GUI pushed, or the startup seed.
  const proto::FileSettings &settings() const
  {
    return m_settings;
  }
  /// relayedCount is how many transfers are being relayed through this
  /// computer right now.
  size_t relayedCount() const
  {
    return m_relay->size();
  }
  /**
   * @brief sendFile offers the local file at \p path to the computer named
   * \p target. A request that cannot start is reported as failed and leaves
   * nothing on the wire.
   * @return false when the request did not start.
   */
  bool sendFile(const QString &target, const QString &path);
  /// cancel ends the transfer the GUI knows as \p id, whichever direction.
  void cancel(quint32 id);
  /// replyFileReceive answers the receive request the GUI knows as \p id.
  /// A request that ended meanwhile is dropped with a log line.
  void replyFileReceive(quint32 id, bool accept);
  /// requestTargets answers the GUI with the computers a file can go to.
  void requestTargets();
  /// setSwitchPause applies the pause the GUI asked for; 0 releases it.
  void setSwitchPause(int seconds);
  //@}

  /// @name peers
  //@{
  /// answerQuery sends the peer \p key the list of computers a file can go
  /// to. A peer below 1.10, or one the manager does not know, gets nothing.
  void answerQuery(const void *key);

  /// addCells puts into \p list where the computers of its names are, and
  /// where the peer itself is; on 1.11 only, as an older peer reads no cells.
  void addCells(ServerFilePeer &peer, const QStringList &names, proto::FileListMsg &list);
  /// applyPeerPause applies a switch pause the peer \p key asked for.
  void applyPeerPause(const void *key, uint16_t leaseSeconds);
  //@}

  /// tick advances time: it lets the endpoints check their timeouts, moves
  /// the clock of a paste that waits, and counts down the switch pause. The
  /// owner calls it about once a second.
  void tick();

  /// @name the paste-to-send-files feature of the primary
  /// Nothing of it is on before setPasteSource(); the switch of the feature is
  /// read each time, so nothing is cached about it.
  //@{
  /// setPasteSource makes \p source answer the paste requests of the peers.
  /// It is not owned and must live until the manager goes or another is set.
  void setPasteSource(paste::PasteSource *source);

  /// onPasteRequest answers a request the peer \p key made: the file is sent
  /// under the number the request gave, or the request is refused on the wire.
  /// Nothing happens unless both switches are on and the peer speaks 1.12.
  void onPasteRequest(const void *key, const paste::PasteRequestMsg &msg);

  /// onPasteInvalid hands over the refusal the peer \p key sent to a paste of
  /// this computer.
  void onPasteInvalid(const void *key, const paste::PasteInvalidMsg &msg);

  /// noteLocalKey tells of a key of the local user, going down or up. A paste
  /// key that goes down may start a paste; the key itself is never taken.
  void noteLocalKey(KeyID keyId, KeyModifierMask mask, bool down);

  /// pasteFeatureOff ends a paste that waits or runs, for the switch going off
  void pasteFeatureOff();

  /// Whether a paste of this computer waits for the source or for the file
  bool isPasteWaiting() const;
  //@}


  /// isSwitchPaused tells whether the manager holds a switch pause, and for
  /// how many more seconds at most.
  payload::SwitchPauseState switchPauseState() const;
  /// clock is the clock of the endpoints.
  proto::Clock clock() const
  {
    return m_env.clock;
  }

private:
  friend class ServerFilePeer;

  /// @name what a peer reports; the wire id is that of the connection
  //@{
  void reportProgress(const void *key, bool sending, uint32_t wireId, uint64_t done, uint64_t total);
  void reportFinished(const void *key, bool sending, uint32_t wireId, const QString &name);
  void reportCancelled(const void *key, bool sending, uint32_t wireId);
  void reportFailed(const void *key, bool sending, uint32_t wireId, proto::FileFailure failure, uint32_t detail);
  /// reportAsked notes that the peer is asking its user about the offer.
  void reportAsked(const void *key, uint32_t wireId);
  void reportRefused(const void *key, uint32_t wireId, uint8_t answer, const QString &name, bool asked);
  //@}

  /// onPeerOffer answers an offer the peer sent, or relays it when it is
  /// for another peer.
  void onPeerOffer(const void *key, const proto::FileOfferMsg &msg);

  /// @name offers held for an answer of the user
  //@{
  /// holdOffer keeps the offer \p msg of \p peer back and asks the GUI.
  void holdOffer(ServerFilePeer &peer, const proto::FileOfferMsg &msg);
  /// takeOffer hands a held offer to the endpoint of its connection.
  void takeOffer(const void *key, const proto::FileOfferMsg &msg);
  /// takeCancel ends the request of the offer \p wireId the peer cancelled.
  /// @return false when no request of that offer waits.
  bool takeCancel(const void *key, uint32_t wireId);
  /// dropAsksOf ends the requests that came on \p key: the connection went.
  void dropAsksOf(const void *key);
  /// expireAsks ends the requests whose deadline passed.
  void expireAsks();
  /// resolveAsk ends \p request for the GUI, with the reason \p reason.
  void resolveAsk(const proto::AskRequest &request, const QString &reason);
  /// endAsk refuses \p request on the wire with \p answer, as the version
  /// of the peer takes it, and ends it for the GUI with \p reason. A peer
  /// that is gone is told nothing.
  void endAsk(const proto::AskRequest &request, uint8_t answer, const QString &reason);
  //@}

  /// @name the paste of the local user
  //@{
  /// pasteCarried tells whether the peer \p key may speak of a paste: known,
  /// on 1.12, with the feature on here and its file transfer on
  bool pasteCarried(const void *key) const;
  /// isPasteOffer tells whether the offer \p msg of the peer \p key is the
  /// very file a paste of this computer asked for, to be taken without asking
  bool isPasteOffer(const void *key, const proto::FileOfferMsg &msg);
  /// refusePaste answers the request \p msg of the peer \p key with \p reason
  void refusePaste(const void *key, const paste::PasteRequestMsg &msg, paste::PasteRefusal reason);
  /// reportPasteResult tells the GUI of this computer how a pasted file ended,
  /// unless the transfer itself already tells it
  void reportPasteResult(const paste::PasteResult &result);
  /// advancePasteClock tells the waiter of a paste the time in milliseconds,
  /// when the clock did not go back
  void advancePasteClock();
  /// pasteConnection is the connection a paste of this computer goes to: the
  /// secondary that owns the clipboard, when it carries the messages
  std::string pasteConnection() const;
  /// sendPasteRequest writes one paste request to the connection \p connection
  void sendPasteRequest(const std::string &connection, const paste::PasteRequestMsg &request);
  /// nextPasteId makes up the number of the next paste request on \p connection:
  /// above everything answered there and the last request of it, and under the
  /// numbers of this computer's offers; 0 when no number is left, so that no
  /// request goes out
  uint32_t nextPasteId(const std::string &connection);
  //@}

  /// @name transfers relayed through this computer
  //@{
  /// relayOffer answers the offer \p msg that \p source made for another
  /// computer: it goes on to that computer, or is refused here.
  void relayOffer(ServerFilePeer &source, const proto::FileOfferMsg &msg);
  /// relayMessage hands a message of \p key to the relays.
  /// @return false when no relayed transfer is its, so the endpoints take it.
  bool relayMessage(const void *key, const RelayMessage &msg) const;
  /// outlet is where the relays write to the peer \p key; null when it is gone.
  proto::FileMessageSink *outlet(const void *key) const;
  //@}

  /// peer is the peer of \p key, or null.
  ServerFilePeer *peer(const void *key) const;
  /// peerNamed is the peer called \p name, exactly or apart from the case.
  ServerFilePeer *peerNamed(const QString &name) const;
  /// applySettings applies the stored settings to one peer.
  void applySettings(ServerFilePeer &peer) const;
  /// sweepReceiveDirOnce removes the remains of transfers that died with the
  /// core, once for every receive folder the enabled settings name.
  void sweepReceiveDirOnce();
  /// tell reports one transfer to the GUI under \p id. The peer, the path and
  /// the role say which computer and local file it is about and in which
  /// direction it ran; the GUI of a version before them reads a report
  /// without the three as it always did.
  void tell(
      quint32 id, const QString &state, uint64_t done, uint64_t total, const QString &error, const QString &name,
      const QString &peer = {}, const QString &path = {}, const QString &role = {}
  ) const;
  /// collect appends the computers a file can go to, leaving out \p requester.
  void collect(const void *requester, QStringList &names, size_t limit) const;
  /// track is the GUI number of a report: that of the transfer in progress
  /// when \p wireId is its wire number, else a new one. A report that ends
  /// a transfer forgets the number.
  quint32
  track(const void *key, bool sending, uint32_t wireId, bool terminal, uint64_t total, uint64_t *knownSize = nullptr);
  /// failAtOnce reports a request that could not start, under a new number.
  /// The peer and the path are what the GUI knows of the file it asked for.
  void failAtOnce(const QString &reason, const QString &peer, const QString &path);
  /// startSend files a send that the endpoint of \p peer took under the wire
  /// number \p transferId, of \p size bytes read from \p path, and tells the
  /// GUI that it started. Called only once the offer went out.
  void startSend(ServerFilePeer &peer, const QString &path, uint32_t transferId, uint64_t size);
  /// pause applies the stored pause to the server.
  void pause(double seconds) const;
  /// releaseSwitchPause ends the pause and tells the GUI.
  void releaseSwitchPause();

  const QString m_primaryName;
  const ServerFileEnvironment m_env;
  proto::FileSettings m_settings;
  /// m_sweptReceiveDirs are the receive folders whose remains of dead
  /// transfers were swept: a folder the settings name later is swept too.
  std::set<QString> m_sweptReceiveDirs;
  /// m_ask holds the offers that wait for an answer of the user.
  proto::FileAskGate m_ask;
  /// m_peers by key; m_order has the keys in the order they connected.
  std::map<const void *, std::unique_ptr<ServerFilePeer>> m_peers;
  std::vector<const void *> m_order;
  /// m_transfers maps the number the GUI knows to the transfer behind it.
  std::map<quint32, std::tuple<const void *, bool, uint32_t>> m_transfers;
  /// m_current is the transfer in progress per connection and direction: the
  /// key of the peer and whether it is a send, to the GUI number, the wire id
  /// and the size offered.
  std::map<std::pair<const void *, bool>, std::tuple<quint32, uint32_t, uint64_t>> m_current;
  /// m_paths is the local file of the transfer in progress per connection and
  /// direction: the source of a send, the expected landing file of a receive.
  /// It is told to the GUI with every report and dropped when one ends.
  std::map<std::pair<const void *, bool>, QString> m_paths;
  /// m_relay holds the transfers that go through this computer.
  std::unique_ptr<ServerFileRelay> m_relay;
  /// The paste of the local user: the waiter that asks the source, the
  /// controller that starts it on a paste key, and the source of the peers.
  std::unique_ptr<paste::PasteWaiter> m_pasteWaiter;
  std::unique_ptr<paste::PasteReceiver> m_pasteReceiver;
  paste::PasteSource *m_pasteSource = nullptr;
  /// the connection the last paste request went to, for the report of its end
  std::string m_pasteConnection;
  /// the last time the waiter was told, in milliseconds; it never goes back
  uint64_t m_pasteNowMs = 0;
  /// m_departedName is the name of the one peer whose transfers removePeer is
  /// ending: the reports the abort raises come after the peer left the map,
  /// and the GUI still needs to know which computer vanished. It is empty
  /// outside that window, so no report of another transfer can pick it up.
  QString m_departedName;
  quint32 m_nextId = 1;
  /// m_pause is who holds the switch pause: 0 nobody, 1 the GUI, 2 a peer.
  int m_pauseOwner = 0;
  const void *m_pausePeer = nullptr;
  double m_pauseLeft = 0.0;
  double m_lastTick = 0.0;
  /// m_closing drops the reports that ending every transfer raises.
  bool m_closing = false;
};

} // namespace deskflow::server
