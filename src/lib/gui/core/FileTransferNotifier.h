/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QString>

#include <functional>

namespace deskflow::gui {

class FileTransferController;

/**
 * @brief FileTransferNotifier turns the controller's transfer states into tray
 *        notifications for the local user.
 *
 * A file that landed on this computer shows a "received" message while the
 * notify-on-receive setting is on; a failed incoming transfer shows its
 * reason. Each transfer id notifies at most once and failures of the same
 * file merge within a short window; the running states stay silent and a
 * finished send never notifies. A transfer the user was asked about before
 * does not notify again when it succeeds.
 * The pop-up itself goes through an injected callback so tests run without a
 * tray; when no callback is installed the message is skipped with a debug
 * line.
 */
class FileTransferNotifier : public QObject
{
  Q_OBJECT

public:
  using ShowMessage = std::function<void(const QString &title, const QString &body)>;

  explicit FileTransferNotifier(FileTransferController *controller, QObject *parent = nullptr);

  /**
   * @brief setShowMessage installs the pop-up action; the main window hands over
   *        its tray message, tests record the messages instead.
   */
  void setShowMessage(const ShowMessage &showMessage);

  /**
   * @brief failureText renders the error word of a failed transfer as readable
   *        text; an unknown word reads as a plain failure. It is the one
   *        place that maps a reason word, so every display reads it here.
   */
  static QString failureText(const QString &error);

private Q_SLOTS:
  void onTransferStatusUpdated(
      quint32 id, const QString &state, qint64 transferred, qint64 size, const QString &error, const QString &name
  );
  void onFileReceiveRequested(quint32 id, const QString &name, qint64 size);

private:
  void showReceived(quint32 id, const QString &name);
  void showFailure(quint32 id, const QString &name, const QString &error);
  bool notifyOnReceive() const;

  FileTransferController *m_controller = nullptr;
  ShowMessage m_showMessage;
  QSet<quint32> m_notifiedIds;
  QSet<quint32> m_askedIds;
  QHash<quint32, QString> m_directions;
  QHash<QString, qint64> m_lastFailureMs;
  QElapsedTimer m_clock;
};

} // namespace deskflow::gui
