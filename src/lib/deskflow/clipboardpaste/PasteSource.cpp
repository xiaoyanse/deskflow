/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "deskflow/clipboardpaste/PasteSource.h"

#include "deskflow/clipboardpaste/PasteFeature.h"
#include "deskflow/clipboardpaste/PasteFileRef.h"

#include <utility>

namespace deskflow::clipboardpaste {

namespace {

//! Whether \p entry is told to the user of the source as the same kind of loss
CopySkip skipOf(RefSkipReason reason)
{
  return reason == RefSkipReason::BadName ? CopySkip::BadName : CopySkip::NotRegularFile;
}

void reportSkips(const CopyResult &result, const PasteSource::Warn &warn)
{
  if (!warn) {
    return;
  }
  for (const CopySkipped &entry : result.skipped) {
    const char *reason = entry.reason == CopySkip::BadName ? "not a bare name" //
                           : entry.reason == CopySkip::NotFirst ? "past the one file of a copy" : "not a regular file";
    warn("copied file left out (" + std::string(reason) + "): " + entry.name);
  }
}

} // namespace

CopyResult PasteSource::registerFirst(const std::vector<PasteSourceFile> &files)
{
  CopyResult out;
  size_t next = 0;
  // the table looks at the file itself: a folder, a link in its place or
  // above it, and a missing file are all left out by it, and each call it
  // takes ends the copy before, whether or not this one can be held
  while (next < files.size()) {
    const PasteSourceFile &candidate = files[next++];
    const RefRegistration held = m_table.registerCopy({candidate});
    if (!held.ref) {
      const CopySkip reason = held.skipped.empty() ? CopySkip::NotRegularFile : skipOf(held.skipped.front().reason);
      out.skipped.push_back({candidate.name, reason});
      continue;
    }
    out.reference = encodeFileRef(*held.ref);
    break;
  }
  // everything past the one file of a copy is left out, without being read
  for (; next < files.size(); ++next) {
    out.skipped.push_back({files[next].name, CopySkip::NotFirst});
  }
  if (out.reference.empty()) {
    // nothing that could be sent came out of it, so nothing is held either
    m_table.invalidate();
  }
  reportSkips(out, m_warn);
  return out;
}

CopyResult PasteSource::onCopy(const std::vector<PasteSourceFile> &files)
{
  if (!isEnabled()) {
    return {};
  }
  return registerFirst(files);
}

CopyResult PasteSource::onCopy(CopiedFileList &list)
{
  if (!isEnabled() || !list.isSupported()) {
    return {};
  }
  return onCopy(list.read());
}

PasteRequestResult PasteSource::resolveAndOpen(
    const std::array<uint8_t, kTokenBytes> &token, uint32_t index, const Requester &requester)
{
  // the table checks the token, its age and the file at its name, and spends
  // the token from the moment they pass
  const RefResolution held = m_table.resolve(token, index, requester);
  PasteRequestResult out;
  switch (held.status) {
  case RefResolve::Available:
    break;
  case RefResolve::OutOfRange:
    out.status = PasteRequestStatus::OutOfRange;
    return out;
  case RefResolve::Changed:
    out.status = PasteRequestStatus::Changed;
    out.file = held.file;
    return out;
  case RefResolve::SourceOff:
    out.status = PasteRequestStatus::SourceOff;
    return out;
  case RefResolve::Used:
    out.status = PasteRequestStatus::Used;
    return out;
  case RefResolve::Expired:
    out.status = PasteRequestStatus::Expired;
    return out;
  }
  out.file = held.file;
  PasteOpenResult opened = openPasteFile(held.file, m_warn);
  if (!opened.file) {
    // the name was found to be what was copied a moment ago, so another
    // file now means it changed in between; no handle means none to read
    out.status = opened.fault == PasteOpenFault::Unreadable ? PasteRequestStatus::Unreadable
                                                            : PasteRequestStatus::Changed;
    return out;
  }
  out.opened = std::move(*opened.file);
  out.status = PasteRequestStatus::Available;
  return out;
}

} // namespace deskflow::clipboardpaste
