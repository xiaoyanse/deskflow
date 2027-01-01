/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "client/FileTransferManager.h"

#include "base/Log.h"
#include "client/FileTransferReporter.h"
#include "deskflow/filetransfer/FileNames.h"
#include "deskflow/filetransfer/FileReceiveDir.h"
#include "deskflow/filetransfer/FileReceiveSink.h"

#include <QStringList>

#include <algorithm>

#include <cstdint>
#include <utility>

namespace deskflow::client {

namespace {

using filetransfer::FileFailure;
constexpr uint64_t noBytes = 0;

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
      m_ask(m_deps.clock, static_cast<double>(payload::ReceiveAskTimeoutSeconds))
{
}

FileTransferManager::~FileTransferManager()
{
  // Nothing of the manager itself is told from here on; a connection that is
  // still bound is detached.
  m_reports = ManagerReports();
  unbind();
}

void FileTransferManager::bindConnection(
    std::unique_ptr<FileMessageSink> out, FileTransferConnection::SetMessages setMessages,
    FileTransferConnection::SetEnabled setEnabled, FileTransferConnection::SendPause sendPause
)
{
  unbind();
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

void FileTransferManager::unbind()
{
  if (!m_connection) {
    return;
  }

  // The proxy must not hand anything more over while the endpoints go; its
  // gate closes for good, as the proxy is about to go away.
  m_connection->setMessages(nullptr);
  m_connection->setEnabled(false);
  m_pasteProxy = nullptr;
  // abort tells the GUI about a transfer that ran, and sends nothing.
  m_connection->receive().abort();
  m_connection->send().abort();
  m_connection->receive().setReports({});
  m_connection->send().setReports({});
  setEndpoints(nullptr, nullptr);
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
  m_settings = settings;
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
    // list it always sent, which says nothing of places
    if (m_peerKnowsAsk) {
      m_connection->out().sendFileQuery(filetransfer::FileQueryMsg{});
    }
  }
  if (m_reports.targets) {
    m_reports.targets(targets, targets.isEmpty() ? QList<payload::FileTargetPlace>{} : m_places);
  }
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
  if (m_pasteProxy != nullptr) {
    m_pasteProxy->sendPasteRequest(msg);
  }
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
