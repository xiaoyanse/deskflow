/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/filetransfer/FileReceiveSink.h"

#include "base/Log.h"

#include <QDir>
#include <QFileInfo>
#include <QUuid>

#include <utility>

namespace deskflow::filetransfer {

void sweepOrphanTempFiles(const QString &dir)
{
  // the temp names are made here alone, so only they are the remains of a
  // transfer; a landed file or one of another name is never touched
  const QFileInfoList orphans = QDir(dir).entryInfoList(
      {QStringLiteral(".deskflow-transfer-*.part")}, QDir::Files | QDir::Hidden, QDir::Name
  );
  for (const QFileInfo &orphan : orphans) {
    if (!QFile::remove(orphan.absoluteFilePath())) {
      LOG_WARN("cannot remove the remains of a transfer: %s", qPrintable(orphan.absoluteFilePath()));
    }
  }
}

FileReceiveSink::FileReceiveSink(const QString &dir) : m_dir(dir)
{
}

FileReceiveSink::~FileReceiveSink()
{
  discard();
}

ReceiverSink FileReceiveSink::sink()
{
  ReceiverSink result;
  result.openTemp = [this]() { return open(); };
  result.write = [this](const char *data, uint32_t size) { return write(data, size); };
  result.nameExists = [this](const QString &name) { return exists(name); };
  result.renameTemp = [this](const QString &name) { return land(name); };
  result.discardTemp = [this]() { discard(); };
  return result;
}

const QString &FileReceiveSink::directory() const
{
  return m_dir;
}

const QString &FileReceiveSink::finalPath() const
{
  return m_finalPath;
}

const QString &FileReceiveSink::lastError() const
{
  return m_error;
}

bool FileReceiveSink::open()
{
  // Nothing of an earlier transfer may be left behind.
  discard();
  m_error.clear();
  m_finalPath.clear();

  const QDir dir(m_dir);
  m_tempName = QStringLiteral(".deskflow-transfer-%1.part").arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
  m_file.setFileName(dir.filePath(m_tempName));
  // NewOnly creates the file and fails if the name is taken, in one step. A
  // folder that is missing or is a file fails here the same way: nothing is
  // made beside it.
  if (!m_file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
    const auto code = static_cast<int>(m_file.error());
    if (!QFileInfo(m_dir).isDir()) {
      m_error = QStringLiteral("Receive folder is not a folder: %1").arg(m_dir);
    } else {
      m_error = QStringLiteral("Cannot create %1: %2").arg(m_file.fileName(), m_file.errorString());
    }
    LOG_WARN("cannot create a temp file in the receive folder: %s (error %d)", qPrintable(m_error), code);
    m_tempName.clear();
    return false;
  }
  m_open = true;
  return true;
}

bool FileReceiveSink::write(const char *data, uint32_t size)
{
  if (!m_open) {
    m_error = QStringLiteral("No temp file is open");
    return false;
  }
  if (m_file.write(data, static_cast<qint64>(size)) != static_cast<qint64>(size)) {
    m_error = QStringLiteral("Cannot write %1: %2").arg(m_file.fileName(), m_file.errorString());
    return false;
  }
  // Chunks are small: what was written is handed to the system at once, so a
  // crash costs no more than the chunk in hand. This is no sync to the disk.
  if (!m_file.flush()) {
    m_error = QStringLiteral("Cannot write %1: %2").arg(m_file.fileName(), m_file.errorString());
    return false;
  }
  return true;
}

bool FileReceiveSink::exists(const QString &name) const
{
  return QFileInfo::exists(QDir(m_dir).filePath(name));
}

bool FileReceiveSink::land(const QString &name)
{
  if (!m_open) {
    m_error = QStringLiteral("No temp file is open");
    return false;
  }
  if (!closeTemp()) {
    discard();
    return false;
  }

  // QFile::rename leaves an existing file of that name alone and fails.
  const QString target = QDir(m_dir).filePath(name);
  if (!m_file.rename(target)) {
    m_error = QStringLiteral("Cannot name the received file %1: %2").arg(target, m_file.errorString());
    LOG_WARN("cannot name the received file: %s (error %d)", qPrintable(m_error), static_cast<int>(m_file.error()));
    discard();
    return false;
  }

  m_open = false;
  m_tempName.clear();
  m_finalPath = target;
  return true;
}

void FileReceiveSink::discard()
{
  m_file.close();
  m_open = false;
  if (!m_tempName.isEmpty()) {
    const QString path = QDir(m_dir).filePath(m_tempName);
    m_tempName.clear();
    QFile left(path);
    if (!left.remove()) {
      m_error = QStringLiteral("Cannot remove %1").arg(path);
      LOG_WARN(
          "cannot remove the temp file of a transfer: %s (error %d)", qPrintable(m_error),
          static_cast<int>(left.error())
      );
    }
  }
}

bool FileReceiveSink::closeTemp()
{
  const bool flushed = m_file.flush();
  const QFileDevice::FileError error = m_file.error();
  // The text is taken with the code: closing may clear the error state.
  const QString errorText = m_file.errorString();
  const QString path = m_file.fileName();
  m_file.close();
  if (!flushed || error != QFileDevice::NoError) {
    m_error = QStringLiteral("Cannot write %1: %2").arg(path, errorText);
    LOG_WARN("cannot write the received file to its end: %s (error %d)", qPrintable(m_error), static_cast<int>(error));
    return false;
  }
  return true;
}

} // namespace deskflow::filetransfer
