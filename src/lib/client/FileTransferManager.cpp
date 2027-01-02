/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "client/FileTransferManager.h"

#include "base/Log.h"
#include "client/FileTransferReporter.h"
#include "deskflow/clipboardpaste/PasteFeature.h"
#include "deskflow/filetransfer/FileNames.h"
#include "deskflow/filetransfer/FileReceiveDir.h"
#include "deskflow/filetransfer/FileWireIds.h"
#include "deskflow/filetransfer/FileReceiveSink.h"


#include <QStringList>

#include <algorithm>
#include <chrono>

#include <cstdint>
#include <utility>

namespace deskflow::client {

namespace {

using clipboardpaste::PasteRefusal;
using clipboardpaste::PasteResultCode;
using filetransfer::FileFailure;
constexpr uint64_t noBytes = 0;
//! The milliseconds of the steady clock, for the wait of a paste
uint64_t steadyPasteClockMs()
{
  return static_cast<uint64_t>(
      std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
          .count()
  );
}

//! The most draws nextPasteId may make for one request before it gives up
constexpr uint32_t kPasteIdLimit = 0x80000000u;
//! The one connection of a client, as the table is told who asks
constexpr uint64_t kConnectionHandle = 1;

//! The word a pasted file that no transfer reports is filed under, by its code
QString pasteFailureReason(PasteResultCode code)
{
  switch (code) {
  case PasteResultCode::NoAnswer:
    return QStringLiteral("paste-no-answer");
  case PasteResultCode::Expired:
    return QStringLiteral("paste-expired");
  case PasteResultCode::Used:
    return QStringLiteral("paste-used");
  case PasteResultCode::Changed:
    return QStringLiteral("paste-changed");
  case PasteResultCode::SourceOff:
    return QStringLiteral("paste-source-off");
  case PasteResultCode::PolicyRejected:
    // nothing reports it in this version: the server has no ask policy for a pull
    break;
  case PasteResultCode::Busy:
    return payload::TransferReasons::Busy;
  case PasteResultCode::TooLarge:
    return payload::TransferReasons::TooLarge;
  case PasteResultCode::Unreadable:
    return QStringLiteral("paste-unreadable");
  case PasteResultCode::Aborted:
    return QStringLiteral("paste-aborted");
  case PasteResultCode::Completed:
  case PasteResultCode::TransferFailed:
  case PasteResultCode::TransferCancelled:
    break;
  }
  return QString();
}

//! Why the send endpoint refused a file that a request asked for
PasteRefusal refusalOf(FileFailure failure)
{
  switch (failure) {
  case FileFailure::Busy:
    return PasteRefusal::Busy;
  case FileFailure::TooLarge:
    return PasteRefusal::TooLarge;
  case FileFailure::Disabled:
    return PasteRefusal::SourceOff;
  case FileFailure::Disk:
    return PasteRefusal::Unreadable;
  case FileFailure::Rejected:
  case FileFailure::Cancelled:
  case FileFailure::PeerCancelled:
  case FileFailure::Stalled:
  case FileFailure::PeerGone:
  case FileFailure::DigestMismatch:
  case FileFailure::NoResult:
  case FileFailure::InvalidData:
    break;
  }
  return PasteRefusal::Busy;
}

/**
 * @brief nameForReport is what the GUI is told of a file name the peer sent:
 * its printable characters only, without line and paragraph separators, and
 * no longer than a name of the wire, as the peer is not trusted to send
 * either.
 */
QString nameForReport(const QString &name)
{
  QString out;
  qsizetype bytes = 0;
  for (qsizetype i = 0; i < name.size(); ++i) {
    const QChar ch = name.at(i);
    // a character outside the basic plane is two units, a surrogate pair,
    // which is kept together: a half of it is not printable
    const bool isPair = ch.isHighSurrogate() && i + 1 < name.size() && name.at(i + 1).isLowSurrogate();
    const QString character = name.mid(i, isPair ? 2 : 1);
    const auto width = character.toUtf8().size();
    // a line or paragraph separator counts as printable, but breaks the line
    const auto category = ch.category();
    const bool isSeparator = category == QChar::Separator_Line || category == QChar::Separator_Paragraph;
    if ((!isPair && !ch.isPrint()) || isSeparator || bytes + width > filetransfer::MaxNameBytes) {
      continue;
    }
    out += character;
    bytes += width;
    if (isPair) {
      ++i;
    }
  }
  return out;
}

} // namespace

FileTransferManager::FileTransferManager(ManagerDeps deps, ManagerReports reports)
    : m_deps(std::move(deps)),
      m_reports(reports),
      m_ledger(std::move(reports)),
      m_ask(m_deps.clock, static_cast<double>(payload::ReceiveAskTimeoutSeconds)),
      m_pasteWaiter(
          [this](const std::string &) { return nextPasteId(); },
          [this](const std::string &connection, const clipboardpaste::PasteRequestMsg &msg) {
            sendPasteRequest(connection, msg);
          }
      ),
      m_pasteReceiver(
          m_pasteWaiter, [this] { return readPasteRef(); }, [] { return std::string(kPasteConnection); },
          [this] { return m_pasteIsLocalSource ? m_pasteIsLocalSource() : false; }
      )
{
  // the table lives on the clock of the endpoints, in milliseconds
  if (m_deps.clock) {
    m_pasteTable = std::make_unique<clipboardpaste::PasteRefTable>(
        [clock = m_deps.clock] { return static_cast<int64_t>(clock() * 1000.0); }
    );
  } else {
    m_pasteTable = std::make_unique<clipboardpaste::PasteRefTable>();
  }
  m_pasteSource = std::make_unique<clipboardpaste::PasteSource>(
      *m_pasteTable, [](const std::string &line) { LOG_DEBUG("%s", line.c_str()); }
  );
  m_pasteReceiver.setResultReport([this](const clipboardpaste::PasteResult &result) { onPasteResult(result); });
}

FileTransferManager::~FileTransferManager()
{
  // Nothing of the manager itself is told from here on; a connection that is
  // still bound is detached.
  m_reports = ManagerReports();
  m_pasteReceiver.setResultReport(nullptr);
  unbind();
}

void FileTransferManager::bindConnection(
    std::unique_ptr<FileMessageSink> out, FileTransferConnection::SetMessages setMessages,
    FileTransferConnection::SetEnabled setEnabled, FileTransferConnection::SendPause sendPause,
    std::function<void()> forgetHandshake
)
{
  unbind();
  m_forgetHandshake = std::move(forgetHandshake);
  m_connection = std::make_unique<FileTransferConnection>(
      std::move(out), std::move(setMessages), std::move(setEnabled), std::move(sendPause), m_deps.engineFactory,
      m_deps.clock
  );
  installReports();
  // The router hands what the proxy parsed to the endpoints of this connection.
  setEndpoints(&m_connection->receive(), &m_connection->send());
  m_connection->setMessages(this);
  // The gate of the proxy is open from here on: with it closed the proxy
  // drops what it parsed, and an offer would get no answer at all. The
  // endpoints answer by the settings, which are off until they arrive.
  m_connection->setEnabled(true);
  applyToConnection();
  requestFileTargets();
}

void FileTransferManager::unbind(bool proxyIsLive)
{
  if (!m_connection) {
    return;
  }

  // The proxy must not hand anything more over while the endpoints go; its
  // gate closes for good, as the proxy is about to go away.
  m_connection->setMessages(nullptr);
  m_connection->setEnabled(false);
  // the copy is over and the paste that waits ends here (#1); the proxy holds
  // no receiver from here on
  m_pasteSource->invalidate();
  m_pasteReceiver.featureOff();
  if (m_pasteWire) {
    // the wire holds the proxy of the connection: only a proxy that is still
    // here is told that its paste has no receiver any more. What it was given
    // is made inert either way, so that a proxy that outlives the binding
    // reaches nothing of this object.
    m_pasteWire->detach();
    if (proxyIsLive) {
      m_pasteWire->close();
    }
    m_pasteWire.reset();
  }
  // abort tells the GUI about a transfer that ran, and sends nothing.
  m_connection->receive().abort();
  m_connection->send().abort();
  m_connection->receive().setReports({});
  m_connection->send().setReports({});
  setEndpoints(nullptr, nullptr);
  // a handshake message that is still in the stream of the proxy is not the
  // handshake of this binding any more
  if (m_forgetHandshake) {
    m_forgetHandshake();
    m_forgetHandshake = nullptr;
  }
  m_handshakeDone = false;
  // the requests of the ask flow end with the connection they came on
  dropAsks();
  m_connection.reset();
  m_places.clear();
  m_ledger.clear();
  m_asking = false;
  // The server can no longer be a target.
  requestFileTargets();
}

void FileTransferManager::applySettings(const filetransfer::FileSettings &settings)
{
  const bool wasEnabled = m_settings.enabled;
  const bool pasteWasOn = clipboardpaste::isEnabled();
  m_settings = settings;
  clipboardpaste::setEnabled(settings.pasteEnabled);
  // S4: a paste that waits ends before the endpoints hear of the settings, so
  // that none of their reports starts the next request
  if (pasteWasOn && !settings.pasteEnabled) {
    pasteSwitchedOff();
  }
  if (m_connection) {
    applyToConnection();
  }
  if (wasEnabled != settings.enabled) {
    requestFileTargets();
  }
}

void FileTransferManager::applyToConnection()
{
  // the one bucket of this process caps everything that leaves; the receive
  // end is not capped
  filetransfer::SendThrottle::instance()->configureRateKb(m_settings.sendRateKb);
  const auto limit = filetransfer::maxBytesOfMb(m_settings.maxSizeMb);
  auto &receive = m_connection->receive();
  auto &send = m_connection->send();

  // The limit comes first, so that nothing is judged by the default.
  receive.setMaxSizeBytes(limit);
  send.setMaxSizeBytes(limit);
  if (m_deps.sinkFactory) {
    receive.setSinkFactory(m_deps.sinkFactory(m_settings.receiveDir));
    if (m_settings.enabled) {
      const auto dir = filetransfer::resolveReceiveDir(m_settings.receiveDir);
      if (dir.has_value() && !m_sweptReceiveDirs.contains(*dir)) {
        m_sweptReceiveDirs.append(*dir);
        filetransfer::sweepOrphanTempFiles(*dir);
      }
    }
  }
  // Turning the endpoints off ends what runs; the reports that follow say why.
  m_switchingOff = !m_settings.enabled;
  receive.setEnabled(m_settings.enabled);
  send.setEnabled(m_settings.enabled);
  m_switchingOff = false;
}

void FileTransferManager::installReports()
{
  filetransfer::ReceiveReports receive;
  receive.progress = [this](uint32_t id, uint64_t done, uint64_t total) { onReceiveProgress(id, done, total); };
  receive.finished = [this](uint32_t id, const QString &name) { onReceiveFinished(id, name); };
  receive.cancelled = [this](uint32_t id) { onReceiveCancelled(id); };
  receive.failed = [this](uint32_t id, FileFailure failure, uint32_t detail) { onReceiveFailed(id, failure, detail); };
  receive.offerRefused = [this](uint32_t id, uint8_t answer, const QString &name) { onOfferRefused(id, answer, name); };
  m_connection->receive().setReports(std::move(receive));

  filetransfer::SendReports send;
  send.progress = [this](uint32_t id, uint64_t done, uint64_t total) { onSendProgress(id, done, total); };
  send.finished = [this](uint32_t id, const QString &name) { onSendFinished(id, name); };
  send.cancelled = [this](uint32_t id) { onSendCancelled(id); };
  send.failed = [this](uint32_t id, FileFailure failure, uint32_t detail) { onSendFailed(id, failure, detail); };
  send.asked = [this](uint32_t id) { onSendAsked(id); };
  m_connection->send().setReports(std::move(send));
}

void FileTransferManager::setEngineFactory(filetransfer::SendEngineFactory engineFactory)
{
  m_deps.engineFactory = std::move(engineFactory);
  if (m_connection) {
    m_connection->send().setEngineFactory(m_deps.engineFactory);
  }
}

void FileTransferManager::setPeerName(const QString &name)
{
  m_peerName = name;
}

void FileTransferManager::setPeerKnowsAsk(bool knows)
{
  m_peerKnowsAsk = knows;
}

void FileTransferManager::requestFileTargets()
{
  // The server is the only target, and only while it can be reached.
  QStringList targets;
  if (m_settings.enabled && m_connection && !m_peerName.isEmpty()) {
    targets.append(m_peerName);
    // only a server of 1.11 answers with the cells; an older one sends the
    // list it always sent, which says nothing of places. The query waits for
    // the handshake: written before it is over, the server reads it in place
    // of the answer to its hello and refuses the connection.
    if (m_peerKnowsAsk && m_handshakeDone) {
      m_connection->out().sendFileQuery(filetransfer::FileQueryMsg{});
    }
  }
  if (m_reports.targets) {
    m_reports.targets(targets, targets.isEmpty() ? QList<payload::FileTargetPlace>{} : m_places);
  }
}

void FileTransferManager::handshakeComplete()
{
  if (!m_connection || m_handshakeDone) {
    return;
  }
  m_handshakeDone = true;
  requestFileTargets();
}

void FileTransferManager::fileList(const FileListMsg &msg)
{
  // what the server answered is good until it answers again, which is asked
  // for whenever the targets are told
  m_places.clear();
  const size_t placed = (std::min)(msg.names.size(), msg.cells.size());
  for (size_t i = 0; i < placed; ++i) {
    if (msg.cells[i].located) {
      const QString name = QString::fromStdString(msg.names[i]);
      m_places.append({name, msg.cells[i].col, msg.cells[i].row, false});
    }
  }
  // this computer has no name of its own here: the GUI knows the entry by
  // isSelf and is not to show the name
  if (msg.selfCell.located) {
    m_places.append({payload::SelfPlaceName, msg.selfCell.col, msg.selfCell.row, true});
  }
  if (m_reports.targets) {
    QStringList targets;
    if (m_settings.enabled && !m_peerName.isEmpty()) {
      targets.append(m_peerName);
    }
    m_reports.targets(targets, targets.isEmpty() ? QList<payload::FileTargetPlace>{} : m_places);
  }
}

void FileTransferManager::sendFile(const QString &path, const QString &target)
{
  const auto name = filetransfer::baseName(path);
  if (!m_connection) {
    m_ledger.fileFresh(name, payload::TransferReasons::NoTarget, m_peerName, path);
    return;
  }

  // A file that cannot be read is known here, before anything is offered.
  auto file = m_deps.opener(path);
  if (!file.open) {
    LOG_DEBUG("file could not be read: %s", file.error.toStdString().c_str());
    m_ledger.fileFresh(name, payload::TransferReasons::Disk, m_peerName, path);
    return;
  }

  // The endpoint reports a request that cannot start with the id 0, so the
  // id of the GUI is reserved before the call and a report takes it.
  m_ledger.reserve(name, file.size, m_peerName, path);
  // The server takes an offer without a target, or with its own name, as
  // one for itself; any other name is one it is to relay.
  const bool forTheServer = target.isEmpty() || target.compare(m_peerName, Qt::CaseInsensitive) == 0;
  m_connection->send().setOfferTarget(forTheServer ? QString() : target);
  const bool started = m_connection->send().sendFile(name, file.size, std::move(file.source));
  if (started) {
    m_ledger.fileSent(m_connection->send().transferId());
    LOG_INFO(
        "file transfer with \"%s\" sending: \"%s\" (0/%llu bytes)", m_peerName.toStdString().c_str(),
        name.toStdString().c_str(), static_cast<unsigned long long>(file.size)
    );
  } else if (m_ledger.hasReservation()) {
    m_ledger.fileUnstarted(failureReason(FileFailure::Disk, 0));
  }
}

void FileTransferManager::pasteRequest(const clipboardpaste::PasteRequestMsg &msg)
{
  // the proxy writes nothing while the feature is off here
  if (m_pasteWire != nullptr) {
    m_pasteWire->sendRequest(msg);
  }
}

void FileTransferManager::advancePasteClock()
{
  m_pasteNowMs = (std::max)(m_pasteNowMs, m_pasteClock ? m_pasteClock() : steadyPasteClockMs());
}

bool FileTransferManager::pasteKeyDown(KeyID keyId, KeyModifierMask mask)
{
  // The wait of a paste is timed from the moment the waiter was told last, so
  // it is told now before a paste can start: without that its deadline would
  // lie before the first tick, and every paste would end as unanswered.
  advancePasteClock();
  m_pasteReceiver.tick(m_pasteNowMs);
  if (m_pasteReceiver.noteKeyDown(keyId, mask)) {
    return true;
  }
  // the paste key itself is no other input, whoever pressed it meanwhile
  if (clipboardpaste::PasteReceiver::isPasteKey(keyId, mask)) {
    return false;
  }
  return m_pasteReceiver.noteOtherInput();
}

void FileTransferManager::pasteKeyUp(KeyID keyId)
{
  m_pasteReceiver.noteKeyUp(keyId);
}

void FileTransferManager::onPasteRequest(const clipboardpaste::PasteRequestMsg &msg)
{
  // the wire of a connection below 1.12, and the switch, are both checked here:
  // a request that arrives anyway is answered nothing
  if (!m_connection || !m_pasteWire || !m_pasteWire->carries() || !m_settings.enabled ||
      !clipboardpaste::isEnabled()) {
    LOG_DEBUG("paste request %u ignored: the feature is off here", msg.transferId);
    return;
  }

  const auto refuse = [this, id = msg.transferId](PasteRefusal reason) {
    m_pasteWire->sendRefusal(clipboardpaste::PasteInvalidMsg{id, reason});
  };
  auto held = m_pasteSource->resolveAndOpen(
      clipboardpaste::tokenFromWords(msg.token), msg.index,
      clipboardpaste::Requester::fromConnection(kConnectionHandle)
  );
  switch (held.status) {
  case clipboardpaste::PasteRequestStatus::Available:
    break;
  case clipboardpaste::PasteRequestStatus::OutOfRange:
    refuse(PasteRefusal::Expired);
    return;
  case clipboardpaste::PasteRequestStatus::Changed:
    refuse(PasteRefusal::Changed);
    return;
  case clipboardpaste::PasteRequestStatus::SourceOff:
    refuse(PasteRefusal::SourceOff);
    return;
  case clipboardpaste::PasteRequestStatus::Used:
    refuse(PasteRefusal::Used);
    return;
  case clipboardpaste::PasteRequestStatus::Unreadable:
    refuse(PasteRefusal::Unreadable);
    return;
  case clipboardpaste::PasteRequestStatus::Expired:
    refuse(PasteRefusal::Expired);
    return;
  }

  // the handle is held by the reader for as long as the transfer reads it
  auto handle = std::make_shared<clipboardpaste::OpenedFile>(std::move(held.opened));
  const QString path = QString::fromStdString(held.file.path);
  const QString name = filetransfer::baseName(path);
  // the offer is for the peer itself, whatever the last send of the GUI named
  m_connection->send().setOfferTarget(QString());
  std::optional<FileFailure> refusal;
  const bool started = m_connection->send().sendFileAs(
      msg.transferId, name, handle->size(),
      [handle](uint32_t maxBytes) {
        filetransfer::SourceResult part;
        // empty means the end; no bytes means the file could not be read
        const auto bytes = handle->read(maxBytes);
        if (bytes.has_value()) {
          part.data = std::move(*bytes);
          part.endOfData = part.data.empty();
        } else {
          part.failed = true;
        }
        return part;
      },
      refusal
  );
  if (started) {
    // filed like a send of the GUI; a request that was refused files nothing
    m_ledger.reserve(name, handle->size(), m_peerName, path);
    m_ledger.fileSent(m_connection->send().transferId());
    LOG_INFO(
        "file transfer with \"%s\" sending on paste request %u: \"%s\" (0/%llu bytes)",
        m_peerName.toStdString().c_str(), msg.transferId, name.toStdString().c_str(),
        static_cast<unsigned long long>(handle->size())
    );
    return;
  }
  // the requester is told by the wire; nothing is filed for a refused request
  refuse(refusal ? refusalOf(*refusal) : PasteRefusal::Unreadable);
}

void FileTransferManager::pasteInvalid(const clipboardpaste::PasteInvalidMsg &msg)
{
  if (m_pasteReceiver.invalid(kPasteConnection, msg)) {
    LOG_DEBUG("paste request %u refused by the server: %u", msg.transferId, static_cast<unsigned>(msg.reason));
  }
}

void FileTransferManager::onPasteResult(const clipboardpaste::PasteResult &result)
{
  const auto asked = m_pasteNames.find(result.transferId);
  const QString name = asked != m_pasteNames.end() ? asked->second : QString();
  if (asked != m_pasteNames.end()) {
    m_pasteNames.erase(asked);
  }
  if (result.code == PasteResultCode::Completed || result.code == PasteResultCode::TransferFailed ||
      result.code == PasteResultCode::TransferCancelled) {
    // the engine reported that transfer, and it was filed with its report
    return;
  }
  if (result.code == PasteResultCode::Aborted && m_connection &&
      m_ledger.find(TransferWay::Receiving, result.transferId)) {
    // the file that was coming stops, and its own report files the cancel
    m_connection->receive().cancel();
    return;
  }
  const QString reason = pasteFailureReason(result.code);
  LOG_INFO(
      "file transfer with \"%s\" failed %s on paste: \"%s\"", m_peerName.toStdString().c_str(),
      reason.toStdString().c_str(), name.toStdString().c_str()
  );
  m_ledger.fileFresh(name, reason, m_peerName, QString());
}

std::string FileTransferManager::readPasteRef()
{
  m_pasteRef.reset();
  const std::string bytes = m_pasteReadRefBytes ? m_pasteReadRefBytes() : std::string();
  if (!bytes.empty() && bytes.size() <= clipboardpaste::MaxFileRefBytes) {
    m_pasteRef = clipboardpaste::decodeFileRef(bytes);
  }
  return bytes;
}

void FileTransferManager::sendPasteRequest(const std::string &, const clipboardpaste::PasteRequestMsg &msg)
{
  pasteRequest(msg);
  if (m_pasteRef && msg.index < m_pasteRef->entries.size()) {
    const QString name = QString::fromStdString(m_pasteRef->entries[msg.index].name);
    m_pasteNames[msg.transferId] = nameForReport(name);
  }
}

uint32_t FileTransferManager::nextPasteId()
{
  // the request of this computer numbers above everything answered here and
  // above the offers of the server, whose band starts at kPrimaryFirstWireId:
  // an offer of a smaller number counts as answered already. the numbers run
  // out at the end of the wire, and a request without a number is not sent.
  for (uint32_t count = 0; count < kPasteIdLimit; ++count) {
    const uint32_t answered = m_connection ? m_connection->receive().lastOfferId() : 0;
    const uint32_t next = (std::max)({answered, m_pasteNextId, filetransfer::kPrimaryFirstWireId}) + 1;
    if (next == 0) {
      return 0;
    }
    m_pasteNextId = next;
    if (!m_pasteNames.count(next) && !m_ledger.find(TransferWay::Sending, next) &&
        !m_ledger.find(TransferWay::Receiving, next)) {
      return next;
    }
  }
  return 0;
}

void FileTransferManager::pasteSwitchedOff()
{
  m_pasteSource->invalidate();
  m_pasteReceiver.featureOff();
}

void FileTransferManager::cancel(quint32 guiId)
{
  const auto slot = m_ledger.find(guiId);
  if (!slot) {
    LOG_DEBUG("file transfer %u is not running, cancel ignored", guiId);
    return;
  }
  if (slot->way == TransferWay::Sending) {
    m_connection->send().cancel();
  } else {
    m_connection->receive().cancel();
  }
}

void FileTransferManager::setSwitchPause(int seconds)
{
  if (m_connection) {
    // The wire takes an unsigned count; a pause past what the core grants is cut.
    const auto bounded = std::clamp(seconds, 0, payload::MaxPauseSeconds);
    m_connection->sendPause(static_cast<uint16_t>(bounded));
  } else {
    LOG_DEBUG("switch pause of %d seconds not sent: not connected", seconds);
  }
}

void FileTransferManager::replyFileReceive(quint32 guiId, bool accept)
{
  auto request = m_ask.reply(guiId);
  if (!request) {
    LOG_DEBUG("file receive reply (id: %u, accept: %d) has no request to answer", guiId, accept ? 1 : 0);
    return;
  }
  if (accept) {
    if (m_connection->receive().isAnswered(request->offer.transferId)) {
      // a later offer was answered while this one waited: the endpoint would
      // ignore it, so the server is let go as busy
      rejectAsk(*request, filetransfer::AnswerBusy);
      resolveAsk(*request, payload::ReceiveResolutionReasons::Declined);
      return;
    }
    resolveAsk(*request, payload::ReceiveResolutionReasons::Accepted);
    takeOffer(request->offer);
    return;
  }
  rejectAsk(*request, m_peerKnowsAsk ? filetransfer::AnswerDeclined : filetransfer::AnswerDenied);
  resolveAsk(*request, payload::ReceiveResolutionReasons::Declined);
}

void FileTransferManager::tick()
{
  expireAsks();
  // the paste first: its wait is over before an endpoint could time anything
  advancePasteClock();
  m_pasteReceiver.tick(m_pasteNowMs);
  if (m_connection) {
    m_connection->receive().tick();
    m_connection->send().tick();
  }
}

void FileTransferManager::fileOffer(const FileOfferMsg &msg)
{
  if (!m_connection) {
    return;
  }
  if (m_settings.enabled && m_pasteWire && m_pasteWire->carries() && clipboardpaste::isEnabled()) {
    // the offer of the very transfer a paste waits for is taken unasked (E1);
    // every other goes the way the settings say
    const auto verdict = m_pasteReceiver.offer(
        kPasteConnection, msg.transferId, msg.fileName, filetransfer::joinFileSize(msg.sizeHigh, msg.sizeLow)
    );
    if (verdict == clipboardpaste::OfferVerdict::AutoAccept) {
      takeOffer(msg);
      return;
    }
  }
  if (m_settings.enabled && m_settings.askBeforeReceive) {
    // held here and never handed to the endpoint: a file must not land on
    // this computer before its user said yes
    holdOffer(msg);
    return;
  }
  takeOffer(msg);
}

void FileTransferManager::takeOffer(const FileOfferMsg &msg)
{
  filetransfer::FileMessageRouter<ServerProxyFileMessages>::fileOffer(msg);
  // An offer that was taken is known to the GUI from here on, by name, so
  // that the reports while it runs can tell which file they are about; the
  // path is the one the file is expected to take when it lands
  const auto &receive = m_connection->receive();
  if (receive.isReceiving()) {
    const QString offered = QString::fromStdString(msg.fileName);
    m_ledger.fileReceived(
        msg.transferId, offered, receive.totalBytes(), m_peerName,
        filetransfer::landingPath(m_settings.receiveDir, nameForReport(offered))
    );
    LOG_INFO(
        "file transfer with \"%s\" receiving: \"%s\" (0/%llu bytes)", m_peerName.toStdString().c_str(),
        nameForReport(QString::fromStdString(msg.fileName)).toStdString().c_str(),
        static_cast<unsigned long long>(filetransfer::joinFileSize(msg.sizeHigh, msg.sizeLow))
    );
  }
}

void FileTransferManager::fileCancel(const FileCancelMsg &msg)
{
  if (auto request = m_ask.takeWire(m_connection.get(), msg.transferId)) {
    // the sender withdrew the offer: nothing of it runs here, so the
    // endpoint is told nothing and no file was touched
    resolveAsk(*request, payload::ReceiveResolutionReasons::Cancelled);
    return;
  }
  filetransfer::FileMessageRouter<ServerProxyFileMessages>::fileCancel(msg);
}

void FileTransferManager::fileQuery(const FileQueryMsg &)
{
  LOG_DEBUG("file list request from the server ignored");
}

void FileTransferManager::switchPause(const SwitchPauseMsg &msg)
{
  LOG_DEBUG("switch pause of %u seconds from the server ignored", msg.leaseSeconds);
}

void FileTransferManager::onReceiveProgress(uint32_t id, uint64_t done, uint64_t total)
{
  if (const auto slot = m_ledger.fileReceived(id, QString(), total, m_peerName, QString())) {
    m_ledger.progress(*slot, done);
  }
}

void FileTransferManager::onReceiveFinished(uint32_t id, const QString &name)
{
  m_pasteReceiver.transferEnded(id, clipboardpaste::TransferEnd::Success);
  // The endpoint has stopped receiving and tells no size any more; the slot
  // kept the one the offer declared.
  if (const auto slot = m_ledger.fileReceived(
          id, name, noBytes, m_peerName, filetransfer::landingPath(m_settings.receiveDir, name)
      )) {
    m_ledger.rename(slot->guiId, name);
    m_ledger.end(*slot, payload::TransferStates::Received, QString());
    LOG_INFO(
        "file transfer with \"%s\" finished: \"%s\" (%llu/%llu bytes)", m_peerName.toStdString().c_str(),
        name.toStdString().c_str(), static_cast<unsigned long long>(slot->size),
        static_cast<unsigned long long>(slot->size)
    );
  }
}

void FileTransferManager::onReceiveCancelled(uint32_t id)
{
  m_pasteReceiver.transferEnded(id, clipboardpaste::TransferEnd::Cancelled);
  // A transfer can end before it reported any progress, so it is filed here.
  if (const auto slot = m_ledger.fileReceived(id, QString(), noBytes, m_peerName, QString())) {
    m_ledger.end(*slot, payload::TransferStates::Cancelled, cancelReason());
    LOG_INFO(
        "file transfer with \"%s\" cancelled: (%llu/%llu bytes)", m_peerName.toStdString().c_str(), 0ULL,
        static_cast<unsigned long long>(slot->size)
    );
  }
}

void FileTransferManager::onReceiveFailed(uint32_t id, FileFailure failure, uint32_t detail)
{
  m_pasteReceiver.transferEnded(id, clipboardpaste::TransferEnd::Failed);
  if (const auto slot = m_ledger.fileReceived(id, QString(), noBytes, m_peerName, QString())) {
    m_ledger.end(*slot, payload::TransferStates::Failed, failureReason(failure, detail));
    LOG_INFO(
        "file transfer with \"%s\" failed %s: (%llu/%llu bytes)", m_peerName.toStdString().c_str(),
        failureReason(failure, detail).toStdString().c_str(), 0ULL, static_cast<unsigned long long>(slot->size)
    );
  }
}

void FileTransferManager::onOfferRefused(uint32_t id, uint8_t answer, const QString &name)
{
  if (m_asking) {
    // ended a request of the ask flow: the GUI was told by
    // receiveResolved, so no transfer of its own is reported
    m_asking = false;
    LOG_DEBUG("file receive request answered %u on the wire", answer);
    return;
  }
  const auto slot = m_ledger.fileRefused(id, name, m_peerName);
  // An endpoint that is off denies as an ask-first computer does; the answer
  // alone does not tell them apart.
  const bool off = answer == filetransfer::AnswerDenied && !m_settings.enabled;
  m_ledger.end(slot, payload::TransferStates::Failed, off ? payload::TransferReasons::Disabled : refusalReason(answer));
}

void FileTransferManager::onSendProgress(uint32_t id, uint64_t done, uint64_t total)
{
  if (const auto slot = m_ledger.find(TransferWay::Sending, id)) {
    m_ledger.progress(*slot, done);
  }
}

void FileTransferManager::onSendFinished(uint32_t id, const QString &name)
{
  if (const auto slot = m_ledger.find(TransferWay::Sending, id)) {
    // The name is the one the peer sent at the end, for the report only; the
    // name the request started with stays when nothing printable is left.
    const auto reported = nameForReport(name);
    m_ledger.rename(slot->guiId, reported.isEmpty() ? slot->name : reported);
    m_ledger.end(*slot, payload::TransferStates::Finished, QString());
    LOG_INFO(
        "file transfer with \"%s\" finished: \"%s\" (%llu/%llu bytes)", m_peerName.toStdString().c_str(),
        (reported.isEmpty() ? slot->name : reported).toStdString().c_str(),
        static_cast<unsigned long long>(slot->size), static_cast<unsigned long long>(slot->size)
    );
  }
}

void FileTransferManager::onSendCancelled(uint32_t id)
{
  if (const auto slot = m_ledger.find(TransferWay::Sending, id)) {
    m_ledger.end(*slot, payload::TransferStates::Cancelled, cancelReason());
    LOG_INFO(
        "file transfer with \"%s\" cancelled: (%llu/%llu bytes)", m_peerName.toStdString().c_str(), 0ULL,
        static_cast<unsigned long long>(slot->size)
    );
  }
}

void FileTransferManager::onSendFailed(uint32_t id, FileFailure failure, uint32_t detail)
{
  // A report inside sendFile, before the transfer was filed: the id 0 of a
  // request that could not start, or the id of one whose engine was not made.
  auto slot = m_ledger.find(TransferWay::Sending, id);
  if (!slot) {
    if (!m_ledger.hasReservation()) {
      return;
    }
    if (id == 0) {
      m_ledger.fileUnstarted(failureReason(failure, detail));
      return;
    }
    slot = m_ledger.fileSent(id);
  }
  if (slot) {
    m_ledger.end(*slot, payload::TransferStates::Failed, failureReason(failure, detail));
    LOG_INFO(
        "file transfer with \"%s\" failed %s: (%llu/%llu bytes)", m_peerName.toStdString().c_str(),
        failureReason(failure, detail).toStdString().c_str(), 0ULL, static_cast<unsigned long long>(slot->size)
    );
  }
}

void FileTransferManager::holdOffer(const FileOfferMsg &msg)
{
  if (!m_connection || m_ask.holds(m_connection.get(), msg.transferId)) {
    // the same offer again while it waits: nothing new to ask
    return;
  }
  if (m_ask.full()) {
    // one request too many: answered busy, and reported like any refusal
    m_connection->receive().rejectOffer(msg, filetransfer::AnswerBusy);
    return;
  }
  const auto guiId = m_ledger.freshId();
  m_ask.hold(m_connection.get(), guiId, msg, [this, msg] { takeOffer(msg); });
  if (m_peerKnowsAsk) {
    m_connection->out().sendFileAccept(FileAcceptMsg{msg.transferId, filetransfer::AnswerAsked, 0});
  }
  if (m_reports.receiveRequest) {
    payload::FileReceiveRequest request;
    request.id = guiId;
    request.name = nameForReport(QString::fromStdString(msg.fileName));
    request.size = static_cast<qint64>(filetransfer::joinFileSize(msg.sizeHigh, msg.sizeLow));
    request.source = nameForReport(m_peerName);
    m_reports.receiveRequest(request);
  }
}

void FileTransferManager::rejectAsk(const filetransfer::AskRequest &request, uint8_t answer)
{
  if (m_connection->receive().isAnswered(request.offer.transferId)) {
    // a later offer was answered, so the endpoint would say nothing: the
    // refusal is written for it
    m_connection->out().sendFileAccept(FileAcceptMsg{request.offer.transferId, answer, 0});
    return;
  }
  // The endpoint marks the offer as answered and sends the refusal; its
  // report is held back by m_asking, as the GUI knows of the request.
  m_asking = true;
  m_connection->receive().rejectOffer(request.offer, answer);
  m_asking = false;
}

void FileTransferManager::resolveAsk(const filetransfer::AskRequest &request, const QString &reason)
{
  if (m_reports.receiveResolved) {
    m_reports.receiveResolved(payload::FileReceiveResolved{request.guiId, reason});
  }
}

void FileTransferManager::expireAsks()
{
  for (const auto &request : m_ask.expire()) {
    rejectAsk(request, m_peerKnowsAsk ? filetransfer::AnswerAskTimedOut : filetransfer::AnswerDenied);
    resolveAsk(request, payload::ReceiveResolutionReasons::TimedOut);
  }
}

void FileTransferManager::dropAsks()
{
  for (const auto &request : m_ask.takeOf(m_connection.get())) {
    resolveAsk(request, payload::ReceiveResolutionReasons::Cancelled);
  }
}

void FileTransferManager::onSendAsked(uint32_t id)
{
  // the transfer goes on: the word tells the GUI what the peer is doing
  if (const auto slot = m_ledger.find(TransferWay::Sending, id)) {
    m_ledger.note(*slot, payload::TransferReasons::Asked);
  }
}

QString FileTransferManager::cancelReason() const
{
  // A cancel of this computer has no reason, unless the settings ended the transfer.
  return m_switchingOff ? payload::TransferReasons::Disabled : QString();
}

} // namespace deskflow::client
