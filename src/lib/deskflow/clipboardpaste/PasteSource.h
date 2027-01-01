/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#pragma once

#include "deskflow/clipboardpaste/CopiedFileList.h"
#include "deskflow/clipboardpaste/PasteFileOpen.h"
#include "deskflow/clipboardpaste/PasteRefTable.h"

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

//! The source of a paste: registers what was copied, and opens it on request
namespace deskflow::clipboardpaste {

//! Why a file of the copy is not in the reference
enum class CopySkip : uint8_t
{
  NotRegularFile, //!< missing, a folder, or a link in its place or above it
  BadName,        //!< not a bare file name, so it could not be sent
  NotFirst        //!< past the one file of a copy that the first version holds
};

//! A file of the copy that a paste does not carry; the name is all it tells
struct CopySkipped
{
  std::string name;
  CopySkip reason = CopySkip::NotRegularFile;
};

//! What a copy put on the clipboard; reference is empty when nothing can be pasted
struct CopyResult
{
  std::string reference; //!< the bytes of IClipboard::Format::FileRef
  std::vector<CopySkipped> skipped;
};

//! What a paste request ended in
enum class PasteRequestStatus : uint8_t
{
  Available = 0,
  Expired,    //!< no such token, its lifetime is over, or it was invalidated
  Used,       //!< the token was consumed by an earlier request
  OutOfRange, //!< the index names no file of the reference
  Changed,    //!< the file is not the regular file it was when copied
  SourceOff,  //!< the feature is off at the source
  Unreadable  //!< the file is as it was, but no handle could be read
};

struct PasteRequestResult
{
  PasteRequestStatus status = PasteRequestStatus::Expired;
  ResolvedRefFile file; //!< where it is; for the logs of this computer only
  OpenedFile opened;    //!< holds the handle while status is Available
};

/**
 * @brief PasteSource is what a computer that copied files answers. It holds
 * nothing of its own: the table is the one of the source, so invalidate()
 * reaches the same entries a request reads.
 */
class PasteSource
{
public:
  using Warn = std::function<void(const std::string &)>;

  explicit PasteSource(PasteRefTable &table, Warn warn = {})
      : m_table(table), m_warn(std::move(warn))
  {
  }

  /**
   * @brief onCopy registers \p files, the list of a copy as the clipboard
   * named it. The copy before this one is over. The first regular file is
   * the one that can be pasted; every other file is reported in skipped
   * without being looked at. Nothing is registered while the feature is off.
   */
  CopyResult onCopy(const std::vector<PasteSourceFile> &files);

  /**
   * @brief onCopy reads \p list and registers what it holds. Nothing is
   * registered while the feature is off or the platform has no reader.
   */
  CopyResult onCopy(CopiedFileList &list);

  /**
   * @brief resolveAndOpen answers a paste request: the table is asked first,
   * which spends the token, and what it held is then opened and checked on
   * the handle. A handle is held only for Available.
   */
  PasteRequestResult resolveAndOpen(
      const std::array<uint8_t, kTokenBytes> &token, uint32_t index, const Requester &requester);

  //! Forgets the copy: call on disconnect, resume and switched off.
  void invalidate()
  {
    m_table.invalidate();
  }

private:
  CopyResult registerFirst(const std::vector<PasteSourceFile> &files);

  PasteRefTable &m_table;
  Warn m_warn;
};

} // namespace deskflow::clipboardpaste
