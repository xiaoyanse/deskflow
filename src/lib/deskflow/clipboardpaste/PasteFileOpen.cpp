/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "deskflow/clipboardpaste/PasteFileOpen.h"

#include "deskflow/clipboardpaste/PasteFetchSupport.h"

#include <cerrno>
#include <cstring>
#include <utility>

#if !DESKFLOW_PASTE_FILE_OPENER

// Windows has no reader of the file list, so nothing is ever registered
// there; until one is added, a paste file is refused rather than opened
// in a way that could follow a link.

#else

#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#endif

namespace deskflow::clipboardpaste {
namespace {

//! The most one read() is asked for at a time
constexpr size_t kReadChunk = 64 * 1024;

} // namespace

std::string pasteOpenFaultText(PasteOpenFault fault)
{
  switch (fault) {
  case PasteOpenFault::Unreadable:
    return "unreadable";
  case PasteOpenFault::NotRegular:
    return "not a regular file";
  case PasteOpenFault::Changed:
    return "changed since copied";
  case PasteOpenFault::None:
    return "open";
  }
  return "unknown";
}

#if !DESKFLOW_PASTE_FILE_OPENER

OpenedFile::~OpenedFile() = default;
OpenedFile::OpenedFile(OpenedFile &&) noexcept = default;
OpenedFile &OpenedFile::operator=(OpenedFile &&) noexcept = default;
bool OpenedFile::isOpen() const
{
  return false;
}

std::optional<std::string> OpenedFile::read(size_t)
{
  return std::nullopt;
}

PasteOpenResult openPasteFile(const ResolvedRefFile &, std::function<void(const std::string &)> warn)
{
  if (warn) {
    warn("paste file refused: " + pasteOpenFaultText(PasteOpenFault::Unreadable));
  }
  return {std::nullopt, PasteOpenFault::Unreadable};
}

#else

namespace {

//! Milliseconds of the modification time that the handle reports
int64_t modifiedMsOf(const struct stat &info)
{
#if defined(__APPLE__)
  const auto &times = info.st_mtimespec;
#else
  const auto &times = info.st_mtim;
#endif
  return static_cast<int64_t>(times.tv_sec) * 1000 + times.tv_nsec / 1000000;
}

} // namespace

OpenedFile::~OpenedFile()
{
  if (m_handle != kClosed) {
    ::close(static_cast<int>(m_handle));
    m_handle = kClosed;
  }
}

OpenedFile::OpenedFile(OpenedFile &&other) noexcept : m_handle(other.m_handle), m_size(other.m_size)
{
  other.m_handle = kClosed;
  other.m_size = 0;
}

OpenedFile &OpenedFile::operator=(OpenedFile &&other) noexcept
{
  if (this != &other) {
    // what this held is closed by the object that takes it over
    OpenedFile gone(std::move(*this));
    m_handle = std::exchange(other.m_handle, kClosed);
    m_size = std::exchange(other.m_size, 0);
  }
  return *this;
}

bool OpenedFile::isOpen() const
{
  return m_handle != kClosed;
}

std::optional<std::string> OpenedFile::read(size_t maxBytes)
{
  if (m_handle == kClosed) {
    return std::nullopt;
  }
  std::string out;
  out.reserve(maxBytes < kReadChunk ? maxBytes : kReadChunk);
  while (out.size() < maxBytes) {
    const size_t want = maxBytes - out.size() < kReadChunk ? maxBytes - out.size() : kReadChunk;
    char buffer[kReadChunk];
    const ssize_t got = ::read(static_cast<int>(m_handle), buffer, want);
    if (got < 0) {
      if (errno == EINTR) {
        continue;
      }
      return std::nullopt;
    }
    if (got == 0) {
      break;
    }
    out.append(buffer, static_cast<size_t>(got));
  }
  return out;
}

PasteOpenResult openPasteFile(const ResolvedRefFile &file, std::function<void(const std::string &)> warn)
{
  // an OpenedFile closes what it holds, so every way out below closes the handle
  OpenedFile opened;
  // O_NOFOLLOW makes a link in the place of the file fail to open; the
  // folders above it were checked by the table right before this call
  const int fd = ::open(file.path.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
  if (fd < 0) {
    // a link is refused by the kernel itself, before there is anything to ask
    const PasteOpenFault fault = errno == ELOOP ? PasteOpenFault::NotRegular : PasteOpenFault::Unreadable;
    if (warn) {
      warn("paste file refused: " + pasteOpenFaultText(fault));
    }
    return {std::nullopt, fault};
  }
  opened.m_handle = fd;
  struct stat info {};
  if (::fstat(fd, &info) != 0) {
    if (warn) {
      warn("paste file not opened: " + pasteOpenFaultText(PasteOpenFault::Unreadable));
    }
    return {std::nullopt, PasteOpenFault::Unreadable};
  }
  if (!S_ISREG(info.st_mode)) {
    if (warn) {
      warn("paste file refused: " + pasteOpenFaultText(PasteOpenFault::NotRegular));
    }
    return {std::nullopt, PasteOpenFault::NotRegular};
  }
  opened.m_size = static_cast<uint64_t>(info.st_size);
  if (opened.m_size != file.size || modifiedMsOf(info) != file.modifiedMs) {
    if (warn) {
      warn("paste file refused: " + pasteOpenFaultText(PasteOpenFault::Changed));
    }
    return {std::nullopt, PasteOpenFault::Changed};
  }
  return {std::move(opened), PasteOpenFault::None};
}

#endif

} // namespace deskflow::clipboardpaste
