/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/filetransfer/FileNames.h"

#include <QByteArray>
#include <QStringList>

namespace deskflow::filetransfer {
namespace {

const QString DefaultName = QStringLiteral("unnamed");
const QString IllegalChars = QStringLiteral("/\\:*?\"<>|>");
const QString Underscore = QStringLiteral("_");
const QStringList ReservedNames = {QStringLiteral("con"), QStringLiteral("prn"),    QStringLiteral("aux"),
                                   QStringLiteral("nul"), QStringLiteral("conin$"), QStringLiteral("conout$")};
const int DeviceNameLength = 4;

constexpr unsigned char Utf8ContinuationMask = 0xC0;
constexpr unsigned char Utf8ContinuationValue = 0x80;
constexpr ushort DigitFirst = '1';
constexpr ushort DigitLast = '9';

bool isIllegalChar(const QChar &ch)
{
  return ch.category() == QChar::Other_Control || ch.category() == QChar::Other_Format || IllegalChars.contains(ch);
}

QString replaceIllegalChars(const QString &name)
{
  QString replaced;
  replaced.reserve(name.size());
  for (const QChar &ch : name) {
    replaced.append(isIllegalChar(ch) ? Underscore.at(0) : ch);
  }
  return replaced;
}

void trimTrailingDotsAndSpaces(QString &name)
{
  while (name.endsWith('.') || name.endsWith(' ')) {
    name.chop(1);
  }
}

bool isDeviceName(const QString &stem)
{
  if (stem.size() != DeviceNameLength) {
    return false;
  }
  const bool isDevice = stem.left(3).compare(QStringLiteral("com"), Qt::CaseInsensitive) == 0 ||
                        stem.left(3).compare(QStringLiteral("lpt"), Qt::CaseInsensitive) == 0;
  const ushort digit = stem.at(3).unicode();
  return isDevice && digit >= DigitFirst && digit <= DigitLast;
}

bool isReservedName(const QString &stem)
{
  for (const auto &reserved : ReservedNames) {
    if (stem.compare(reserved, Qt::CaseInsensitive) == 0) {
      return true;
    }
  }
  return isDeviceName(stem);
}

QString prefixReservedName(const QString &name)
{
  // Windows treats `COM1 .txt` as the device, so spaces before the dot are ignored.
  if (!isReservedName(name.section('.', 0, 0).trimmed())) {
    return name;
  }
  return Underscore + name;
}

QString truncateBytes(const QString &name)
{
  const QByteArray bytes = name.toUtf8();
  if (bytes.size() <= MaxNameBytes) {
    return name;
  }
  qsizetype cut = MaxNameBytes;
  while ((static_cast<unsigned char>(bytes.at(cut)) & Utf8ContinuationMask) == Utf8ContinuationValue) {
    --cut;
  }
  return QString::fromUtf8(bytes.left(cut));
}

bool isOnlyUnderscores(const QString &name)
{
  return !name.isEmpty() && name.count(Underscore) == name.size();
}

} // anonymous namespace

QString baseName(const QString &path)
{
  const qsizetype separator = qMax(path.lastIndexOf('/'), path.lastIndexOf('\\'));
  return separator < 0 ? path : path.mid(separator + 1);
}

QString sanitize(const QString &name)
{
  QString cleaned = replaceIllegalChars(name);
  cleaned = cleaned.normalized(QString::NormalizationForm_C);
  trimTrailingDotsAndSpaces(cleaned);
  cleaned = prefixReservedName(cleaned);
  cleaned = truncateBytes(cleaned);
  trimTrailingDotsAndSpaces(cleaned);
  if (cleaned.isEmpty() || isOnlyUnderscores(cleaned)) {
    return DefaultName;
  }
  return cleaned;
}

QString candidate(const QString &name, int index)
{
  if (index <= 0) {
    return name;
  }
  const qsizetype dot = name.lastIndexOf('.');
  if (dot <= 0) {
    return name + QStringLiteral(" (") + QString::number(index) + QStringLiteral(")");
  }
  return name.left(dot) + QStringLiteral(" (") + QString::number(index) + QStringLiteral(")") + name.mid(dot);
}

std::optional<QString> pickAvailableName(const QString &name, const NameExists &exists)
{
  for (int index = 0; index <= MaxCandidateIndex; ++index) {
    const auto next = candidate(name, index);
    if (!exists || !exists(next)) {
      return next;
    }
  }
  return std::nullopt;
}

std::optional<QString> sanitizeAvailableName(const QString &rawName, const NameExists &exists)
{
  return pickAvailableName(sanitize(rawName), exists);
}

} // namespace deskflow::filetransfer
