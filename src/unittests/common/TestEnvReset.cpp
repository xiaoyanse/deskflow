/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include <cstdlib>
#include <filesystem>

namespace {

// Wipes the suite's private fallback directory before main runs, so a suite always starts from
// an empty directory and never reads what an earlier run left in the settings or state file.
// Runs from a static initializer because a suite may create the settings singleton from any
// test slot.
struct TestEnvReset
{
  TestEnvReset()
  {
    cleanFromEnv("DESKFLOW_SETTINGS_FILE");
    cleanFromEnv("DESKFLOW_STATE_FILE");
  }

  static void cleanFromEnv(const char *name)
  {
    const auto *value = std::getenv(name);
    if (value == nullptr || *value == '\0')
      return;

    const auto dir = std::filesystem::path(value).parent_path();
    if (dir.empty())
      return;

    // Only wipe directories under a "test-env" parent (the layout create_test sets up), so a
    // manually pointed override never gets its directory wiped.
    if (dir.filename() != "test-env" && dir.parent_path().filename() != "test-env")
      return;

    std::error_code ec;
    const auto present = std::filesystem::exists(dir, ec);
    if (ec || !present)
      return;

    std::filesystem::remove_all(dir, ec);
    if (ec)
      return;
    std::filesystem::create_directory(dir, ec);
  }
};

const TestEnvReset s_testEnvReset;

} // namespace
