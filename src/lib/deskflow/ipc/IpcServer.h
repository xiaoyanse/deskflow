/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2025-2026 Synergy App Ltd
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QHash>
#include <QObject>
#include <QSet>

class QLocalServer;
class QLocalSocket;

namespace deskflow::core::ipc {

class IpcServer : public QObject
{
  Q_OBJECT

public:
  explicit IpcServer(QObject *parent, const QString &serverName, const QString &typeName);
  ~IpcServer() override;

  // Returns false when another process already owns the name or the platform refuses the listen.
  bool listen();
  void broadcastCommand(const QString &command, const QString &args = "");

  bool isListening() const;
  QString errorString() const;

  // Test observability of the pending queue rules.
  int pendingMessageCount() const
  {
    return static_cast<int>(m_pendingMessages.size());
  }
  QStringList pendingMessages() const
  {
    return m_pendingMessages;
  }
  int droppedTransientCount() const
  {
    return m_droppedTransient;
  }
  int droppedOverflowCount() const
  {
    return m_droppedOverflow;
  }

Q_SIGNALS:
  void logLevelChanged(const QString &logLevel);
  void configFileChanged(const QString &configFile);
  void startProcessRequested();
  void stopProcessRequested();
  void clearSettingsRequested();

protected:
  /**!
   * Write a message to the client socket and append a newline character.
   *
   * \param clientSocket The client socket to write to.
   * \param message The message to write (without trailing newline).
   */
  void writeToClientSocket(QLocalSocket *&clientSocket, const QString &message) const;

  /**!
   * True when the client has completed the hello handshake on this socket.
   */
  bool isClientHandshaken(QLocalSocket *clientSocket) const;

private:
  void processMessage(QLocalSocket *clientSocket, const QString &message);
  virtual void processCommand(QLocalSocket *clientSocket, const QString &command, const QStringList &parts) = 0;
  bool isNameInUse() const;
  void handleNewConnection();
  void handleReadyRead();
  void handleDisconnected();
  void handleErrorOccurred();
  void enqueuePendingMessage(const QString &command, const QString &message);
  void forgetClient(QLocalSocket *clientSocket);

  QLocalServer *m_server;
  QSet<QLocalSocket *> m_clients;
  QSet<QLocalSocket *> m_handshakenClients;
  QHash<QLocalSocket *, QByteArray> m_partialMessages;
  QString m_serverName;
  QStringList m_pendingMessages;
  int m_droppedTransient = 0;
  int m_droppedOverflow = 0;
  QByteArray m_typeName;
};

} // namespace deskflow::core::ipc
