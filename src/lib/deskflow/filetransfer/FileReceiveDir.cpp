/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/filetransfer/FileReceiveDir.h"

#include <QDir>
#include <QStandardPaths>

namespace deskflow::filetransfer {

std::optional<QString> resolveReceiveDir(const QString &configured)
{
  if (!configured.isEmpty()) {
    if (!QDir::isAbsolutePath(configured)) {
      return std::nullopt;
    }
    return configured;
  }

  const auto download = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
  if (download.isEmpty()) {
    return QStandardPaths::writableLocation(QStandardPaths::HomeLocation);
  }
  return download;
}

} // namespace deskflow::filetransfer
