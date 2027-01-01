/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#pragma once

#include "deskflow/clipboardpaste/PasteRefTable.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>

//! Opening a copied file for a paste: on the handle, and only what was copied
namespace deskflow::clipboardpaste {

//! Why a file that the table held could not be opened
enum class PasteOpenFault : uint8_t
{
  None = 0,
  Unreadable,  //!< no handle could be got, or it could not be asked what it is
  NotRegular,  //!< the handle is not a regular file, or a link is in its place
  Changed      //!< another size or modification time than when it was copied
};

//! What openPasteFile() answers; declared here for the handle to name a friend
struct PasteOpenResult;

/**
 * @brief OpenedFile is the handle of a copied file, open for reading only. It
 * is closed when it goes out of scope; the name plays no part from here on,
 * so the sender reads what was checked, whatever is put at the name later.
 */
class OpenedFile
{
public:
  OpenedFile() = default;
  ~OpenedFile();
  OpenedFile(const OpenedFile &) = delete;
  OpenedFile &operator=(const OpenedFile &) = delete;
  OpenedFile(OpenedFile &&other) noexcept;
  OpenedFile &operator=(OpenedFile &&other) noexcept;

  //! Whether a handle is held
  bool isOpen() const;

  //! The size of the file as its handle reports it
  uint64_t size() const
  {
    return m_size;
  }

  /**
   * @brief read reads up to \p maxBytes from where the last read ended.
   * Empty at the end of the file; nothing when the handle is not held or
   * the read fails.
   */
  std::optional<std::string> read(size_t maxBytes);

private:
  friend PasteOpenResult openPasteFile(const ResolvedRefFile &file, std::function<void(const std::string &)> warn);

  std::intptr_t m_handle = kClosed;
  uint64_t m_size = 0;

  static constexpr std::intptr_t kClosed = -1;
};

//! What openPasteFile() answers: file holds a handle while fault is None
struct PasteOpenResult
{
  std::optional<OpenedFile> file;
  PasteOpenFault fault = PasteOpenFault::None;
};

/**
 * @brief openPasteFile opens \p file for reading without following a link in
 * its place, then asks the handle: it must be a regular file of the size and
 * modification time recorded at the copy. Anything else is closed again, and
 * \p warn is told why, without the path. The file is never written.
 */
PasteOpenResult openPasteFile(const ResolvedRefFile &file, std::function<void(const std::string &)> warn = {});

//! The text of \p fault, for logs.
std::string pasteOpenFaultText(PasteOpenFault fault);

} // namespace deskflow::clipboardpaste
