/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2025-2026 Synergy App Ltd
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "IpcServer.h"

#include "base/Log.h"
#include "common/IpcPayload.h"
#include "common/SwitchNoticePayload.h"
#include "common/VersionInfo.h"

#include <QLocalServer>
#include <QLocalSocket>

namespace deskflow::core::ipc {

namespace payload = ::deskflow::ipc;

// Matches the protocol limit for a single string; no ipc message should be larger.
constexpr qsizetype kMaxPartialMessageSize = 1024 * 1024;

// Cap of messages queued while no client is connected; per command only the newest is kept.
constexpr qsizetype kMaxPendingMessages = 16;

// Upper bound for asking whether a server already answers on the name; the answer is immediate.
constexpr int kNameProbeTimeoutMs = 250;

IpcServer::IpcServer(QObject *parent, const QString &serverName, const QString &typeName)
    : QObject(parent),
      m_server{new QLocalServer(this)}, // NOSONAR - Qt memory
      m_serverName(serverName),
      m_typeName(typeName.toUtf8())
{
  // do nothing
}

IpcServer::~IpcServer()
{
  m_server->close();
}

bool IpcServer::listen()
{
  // IPC server normally runs as system, but GUI runs as regular user, so we need to allow world access.
  m_server->setSocketOptions(QLocalServer::WorldAccessOption);

  connect(m_server, &QLocalServer::newConnection, this, &IpcServer::handleNewConnection);

  // Probing comes first: on macOS a stale socket file must be removed before listening, but removing
  // the file of a live server would let this instance take over its name silently.
  if (isNameInUse()) {
    LOG_ERR(
        "%s ipc server name already in use by another process: %s", m_typeName.constData(),
        m_serverName.toUtf8().constData()
    );
    return false;
  }

  QLocalServer::removeServer(m_serverName);
  if (!m_server->listen(m_serverName)) {
    LOG_ERR(
        "%s ipc server failed to listen on: %s (%s)", m_typeName.constData(), m_serverName.toUtf8().constData(),
        m_server->errorString().toUtf8().constData()
    );
    return false;
  }

  LOG_DEBUG("%s ipc server listening on: %s", m_typeName.constData(), m_serverName.toUtf8().constData());
  return true;
}

bool IpcServer::isListening() const
{
  return m_server->isListening();
}

QString IpcServer::errorString() const
{
  return m_server->errorString();
}

bool IpcServer::isNameInUse() const
{
  QLocalSocket probe;
  probe.connectToServer(m_serverName);
  if (probe.waitForConnected(kNameProbeTimeoutMs)) {
    probe.disconnectFromServer();
    return true;
  }

  // A missing or refused name is free; any other outcome (access denied, timeout) is no proof of that.
  return probe.error() != QLocalSocket::ServerNotFoundError && probe.error() != QLocalSocket::ConnectionRefusedError;
}

void IpcServer::handleNewConnection()
{
  QLocalSocket *clientSocket = m_server->nextPendingConnection();
  if (!clientSocket) {
    LOG_ERR("%s ipc server failed to get new connection", m_typeName.constData());
    return;
  }

  LOG_DEBUG("%s ipc server got new connection", m_typeName.constData());
  m_clients.insert(clientSocket);

  connect(clientSocket, &QLocalSocket::readyRead, this, &IpcServer::handleReadyRead);
  connect(clientSocket, &QLocalSocket::disconnected, this, &IpcServer::handleDisconnected);
  connect(clientSocket, &QLocalSocket::errorOccurred, this, &IpcServer::handleErrorOccurred);
}

void IpcServer::handleReadyRead()
{
  const auto clientSocket = qobject_cast<QLocalSocket *>(sender());
  LOG_VERBOSE("%s ipc server ready to read data", m_typeName.constData());

  QByteArray data = m_partialMessages.take(clientSocket) + clientSocket->readAll();
  if (data.isEmpty()) {
    LOG_WARN("%s ipc server got empty message", m_typeName.constData());
    return;
  }

  // A message can arrive across several reads; an unterminated tail is buffered per client.
  // Each message may be at most kMaxPartialMessageSize bytes, newline not counted.
  while (true) {
    const auto index = data.indexOf('\n');
    const auto messageSize = index < 0 ? data.size() : index;
    if (messageSize > kMaxPartialMessageSize) {
      LOG_ERR("%s ipc server message too large, disconnecting client", m_typeName.constData());
      clientSocket->disconnectFromServer();
      return;
    }
    if (index < 0) {
      break;
    }

    QString message = QString::fromUtf8(data.left(index));
    data.remove(0, index + 1);
    processMessage(clientSocket, message);
  }

  if (!data.isEmpty()) {
    m_partialMessages.insert(clientSocket, data);
  }
}

void IpcServer::handleDisconnected()
{
  const auto clientSocket = qobject_cast<QLocalSocket *>(sender());
  LOG_DEBUG("%s ipc server client disconnected", m_typeName.constData());
  forgetClient(clientSocket);
  clientSocket->deleteLater();
}

void IpcServer::handleErrorOccurred()
{
  const auto clientSocket = qobject_cast<QLocalSocket *>(sender());
  if (clientSocket->error() == QLocalSocket::PeerClosedError) {
    LOG_DEBUG("%s ipc server client closed connection", m_typeName.constData());
  } else {
    LOG_ERR("%s ipc server client error: %s", m_typeName.constData(), clientSocket->errorString().toUtf8().constData());
  }

  forgetClient(clientSocket);
  clientSocket->deleteLater();
}

void IpcServer::forgetClient(QLocalSocket *clientSocket)
{
  m_clients.remove(clientSocket);
  m_handshakenClients.remove(clientSocket);
  m_partialMessages.remove(clientSocket);
}

bool IpcServer::isClientHandshaken(QLocalSocket *clientSocket) const
{
  return m_handshakenClients.contains(clientSocket);
}

void IpcServer::processMessage(QLocalSocket *clientSocket, const QString &message)
{
  LOG_VERBOSE("%s ipc server got message: %s", m_typeName.constData(), message.toUtf8().constData());
  const auto parts = message.split('=');
  if (parts.isEmpty()) {
    LOG_ERR("%s ipc server got invalid message: %s", m_typeName.constData(), message.toUtf8().constData());
    writeToClientSocket(clientSocket, QStringLiteral("error"));
    return;
  }

  if (const auto &command = parts.at(0); command == QStringLiteral("hello")) {
    if (parts.size() < 2) {
      LOG_ERR("%s ipc client hello missing version", m_typeName.constData());
      writeToClientSocket(clientSocket, "error=missing version");
      clientSocket->flush();
      clientSocket->disconnectFromServer();
      return;
    }

    const auto versionId = QStringLiteral("%1+%2").arg(kVersion, kVersionGitSha);
    const auto clientVersion = parts.at(1);
    LOG_DEBUG("%s ipc server got hello message (version: %s)", m_typeName.constData(), versionId.toUtf8().constData());

    if (clientVersion != versionId) {
      LOG_WARN(
          "%s ipc client version mismatch (client: %s, server: %s)", m_typeName.constData(),
          clientVersion.toUtf8().constData(), versionId.toUtf8().constData()
      );
      writeToClientSocket(clientSocket, QStringLiteral("versionMismatch=%1").arg(versionId));
      clientSocket->flush();
      return;
    }

    LOG_DEBUG("%s ipc server sending hello back", m_typeName.constData());
    writeToClientSocket(clientSocket, QStringLiteral("hello=%1").arg(versionId));
    // The handshake is complete; commands on this socket are accepted from now on.
    m_handshakenClients.insert(clientSocket);

    // Replay messages that were queued before any clients connected.
    LOG_VERBOSE("ipc server replaying %d pending messages", m_pendingMessages.size());
    for (const auto &pending : std::as_const(m_pendingMessages)) {
      LOG_VERBOSE("%s ipc server replaying: %s", m_typeName.constData(), pending.toUtf8().constData());
      writeToClientSocket(clientSocket, pending);
    }
    m_pendingMessages.clear();
  } else if (command == QStringLiteral("noop")) {
    LOG_DEBUG("%s ipc server got noop message", m_typeName.constData());
    writeToClientSocket(clientSocket, QStringLiteral("ok"));
  } else {
    processCommand(clientSocket, command, parts);
  }

  clientSocket->flush();
}

void IpcServer::broadcastCommand(const QString &command, const QString &args)
{
  const auto message = args.isEmpty() ? command : QStringLiteral("%1=%2").arg(command, args);

  if (m_clients.isEmpty()) {
    // File and pause messages describe a transfer or pause moment; replaying a stale
    // one to the next client would show state that no longer holds.
    const bool transient =
        command == payload::Commands::FileTransferState || command == payload::Commands::FileTargets ||
        command == payload::Commands::FileReceiveRequest || command == payload::Commands::SwitchPauseState ||
        command == payload::SwitchNoticeCommand;
    if (transient) {
      LOG_VERBOSE(
          "%s ipc server has no clients, transient message dropped: %s", m_typeName.constData(),
          message.toUtf8().constData()
      );
      ++m_droppedTransient;
      return;
    }
    enqueuePendingMessage(command, message);
    return;
  }

  LOG_VERBOSE(
      "%s ipc server broadcasting message to %d clients: %s", m_typeName.constData(), m_clients.size(),
      message.toUtf8().constData()
  );
  for (auto *client : std::as_const(m_clients)) {
    writeToClientSocket(client, message);
    client->flush();
  }
}

void IpcServer::enqueuePendingMessage(const QString &command, const QString &message)
{
  // Keep only the newest entry per command; an older entry for the same command is stale.
  for (qsizetype i = m_pendingMessages.size() - 1; i >= 0; --i) {
    if (m_pendingMessages.at(i).section(QLatin1Char('='), 0, 0) == command) {
      m_pendingMessages.removeAt(i);
    }
  }

  if (m_pendingMessages.size() >= kMaxPendingMessages) {
    LOG_WARN(
        "%s ipc server pending queue is full, message dropped: %s", m_typeName.constData(), message.toUtf8().constData()
    );
    ++m_droppedOverflow;
    return;
  }

  LOG_VERBOSE("%s ipc server has no clients, message queued: %s", m_typeName.constData(), message.toUtf8().constData());
  m_pendingMessages.append(message);
}

void IpcServer::writeToClientSocket(QLocalSocket *&clientSocket, const QString &message) const
{
  QByteArray messageData = message.toUtf8() + '\n';
  qint64 bytesWritten = clientSocket->write(messageData);
  if (bytesWritten != messageData.size()) {
    LOG_ERR("%s ipc server failed to write full message to client socket", m_typeName.constData());
  } else {
    LOG_VERBOSE(
        "%s ipc server wrote message to client socket: %s", m_typeName.constData(), message.toUtf8().constData()
    );
  }
}

} // namespace deskflow::core::ipc
