/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <QStringList>

#include <optional>

/**
 * @file IpcPayload.h
 * @brief Payloads of the file transfer commands on the local IPC channel.
 *
 * A message is `command=` followed by base64url (no padding) of a compact JSON
 * object, so the argument never contains `=` or a newline.
 */
namespace deskflow::ipc {

/**
 * @brief Command names shared by the GUI client and the core server.
 */
struct Commands
{
  inline static const QString FileSettings = QStringLiteral("fileSettings");
  inline static const QString FileSend = QStringLiteral("fileSend");
  inline static const QString FileCancel = QStringLiteral("fileCancel");
  inline static const QString FileTargetsRequest = QStringLiteral("fileTargetsRequest");
  inline static const QString FileReceiveReply = QStringLiteral("fileReceiveReply");
  inline static const QString SwitchPause = QStringLiteral("switchPause");
  inline static const QString FileTransferState = QStringLiteral("fileTransferState");
  inline static const QString FileTargets = QStringLiteral("fileTargets");
  inline static const QString FileReceiveRequest = QStringLiteral("fileReceiveRequest");
  inline static const QString SwitchPauseState = QStringLiteral("switchPauseState");
};

/**
 * @brief MaxPauseSeconds is the longest switch pause the core grants, in seconds.
 */
constexpr int MaxPauseSeconds = 30;

/**
 * @brief MaxTargets is the largest target list, the same limit as the network target list.
 */
constexpr qsizetype MaxTargets = 64;

/**
 * @brief FileSettings holds the feature switch and limits, GUI to core.
 */
struct FileSettings
{
  bool enabled{false};
  QString receiveDir;
  bool askBeforeReceive{false};
  qint64 maxSizeMb{0};
};

/**
 * @brief FileSend names the target computer and the local file to read, GUI to core.
 */
struct FileSend
{
  QString target;
  QString path;
};

/**
 * @brief FileCancel stops one transfer, GUI to core.
 */
struct FileCancel
{
  quint32 id{0};
};

/**
 * @brief FileReceiveReply answers a receive request, GUI to core.
 */
struct FileReceiveReply
{
  quint32 id{0};
  bool accept{false};
};

/**
 * @brief SwitchPause asks for an edge switch pause; 0 releases it, GUI to core.
 */
struct SwitchPause
{
  int seconds{0};
};

/**
 * @brief FileTargets lists the computers a file can be sent to, core to GUI.
 */
struct FileTargets
{
  QStringList targets;
  int edges{0};
};

/**
 * @brief FileReceiveRequest asks the user to accept an incoming file, core to GUI.
 */
struct FileReceiveRequest
{
  quint32 id{0};
  QString name;
  qint64 size{0};
};

/**
 * @brief TransferStates are the state values of FileTransferState; the primary and
 * the secondary cores write the same words and the GUI shows them as they are.
 *
 * Sending and receiving are the two directions while they run, with the bytes
 * so far; finished means a file of this computer landed on the peer, received
 * a file of the peer landed here; failed and cancelled end a transfer.
 */
struct TransferStates
{
  inline static const QString Sending = QStringLiteral("sending");
  inline static const QString Receiving = QStringLiteral("receiving");
  inline static const QString Finished = QStringLiteral("finished");
  inline static const QString Failed = QStringLiteral("failed");
  inline static const QString Cancelled = QStringLiteral("cancelled");
  inline static const QString Received = QStringLiteral("received");
};

/**
 * @brief TransferReasons are the words a failed transfer carries in error.
 *
 * A refusal by policy is a failure like any other and carries its word here;
 * with a protocol result code the error is "word (code)".
 */
struct TransferReasons
{
  inline static const QString Disabled = QStringLiteral("disabled");
  inline static const QString Busy = QStringLiteral("busy");
  inline static const QString TooLarge = QStringLiteral("too-large");
  inline static const QString NoTarget = QStringLiteral("no-target");
  inline static const QString OldVersion = QStringLiteral("old-version");
  inline static const QString PeerRejected = QStringLiteral("peer-rejected");
  inline static const QString PeerCancelled = QStringLiteral("peer-cancelled");
  inline static const QString Cancelled = QStringLiteral("cancelled");
  inline static const QString Stalled = QStringLiteral("stalled");
  inline static const QString PeerGone = QStringLiteral("peer-gone");
  inline static const QString Digest = QStringLiteral("digest");
  inline static const QString Disk = QStringLiteral("disk");
  inline static const QString NoResult = QStringLiteral("no-result");
  inline static const QString InvalidData = QStringLiteral("invalid-data");
  inline static const QString Ask = QStringLiteral("ask");
  inline static const QString Unanswered = QStringLiteral("unanswered");
  inline static const QString Asked = QStringLiteral("asked");
};

/**
 * @brief FileTransferState reports the progress or the outcome of a transfer, core to GUI.
 *
 * The name is the final name of a file that landed or was sent; it is optional
 * and left out when empty, so a payload without it reads as before.
 */
struct FileTransferState
{
  quint32 id{0};
  QString state;
  qint64 transferred{0};
  qint64 size{0};
  QString error;
  QString name;
};

/**
 * @brief SwitchPauseState reports the current switch pause, core to GUI.
 */
struct SwitchPauseState
{
  bool paused{false};
  int secondsLeft{0};
};

QJsonObject toJson(const FileSettings &value);
QJsonObject toJson(const FileSend &value);
QJsonObject toJson(const FileCancel &value);
QJsonObject toJson(const FileReceiveReply &value);
QJsonObject toJson(const SwitchPause &value);
QJsonObject toJson(const FileTargets &value);
QJsonObject toJson(const FileReceiveRequest &value);
QJsonObject toJson(const FileTransferState &value);
QJsonObject toJson(const SwitchPauseState &value);

template <typename T> std::optional<T> fromJson(const QJsonObject &object);

/**
 * @brief encodeBase64Url encodes bytes as base64url without padding.
 */
QString encodeBase64Url(const QByteArray &bytes);

/**
 * @brief decodeBase64Url decodes unpadded base64url; nullopt for malformed text.
 */
std::optional<QByteArray> decodeBase64Url(const QString &text);

/**
 * @brief encodePayload serialises a payload to its IPC argument.
 */
template <typename T> QString encodePayload(const T &value)
{
  return encodeBase64Url(QJsonDocument(toJson(value)).toJson(QJsonDocument::Compact));
}

/**
 * @brief decodePayload parses an IPC argument; nullopt when it is not a valid payload.
 */
template <typename T> std::optional<T> decodePayload(const QString &argument)
{
  const auto bytes = decodeBase64Url(argument);
  if (!bytes) {
    return std::nullopt;
  }

  QJsonParseError error;
  const auto document = QJsonDocument::fromJson(*bytes, &error);
  if (error.error != QJsonParseError::NoError || !document.isObject()) {
    return std::nullopt;
  }

  return fromJson<T>(document.object());
}

} // namespace deskflow::ipc
