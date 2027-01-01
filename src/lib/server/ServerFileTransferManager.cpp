/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "server/ServerFileTransferManager.h"

#include "base/Log.h"
#include "deskflow/filetransfer/FileReceiveDir.h"
#include "deskflow/filetransfer/FileReceiveSink.h"
#include "server/ServerFilePeer.h"
#include "server/ServerFileWords.h"

#include <QStringList>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <utility>

namespace deskflow::server {

namespace {
//! Who holds the switch pause: nobody, the GUI, or a peer.
constexpr int kPauseNobody = 0;
constexpr int kPauseGui = 1;
constexpr int kPausePeer = 2;
//! The minor version from which a peer knows the file messages.
constexpr int kFileMinorVersion = 10;
//! The minor version from which a peer reads the cells of a file list.
constexpr int kCellsMinorVersion = 11;

//! lastElement is the last element of a path, whichever separator it uses.
QString lastElement(const QString &path)
{
  const auto slash = path.lastIndexOf(QChar(u'/'));
  const auto backslash = path.lastIndexOf(QChar(u'\\'));
  return path.mid((std::max)(slash, backslash) + 1);
}

} // namespace

ServerFileTransferManager::ServerFileTransferManager(QString primaryName, ServerFileEnvironment environment)
    : m_primaryName(std::move(primaryName)),
      m_env(std::move(environment)),
      m_ask(m_env.clock, static_cast<double>(payload::ReceiveAskTimeoutSeconds))
{
  m_lastTick = m_env.clock();
  m_relay = std::make_unique<ServerFileRelay>([this](const void *key) { return outlet(key); });

  // the paste of the local user asks the secondary that owns the clipboard
  m_pasteWaiter = std::make_unique<paste::PasteWaiter>(
      [this](const std::string &connection) { return nextPasteId(connection); },
      [this](const std::string &connection, const paste::PasteRequestMsg &request) {
        sendPasteRequest(connection, request);
      }
  );
  m_pasteReceiver = std::make_unique<paste::PasteReceiver>(
      *m_pasteWaiter,
      [this] { return m_env.clipboardReference ? m_env.clipboardReference(kClipboardClipboard) : std::string(); },
      [this] { return pasteConnection(); },
      [this] {
        const auto *source = peerNamed(QString::fromStdString(pasteConnection()));
        return source == nullptr || source->name().compare(m_primaryName, Qt::CaseInsensitive) == 0;
      }
  );
  m_pasteReceiver->setResultReport([this](const paste::PasteResult &result) { reportPasteResult(result); });
}

ServerFileTransferManager::~ServerFileTransferManager()
{
  m_closing = true;
  for (const auto *key : m_order) {
    m_peers.at(key)->close();
  }
}

void ServerFileTransferManager::addPeer(
    const void *key, const QString &name, int minorVersion, std::unique_ptr<FilePeerPort> port
)
{
  if (key == nullptr || m_peers.count(key) != 0) {
    return;
  }
  if (minorVersion < kFileMinorVersion) {
    // an older peer cannot be talked to about files, whatever it was given
    port.reset();
  }
  m_peers.emplace(key, std::make_unique<ServerFilePeer>(*this, key, name, minorVersion, std::move(port)));
  m_order.push_back(key);
  applySettings(*m_peers.at(key));
}

void ServerFileTransferManager::removePeer(const void *key)
{
  const auto it = m_peers.find(key);
  if (it == m_peers.end()) {
    return;
  }
  // while the other ends of its relayed transfers can still be told
  m_relay->peerGone(key);
  // out of the map first: what ending its transfers raises must not find it
  auto peer = std::move(it->second);
  m_peers.erase(it);
  m_order.erase(std::remove(m_order.begin(), m_order.end(), key), m_order.end());
  // the reports of the abort run after the name left the map, so it is kept
  // for them alone and cleared however the close ends
  m_departedName = peer->name();
  struct DepartedName
  {
    ServerFileTransferManager *self;
    ~DepartedName()
    {
      self->m_departedName.clear();
    }
  } departed{this};
  dropAsksOf(key);
  if (m_pauseOwner == kPausePeer && m_pausePeer == key) {
    releaseSwitchPause();
  }
  peer->close();
}

void ServerFileTransferManager::removeAllPeers()
{
  // a copy: removing a peer may release a pause, which changes nothing here,
  // but the map itself is edited as it goes
  const auto keys = m_order;
  for (const auto *key : keys) {
    removePeer(key);
  }
}

ClientProxyFileMessages *ServerFileTransferManager::peerMessages(const void *key) const
{
  const auto *found = peer(key);
  return found != nullptr && found->bound() ? &found->router() : nullptr;
}

paste::ClientProxyPasteMessages *ServerFileTransferManager::peerPasteMessages(const void *key) const
{
  auto *messages = peerMessages(key);
  return messages != nullptr ? dynamic_cast<paste::ClientProxyPasteMessages *>(messages) : nullptr;
}

QStringList ServerFileTransferManager::peerNames() const
{
  QStringList names;
  for (const auto *key : m_order) {
    names.append(m_peers.at(key)->name());
  }
  return names;
}

void ServerFileTransferManager::applySettings(const proto::FileSettings &settings)
{
  m_settings = settings;
  // the one bucket of this process caps everything this computer sends; the
  // transfers it relays for other computers go through it as well
  proto::SendThrottle::instance()->configureRateKb(settings.sendRateKb);
  sweepReceiveDirOnce();
  for (const auto *key : m_order) {
    applySettings(*m_peers.at(key));
  }
}

void ServerFileTransferManager::sweepReceiveDirOnce()
{
  if (!m_settings.enabled) {
    return;
  }
  const auto dir = proto::resolveReceiveDir(m_settings.receiveDir);
  if (!dir.has_value() || m_sweptReceiveDirs.count(*dir) != 0) {
    return;
  }
  m_sweptReceiveDirs.insert(*dir);
  proto::sweepOrphanTempFiles(*dir);
}

bool ServerFileTransferManager::isEnabled() const
{
  return m_settings.enabled;
}

bool ServerFileTransferManager::sendFile(const QString &target, const QString &path)
{
  if (!m_settings.enabled) {
    failAtOnce(fileWords::reason(proto::FileFailure::Disabled, 0), target, path);
    return false;
  }
  auto *found = peerNamed(target);
  if (found == nullptr) {
    failAtOnce(QStringLiteral("no-target"), target, path);
    return false;
  }
  if (!found->bound()) {
    failAtOnce(QStringLiteral("old-version"), target, path);
    return false;
  }
  // a peer that a relay goes through takes no file of this computer meanwhile
  if (m_relay->isRelayed(found->key())) {
    failAtOnce(fileWords::reason(proto::FileFailure::Busy, 0), target, path);
    return false;
  }

  // the file is opened, and its length known, before anything is offered
  const auto file = m_env.openSource ? m_env.openSource(path) : std::nullopt;
  if (!file.has_value() || !file->source) {
    failAtOnce(fileWords::reason(proto::FileFailure::Disk, 0), target, path);
    return false;
  }
  if (file->size > proto::maxBytesOfMb(m_settings.maxSizeMb)) {
    failAtOnce(fileWords::reason(proto::FileFailure::TooLarge, 0), target, path);
    return false;
  }

  // a refusal of the endpoint is reported by the endpoint, with the number 0
  if (!found->send()->sendFile(lastElement(path), file->size, file->source)) {
    return false;
  }
  startSend(*found, path, found->send()->transferId(), file->size);
  return true;
}

void ServerFileTransferManager::startSend(ServerFilePeer &peer, const QString &path, uint32_t transferId, uint64_t size)
{
  const auto *key = peer.key();
  // the reports of this transfer carry the source file, so the GUI can tell
  // which one they are about
  m_paths[std::make_pair(key, true)] = path;
  const auto id = track(key, true, transferId, false, size);
  tell(id, fileWords::sending(), 0, size, QString(), QString(), peer.name(), path, payload::TransferStates::Sending);
  LOG_INFO(
      "file transfer with \"%s\" sending: \"%s\" (0/%llu bytes)", peer.name().toStdString().c_str(),
      lastElement(path).toStdString().c_str(), static_cast<unsigned long long>(size)
  );
}

void ServerFileTransferManager::cancel(quint32 id)
{
  const auto it = m_transfers.find(id);
  if (it == m_transfers.end()) {
    return;
  }
  const auto [key, sending, wireId] = it->second;
  // forgotten first: ending the transfer raises a report that touches the map
  m_transfers.erase(it);
  const auto *found = peer(key);
  const bool current = found != nullptr && sending && found->send()->transferId() == wireId;
  const bool currentReceive = found != nullptr && !sending && found->receive()->transferId() == wireId;
  if (current) {
    found->send()->cancel();
  } else if (currentReceive) {
    found->receive()->cancel();
  }
}

void ServerFileTransferManager::requestTargets()
{
  payload::FileTargets targets;
  targets.edges = m_env.neighbourSides ? static_cast<int>(m_env.neighbourSides()) : 0;
  if (m_settings.enabled) {
    collect(nullptr, targets.targets, static_cast<size_t>(payload::MaxTargets));
    if (m_env.localPlacesOf) {
      targets.places = m_env.localPlacesOf(targets.targets);
    } else if (m_env.placesOf) {
      // this computer is placed too, as the one the others are placed from
      targets.places = m_env.placesOf(QStringList{m_primaryName} + targets.targets);
    }
  }
  if (m_env.gui.targets) {
    m_env.gui.targets(targets);
  }
}

void ServerFileTransferManager::answerQuery(const void *key)
{
  auto *found = peer(key);
  if (found == nullptr || !found->bound()) {
    return;
  }
  proto::FileListMsg list;
  if (m_settings.enabled) {
    QStringList names;
    names.append(m_primaryName);
    collect(key, names, proto::MaxListCount - 1);
    list.edgeMask = m_env.neighbourSides ? static_cast<uint8_t>(m_env.neighbourSides()) : 0;
    QStringList sent;
    for (const auto &name : names) {
      if (name.toUtf8().size() <= static_cast<qsizetype>(proto::MaxListNameBytes)) {
        list.names.push_back(name.toStdString());
        sent.append(name);
      }
    }
    list.count = static_cast<uint16_t>(list.names.size());
    addCells(*found, sent, list);
  }
  found->port().out().sendFileList(list);
}

void ServerFileTransferManager::addCells(ServerFilePeer &peer, const QStringList &names, proto::FileListMsg &list)
{
  if (!m_env.placesOf || peer.minorVersion() < kCellsMinorVersion) {
    return;
  }
  list.cells.assign(names.size(), proto::FileCell());
  QStringList asked = names;
  asked.append(peer.name());
  for (const auto &place : m_env.placesOf(asked)) {
    const auto index = names.indexOf(place.name);
    if (index < 0) {
      list.selfCell.col = static_cast<int8_t>(place.col);
      list.selfCell.row = static_cast<int8_t>(place.row);
      list.selfCell.located = true;
    } else {
      list.cells[static_cast<size_t>(index)] = {static_cast<int8_t>(place.col), static_cast<int8_t>(place.row), true};
    }
  }
}

void ServerFileTransferManager::collect(const void *requester, QStringList &names, size_t limit) const
{
  for (const auto *key : m_order) {
    if (static_cast<size_t>(names.size()) >= limit) {
      break;
    }
    const auto &item = *m_peers.at(key);
    if (key == requester || item.minorVersion() < kFileMinorVersion || !item.bound()) {
      continue;
    }
    if (item.name().toUtf8().size() > static_cast<qsizetype>(proto::MaxListNameBytes)) {
      continue;
    }
    names.append(item.name());
  }
}

void ServerFileTransferManager::setSwitchPause(int seconds)
{
  if (seconds <= 0) {
    if (m_pauseOwner == kPauseGui) {
      releaseSwitchPause();
    }
    return;
  }
  m_pauseOwner = kPauseGui;
  m_pausePeer = nullptr;
  m_pauseLeft = (std::min)(static_cast<double>(seconds), static_cast<double>(payload::MaxPauseSeconds));
  pause(m_pauseLeft);
  if (m_env.gui.pause) {
    m_env.gui.pause(payload::SwitchPauseState{true, static_cast<int>(m_pauseLeft)});
  }
}

void ServerFileTransferManager::applyPeerPause(const void *key, uint16_t leaseSeconds)
{
  // the pause the GUI asked for is its own: a peer can neither shorten it,
  // release it, nor put a lease of its own in its place
  if (m_pauseOwner == kPauseGui) {
    return;
  }
  if (leaseSeconds == 0) {
    // a peer ends its own pause
    if (m_pauseOwner == kPausePeer && m_pausePeer == key) {
      releaseSwitchPause();
    }
    return;
  }
  m_pauseOwner = kPausePeer;
  m_pausePeer = key;
  m_pauseLeft = (std::min)(static_cast<double>(leaseSeconds), static_cast<double>(payload::MaxPauseSeconds));
  pause(m_pauseLeft);
  if (m_env.gui.pause) {
    m_env.gui.pause(payload::SwitchPauseState{true, static_cast<int>(m_pauseLeft)});
  }
}

void ServerFileTransferManager::tick()
{
  for (const auto *key : m_order) {
    const auto &item = *m_peers.at(key);
    if (item.receive() != nullptr) {
      item.receive()->tick();
      item.send()->tick();
    }
  }
  expireAsks();
  // the clock of a paste that waits
  advancePasteClock();
  const auto now = m_env.clock();
  m_pauseLeft -= now - m_lastTick;
  m_lastTick = now;
  if (m_pauseOwner != kPauseNobody && m_pauseLeft <= 0.0) {
    // the lease of the server ran out on its own timer
    m_pauseOwner = kPauseNobody;
    m_pausePeer = nullptr;
    if (m_env.gui.pause) {
      m_env.gui.pause(payload::SwitchPauseState{false, 0});
    }
  }
}

payload::SwitchPauseState ServerFileTransferManager::switchPauseState() const
{
  return payload::SwitchPauseState{m_pauseOwner != kPauseNobody, static_cast<int>(std::ceil(m_pauseLeft))};
}

void ServerFileTransferManager::onPeerOffer(const void *key, const proto::FileOfferMsg &msg)
{
  auto *found = peer(key);
  if (found == nullptr || found->receive() == nullptr) {
    return;
  }
  const auto target = QString::fromStdString(msg.targetName);
  if (msg.transferId != 0 && !target.isEmpty() && target.compare(m_primaryName, Qt::CaseInsensitive) != 0) {
    // for another computer: this computer is only in between
    relayOffer(*found, msg);
    return;
  }
  // the offer of the file a paste of this computer asked for is taken
  // without a question; any other goes as the settings say (E1)
  if (isPasteOffer(key, msg)) {
    takeOffer(key, msg);
    return;
  }
  if (m_settings.enabled && m_settings.askBeforeReceive) {
    // held here and never handed to the endpoint: a transfer must not land
    // on this computer before its user said yes
    holdOffer(*found, msg);
    return;
  }
  takeOffer(key, msg);
}

void ServerFileTransferManager::takeOffer(const void *key, const proto::FileOfferMsg &msg)
{
  auto *found = peer(key);
  if (found == nullptr || found->receive() == nullptr) {
    return;
  }
  found->receive()->onOffer(msg);
  if (found->receive()->isReceiving()) {
    // the reports of this transfer carry the file that is expected to land,
    // so the GUI can tell which one they are about
    m_paths[std::make_pair(key, false)] =
        proto::landingPath(m_settings.receiveDir, fileWords::displayName(QString::fromStdString(msg.fileName)));
    LOG_INFO(
        "file transfer with \"%s\" receiving: \"%s\" (0/%llu bytes)", found->name().toStdString().c_str(),
        fileWords::displayName(QString::fromStdString(msg.fileName)).toStdString().c_str(),
        static_cast<unsigned long long>(proto::joinFileSize(msg.sizeHigh, msg.sizeLow))
    );
  }
}

ServerFilePeer *ServerFileTransferManager::peer(const void *key) const
{
  const auto it = m_peers.find(key);
  return it == m_peers.end() ? nullptr : it->second.get();
}

ServerFilePeer *ServerFileTransferManager::peerNamed(const QString &name) const
{
  for (const auto *key : m_order) {
    if (m_peers.at(key)->name() == name) {
      return m_peers.at(key).get();
    }
  }
  for (const auto *key : m_order) {
    if (m_peers.at(key)->name().compare(name, Qt::CaseInsensitive) == 0) {
      return m_peers.at(key).get();
    }
  }
  return nullptr;
}

void ServerFileTransferManager::applySettings(ServerFilePeer &peer) const
{
  const auto limit = proto::maxBytesOfMb(m_settings.maxSizeMb);
  // the limits and the factories stand before the switch, and the switch is
  // the last thing set on either side
  if (peer.send() != nullptr) {
    peer.send()->setEngineFactory(m_env.engineFactory);
    peer.send()->setMaxSizeBytes(limit);
    peer.send()->setEnabled(m_settings.enabled);
  }
  if (peer.receive() != nullptr) {
    proto::SinkFactory factory;
    if (m_settings.enabled && m_env.sinkFactory) {
      factory = m_env.sinkFactory(m_settings.receiveDir);
    }
    peer.receive()->setSinkFactory(std::move(factory));
    peer.receive()->setMaxSizeBytes(limit);
    peer.receive()->setEnabled(m_settings.enabled);
  }
}

void ServerFileTransferManager::pause(double seconds) const
{
  if (m_env.setSwitchPaused) {
    m_env.setSwitchPaused(seconds);
  }
}

void ServerFileTransferManager::releaseSwitchPause()
{
  m_pauseOwner = kPauseNobody;
  m_pausePeer = nullptr;
  m_pauseLeft = 0.0;
  pause(0.0);
  if (m_env.gui.pause) {
    m_env.gui.pause(payload::SwitchPauseState{false, 0});
  }
}

} // namespace deskflow::server
