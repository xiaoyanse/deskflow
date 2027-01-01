/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "deskflow/clipboardpaste/PasteFileRef.h"

#include "deskflow/filetransfer/FileMessages.h"

#include <QString>

#include <algorithm>

namespace deskflow::clipboardpaste {

namespace {

constexpr uint32_t kFieldBytes = 4;
constexpr uint32_t kSizeBytes = 8;

bool isAsciiAlpha(char c)
{
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

bool hasDrivePrefix(const std::string &text)
{
  return text.size() >= 2 && isAsciiAlpha(text[0]) && text[1] == ':';
}

void putUInt32(std::string &out, uint32_t value)
{
  for (int shift = 24; shift >= 0; shift -= 8) {
    out += static_cast<char>((value >> shift) & 0xff);
  }
}

uint32_t takeUInt32(const std::string &data, size_t at)
{
  uint32_t value = 0;
  for (size_t i = 0; i < kFieldBytes; ++i) {
    value = (value << 8) | static_cast<uint8_t>(data[at + i]);
  }
  return value;
}

} // namespace

bool hasPathPart(const std::string &text)
{
  return text.find_first_of("/\\") != std::string::npos || hasDrivePrefix(text) ||
         text.find('\0') != std::string::npos;
}

bool isBareFileName(const std::string &name)
{
  if (name.empty() || name.size() > filetransfer::MaxFileNameBytes || hasPathPart(name) || name == "." ||
      name == "..") {
    return false;
  }
  if (std::any_of(name.begin(), name.end(), [](char c) { return static_cast<uint8_t>(c) < 0x20; })) {
    return false;
  }
  // a broken UTF-8 sequence would be read as something else by the peer
  const QByteArray utf8(name.data(), static_cast<qsizetype>(name.size()));
  return QString::fromUtf8(utf8).toUtf8() == utf8;
}

TokenWords tokenWords(const std::array<uint8_t, kTokenBytes> &token)
{
  TokenWords words{};
  for (size_t w = 0; w < words.size(); ++w) {
    const uint32_t high = static_cast<uint32_t>(token[4 * w]) << 24 | static_cast<uint32_t>(token[4 * w + 1]) << 16;
    words[w] = high | static_cast<uint32_t>(token[4 * w + 2]) << 8 | static_cast<uint32_t>(token[4 * w + 3]);
  }
  return words;
}

std::array<uint8_t, kTokenBytes> tokenFromWords(const TokenWords &words)
{
  std::array<uint8_t, kTokenBytes> token{};
  for (size_t w = 0; w < words.size(); ++w) {
    for (size_t b = 0; b < sizeof(uint32_t); ++b) {
      token[4 * w + b] = static_cast<uint8_t>(words[w] >> (24 - 8 * b));
    }
  }
  return token;
}

std::string encodeFileRef(const FileRef &ref)
{
  if (ref.entries.empty() || ref.entries.size() > MaxFileRefCount) {
    return "";
  }
  if (!std::all_of(ref.entries.begin(), ref.entries.end(),
                   [](const FileRefEntry &e) { return isBareFileName(e.name); })) {
    return "";
  }

  std::string out;
  putUInt32(out, static_cast<uint32_t>(ref.entries.size()));
  out.append(reinterpret_cast<const char *>(ref.token.data()), ref.token.size());
  for (const auto &entry : ref.entries) {
    putUInt32(out, static_cast<uint32_t>(entry.name.size()));
    out += entry.name;
    const auto [high, low] = filetransfer::splitFileSize(entry.size);
    putUInt32(out, high);
    putUInt32(out, low);
  }
  return out.size() > MaxFileRefBytes ? "" : out;
}

FileRef decodeFileRef(const std::string &data)
{
  FileRef ref;
  const size_t head = kFieldBytes + kTokenBytes;
  if (data.size() < head || data.size() > MaxFileRefBytes) {
    return {};
  }

  const uint32_t count = takeUInt32(data, 0);
  if (count == 0 || count > MaxFileRefCount) {
    return {};
  }
  std::copy_n(data.begin() + kFieldBytes, kTokenBytes, ref.token.begin());
  if (std::all_of(ref.token.begin(), ref.token.end(), [](uint8_t b) { return b == 0; })) {
    return {};
  }

  std::vector<FileRefEntry> entries;
  size_t at = head;
  for (uint32_t i = 0; i < count; ++i) {
    // the length and the size words must be inside the data, as must be the name
    if (data.size() - at < kFieldBytes) {
      return {};
    }
    const uint32_t length = takeUInt32(data, at);
    at += kFieldBytes;
    if (length > filetransfer::MaxFileNameBytes || length > data.size() - at) {
      return {};
    }
    FileRefEntry entry;
    entry.name.assign(data, at, length);
    at += length;
    if (data.size() - at < kSizeBytes) {
      return {};
    }
    entry.size = filetransfer::joinFileSize(takeUInt32(data, at), takeUInt32(data, at + kFieldBytes));
    at += kSizeBytes;
    if (!isBareFileName(entry.name)) {
      return {};
    }
    entries.push_back(std::move(entry));
  }
  if (at != data.size()) {
    return {};
  }
  ref.entries = std::move(entries);
  return ref;
}

} // namespace deskflow::clipboardpaste
