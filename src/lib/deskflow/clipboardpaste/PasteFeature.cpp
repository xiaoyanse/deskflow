/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "deskflow/clipboardpaste/PasteFeature.h"

#include "common/Settings.h"
#include "deskflow/ProtocolTypes.h"
#include "deskflow/clipboardpaste/PasteProtocol.h"

#include <atomic>
#include <utility>

namespace deskflow::clipboardpaste {

namespace {

// read from the event queue threads and from wherever a setting is applied
std::atomic<bool> g_enabled{false};

//! The formats a clipboard had before 1.12, in their order.
constexpr IClipboard::Format kLegacyFormats[] = {
    IClipboard::Format::Text, IClipboard::Format::HTML, IClipboard::Format::Bitmap
};

} // namespace

void setEnabled(bool enabled)
{
  g_enabled = enabled;
}

bool isEnabled()
{
  return g_enabled;
}

void applySettingsSeed()
{
  setEnabled(Settings::value(Settings::FileTransfer::PasteEnabled).toBool());
}

int16_t advertisedMinor()
{
  return isEnabled() ? kMinorVersion : kProtocolMinorVersion;
}

int16_t agreedMinor(int16_t remoteMinor)
{
  return remoteMinor < advertisedMinor() ? remoteMinor : advertisedMinor();
}

bool wireCarriesPaste(int16_t negotiatedMinor)
{
  return isEnabled() && negotiatedMinor >= kMinorVersion;
}

void stripFileRef(Clipboard &clipboard)
{
  const IClipboard::Time time = clipboard.getTime();
  if (!clipboard.open(time)) {
    return;
  }
  if (!clipboard.has(IClipboard::Format::FileRef)) {
    clipboard.close();
    return;
  }

  // the data is taken out first: empty() is what clears the reference
  std::string kept[3];
  bool present[3] = {false, false, false};
  for (size_t i = 0; i < 3; ++i) {
    if (clipboard.has(kLegacyFormats[i])) {
      kept[i] = clipboard.get(kLegacyFormats[i]);
      present[i] = true;
    }
  }
  clipboard.close();

  if (clipboard.open(time) && clipboard.empty()) {
    for (size_t i = 0; i < 3; ++i) {
      if (present[i]) {
        clipboard.add(kLegacyFormats[i], kept[i]);
      }
    }
  }
  clipboard.close();
}

void applySendGate(Clipboard &clipboard, int16_t negotiatedMinor)
{
  if (!wireCarriesPaste(negotiatedMinor)) {
    stripFileRef(clipboard);
  }
}

const IClipboard *forPrimaryClipboard(const IClipboard *clipboard, Clipboard &spare)
{
  if (isEnabled()) {
    return clipboard;
  }
  if (!IClipboard::copy(&spare, clipboard)) {
    return clipboard;
  }
  stripFileRef(spare);
  return &spare;
}

void PasteCache::contentCached(ClipboardID id, bool hasReference)
{
  m_hasReference[id] = hasReference;
}

bool PasteCache::hasReference(ClipboardID id) const
{
  const auto found = m_hasReference.find(id);
  return found != m_hasReference.end() && found->second;
}

void PasteCache::setPending(const std::string &client, ClipboardID id, bool pending)
{
  m_pending[{client, id}] = pending;
}

bool PasteCache::isPending(const std::string &client, ClipboardID id) const
{
  const auto found = m_pending.find({client, id});
  return found != m_pending.end() && found->second;
}

void PasteCache::clear()
{
  m_hasReference.clear();
  m_pending.clear();
}

void disableAndClear(PasteCache &cache)
{
  setEnabled(false);
  cache.clear();
}

} // namespace deskflow::clipboardpaste
