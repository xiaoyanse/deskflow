/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#pragma once

#include "deskflow/Clipboard.h"
#include "deskflow/ClipboardTypes.h"
#include "deskflow/IClipboard.h"

#include <cstdint>
#include <map>
#include <string>

//! The switch of the paste-to-send-files feature, and the gates of its format
namespace deskflow::clipboardpaste {

//! Switches the feature on or off; off until a settings source says otherwise
void setEnabled(bool enabled);
bool isEnabled();

//! The startup seed: reads the paste switch from this computer's settings and
//! applies it, so the hello carries the right version before any GUI pushes
//! settings. A missing switch reads as off.
void applySettingsSeed();

/**
 * @brief advertisedMinor is the minor version this computer offers in its
 * hello: kMinorVersion while the feature is on, kProtocolMinorVersion while
 * it is off. A switched-off build therefore never brings 1.12 about.
 */
int16_t advertisedMinor();

//! The version to agree on with a peer that offered \p remoteMinor.
int16_t agreedMinor(int16_t remoteMinor);

/**
 * @brief wireCarriesPaste is the gate of every send: the switch must be on
 * now, and this one connection must have negotiated kMinorVersion. It reads
 * the switch each time, so nothing is cached about the peers.
 */
bool wireCarriesPaste(int16_t negotiatedMinor);

//! Removes the file reference format from \p clipboard, keeping the rest.
void stripFileRef(Clipboard &clipboard);

//! Applies wireCarriesPaste(\p negotiatedMinor) to \p clipboard.
void applySendGate(Clipboard &clipboard, int16_t negotiatedMinor);

/**
 * @brief forPrimaryClipboard is the clipboard the primary may set on itself:
 * \p clipboard while the feature is on, otherwise the same data without the
 * file reference, held in \p spare for as long as it is used.
 */
const IClipboard *forPrimaryClipboard(const IClipboard *clipboard, Clipboard &spare);

/**
 * @brief PasteCache is what the primary keeps about references: which of its
 * cached clipboards holds one, and which secondary has yet to be sent one.
 * The server does not own it yet; it is what G6 clears.
 */
class PasteCache
{
public:
  //! A cached clipboard changed; it holds a reference if \p hasReference
  void contentCached(ClipboardID id, bool hasReference);
  bool hasReference(ClipboardID id) const;

  //! Whether \p client is waiting to be sent the reference of clipboard \p id
  void setPending(const std::string &client, ClipboardID id, bool pending);
  bool isPending(const std::string &client, ClipboardID id) const;

  //! Forgets every reference and every pending mark
  void clear();

private:
  std::map<ClipboardID, bool> m_hasReference;
  std::map<std::pair<std::string, ClipboardID>, bool> m_pending;
};

//! G6: switches the feature off and clears \p cache.
void disableAndClear(PasteCache &cache);

} // namespace deskflow::clipboardpaste
