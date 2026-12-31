/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "SwitchNoticePayload.h"

namespace deskflow::ipc {

namespace {

const QString kComputer = QStringLiteral("computer");
const QString kSource = QStringLiteral("source");

} // namespace

QJsonObject toJson(const SwitchNotice &value)
{
  QJsonObject object{{kComputer, value.computer}};
  if (!value.source.isEmpty()) {
    object.insert(kSource, value.source);
  }
  return object;
}

template <> std::optional<SwitchNotice> fromJson<SwitchNotice>(const QJsonObject &object)
{
  const auto computer = object.value(kComputer);
  const auto source = object.value(kSource);
  if (!computer.isString() || computer.toString().isEmpty() || (!source.isString() && !source.isUndefined())) {
    return std::nullopt;
  }

  // a notice names one computer; anything else it may carry is not read
  return SwitchNotice{computer.toString(), source.toString()};
}

} // namespace deskflow::ipc
