/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "FileSettings.h"

#include "common/Settings.h"
#include "deskflow/clipboardpaste/PasteFeature.h"

#include <QDir>
#include <QString>

namespace deskflow::filetransfer {

namespace {

FileSettings g_startupSettings;

//! settingsFileSeed is the settings as the shared settings file holds them.
FileSettings settingsFileSeed()
{
  FileSettings settings;
  settings.enabled = Settings::value(Settings::FileTransfer::Enabled).toBool();
  // an empty folder is the default one of the core; one that is not absolute is
  // nobody's choice and reads the same
  const auto receiveDir = Settings::value(Settings::FileTransfer::ReceiveDir).toString();
  settings.receiveDir = QDir::isAbsolutePath(receiveDir) ? receiveDir : QString();
  settings.askBeforeReceive = Settings::value(Settings::FileTransfer::AskBeforeReceive).toBool();
  const auto maxSizeMb = Settings::value(Settings::FileTransfer::MaxSizeMb).toLongLong();
  settings.maxSizeMb = isValidMaxSizeMb(maxSizeMb) ? static_cast<int>(maxSizeMb) : kMaxSizeMbDefault;
  const auto hideSeconds = Settings::value(Settings::FileTransfer::WindowAutoHideSeconds).toInt();
  settings.windowAutoHideSeconds =
      isValidWindowAutoHideSeconds(hideSeconds) ? hideSeconds : kWindowAutoHideSecondsDefault;
  const auto sendRateKb = Settings::value(Settings::FileTransfer::SendRateKb).toLongLong();
  settings.sendRateKb = isValidSendRateKb(sendRateKb) ? sendRateKb : kSendRateKbDefault;
  settings.pasteEnabled = Settings::value(Settings::FileTransfer::PasteEnabled).toBool();
  return settings;
}

} // namespace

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

void applySettingsSeed()
{
  g_startupSettings = settingsFileSeed();
  clipboardpaste::setEnabled(g_startupSettings.pasteEnabled);
}

const FileSettings &startupSettings()
{
  return g_startupSettings;
}

} // namespace deskflow::filetransfer
