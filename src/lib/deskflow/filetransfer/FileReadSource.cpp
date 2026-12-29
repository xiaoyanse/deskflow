/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "deskflow/filetransfer/FileReadSource.h"

#include <algorithm>
#include <cerrno>
#include <filesystem>
#include <system_error>

namespace deskflow::filetransfer {

namespace {

/**
 * @brief nativePath is the path of a file for the standard library, in the
 * encoding the platform expects.
 */
std::filesystem::path nativePath(const QString &path)
{
#ifdef Q_OS_WIN
  return std::filesystem::path(path.toStdWString());
#else
  return std::filesystem::path(path.toStdString());
#endif
}

/**
 * @brief systemError is the text of a system error number.
 */
QString systemError(int number)
{
  return QString::fromUtf8(std::system_category().message(number));
}

} // namespace

FileReadSource::FileReadSource(const QString &path)
{
  std::error_code code;
  const std::filesystem::path filePath = nativePath(path);
  const auto status = std::filesystem::status(filePath, code);
  if (code) {
    m_error = QStringLiteral("Cannot access %1: %2").arg(path, QString::fromUtf8(code.message()));
    return;
  }
  if (!std::filesystem::is_regular_file(status)) {
    m_error = QStringLiteral("Not a regular file: %1").arg(path);
    return;
  }

  m_file.open(filePath, std::ios::binary);
  if (!m_file.is_open()) {
    m_error = QStringLiteral("Cannot open %1: %2").arg(path, systemError(errno));
    return;
  }
  m_file.seekg(0, std::ios::end);
  const auto end = m_file.tellg();
  if (end < 0) {
    m_file.close();
    m_error = QStringLiteral("Cannot measure %1").arg(path);
    return;
  }
  m_file.seekg(0, std::ios::beg);
  m_size = static_cast<uint64_t>(end);
  m_path = path;
  m_open = true;
}

bool FileReadSource::isOpen() const
{
  return m_open;
}

QString FileReadSource::errorString() const
{
  return m_error;
}

uint64_t FileReadSource::size() const
{
  return m_size;
}

SourceResult FileReadSource::read(uint32_t maxBytes)
{
  if (!m_open) {
    return fail(m_error.isEmpty() ? QStringLiteral("File is not open") : m_error);
  }
  if (m_failed) {
    return fail(m_error);
  }
  SourceResult result;
  if (m_ended) {
    result.endOfData = true;
    return result;
  }
  if (maxBytes == 0) {
    return result;
  }

  const auto count = static_cast<std::size_t>(std::min<uint64_t>(maxBytes, m_size - m_offset));
  m_buffer.assign(count, '\0');
  m_file.clear();
  m_file.seekg(static_cast<std::streamoff>(m_offset), std::ios::beg);
  m_file.read(m_buffer.data(), static_cast<std::streamsize>(count));
  const auto got = m_file.gcount();
  if (got != static_cast<std::streamsize>(count)) {
    // Fewer bytes than the file had when opened: it was cut short.
    return fail(QStringLiteral("File became shorter while it was read"));
  }
  result.data.assign(m_buffer.data(), count);
  m_offset += count;

  if (m_offset >= m_size) {
    std::error_code code;
    const auto length = std::filesystem::file_size(nativePath(m_path), code);
    if (code || length != m_size) {
      // The length seen at the end is not the one offered: the file changed.
      return fail(QStringLiteral("File changed while it was read"));
    }
    m_ended = true;
    result.endOfData = true;
  }
  return result;
}

SourceResult FileReadSource::fail(const QString &reason)
{
  m_failed = true;
  m_error = reason;
  SourceResult result;
  result.failed = true;
  return result;
}

std::shared_ptr<FileReadSource> openFileSource(const QString &path)
{
  return std::make_shared<FileReadSource>(path);
}

ReadCallback sourceCallback(const std::shared_ptr<FileReadSource> &source)
{
  return [source](uint32_t maxBytes) { return source->read(maxBytes); };
}

} // namespace deskflow::filetransfer
