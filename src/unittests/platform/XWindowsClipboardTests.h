/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2025 Chris Rizzitello <sithlord48@gmail.com>
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "arch/Arch.h"
#include "base/Log.h"

#if !WINAPI_LIBEI && !WINAPI_PORTAL
#include "platform/XWindowsClipboard.h"
#endif

#include <QTest>

class XWindowsClipboardTests : public QObject
{
  Q_OBJECT
private Q_SLOTS:
  // Test are run in order top to bottom
  void defaultCtor();
  // Tests only work on X Windows
#if !WINAPI_LIBEI && !WINAPI_PORTAL
  void initTestCase();
  void cleanupTestCase();
  void open();
  void singleFormat();
#endif
  // The selection read over X11, whatever else the build has beside it
  // (their slots and helpers need only the X11 headers)
  void silentOwner_givesUpAfterOneUnansweredRequest();
  void lateAnswers_areNotReadAsTheNextRequestsData();
  void answersHeldThroughAFill_areNotReadByTheNext();
  void slowOwner_isAskedWithinABudget_andTheNextFillIsClean();
  void ownerAnsweringIn200ms_isReadWhole();
  void ownerThatSlowsDown_cannotHoldAReadingPastItsLimit();
private:
  // the sleep and the clock of the platform, as a process of the product has it
  Arch m_arch;
  Log m_log;
#if !WINAPI_LIBEI && !WINAPI_PORTAL
  const std::string m_testString = "deskflow test string";
  const std::string m_testString2 = "Another String";
  Display *m_display;
  Window m_window;
  XWindowsClipboard &getClipboard();
  std::unique_ptr<XWindowsClipboard> m_clipboard;
#endif
};
