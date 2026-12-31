/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "SwitchNoticeIpc.h"

#include "base/Event.h"
#include "common/SwitchNoticePayload.h"
#include "deskflow/ipc/CoreIpc.h"
#include "server/Server.h"

namespace deskflow::core::ipc {

namespace payload = ::deskflow::ipc;

QString switchNoticeArgument(const Event &event)
{
  // the event data is freed once the handlers ran, so the name is copied here
  const auto *info = dynamic_cast<const ::Server::SwitchToComputerInfo *>(event.getDataObject());
  if (!info) {
    return QString();
  }

  const auto computer = QString::fromUtf8(info->m_computer.c_str(), static_cast<qsizetype>(info->m_computer.size()));
  return computer.isEmpty() ? QString() : payload::encodePayload(payload::SwitchNotice{computer});
}

void sendSwitchNotice(const Event &event)
{
  const auto argument = switchNoticeArgument(event);
  if (argument.isEmpty()) {
    return;
  }
  ipcSendToClient(payload::SwitchNoticeCommand, argument);
}

} // namespace deskflow::core::ipc
