/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#pragma once

//! Whether a paste can fetch files on this platform; the conditions live here only
namespace deskflow::clipboardpaste {

//! Whether a reader of the file list in the system clipboard is built in; macros, for #if
#if WINAPI_XWINDOWS
#define DESKFLOW_PASTE_FILE_LIST_READER 1
#else
#define DESKFLOW_PASTE_FILE_LIST_READER 0
#endif

//! Whether a copied file can be opened for a paste without following a link
#if defined(_WIN32)
#define DESKFLOW_PASTE_FILE_OPENER 0
#else
#define DESKFLOW_PASTE_FILE_OPENER 1
#endif

//! Both halves are needed: the names of the files, and a safe way to open them
inline constexpr bool kPasteFetchSupported = DESKFLOW_PASTE_FILE_LIST_READER && DESKFLOW_PASTE_FILE_OPENER;

//! The answer for this platform; where it is false, the setting does nothing
inline bool pasteFetchSupported()
{
  return kPasteFetchSupported;
}

} // namespace deskflow::clipboardpaste
