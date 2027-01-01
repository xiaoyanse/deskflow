/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#pragma once

#include "deskflow/clipboardpaste/PasteFileRef.h"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

//! The table of the source of a file reference: where a paste request lands
namespace deskflow::clipboardpaste {

//! How long a copy stays pasteable, counted from the moment it was registered
constexpr int64_t RefLifetimeMs = 10 * 60 * 1000;

/**
 * @brief RefClock is the table's time in milliseconds. The default is the
 * steady clock: a clock adjustment must neither shorten nor extend a lifetime,
 * and the table is memory only, so no epoch has to survive a restart.
 */
using RefClock = std::function<int64_t()>;

//! One file of a copy, as the platform layer named it on the system clipboard
struct PasteSourceFile
{
  std::string path;
  std::string name;
};

enum class RefSkipReason : uint8_t
{
  NotRegularFile, //!< missing, a folder, or a link in its place or above it
  BadName,        //!< not a bare file name, so it could not have been sent
  TooMany         //!< above MaxFileRefCount
};

//! A file of the copy that was left out, so that nothing points at it
struct SkippedSourceFile
{
  std::string path;
  std::string name;
  RefSkipReason reason = RefSkipReason::NotRegularFile;
};

//! What a registration produced; ref is empty while nothing can be pasted
struct RefRegistration
{
  std::optional<FileRef> ref;
  std::vector<SkippedSourceFile> skipped;
};

/**
 * @brief Requester is who asks, as the connection layer holds it. It is made
 * from the connection only and holds no text, so a name read from a message
 * has no way in.
 */
class Requester
{
public:
  static Requester fromConnection(uint64_t connectionHandle)
  {
    return Requester(connectionHandle);
  }

  uint64_t connectionHandle() const
  {
    return m_connectionHandle;
  }

private:
  explicit Requester(uint64_t connectionHandle) : m_connectionHandle(connectionHandle)
  {
  }

  uint64_t m_connectionHandle;
};

enum class RefResolve : uint8_t
{
  Available = 0,
  Expired,    //!< no such token, its lifetime is over, or it was invalidated
  Used,       //!< the token was consumed by an earlier request
  OutOfRange, //!< the index names no file of the reference
  Changed,    //!< the file is not what it was when copied
  SourceOff   //!< the feature is off at the source
};

//! The file a request may read: where it is, and what it was when copied
struct ResolvedRefFile
{
  std::string path;
  uint64_t size = 0;
  int64_t modifiedMs = 0;
};

struct RefResolution
{
  RefResolve status = RefResolve::Expired;
  ResolvedRefFile file;
};

enum class RefCheck : uint8_t
{
  Unchanged,
  Changed
};

//! URL safe text of the 16 token bytes, as logs and platforms may carry it
std::string tokenToText(const std::array<uint8_t, kTokenBytes> &token);

/**
 * @brief PasteRefTable holds the one copy that can be pasted next. It lives in
 * memory only. A new copy, invalidate() and a switched-off feature each make
 * whatever was held before unpasteable.
 *
 * A token is spent by the first request that passes every check, whatever
 * happens to the transfer after it. The caller calls resolve() when a request
 * arrives, and verify() again right before it opens the file.
 */
class PasteRefTable
{
public:
  PasteRefTable() = default;
  explicit PasteRefTable(RefClock clock) : m_clock(std::move(clock)) {}

  /**
   * @brief registerCopy replaces what was held with \p files. Only a regular
   * file with a bare name is kept, up to MaxFileRefCount; the rest is reported
   * in skipped. The result is empty while the feature is off or nothing was
   * kept.
   */
  RefRegistration registerCopy(const std::vector<PasteSourceFile> &files);

  //! Forgets the held copy: call on disconnect, resume and switched off
  void invalidate();

  /**
   * @brief resolve answers a request for the file at \p index of the copy
   * whose token is \p token, as the wire carried it. Nothing is built from
   * the arguments: the token only selects the held copy, and the index only
   * selects inside it.
   */
  RefResolution resolve(const std::array<uint8_t, kTokenBytes> &token, uint32_t index, const Requester &requester);

  //! The same for a token in the URL safe text of tokenToText()
  RefResolution resolve(const std::string &tokenText, uint32_t index, const Requester &requester);

  //! Whether \p file is still the regular file it was when copied
  RefCheck verify(const ResolvedRefFile &file);

private:
  struct Held
  {
    std::vector<ResolvedRefFile> files;
    int64_t createdMs = 0;
    bool used = false;
  };

  bool matches(const std::array<uint8_t, kTokenBytes> &token) const;
  int64_t now() const;

  RefClock m_clock;
  std::optional<Held> m_held;
  std::array<uint8_t, kTokenBytes> m_token{};
};

} // namespace deskflow::clipboardpaste
