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
 * @brief FileTransferState reports the progress or the outcome of a transfer, core to GUI.
 */
struct FileTransferState
{
  quint32 id{0};
  QString state;
  qint64 transferred{0};
  qint64 size{0};
  QString error;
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
