/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "deskflow/AppUtil.h"

#include <string>
#include <vector>

//! Test support code; not part of any shipped library.
namespace deskflow::test {

/*!
Stand-in for the platform AppUtil. Construct one before any code that calls
AppUtil::instance(): the base constructor makes the newest object the instance,
so a test program must have only one.
*/
class FakeAppUtil : public AppUtil
{
public:
  //! @name test configuration
  //@{
  void setLanguageCode(const std::string &languageCode)
  {
    m_languageCode = languageCode;
  }

  void setKeyboardLayouts(const std::vector<std::string> &layouts)
  {
    m_layouts = layouts;
  }
  //@}

  // AppUtil overrides
  int run() override
  {
    return 0;
  }

  std::vector<std::string> getKeyboardLayoutList() override
  {
    return m_layouts;
  }

  std::string getCurrentLanguageCode() override
  {
    return m_languageCode;
  }

private:
  std::vector<std::string> m_layouts{"en"};
  std::string m_languageCode = "en";
};

} // namespace deskflow::test
