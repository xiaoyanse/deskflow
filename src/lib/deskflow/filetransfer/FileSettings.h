/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QString>

namespace deskflow::filetransfer {

// Single source of the numeric bounds of the file transfer settings. The GUI
// settings page reads these bounds from here; the core validates pushed
// settings against them. Defaults match the defaults of the matching keys in
// common/Settings.h (fileTransfer/*).
constexpr int kMaxSizeMbMin = 1;
constexpr int kMaxSizeMbMax = 1048576;
constexpr int kMaxSizeMbDefault = 2048;
constexpr int kWindowAutoHideSecondsMin = 1;
constexpr int kWindowAutoHideSecondsMax = 600;
constexpr int kWindowAutoHideSecondsDefault = 10;
// The cap on how fast this computer sends, in KiB per second; zero means no
// cap. The settings page asks for MiB per second and stores MiB * 1024 here,
// which is exact, so nothing between one MiB per second and the cap is lost.
constexpr qint64 kSendRateKbMin = 64;
constexpr qint64 kSendRateKbMax = 1048576;
// What one step of the settings page adds to or takes from the cap, in KiB per
// second.
constexpr qint64 kSendRateKbStep = 64;
constexpr qint64 kSendRateKbDefault = 0;

/**
 * @brief isValidMaxSizeMb checks a file size limit against the single-source bounds.
 */
bool isValidMaxSizeMb(qint64 value);

/**
 * @brief isValidWindowAutoHideSeconds checks a drop window timeout against the bounds.
 */
bool isValidWindowAutoHideSeconds(int value);

/**
 * @brief isValidSendRateKb checks a send cap against the bounds; zero is valid
 *        and means no cap.
 */
bool isValidSendRateKb(qint64 value);

/**
 * @brief FileSettings is the core-side value type of the file transfer settings.
 *
 * A default-constructed instance equals the feature being off, which is the
 * behaviour of the core until the GUI pushes fileSettings on a handshaken
 * connection. It carries windowAutoHideSeconds so the drop window timeout has
 * the same single source of bounds, although the GUI does not push it.
 */
struct FileSettings
{
  bool enabled{false};
  QString receiveDir;
  bool askBeforeReceive{false};
  int maxSizeMb{kMaxSizeMbDefault};
  int windowAutoHideSeconds{kWindowAutoHideSecondsDefault};
  /// sendRateKb caps how fast this computer sends, in KiB per second; zero is
  /// no cap. A payload of a core before the field carries none of it, which
  /// reads as no cap.
  qint64 sendRateKb{kSendRateKbDefault};
  /// pasteEnabled lets a paste on another computer fetch files copied here. A
  /// payload of a GUI before the field carries none of it, which reads as off.
  bool pasteEnabled{false};

  /**
   * @brief isValid reports whether all fields are within the single-source bounds.
   *
   * An empty receiveDir is valid and means the default download sub-folder;
   * a non-empty one must be an absolute path.
   */
  bool isValid() const;
};

/**
 * @brief applySettingsSeed reads the whole of the file transfer settings from
 * the shared settings file and keeps them as the startup seed, which stands
 * while the GUI pushes nothing. The paste switch is switched at once: the
 * hello carries its version before any settings could be applied elsewhere.
 * The core calls it as it starts, before its event queue runs.
 *
 * A field out of range reads as its default, so a damaged file switches
 * nothing off and stops nothing from starting.
 */
void applySettingsSeed();

//! startupSettings is what applySettingsSeed() read: all off until then.
const FileSettings &startupSettings();

} // namespace deskflow::filetransfer
