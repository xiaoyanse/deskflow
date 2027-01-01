/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

/**
 * @file ServerFileTransferReports.cpp
 * @brief What ServerFileTransferManager tells the GUI: the state and reason
 * words of every transfer, under the number the GUI knows it by.
 */

#include "server/ServerFileTransferManager.h"

#include "base/Log.h"
#include "server/ServerFilePeer.h"
#include "deskflow/clipboardpaste/PasteFeature.h"
#include "server/ServerFileWords.h"

#include <QString>

#include <cstdint>
#include <map>
#include <tuple>
#include <utility>

namespace deskflow::server {

namespace paste = ::deskflow::clipboardpaste;

namespace {

//! roleOf is the word for the direction of a transfer, the same word a
//! running state carries.
QString roleOf(bool sending)
{
  return sending ? payload::TransferStates::Sending : payload::TransferStates::Receiving;
}

//! nameOf is the name of the peer of \p key; when the peer is already gone,
//! which is how the reports of its own abort run, the name kept for that
//! departure alone is used.
QString nameOf(const ServerFilePeer *peer, const QString &departed)
{
  return peer != nullptr ? peer->name() : departed;
}

} // namespace

void ServerFileTransferManager::reportProgress(
    const void *key, bool sending, uint32_t wireId, uint64_t done, uint64_t total
)
{
  if (m_closing) {
    return;
  }
  const auto slot = std::make_pair(key, sending);
  const QString path = m_paths.count(slot) != 0 ? m_paths.at(slot) : QString();
  const auto id = track(key, sending, wireId, false, total);
  tell(
      id, sending ? fileWords::sending() : fileWords::receiving(), done, total, QString(), QString(),
      nameOf(peer(key), m_departedName), path, roleOf(sending)
  );
}

void ServerFileTransferManager::reportFinished(const void *key, bool sending, uint32_t wireId, const QString &finalName)
{
  // the end of a transfer a paste of this computer waits for
  if (!sending && m_pasteReceiver != nullptr) {
    m_pasteReceiver->transferEnded(wireId, paste::TransferEnd::Success);
  }
  if (m_closing) {
    return;
  }
  uint64_t total = 0;
  const auto slot = std::make_pair(key, sending);
  const QString path = m_paths.count(slot) != 0 ? m_paths.at(slot) : QString();
  const auto id = track(key, sending, wireId, true, 0, &total);
  // the name of a landed file is one this computer chose; the name the peer
  // reports for a file sent to it is the peer's own text, shown as such
  const QString shown = sending ? fileWords::displayName(finalName) : finalName;
  tell(
      id, sending ? fileWords::finished() : fileWords::received(), total, total, QString(), shown,
      nameOf(peer(key), m_departedName), path, roleOf(sending)
  );
  LOG_INFO(
      "file transfer with \"%s\" finished: \"%s\" (%llu/%llu bytes)",
      nameOf(peer(key), m_departedName).toStdString().c_str(), shown.toStdString().c_str(),
      static_cast<unsigned long long>(total), static_cast<unsigned long long>(total)
  );
}

void ServerFileTransferManager::reportCancelled(const void *key, bool sending, uint32_t wireId)
{
  // the end of a transfer a paste of this computer waits for
  if (!sending && m_pasteReceiver != nullptr) {
    m_pasteReceiver->transferEnded(wireId, paste::TransferEnd::Cancelled);
  }
  if (m_closing) {
    return;
  }
  uint64_t total = 0;
  const auto slot = std::make_pair(key, sending);
  const QString path = m_paths.count(slot) != 0 ? m_paths.at(slot) : QString();
  const auto id = track(key, sending, wireId, true, 0, &total);
  tell(
      id, fileWords::cancelled(), 0, total, QString(), QString(), nameOf(peer(key), m_departedName), path,
      roleOf(sending)
  );
  LOG_INFO(
      "file transfer with \"%s\" cancelled: (%llu/%llu bytes)", nameOf(peer(key), m_departedName).toStdString().c_str(),
      0ULL, static_cast<unsigned long long>(total)
  );
}

void ServerFileTransferManager::reportFailed(
    const void *key, bool sending, uint32_t wireId, proto::FileFailure failure, uint32_t detail
)
{
  // the end of a transfer a paste of this computer waits for
  if (!sending && m_pasteReceiver != nullptr) {
    m_pasteReceiver->transferEnded(wireId, paste::TransferEnd::Failed);
  }
  if (m_closing) {
    return;
  }
  uint64_t total = 0;
  const auto slot = std::make_pair(key, sending);
  const QString path = m_paths.count(slot) != 0 ? m_paths.at(slot) : QString();
  const auto id = track(key, sending, wireId, true, 0, &total);
  tell(
      id, fileWords::failed(), 0, total, fileWords::reason(failure, detail), QString(),
      nameOf(peer(key), m_departedName), path, roleOf(sending)
  );
  LOG_INFO(
      "file transfer with \"%s\" failed %s: (%llu/%llu bytes)", nameOf(peer(key), m_departedName).toStdString().c_str(),
      fileWords::reason(failure, detail).toStdString().c_str(), 0ULL, static_cast<unsigned long long>(total)
  );
}

void ServerFileTransferManager::reportRefused(
    const void *key, uint32_t wireId, uint8_t answer, const QString &name, bool asked
)
{
  if (m_closing) {
    return;
  }
  const QString shown = fileWords::displayName(name);
  if (asked) {
    // ended a request of the ask flow: the GUI was told by
    // receiveResolved, so no transfer of its own is reported
    LOG_DEBUG("file receive request answered %u on the wire", answer);
    return;
  }
  if (answer == proto::AnswerDenied) {
    // refused because the feature is off, which holds until the user changes
    // it: a peer that keeps offering is answered every time, but reported
    // once in a while
    auto *found = peer(key);
    if (found == nullptr || !found->notePolicyRefusal(m_env.clock())) {
      return;
    }
    LOG_INFO("offers of a peer refused by policy since the last report: %u", found->takePolicyRefusals());
  }
  // an offer that was refused is whole in one report: it gets its own number.
  // No file of it ever landed here, so the report carries no path
  const auto id = m_nextId++;
  tell(
      id, fileWords::failed(), 0, 0, fileWords::refusalReason(answer, asked), shown, nameOf(peer(key), m_departedName),
      QString(), roleOf(false)
  );
}

void ServerFileTransferManager::reportAsked(const void *key, uint32_t wireId)
{
  if (m_closing) {
    return;
  }
  // the transfer goes on: the word in the error tells the GUI what the
  // peer is doing meanwhile
  uint64_t total = 0;
  const auto slot = std::make_pair(key, true);
  const QString path = m_paths.count(slot) != 0 ? m_paths.at(slot) : QString();
  const auto id = track(key, true, wireId, false, 0, &total);
  tell(
      id, fileWords::sending(), 0, total, payload::TransferReasons::Asked, QString(), nameOf(peer(key), m_departedName),
      path, roleOf(true)
  );
}

void ServerFileTransferManager::failAtOnce(const QString &reason, const QString &peer, const QString &path)
{
  if (m_closing) {
    return;
  }
  tell(m_nextId++, fileWords::failed(), 0, 0, reason, QString(), peer, path, roleOf(true));
}

void ServerFileTransferManager::tell(
    quint32 id, const QString &state, uint64_t done, uint64_t total, const QString &error, const QString &name,
    const QString &peer, const QString &path, const QString &role
) const
{
  if (!m_env.gui.transfer) {
    return;
  }
  payload::FileTransferState report;
  report.id = id;
  report.state = state;
  report.transferred = static_cast<qint64>(done);
  report.size = static_cast<qint64>(total);
  report.error = error;
  report.name = name;
  report.peer = peer;
  report.path = path;
  report.role = role;
  m_env.gui.transfer(report);
}

quint32 ServerFileTransferManager::track(
    const void *key, bool sending, uint32_t wireId, bool terminal, uint64_t total, uint64_t *knownSize
)
{
  const auto slot = std::make_pair(key, sending);
  const auto it = m_current.find(slot);
  if (it != m_current.end() && std::get<1>(it->second) == wireId) {
    const auto id = std::get<0>(it->second);
    if (knownSize != nullptr) {
      *knownSize = std::get<2>(it->second);
    }
    if (terminal) {
      m_current.erase(it);
      m_transfers.erase(id);
      m_paths.erase(slot);
    }
    return id;
  }
  // a report that ends a transfer which never progressed, or one that could
  // not start and has the wire number 0, is whole in this report
  const auto id = m_nextId++;
  if (!terminal) {
    m_current[slot] = std::make_tuple(id, wireId, total);
    m_transfers[id] = std::make_tuple(key, sending, wireId);
  } else {
    m_paths.erase(slot);
  }
  return id;
}


void ServerFileTransferManager::reportPasteResult(const paste::PasteResult &result)
{
  if (m_closing || !m_env.gui.transfer) {
    return;
  }
  // the transfer itself, and a paste given up before one ran, are not a
  // failed transfer of the GUI
  QString reason;
  using paste::PasteResultCode;
  switch (result.code) {
  case PasteResultCode::NoAnswer:
    reason = QStringLiteral("paste-no-answer");
    break;
  case PasteResultCode::Expired:
    reason = QStringLiteral("paste-expired");
    break;
  case PasteResultCode::Used:
    reason = QStringLiteral("paste-used");
    break;
  case PasteResultCode::Changed:
    reason = QStringLiteral("paste-changed");
    break;
  case PasteResultCode::SourceOff:
    reason = QStringLiteral("paste-source-off");
    break;
  case PasteResultCode::PolicyRejected:
    reason = payload::TransferReasons::PeerRejected;
    break;
  case PasteResultCode::Busy:
    reason = payload::TransferReasons::Busy;
    break;
  case PasteResultCode::TooLarge:
    reason = payload::TransferReasons::TooLarge;
    break;
  case PasteResultCode::Unreadable:
    reason = QStringLiteral("paste-unreadable");
    break;
  case PasteResultCode::Completed:
  case PasteResultCode::TransferFailed:
  case PasteResultCode::TransferCancelled:
  case PasteResultCode::Aborted:
    return;
  }
  // a paste that did not start is whole in one report, with no file landed
  tell(
      m_nextId++, fileWords::failed(), 0, 0, reason, QString(), QString::fromStdString(m_pasteConnection),
      QString(), roleOf(false)
  );
}

} // namespace deskflow::server
