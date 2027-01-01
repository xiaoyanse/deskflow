/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "deskflow/clipboardpaste/PasteRefTable.h"

#include "deskflow/clipboardpaste/PasteFeature.h"

#include <QDateTime>
#include <QFileInfo>
#include <QRandomGenerator>

#include <algorithm>
#include <chrono>
#include <utility>

namespace deskflow::clipboardpaste {
namespace {

//! Size and modification time of what is at \p path now, if that is a regular
//! file with no link at its place or in any folder above it
std::optional<ResolvedRefFile> readRegularFile(const std::string &path)
{
  const QString name = QString::fromUtf8(path.c_str());
  QFileInfo info(name);
  if (!info.exists() || !info.isFile() || info.isSymLink()) {
    return std::nullopt;
  }
  QString folder = info.absolutePath();
  QString parent;
  do {
    const QFileInfo at(folder);
    if (at.isSymLink()) {
      return std::nullopt;
    }
    parent = folder;
    folder = at.absolutePath();
  } while (folder != parent);
  const QDateTime modified = info.lastModified();
  return ResolvedRefFile{path, static_cast<uint64_t>(info.size()), modified.toMSecsSinceEpoch()};
}

//! Whether \p text is the URL safe form of 16 bytes, and those bytes if it is
bool decodeTokenText(const std::string &text, std::array<uint8_t, kTokenBytes> &token)
{
  constexpr int kTextLength = (kTokenBytes * 8 + 5) / 6;
  if (text.size() != kTextLength) {
    return false;
  }
  uint32_t group = 0;
  int count = 0;
  size_t at = 0;
  for (const char ch : text) {
    int value;
    if (ch >= 'A' && ch <= 'Z') {
      value = ch - 'A';
    } else if (ch >= 'a' && ch <= 'z') {
      value = ch - 'a' + 26;
    } else if (ch >= '0' && ch <= '9') {
      value = ch - '0' + 52;
    } else if (ch == '-') {
      value = 62;
    } else if (ch == '_') {
      value = 63;
    } else {
      return false;
    }
    // four characters make three bytes, and the two left over at the end make
    // one, so nothing is written past the token
    group = (group << 6) | static_cast<uint32_t>(value);
    if (++count < 4) {
      continue;
    }
    token[at++] = static_cast<uint8_t>(group >> 16);
    token[at++] = static_cast<uint8_t>(group >> 8);
    token[at++] = static_cast<uint8_t>(group);
    group = 0;
    count = 0;
  }
  if (count == 2) {
    token[at++] = static_cast<uint8_t>(group >> 4);
  } else if (count == 3) {
    token[at++] = static_cast<uint8_t>(group >> 10);
    token[at++] = static_cast<uint8_t>(group >> 2);
  }
  return at == token.size() && count != 1;
}

std::array<uint8_t, kTokenBytes> makeToken()
{
  std::array<uint8_t, kTokenBytes> token{};
  // the wire format has no room for an all-zero token
  for (int attempt = 0; attempt < 8 && std::all_of(token.begin(), token.end(), [](uint8_t b) { return b == 0; });
       ++attempt) {
    auto *random = QRandomGenerator::system();
    for (size_t at = 0; at < token.size(); at += sizeof(quint64)) {
      const quint64 word = random->generate64();
      std::copy_n(reinterpret_cast<const uint8_t *>(&word), sizeof(word), token.begin() + at);
    }
  }
  return token;
}

} // namespace

std::string tokenToText(const std::array<uint8_t, kTokenBytes> &token)
{
  static const char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
  std::string text;
  text.reserve((token.size() * 8 + 5) / 6);
  uint32_t group = 0;
  int bits = -6;
  for (const uint8_t byte : token) {
    group = (group << 8) | byte;
    bits += 8;
    while (bits >= 0) {
      text.push_back(alphabet[(group >> bits) & 0x3F]);
      bits -= 6;
    }
  }
  // the last two bits of 16 bytes fill one more character
  if (bits > -6) {
    text.push_back(alphabet[(group << (-bits)) & 0x3F]);
  }
  return text;
}

RefRegistration PasteRefTable::registerCopy(const std::vector<PasteSourceFile> &files)
{
  RefRegistration out;
  // the copy before this one is over, whether or not this one can be held
  m_held.reset();
  if (!isEnabled()) {
    return out;
  }
  std::vector<ResolvedRefFile> kept;
  std::vector<FileRefEntry> entries;
  for (const PasteSourceFile &file : files) {
    // the order is the one of the report: a file past the limit is never read
    if (kept.size() == MaxFileRefCount) {
      out.skipped.push_back({file.path, file.name, RefSkipReason::TooMany});
    } else if (!isBareFileName(file.name)) {
      out.skipped.push_back({file.path, file.name, RefSkipReason::BadName});
    } else if (const auto current = readRegularFile(file.path)) {
      kept.push_back({file.path, current->size, current->modifiedMs});
      entries.push_back({file.name, current->size});
    } else {
      out.skipped.push_back({file.path, file.name, RefSkipReason::NotRegularFile});
    }
  }
  if (kept.empty()) {
    return out;
  }
  m_token = makeToken();
  m_held = Held{std::move(kept), now(), false};
  out.ref = FileRef{m_token, std::move(entries)};
  return out;
}

void PasteRefTable::invalidate()
{
  m_held.reset();
}

RefResolution PasteRefTable::resolve(const std::string &tokenText, uint32_t index, const Requester &requester)
{
  std::array<uint8_t, kTokenBytes> token{};
  // a text of another length than the 22 characters of 16 bytes is no token
  decodeTokenText(tokenText, token);
  return resolve(token, index, requester);
}

RefResolution PasteRefTable::resolve(
    const std::array<uint8_t, kTokenBytes> &token, uint32_t index, const Requester &
)
{
  if (!isEnabled()) {
    return {RefResolve::SourceOff, {}};
  }
  if (!matches(token)) {
    return {RefResolve::Expired, {}};
  }
  if (m_held->used) {
    return {RefResolve::Used, {}};
  }
  const int64_t elapsed = now() - m_held->createdMs;
  if (elapsed < 0 || elapsed >= RefLifetimeMs) {
    return {RefResolve::Expired, {}};
  }
  if (index >= m_held->files.size()) {
    return {RefResolve::OutOfRange, {}};
  }
  // spent from here on, whatever the file and the transfer do
  m_held->used = true;
  const ResolvedRefFile &file = m_held->files[index];
  if (verify(file) != RefCheck::Unchanged) {
    return {RefResolve::Changed, {}};
  }
  return {RefResolve::Available, file};
}

RefCheck PasteRefTable::verify(const ResolvedRefFile &file)
{
  const auto current = readRegularFile(file.path);
  if (!current || current->size != file.size || current->modifiedMs != file.modifiedMs) {
    return RefCheck::Changed;
  }
  return RefCheck::Unchanged;
}

bool PasteRefTable::matches(const std::array<uint8_t, kTokenBytes> &token) const
{
  if (!m_held) {
    return false;
  }
  // one pass over every byte, so the time does not tell where two tokens differ
  uint8_t difference = 0;
  for (size_t at = 0; at < token.size(); ++at) {
    difference |= token[at] ^ m_token[at];
  }
  return difference == 0;
}

int64_t PasteRefTable::now() const
{
  if (m_clock) {
    return m_clock();
  }
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

} // namespace deskflow::clipboardpaste
