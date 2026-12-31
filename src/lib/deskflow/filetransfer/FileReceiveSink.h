/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "deskflow/filetransfer/FileReceiver.h"

#include <QFile>
#include <QString>

namespace deskflow::filetransfer {

/**
 * @brief sweepOrphanTempFiles deletes the remains of transfers that died with
 * their core: the temp files this feature names and nothing else. A file that
 * cannot be removed is logged and left; nothing is raised. Call it once when
 * the receive folder is first set up.
 */
void sweepOrphanTempFiles(const QString &dir);

/**
 * @brief FileReceiveSink is the ReceiverSink that writes into one folder.
 *
 * openTemp creates a temp file in the folder. The name is random and ends in
 * .part, so the file is never taken for a landed one and cannot be a name a
 * final candidate could miss. The temp file is renamed to its final name only
 * after all of it is written, and an existing file is never replaced.
 *
 * The sink is used from one thread at a time and needs no event loop. A
 * folder that does not exist is an error; it is not created. The reason of
 * the last failure is kept for the log, as ReceiverSink carries no error
 * detail itself.
 */
class FileReceiveSink
{
public:
  explicit FileReceiveSink(const QString &dir);
  FileReceiveSink(const FileReceiveSink &) = delete;
  FileReceiveSink &operator=(const FileReceiveSink &) = delete;
  /// A temp file that was never landed is removed when the sink goes away.
  ~FileReceiveSink();

  /// sink is the ReceiverSink for a FileReceiver; it stays valid as long as
  /// this object lives.
  ReceiverSink sink();

  /// directory is the folder files are written to.
  const QString &directory() const;
  /// finalPath is the folder joined with the final name; empty until a
  /// renameTemp succeeded.
  const QString &finalPath() const;
  /// lastError tells why the last open, write or rename failed; empty when
  /// none failed.
  const QString &lastError() const;

private:
  /// open is openTemp.
  bool open();
  /// write appends to the temp file.
  bool write(const char *data, uint32_t size);
  /// exists tells whether a name is taken in the folder.
  bool exists(const QString &name) const;
  /// land closes the temp file and renames it to name.
  bool land(const QString &name);
  /// discard closes and removes the temp file, whatever its state.
  void discard();
  /// closeTemp closes the temp file; false when unwritten bytes were lost.
  bool closeTemp();

  QString m_dir;
  QFile m_file;
  QString m_tempName;
  QString m_finalPath;
  QString m_error;
  bool m_open = false;
};

} // namespace deskflow::filetransfer
