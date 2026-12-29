/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "deskflow/filetransfer/FileSender.h"

#include <QString>

#include <cstdint>
#include <fstream>
#include <memory>
#include <string>

namespace deskflow::filetransfer {

/**
 * @brief FileReadSource is one local file behind the ReadCallback of a sender.
 *
 * The file is opened when the source is created, so a file that cannot be read
 * is known before the offer goes out. The caller must confirm isOpen() and
 * size() before it offers the file: the first read happens only after the
 * offer was sent, so a file that is not open cannot be refused that late.
 * The source is used from one thread at a
 * time and needs no event loop. Only regular files are read; a directory, a
 * device or a pipe is refused.
 *
 * Reads go in sequence from the start of the file. A file that is not as long
 * as it was when opened, or no longer has that length once it is read to the
 * end, fails instead of sending fewer or other bytes than were offered.
 */
class FileReadSource
{
public:
  FileReadSource(const QString &path);
  FileReadSource(const FileReadSource &) = delete;
  FileReadSource &operator=(const FileReadSource &) = delete;
  ~FileReadSource() = default;

  /// isOpen tells whether the file is open and can be read.
  bool isOpen() const;
  /// errorString tells why the file could not be opened or read; empty when
  /// nothing failed.
  QString errorString() const;
  /// size is the length the file had when it was opened; 0 when it is not
  /// open.
  uint64_t size() const;

  /**
   * @brief read returns the next bytes of the file, at most maxBytes.
   *
   * endOfData is set with the last bytes of the file and stays set. failed is
   * set when the file could not be read or changed while it was read, and
   * stays set; no data is returned then.
   */
  SourceResult read(uint32_t maxBytes);

private:
  /// fail records an error and returns an empty failed result.
  SourceResult fail(const QString &reason);

  std::ifstream m_file;
  QString m_path;
  QString m_error;
  uint64_t m_size = 0;
  uint64_t m_offset = 0;
  bool m_open = false;
  bool m_ended = false;
  bool m_failed = false;
  std::string m_buffer;
};

/**
 * @brief openFileSource opens a local file for sending.
 *
 * The result is never null; a file that cannot be read gives a source that is
 * not open and tells why.
 */
std::shared_ptr<FileReadSource> openFileSource(const QString &path);

/**
 * @brief sourceCallback is the ReadCallback of a source. It keeps the source
 * alive, so the callback can be handed to a sender on its own.
 */
ReadCallback sourceCallback(const std::shared_ptr<FileReadSource> &source);

} // namespace deskflow::filetransfer
