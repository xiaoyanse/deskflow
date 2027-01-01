/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "deskflow/clipboardpaste/CopiedFileList.h"

#include "deskflow/clipboardpaste/PasteFetchSupport.h"
#include "deskflow/clipboardpaste/PasteFileRef.h"

#include <QByteArray>
#include <QString>

#include <cctype>
#include <optional>
#include <string>
#include <vector>

namespace deskflow::clipboardpaste {
namespace {

//! Whether \p text is well formed UTF-8 without a NUL byte
bool isCleanUtf8(const std::string &text)
{
  if (text.find('\0') != std::string::npos) {
    return false;
  }
  const QByteArray utf8(text.data(), static_cast<qsizetype>(text.size()));
  return QString::fromUtf8(utf8).toUtf8() == utf8;
}

int hexValue(char c)
{
  if (c >= '0' && c <= '9') {
    return c - '0';
  }
  if (c >= 'a' && c <= 'f') {
    return c - 'a' + 10;
  }
  if (c >= 'A' && c <= 'F') {
    return c - 'A' + 10;
  }
  return -1;
}

//! The bytes behind the percent escapes of \p text; nothing if one is broken
std::optional<std::string> percentDecode(const std::string &text)
{
  std::string out;
  out.reserve(text.size());
  for (std::size_t i = 0; i < text.size(); ++i) {
    if (text[i] != '%') {
      out += text[i];
      continue;
    }
    if (i + 2 >= text.size()) {
      return std::nullopt;
    }
    const int high = hexValue(text[i + 1]);
    const int low = hexValue(text[i + 2]);
    if (high < 0 || low < 0) {
      return std::nullopt;
    }
    out += static_cast<char>(high * 16 + low);
    i += 2;
  }
  return out;
}

//! The absolute path of a file URI, or of a URI that names another host
std::optional<std::string> pathOfUri(const std::string &line)
{
  constexpr std::size_t kScheme = 5; // "file:"
  bool isFile = line.size() > kScheme;
  for (std::size_t i = 0; isFile && i < kScheme; ++i) {
    isFile = std::tolower(static_cast<unsigned char>(line[i])) == "file:"[i];
  }
  if (!isFile) {
    return std::nullopt;
  }
  std::string rest = line.substr(kScheme);
  // file://host/path is another machine: only file:///path and file:/path
  if (rest.starts_with("//")) {
    rest.erase(0, 2);
  }
  if (!rest.starts_with('/')) {
    return std::nullopt;
  }
  return rest;
}

//! The file of one URI line; nothing if the line is not a file to copy
std::optional<PasteSourceFile> parseFileUri(const std::string &line)
{
  const auto encoded = pathOfUri(line);
  if (!encoded) {
    return std::nullopt;
  }
  const auto path = percentDecode(*encoded);
  if (!path || !isCleanUtf8(*path)) {
    return std::nullopt;
  }
  if (path->ends_with('/')) {
    return std::nullopt; // a folder: what was copied is a file
  }
  // the path is absolute, so there is always a separator to cut at
  const std::string name = path->substr(path->rfind('/') + 1);
  if (!isBareFileName(name)) {
    return std::nullopt;
  }
  return PasteSourceFile{*path, name};
}

bool isBlank(const std::string &line)
{
  return std::all_of(line.begin(), line.end(), [](unsigned char c) {
    return c == ' ' || c == '\t' || c == '\r';
  });
}

//! The files of the URI lines of \p text; blank and comment lines are skipped
std::vector<PasteSourceFile> parseUriLines(const std::string &text)
{
  std::vector<PasteSourceFile> files;
  std::size_t start = 0;
  while (start <= text.size()) {
    const std::size_t end = text.find('\n', start);
    const std::size_t stop = end == std::string::npos ? text.size() : end;
    std::string line = text.substr(start, stop - start);
    start = stop + 1;
    line.erase(line.find_last_not_of(" \t\r") + 1);
    line.erase(0, line.find_first_not_of(" \t\r"));
    if (line.empty() || line.starts_with('#')) {
      continue;
    }
    if (const auto file = parseFileUri(line)) {
      files.push_back(*file);
    }
  }
  return files;
}

} // namespace

std::vector<PasteSourceFile> parseUriList(const std::string &text)
{
  return parseUriLines(text);
}

std::vector<PasteSourceFile> parseGnomeCopiedFiles(const std::string &text)
{
  const std::size_t end = text.find('\n');
  std::string action = text.substr(0, end);
  if (action.ends_with('\r')) {
    action.pop_back();
  }
  if (action != "copy" || end == std::string::npos) {
    return {};
  }
  return parseUriLines(text.substr(end + 1));
}

} // namespace deskflow::clipboardpaste

#if !DESKFLOW_PASTE_FILE_LIST_READER

namespace deskflow::clipboardpaste {
namespace {

//! What a platform without a reader of the file list holds
class UnsupportedCopiedFileList final : public CopiedFileList
{
public:
  bool isSupported() const override { return false; }
  std::vector<PasteSourceFile> read() override { return {}; }
};

} // namespace

std::unique_ptr<CopiedFileList> makeCopiedFileList()
{
  return std::make_unique<UnsupportedCopiedFileList>();
}

} // namespace deskflow::clipboardpaste

#endif
