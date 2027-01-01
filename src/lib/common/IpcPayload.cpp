/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "IpcPayload.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonValue>

#include <cmath>
#include <cstdlib>
#include <limits>
#include <type_traits>
#include <utility>

namespace deskflow::ipc {

namespace {

const QString kEnabled = QStringLiteral("enabled");
const QString kReceiveDir = QStringLiteral("receiveDir");
const QString kAskBeforeReceive = QStringLiteral("askBeforeReceive");
const QString kMaxSizeMb = QStringLiteral("maxSizeMb");
const QString kTarget = QStringLiteral("target");
const QString kPath = QStringLiteral("path");
const QString kId = QStringLiteral("id");
const QString kAccept = QStringLiteral("accept");
const QString kSeconds = QStringLiteral("seconds");
const QString kTargets = QStringLiteral("targets");
const QString kEdges = QStringLiteral("edges");
const QString kPlaces = QStringLiteral("places");
const QString kCol = QStringLiteral("col");
const QString kRow = QStringLiteral("row");
const QString kSelf = QStringLiteral("isSelf");
const QString kName = QStringLiteral("name");
const QString kSize = QStringLiteral("size");
const QString kState = QStringLiteral("state");
const QString kTransferred = QStringLiteral("transferred");
const QString kError = QStringLiteral("error");
const QString kPaused = QStringLiteral("paused");
const QString kSecondsLeft = QStringLiteral("secondsLeft");
const QString kReason = QStringLiteral("reason");
const QString kSource = QStringLiteral("source");
const QString kSendRate = QStringLiteral("sendRateKb");
const QString kPasteEnabled = QStringLiteral("pasteEnabled");
const QString kPeer = QStringLiteral("peer");
const QString kRole = QStringLiteral("role");

bool isInteger(double value)
{
  return std::isfinite(value) && value == std::floor(value);
}

/**
 * @brief makeObject builds an object from key-value pairs.
 */
QJsonObject makeObject(std::initializer_list<std::pair<QString, QJsonValue>> items)
{
  QJsonObject object;
  for (const auto &item : items) {
    object.insert(item.first, item.second);
  }
  return object;
}

/**
 * @brief readValue reads a required field; false when it is missing or has another type.
 */
bool readValue(const QJsonObject &object, const QString &key, bool &value)
{
  const auto json = object.value(key);
  if (!json.isBool()) {
    return false;
  }
  value = json.toBool();
  return true;
}

bool readValue(const QJsonObject &object, const QString &key, QString &value)
{
  const auto json = object.value(key);
  if (!json.isString()) {
    return false;
  }
  value = json.toString();
  return true;
}

bool readValue(const QJsonObject &object, const QString &key, QStringList &value)
{
  const auto json = object.value(key);
  if (!json.isArray()) {
    return false;
  }
  for (const auto &item : json.toArray()) {
    if (!item.isString()) {
      return false;
    }
    value.append(item.toString());
  }
  return true;
}

/**
 * @brief readInteger reads a non-negative integer that fits in type T.
 */
template <typename T>
  requires std::is_integral_v<T> && std::is_signed_v<T>
bool readInteger(const QJsonObject &object, const QString &key, T &value)
{
  const auto json = object.value(key);
  if (!json.isDouble()) {
    return false;
  }
  const double number = json.toDouble();
  if (!isInteger(number) || number < 0 || number > static_cast<double>(std::numeric_limits<T>::max())) {
    return false;
  }
  value = static_cast<T>(number);
  return true;
}

bool readValue(const QJsonObject &object, const QString &key, int &value)
{
  return readInteger(object, key, value);
}

bool readValue(const QJsonObject &object, const QString &key, qint64 &value)
{
  return readInteger(object, key, value);
}

/**
 * @brief readOffset reads a column or row of a place: an integer that may be
 * negative, as far from the primary as MaxPlaceOffset.
 */
bool readOffset(const QJsonObject &object, const QString &key, int &value)
{
  const auto json = object.value(key);
  if (!json.isDouble()) {
    return false;
  }
  const double number = json.toDouble();
  if (!isInteger(number) || std::abs(number) > MaxPlaceOffset) {
    return false;
  }
  value = static_cast<int>(number);
  return true;
}

/**
 * @brief readPlaces reads the places of a file target list; an empty list
 * when the key is missing or any place is not valid.
 */
QList<FileTargetPlace> readPlaces(const QJsonValue &json)
{
  QList<FileTargetPlace> places;
  if (!json.isArray()) {
    return places;
  }
  QStringList names;
  bool selfFound = false;
  for (const auto &item : json.toArray()) {
    FileTargetPlace place;
    if (!item.isObject()) {
      return {};
    }
    const auto object = item.toObject();
    const auto self = object.value(kSelf);
    if (!readValue(object, kName, place.name) || place.name.isEmpty() || !readOffset(object, kCol, place.col) ||
        !readOffset(object, kRow, place.row) || (!self.isUndefined() && !self.isBool()) || names.contains(place.name) ||
        (self.toBool() && selfFound)) {
      return {};
    }
    place.isSelf = self.toBool();
    selfFound = selfFound || place.isSelf;
    names.append(place.name);
    places.append(place);
  }
  return places;
}

bool readId(const QJsonObject &object, quint32 &value)
{
  qint64 number = 0;
  if (!readInteger(object, kId, number) || number < 1 || number > std::numeric_limits<quint32>::max()) {
    return false;
  }
  value = static_cast<quint32>(number);
  return true;
}

} // namespace

QJsonObject toJson(const FileSettings &value)
{
  QJsonObject object = makeObject(
      {{kEnabled, value.enabled},
       {kReceiveDir, value.receiveDir},
       {kAskBeforeReceive, value.askBeforeReceive},
       {kMaxSizeMb, static_cast<double>(value.maxSizeMb)}}
  );
  if (value.sendRateKb != 0) {
    object.insert(kSendRate, static_cast<double>(value.sendRateKb));
  }
  if (value.pasteEnabled) {
    object.insert(kPasteEnabled, true);
  }
  return object;
}

QJsonObject toJson(const FileSend &value)
{
  return makeObject({{kTarget, value.target}, {kPath, value.path}});
}

QJsonObject toJson(const FileCancel &value)
{
  return makeObject({{kId, static_cast<double>(value.id)}});
}

QJsonObject toJson(const FileReceiveReply &value)
{
  return makeObject({{kId, static_cast<double>(value.id)}, {kAccept, value.accept}});
}

QJsonObject toJson(const SwitchPause &value)
{
  return makeObject({{kSeconds, value.seconds}});
}

QJsonObject toJson(const FileTargets &value)
{
  auto object = makeObject({{kTargets, QJsonArray::fromStringList(value.targets)}, {kEdges, value.edges}});
  if (!value.places.isEmpty()) {
    QJsonArray places;
    for (const auto &place : value.places) {
      places.append(makeObject({{kName, place.name}, {kCol, place.col}, {kRow, place.row}, {kSelf, place.isSelf}}));
    }
    object.insert(kPlaces, places);
  }
  return object;
}

QJsonObject toJson(const FileReceiveRequest &value)
{
  QJsonObject object = makeObject(
      {{kId, static_cast<double>(value.id)}, {kName, value.name}, {kSize, static_cast<double>(value.size)}}
  );
  if (!value.source.isEmpty()) {
    object.insert(kSource, value.source);
  }
  return object;
}

QJsonObject toJson(const FileReceiveResolved &value)
{
  return makeObject({{kId, static_cast<double>(value.id)}, {kReason, value.reason}});
}

QJsonObject toJson(const FileTransferState &value)
{
  QJsonObject object = makeObject(
      {{kId, static_cast<double>(value.id)},
       {kState, value.state},
       {kTransferred, static_cast<double>(value.transferred)},
       {kSize, static_cast<double>(value.size)},
       {kError, value.error}}
  );
  if (!value.name.isEmpty()) {
    object.insert(kName, value.name);
  }
  if (!value.peer.isEmpty()) {
    object.insert(kPeer, value.peer);
  }
  if (!value.path.isEmpty()) {
    object.insert(kPath, value.path);
  }
  if (!value.role.isEmpty()) {
    object.insert(kRole, value.role);
  }
  return object;
}

QJsonObject toJson(const SwitchPauseState &value)
{
  return makeObject({{kPaused, value.paused}, {kSecondsLeft, value.secondsLeft}});
}

template <> std::optional<FileSettings> fromJson<FileSettings>(const QJsonObject &object)
{
  FileSettings value;
  if (!readValue(object, kEnabled, value.enabled) || !readValue(object, kReceiveDir, value.receiveDir) ||
      !readValue(object, kAskBeforeReceive, value.askBeforeReceive) ||
      !readValue(object, kMaxSizeMb, value.maxSizeMb)) {
    return std::nullopt;
  }
  // the paste switch is optional: a GUI of a version before it sends none,
  // which reads as off; it is read before the send cap, whose missing key
  // returns early
  const auto pasteEnabled = object.value(kPasteEnabled);
  if (!pasteEnabled.isUndefined()) {
    if (!pasteEnabled.isBool()) {
      return std::nullopt;
    }
    value.pasteEnabled = pasteEnabled.toBool();
  }
  // the send cap is optional: a GUI of a version before it sends none, which
  // reads as no cap
  const auto sendRate = object.value(kSendRate);
  if (sendRate.isUndefined()) {
    return value;
  }
  if (!sendRate.isDouble()) {
    return std::nullopt;
  }
  value.sendRateKb = static_cast<qint64>(sendRate.toDouble());
  return value;
}

template <> std::optional<FileSend> fromJson<FileSend>(const QJsonObject &object)
{
  FileSend value;
  if (!readValue(object, kTarget, value.target) || !readValue(object, kPath, value.path) || value.target.isEmpty() ||
      value.path.isEmpty()) {
    return std::nullopt;
  }
  return value;
}

template <> std::optional<FileCancel> fromJson<FileCancel>(const QJsonObject &object)
{
  FileCancel value;
  if (!readId(object, value.id)) {
    return std::nullopt;
  }
  return value;
}

template <> std::optional<FileReceiveReply> fromJson<FileReceiveReply>(const QJsonObject &object)
{
  FileReceiveReply value;
  if (!readId(object, value.id) || !readValue(object, kAccept, value.accept)) {
    return std::nullopt;
  }
  return value;
}

template <> std::optional<SwitchPause> fromJson<SwitchPause>(const QJsonObject &object)
{
  SwitchPause value;
  if (!readValue(object, kSeconds, value.seconds) || value.seconds > MaxPauseSeconds) {
    return std::nullopt;
  }
  return value;
}

template <> std::optional<FileTargets> fromJson<FileTargets>(const QJsonObject &object)
{
  FileTargets value;
  if (!readValue(object, kTargets, value.targets) || !readValue(object, kEdges, value.edges) ||
      value.targets.size() > MaxTargets) {
    return std::nullopt;
  }
  for (const auto &target : value.targets) {
    if (target.isEmpty()) {
      return std::nullopt;
    }
  }
  // places is optional: what is not a list of valid places reads as none
  value.places = readPlaces(object.value(kPlaces));
  return value;
}

template <> std::optional<FileReceiveRequest> fromJson<FileReceiveRequest>(const QJsonObject &object)
{
  FileReceiveRequest value;
  if (!readId(object, value.id) || !readValue(object, kName, value.name) || value.name.isEmpty() ||
      !readValue(object, kSize, value.size)) {
    return std::nullopt;
  }
  const auto source = object.value(kSource);
  if (!source.isString() && !source.isUndefined()) {
    return std::nullopt;
  }
  value.source = source.toString();
  return value;
}

template <> std::optional<FileReceiveResolved> fromJson<FileReceiveResolved>(const QJsonObject &object)
{
  FileReceiveResolved value;
  if (!readId(object, value.id) || !readValue(object, kReason, value.reason)) {
    return std::nullopt;
  }
  static const QStringList reasons = {
      ReceiveResolutionReasons::Accepted,
      ReceiveResolutionReasons::Declined,
      ReceiveResolutionReasons::TimedOut,
      ReceiveResolutionReasons::Cancelled
  };
  if (!reasons.contains(value.reason)) {
    return std::nullopt;
  }
  return value;
}

template <> std::optional<FileTransferState> fromJson<FileTransferState>(const QJsonObject &object)
{
  FileTransferState value;
  if (!readId(object, value.id) || !readValue(object, kState, value.state) || value.state.isEmpty() ||
      !readValue(object, kTransferred, value.transferred) || !readValue(object, kSize, value.size)) {
    return std::nullopt;
  }
  const auto error = object.value(kError);
  if (!error.isString() && !error.isUndefined()) {
    return std::nullopt;
  }
  value.error = error.toString();
  const auto name = object.value(kName);
  if (!name.isString() && !name.isUndefined()) {
    return std::nullopt;
  }
  value.name = name.toString();
  // peer, path and role are optional: what is missing reads as empty, which
  // is what a payload of a core before them carries
  const auto peer = object.value(kPeer);
  if (!peer.isString() && !peer.isUndefined()) {
    return std::nullopt;
  }
  value.peer = peer.toString();
  const auto path = object.value(kPath);
  if (!path.isString() && !path.isUndefined()) {
    return std::nullopt;
  }
  value.path = path.toString();
  const auto role = object.value(kRole);
  if (!role.isString() && !role.isUndefined()) {
    return std::nullopt;
  }
  value.role = role.toString();
  return value;
}

template <> std::optional<SwitchPauseState> fromJson<SwitchPauseState>(const QJsonObject &object)
{
  SwitchPauseState value;
  if (!readValue(object, kPaused, value.paused) || !readValue(object, kSecondsLeft, value.secondsLeft) ||
      value.secondsLeft > MaxPauseSeconds) {
    return std::nullopt;
  }
  return value;
}

QString encodeBase64Url(const QByteArray &bytes)
{
  return QString::fromLatin1(
      bytes.toBase64(QByteArray::Base64Options(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals))
  );
}

std::optional<QByteArray> decodeBase64Url(const QString &text)
{
  const auto length = text.size();
  if (length % 4 == 1) {
    return std::nullopt;
  }

  for (const auto character : text) {
    const auto code = character.unicode();
    const bool isLetter = (code >= 'a' && code <= 'z') || (code >= 'A' && code <= 'Z');
    const bool isDigit = code >= '0' && code <= '9';
    if (!isLetter && !isDigit && code != '-' && code != '_') {
      return std::nullopt;
    }
  }

  const auto options = QByteArray::Base64Options(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
  return QByteArray::fromBase64(text.toLatin1(), options);
}

} // namespace deskflow::ipc
