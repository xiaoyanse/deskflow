/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "FileSettings.h"

#include <QDir>

namespace deskflow::filetransfer {

bool isValidMaxSizeMb(qint64 value)
{
  return value >= kMaxSizeMbMin && value <= kMaxSizeMbMax;
}

bool isValidWindowAutoHideSeconds(int value)
{
  return value >= kWindowAutoHideSecondsMin && value <= kWindowAutoHideSecondsMax;
}

bool isValidSendRateKb(qint64 value)
{
  // zero is the widest setting: no cap at all
  return value == kSendRateKbDefault || (value >= kSendRateKbMin && value <= kSendRateKbMax);
}

bool FileSettings::isValid() const
{
  if (!isValidMaxSizeMb(maxSizeMb) || !isValidWindowAutoHideSeconds(windowAutoHideSeconds) ||
      !isValidSendRateKb(sendRateKb)) {
    return false;
  }
  return receiveDir.isEmpty() || QDir::isAbsolutePath(receiveDir);
}

} // namespace deskflow::filetransfer
