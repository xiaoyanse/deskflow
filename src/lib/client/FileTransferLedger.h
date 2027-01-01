/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#pragma once

#include "common/IpcPayload.h"

#include <QString>
#include <QStringList>

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace deskflow::client {

namespace payload = ::deskflow::ipc;

/**
 * @brief ManagerReports is how the manager tells the GUI what happened. A
 * transfer state carries the id the GUI cancels by.
 */
struct ManagerReports
{
  std::function<void(const payload::FileTransferState &state)> transfer;
  /// targets tells the targets, and where in the layout each computer named
  /// in places is; places is empty while the layout is not known.
  std::function<void(const QStringList &targets, const QList<payload::FileTargetPlace> &places)> targets;
  /// receiveRequest asks the user to take a file; receiveResolved ends
  /// such a request that ended without the user's answer.
  std::function<void(const payload::FileReceiveRequest &request)> receiveRequest;
  std::function<void(const payload::FileReceiveResolved &resolved)> receiveResolved;
};

enum class TransferWay : uint8_t
{
  Sending,
  Receiving
};

/// TransferSlot ties the id of the GUI to the id of the wire.
struct TransferSlot
{
  quint32 guiId = 0;
  TransferWay way = TransferWay::Sending;
  uint32_t endpointId = 0;
  QString name;
  uint64_t size = 0;
  /// transferred is what the last progress report said; an ending report
  /// repeats it, so the GUI does not show a transfer falling back to zero.
  uint64_t transferred = 0;
  /// peer is the name of the computer at the other end; localPath is the
  /// local file, the source of a send and the expected landing file of a
  /// receive. Both go into every report, so the GUI can tell which file of
  /// which computer it is about.
  QString peer;
  QString localPath;
};

/**
 * @brief TransferLedger is the book of the transfers the GUI knows: it hands
 * out the ids of the GUI and tells the GUI what became of each.
 *
 * The endpoints of a connection count their ids from 1 in each direction, so
 * the id of the wire alone does not tell a sent file from a received one.
 * Every transfer gets an id here that no other transfer had. A sent transfer
 * takes the id its request reserved, so a report that comes before the
 * request returned is filed under the same id; a received one is filed when
 * it first reports. A transfer that ended leaves the book.
 */
class TransferLedger
{
public:
  explicit TransferLedger(ManagerReports reports);

  /// find is the slot of the transfer \p way knows by \p endpointId.
  std::optional<TransferSlot> find(TransferWay way, uint32_t endpointId) const;
  /// find is the slot the GUI knows by \p guiId.
  std::optional<TransferSlot> find(quint32 guiId) const;

  /// @name Sent transfers
  //@{
  /// reserve takes the id for the request that offers \p name of \p size
  /// bytes of the local file at \p path to \p peer; the reservation ends
  /// with the request.
  quint32 reserve(const QString &name, uint64_t size, const QString &peer, const QString &path);
  /// reservation tells whether a reserved id was not taken by a report.
  bool hasReservation() const;
  /// fileSent files the started transfer under the reserved id.
  std::optional<TransferSlot> fileSent(uint32_t endpointId);
  /// fileUnstarted reports the reserved request as failed and ends it.
  void fileUnstarted(const QString &error);
  //@}

  /// @name Received transfers
  //@{
  /// fileReceived is the slot of a transfer that reports; one the GUI has
  /// not heard of is filed under the next id with \p name and \p size. A slot
  /// that exists takes a \p name, \p size or \p path that is not empty over.
  std::optional<TransferSlot>
  fileReceived(uint32_t endpointId, const QString &name, uint64_t size, const QString &peer, const QString &path);
  /// fileRefused files an offer that was refused under the next id. No file
  /// of it ever landed here, so the slot carries no path.
  TransferSlot fileRefused(uint32_t endpointId, const QString &name, const QString &peer);
  //@}

  /// fileFresh is a request that cannot start: it gets an id of its own and
  /// ends at once.
  void fileFresh(const QString &name, const QString &error, const QString &peer, const QString &path);

  /// progress tells the GUI that \p slot got \p transferred bytes so far and
  /// keeps that, in the state of its direction.
  void progress(const TransferSlot &slot, uint64_t transferred);
  /// end tells the GUI that \p slot is over, with the bytes it had reached;
  /// \p error is empty unless the transfer failed. The transfer leaves the book.
  void end(const TransferSlot &slot, const QString &state, const QString &error);

  /// rename notes the final name of a sent transfer.
  void rename(quint32 guiId, const QString &name);

  /// freshId is a number of the GUI that no transfer has, for a request
  /// that is not a transfer.
  quint32 freshId();
  /// note tells the GUI that \p slot goes on and what it waits for, in
  /// \p error, as a word the GUI shows next to the progress.
  void note(const TransferSlot &slot, const QString &error);

  /// clear forgets every transfer.
  void clear();

private:
  std::optional<quint32> takeReserved();
  TransferSlot file(
      quint32 guiId, TransferWay way, uint32_t endpointId, const QString &name, uint64_t size, const QString &peer,
      const QString &path
  );
  void forget(quint32 guiId);
  void publish(const TransferSlot &slot, const QString &state, uint64_t transferred, const QString &error, bool ended);
  /// store keeps what a report said about a transfer that goes on.
  void store(const TransferSlot &slot);

  ManagerReports m_reports;
  std::vector<TransferSlot> m_slots;
  quint32 m_nextGuiId = 1;
  std::optional<quint32> m_reservedGuiId;
  QString m_reservedName;
  uint64_t m_reservedSize = 0;
  QString m_reservedPeer;
  QString m_reservedPath;
};

} // namespace deskflow::client
