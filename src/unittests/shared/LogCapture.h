/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

//! A capture of lines of the log of the product, for tests that check what a
//! failure left in it.

#pragma once

#include "base/ILogOutputter.h"
#include "common/LogLevel.h"

#include <QString>

#include <utility>
#include <vector>

namespace deskflow::test {

/**
 * @brief LogCapture counts the lines of the log that hold a text. One is
 * current at a time: the log is one for the whole program.
 */
class LogCapture : public ILogOutputter
{
public:
  explicit LogCapture(QString text) : m_text(std::move(text))
  {
  }
  void open(const QString &) override
  {
  }
  void close() override
  {
  }
  bool write(LogLevel::Level, const QString &message) override
  {
    if (message.contains(m_text)) {
      m_count++;
      m_lines.push_back(message);
    }
    return false;
  }
  int count() const
  {
    return m_count;
  }
  const std::vector<QString> &lines() const
  {
    return m_lines;
  }

private:
  const QString m_text;
  int m_count = 0;
  std::vector<QString> m_lines;
};

} // namespace deskflow::test
