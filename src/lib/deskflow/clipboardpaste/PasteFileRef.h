/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

//! The clipboard format of 1.12 that lets the peer pull files on paste
namespace deskflow::clipboardpaste {

//! Byte length of the reference token: 128 bit, as the security list asks
constexpr uint32_t kTokenBytes = 16;

//! Highest byte length of a reference; a longer one is not decoded
constexpr uint32_t MaxFileRefBytes = 64 * 1024;

//! Highest number of files one reference names
constexpr uint32_t MaxFileRefCount = 1024;

//! One file of a reference: a bare name and a size, never a path
struct FileRefEntry
{
  std::string name;
  uint64_t size = 0;
  bool operator==(const FileRefEntry &) const = default;
};

//! What travels in IClipboard::Format::FileRef. Its index in entries is the
//! number a paste request names, so no index is carried.
struct FileRef
{
  std::array<uint8_t, kTokenBytes> token{};
  std::vector<FileRefEntry> entries;
  bool operator==(const FileRef &) const = default;
};

//! The token as four words of the wire, as a paste request carries it
using TokenWords = std::array<uint32_t, kTokenBytes / sizeof(uint32_t)>;

/**
 * @brief tokenWords packs a token into words. This is the only way a token is
 * packed for the wire: word i holds the bytes 4i to 4i+3, high byte first,
 * as the fields of encodeFileRef are written.
 */
TokenWords tokenWords(const std::array<uint8_t, kTokenBytes> &token);

//! The inverse of tokenWords()
std::array<uint8_t, kTokenBytes> tokenFromWords(const TokenWords &words);

//! Whether \p name can be sent: bare, so without a separator or a drive, and
//! not "." or ".."; valid UTF-8 of at most 255 bytes without control bytes.
bool isBareFileName(const std::string &name);

//! Whether \p text holds a path separator, a drive prefix or a NUL byte.
bool hasPathPart(const std::string &text);

/**
 * @brief encodeFileRef writes \p ref as 4 byte network order fields: the
 * count, the token, then per file the name length, the name, and the size
 * high word first. Every name is sent as is, so the result is empty unless
 * isBareFileName() holds for each: a list is refused as a whole, since
 * sending part of it would not be what was copied.
 */
std::string encodeFileRef(const FileRef &ref);

/**
 * @brief decodeFileRef is the inverse of encodeFileRef. Any fault, such as a
 * truncated field, a count above MaxFileRefCount, a zero token, a trailing
 * byte or a name that is not bare, yields an empty reference.
 */
FileRef decodeFileRef(const std::string &data);

} // namespace deskflow::clipboardpaste
