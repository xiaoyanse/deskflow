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

/**
 * @brief isValidMaxSizeMb checks a file size limit against the single-source bounds.
 */
bool isValidMaxSizeMb(qint64 value);

/**
 * @brief isValidWindowAutoHideSeconds checks a drop window timeout against the bounds.
 */
bool isValidWindowAutoHideSeconds(int value);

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

  /**
   * @brief isValid reports whether all fields are within the single-source bounds.
   *
   * An empty receiveDir is valid and means the default download sub-folder;
   * a non-empty one must be an absolute path.
   */
  bool isValid() const;
};

} // namespace deskflow::filetransfer
