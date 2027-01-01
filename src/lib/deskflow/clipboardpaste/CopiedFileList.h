/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#pragma once

#include "deskflow/clipboardpaste/PasteRefTable.h"

#include <memory>
#include <string>
#include <vector>

//! The files the system clipboard names as copied, as the source of a paste
namespace deskflow::clipboardpaste {

/**
 * @brief parseUriList reads the files of a text/uri-list selection. Each line
 * is a file URI; blank lines, comments, other schemes, folders and anything
 * that is not clean UTF-8 are left out, and so is a file whose name is not
 * bare by isBareFileName(): such a line reads as no file at all, so the copy
 * is no paste. Nothing on disk is touched.
 */
std::vector<PasteSourceFile> parseUriList(const std::string &text);

/**
 * @brief parseGnomeCopiedFiles reads x-special/gnome-copied-files the same
 * way. The first line is the action, and the result is empty unless it is
 * `copy`: a cut must not be pasted as a copy.
 */
std::vector<PasteSourceFile> parseGnomeCopiedFiles(const std::string &text);

//! The file list that the system clipboard holds right now
class CopiedFileList
{
public:
  virtual ~CopiedFileList() = default;

  //! Whether the platform can read the file list at all
  virtual bool isSupported() const = 0;

  /**
   * @brief read names the files in the clipboard, in the order of the
   * clipboard. Empty when unsupported, when no owner answers in time, or
   * when it holds no file list that could be read.
   */
  virtual std::vector<PasteSourceFile> read() = 0;
};

//! The file list of this platform; on a platform without a reader it only answers unsupported
std::unique_ptr<CopiedFileList> makeCopiedFileList();

} // namespace deskflow::clipboardpaste
