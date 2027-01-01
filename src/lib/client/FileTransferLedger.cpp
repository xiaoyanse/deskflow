/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "client/FileTransferLedger.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <utility>

namespace deskflow::client {

TransferLedger::TransferLedger(ManagerReports reports) : m_reports(std::move(reports))
{
}

std::optional<TransferSlot> TransferLedger::find(TransferWay way, uint32_t endpointId) const
{
  const auto found = std::find_if(m_slots.begin(), m_slots.end(), [way, endpointId](const TransferSlot &slot) {
    return slot.way == way && slot.endpointId == endpointId;
  });
  if (found == m_slots.end()) {
    return std::nullopt;
  }
  return *found;
}

std::optional<TransferSlot> TransferLedger::find(quint32 guiId) const
{
  const auto found =
      std::find_if(m_slots.begin(), m_slots.end(), [guiId](const TransferSlot &slot) { return slot.guiId == guiId; });
  if (found == m_slots.end()) {
    return std::nullopt;
  }
  return *found;
}

quint32 TransferLedger::reserve(const QString &name, uint64_t size, const QString &peer, const QString &path)
{
  m_reservedGuiId = m_nextGuiId++;
  m_reservedName = name;
  m_reservedSize = size;
  m_reservedPeer = peer;
  m_reservedPath = path;
  return *m_reservedGuiId;
}

bool TransferLedger::hasReservation() const
{
  return m_reservedGuiId.has_value();
}

std::optional<quint32> TransferLedger::takeReserved()
{
  // A report inside the request may have taken the id already.
  if (!m_reservedGuiId.has_value()) {
    return std::nullopt;
  }
  const auto guiId = *m_reservedGuiId;
  m_reservedGuiId.reset();
  return guiId;
}

TransferSlot TransferLedger::file(
    quint32 guiId, TransferWay way, uint32_t endpointId, const QString &name, uint64_t size, const QString &peer,
    const QString &path
)
{
  TransferSlot slot;
  slot.guiId = guiId;
  slot.way = way;
  slot.endpointId = endpointId;
  slot.name = name;
  slot.size = size;
  slot.peer = peer;
  slot.localPath = path;
  m_slots.push_back(slot);
  return slot;
}

void TransferLedger::forget(quint32 guiId)
{
  std::erase_if(m_slots, [guiId](const TransferSlot &slot) { return slot.guiId == guiId; });
}

void TransferLedger::store(const TransferSlot &slot)
{
  const auto found = std::find_if(m_slots.begin(), m_slots.end(), [&slot](const TransferSlot &item) {
    return item.guiId == slot.guiId;
  });
  if (found != m_slots.end()) {
    *found = slot;
  }
}

std::optional<TransferSlot> TransferLedger::fileSent(uint32_t endpointId)
{
  const auto guiId = takeReserved();
  if (!guiId.has_value()) {
    return std::nullopt;
  }
  return file(*guiId, TransferWay::Sending, endpointId, m_reservedName, m_reservedSize, m_reservedPeer, m_reservedPath);
}

void TransferLedger::fileUnstarted(const QString &error)
{
  const auto guiId = takeReserved();
  if (guiId.has_value()) {
    TransferSlot slot;
    slot.guiId = *guiId;
    slot.name = m_reservedName;
    slot.peer = m_reservedPeer;
    slot.localPath = m_reservedPath;
    end(slot, payload::TransferStates::Failed, error);
  }
}

std::optional<TransferSlot> TransferLedger::fileReceived(
    uint32_t endpointId, const QString &name, uint64_t size, const QString &peer, const QString &path
)
{
  if (auto known = find(TransferWay::Receiving, endpointId)) {
    if (!name.isEmpty()) {
      known->name = name;
    }
    if (size != 0) {
      known->size = size;
    }
    if (!path.isEmpty()) {
      known->localPath = path;
    }
    store(*known);
    return known;
  }
  return file(m_nextGuiId++, TransferWay::Receiving, endpointId, name, size, peer, path);
}

TransferSlot TransferLedger::fileRefused(uint32_t endpointId, const QString &name, const QString &peer)
{
  // An offer is refused before a transfer runs, so its id was never filed.
  return file(m_nextGuiId++, TransferWay::Receiving, endpointId, name, 0, peer, QString());
}

void TransferLedger::fileFresh(const QString &name, const QString &error, const QString &peer, const QString &path)
{
  TransferSlot slot;
  slot.guiId = m_nextGuiId++;
  slot.name = name;
  slot.peer = peer;
  slot.localPath = path;
  end(slot, payload::TransferStates::Failed, error);
}

void TransferLedger::note(const TransferSlot &slot, const QString &error)
{
  publish(slot, payload::TransferStates::Sending, slot.transferred, error, false);
}

quint32 TransferLedger::freshId()
{
  return m_nextGuiId++;
}

void TransferLedger::progress(const TransferSlot &slot, uint64_t transferred)
{
  auto current = slot;
  current.transferred = transferred;
  store(current);
  const auto state =
      slot.way == TransferWay::Sending ? payload::TransferStates::Sending : payload::TransferStates::Receiving;
  publish(current, state, transferred, QString(), false);
}

void TransferLedger::end(const TransferSlot &slot, const QString &state, const QString &error)
{
  // What the book knows is what was reported last, whatever the caller holds.
  const auto known = find(slot.guiId);
  publish(known.has_value() ? *known : slot, state, known.has_value() ? known->transferred : 0, error, true);
}

void TransferLedger::publish(
    const TransferSlot &slot, const QString &state, uint64_t transferred, const QString &error, bool ended
)
{
  if (m_reports.transfer) {
    payload::FileTransferState report;
    report.id = slot.guiId;
    report.state = state;
    report.transferred = static_cast<qint64>(transferred);
    report.size = static_cast<qint64>(slot.size);
    report.error = error;
    report.name = slot.name;
    report.peer = slot.peer;
    report.path = slot.localPath;
    report.role =
        slot.way == TransferWay::Sending ? payload::TransferStates::Sending : payload::TransferStates::Receiving;
    m_reports.transfer(report);
  }
  if (ended) {
    forget(slot.guiId);
  }
}

void TransferLedger::rename(quint32 guiId, const QString &name)
{
  if (auto slot = find(guiId)) {
    slot->name = name;
    store(*slot);
  }
}

void TransferLedger::clear()
{
  m_slots.clear();
  m_reservedGuiId.reset();
  m_reservedPeer.clear();
  m_reservedPath.clear();
}

} // namespace deskflow::client
