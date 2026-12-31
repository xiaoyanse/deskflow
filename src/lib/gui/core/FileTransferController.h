/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "common/IpcPayload.h"

#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QStringList>

namespace deskflow::gui {

namespace ipc {
class CoreIpcClient;
} // namespace ipc

/**
 * @brief FileTransferStatus is the last state the core reported for one transfer.
 */
struct FileTransferStatus
{
  quint32 id{0};
  QString state;
  qint64 transferred{0};
  qint64 size{0};
  QString error;
  QString name;
};

/**
 * @brief FileTransferController turns GUI actions into core commands and core
 * state messages into properties, ready for the drop window and the tray to bind.
 *
 * The controller owns no lifecycle rules: it keeps the last state reported per
 * transfer id and leaves the interpretation of the state strings to the views.
 * Ended transfers leave the table after a fixed count; running ones stay.
 * The controller exists for the whole main window lifetime, so the client is
 * null until the core runs; the main window hands over a fresh controller when
 * the core restarts with a fresh client.
 */
class FileTransferController : public QObject
{
  Q_OBJECT

public:
  explicit FileTransferController(ipc::CoreIpcClient *client, QObject *parent = nullptr);

  // actions, encoded and sent to the core
  void sendFile(const QString &target, const QString &path);
  void cancelFile(quint32 id);
  void replyFileReceive(quint32 id, bool accept);
  void requestFileTargets();

  /**
   * @brief setSwitchPause pauses edge switching for the given seconds; 0 releases it.
   */
  void setSwitchPause(int seconds);

  /**
   * @brief pauseSwitch asks for the longest pause the core grants; the drop window
   *        renews it while it is shown.
   */
  void pauseSwitch();

  /**
   * @brief releaseSwitchPause releases the pause by sending zero seconds.
   */
  void releaseSwitchPause();

  // last state reported by the core
  FileTransferStatus transferStatus(quint32 id) const;
  QList<quint32> transferIds() const;
  QStringList fileTargets() const;
  int targetEdges() const;
  deskflow::ipc::FileReceiveRequest receiveRequest() const;
  bool isSwitchPaused() const;
  int switchPauseSecondsLeft() const;

Q_SIGNALS:
  void transferStatusUpdated(
      quint32 id, const QString &state, qint64 transferred, qint64 size, const QString &error, const QString &name
  );
  void fileTargetsReceived(const QStringList &targets, int edges);
  void fileReceiveRequested(quint32 id, const QString &name, qint64 size);
  void switchPauseUpdated(bool paused, int secondsLeft);

private Q_SLOTS:
  void onCommandReceived(const QString &command, const QString &args);

private:
  void onTransferState(const QString &args);
  void storeTransferState(const deskflow::ipc::FileTransferState &state);

private:
  QPointer<ipc::CoreIpcClient> m_client;
  QHash<quint32, FileTransferStatus> m_statuses;
  QList<quint32> m_resultOrder;
  deskflow::ipc::FileTargets m_targets;
  deskflow::ipc::FileReceiveRequest m_receiveRequest;
  deskflow::ipc::SwitchPauseState m_switchPauseState;
};

} // namespace deskflow::gui
