/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2025 Chris Rizzitello <sithlord48@gmail.com>
 * SPDX-FileCopyrightText: (C) 2012 - 2016 Synergy App Ltd
 * SPDX-FileCopyrightText: (C) 2011 Nick Bolton
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "XWindowsClipboardTests.h"

#include "platform/XWindowsClipboard.h"

#include <QElapsedTimer>

#include <X11/Xlib.h>

#include <chrono>
#include <map>
#include <mutex>
#include <thread>
#include <vector>

using namespace std::chrono_literals;

//! The time the owner is given for the time of the selection and again for the
//! first request is two seconds; a loaded machine is given the rest
constexpr qint64 kSilentReadMs = 2800;
//! An answer this late has missed its own request: the next one is waited for
constexpr auto kTooLate = 1200ms;
//! An owner that answers every request this late is answered every time, with
//! the better part of half a second to spare under load: one reading against
//! it ends by its limit, with part of what it had to give
constexpr auto kSlowAnswer = 600ms;
constexpr auto kSteadyAnswer = 200ms;
//! One reading of the clipboard ends within its limit (2.8 s) and a margin
constexpr qint64 kFillLimitMs = 3100;
//! ... and one that ran out of its time took at least this long
constexpr qint64 kFillFloorMs = 2600;

//! A selection owner on a connection of its own.  Each request is answered
//! from a thread of its own, some time after the request: while the owner is
//! held nothing is answered, and what was held goes out once it is released.
class LateOwner
{
public:
  explicit LateOwner(const char *selection)
  {
    m_display = XOpenDisplay(nullptr);
    m_window = XCreateSimpleWindow(m_display, DefaultRootWindow(m_display), 0, 0, 1, 1, 0, 0, 0);
    const Atom atom = XInternAtom(m_display, selection, False);
    XSetSelectionOwner(m_display, atom, m_window, CurrentTime);
    XSync(m_display, False);
    m_loop = std::thread([this] { serve(); });
  }
  ~LateOwner()
  {
    {
      const std::scoped_lock lock{m_mutex};
      m_stop = true;
    }
    m_loop.join();
    for (auto &answer : m_answers) {
      answer.join();
    }
    XDestroyWindow(m_display, m_window);
    XCloseDisplay(m_display);
  }

  //! Answers from now on carry \p body and come \p delay after their request.
  void answerIn(std::chrono::milliseconds delay, const std::string &body)
  {
    const std::scoped_lock lock{m_mutex};
    m_delay = delay;
    m_body = body;
  }

  //! The \p nth request of all (the first is 1) is answered \p delay later with \p body, whatever the rest.
  void answerNth(int nth, std::chrono::milliseconds delay, const std::string &body)
  {
    const std::scoped_lock lock{m_mutex};
    m_byNumber[nth] = {delay, body};
  }

  //! Lets go of the held requests: each is answered \p delay later with \p body.
  void releaseHeld(std::chrono::milliseconds delay, const std::string &body)
  {
    const std::scoped_lock lock{m_mutex};
    for (const auto &request : m_held) {
      m_answers.emplace_back([this, request, delay, body] { answer(request, delay, body); });
    }
    m_held.clear();
  }

private:
  void serve()
  {
    for (;;) {
      {
        const std::scoped_lock lock{m_mutex};
        if (m_stop) {
          return;
        }
      }
      if (XPending(m_display) == 0) {
        std::this_thread::sleep_for(5ms);
        continue;
      }
      XEvent event;
      XNextEvent(m_display, &event);
      if (event.type != SelectionRequest) {
        continue;
      }
      const std::scoped_lock lock{m_mutex};
      ++m_received;
      if (const auto special = m_byNumber.find(m_received); special != m_byNumber.end()) {
        m_answers.emplace_back([this, request = event.xselectionrequest, delay = special->second.first,
                                body = special->second.second] { answer(request, delay, body); });
      } else if (m_delay < 0ms) {
        m_held.push_back(event.xselectionrequest);
      } else {
        m_answers.emplace_back([this, request = event.xselectionrequest] { answer(request, m_delay, m_body); });
      }
    }
  }

  void answer(const XSelectionRequestEvent &request, std::chrono::milliseconds delay, const std::string &body)
  {
    std::this_thread::sleep_for(delay);
    const std::scoped_lock lock{m_mutex};
    const Atom property = request.property != None ? request.property : request.target;
    XChangeProperty(m_display, request.requestor, property, request.target, 8, PropModeReplace,
                    reinterpret_cast<const unsigned char *>(body.data()), static_cast<int>(body.size()));
    XSelectionEvent notify{};
    notify.type = SelectionNotify;
    notify.display = m_display;
    notify.requestor = request.requestor;
    notify.selection = request.selection;
    notify.target = request.target;
    notify.property = property;
    notify.time = request.time;
    XSendEvent(m_display, request.requestor, False, 0, reinterpret_cast<XEvent *>(&notify));
    XFlush(m_display);
  }

  Display *m_display = nullptr;
  Window m_window = None;
  std::mutex m_mutex;
  std::vector<XSelectionRequestEvent> m_held;
  std::vector<std::thread> m_answers;
  std::thread m_loop;
  std::map<int, std::pair<std::chrono::milliseconds, std::string>> m_byNumber;
  int m_received = 0;
  std::chrono::milliseconds m_delay = -1ms;
  std::string m_body;
  bool m_stop = false;
};

class TestXWindowsClipboard : public XWindowsClipboard
{
public:
  class TestCICCCMGetClipboard : public CICCCMGetClipboard
  {
  public:
    TestCICCCMGetClipboard() : CICCCMGetClipboard(None, None, None)
    {
    }
  };
};

void XWindowsClipboardTests::defaultCtor()
{
  TestXWindowsClipboard::TestCICCCMGetClipboard clipboard;
  QCOMPARE(None, clipboard.error());
}

// Only work on XWindows
#if !WINAPI_LIBEI && !WINAPI_PORTAL
void XWindowsClipboardTests::initTestCase()
{
  m_display = XOpenDisplay(nullptr);
  int screen = DefaultScreen(m_display);
  Window root = XRootWindow(m_display, screen);

  XSetWindowAttributes attr;
  attr.do_not_propagate_mask = 0;
  attr.override_redirect = True;
  attr.cursor = Cursor();

  m_window = XCreateWindow(m_display, root, 0, 0, 1, 1, 0, 0, InputOnly, nullptr, 0, &attr);
}

void XWindowsClipboardTests::cleanupTestCase()
{
  XDestroyWindow(m_display, m_window);
  XCloseDisplay(m_display);
}

void XWindowsClipboardTests::open()
{
  m_clipboard = std::make_unique<XWindowsClipboard>(m_display, m_window, 0);
  QVERIFY(m_clipboard->open(0));
  QVERIFY(m_clipboard->empty());
}

void XWindowsClipboardTests::singleFormat()
{
  auto &clipboard = getClipboard();
  QVERIFY(clipboard.empty());
  clipboard.add(XWindowsClipboard::kText, m_testString);
  QVERIFY(!clipboard.has(XWindowsClipboard::kText));
  QCOMPARE(clipboard.get(XWindowsClipboard::kText), m_testString);

  clipboard.add(XWindowsClipboard::kText, m_testString2);
  QCOMPARE(clipboard.get(XWindowsClipboard::kText), m_testString2);
}

XWindowsClipboard &XWindowsClipboardTests::getClipboard()
{
  return *m_clipboard;
}

#endif

//! A connection to the server of the test's display and a window on it, for the
//! readers: the same window all along, as the product reads on one window
class X11Display
{
public:
  //! Xlib for use from more than one thread, as the product has it before it opens its display
  static Display *openThreadsafe()
  {
    XInitThreads();
    return XOpenDisplay(nullptr);
  }

public:
  X11Display() : m_display(openThreadsafe())
  {
    m_window = XCreateSimpleWindow(m_display, DefaultRootWindow(m_display), 0, 0, 1, 1, 0, 0, 0);
  }
  ~X11Display()
  {
    XDestroyWindow(m_display, m_window);
    XCloseDisplay(m_display);
  }
  Display *get() const
  {
    return m_display;
  }
  Window window() const
  {
    return m_window;
  }

private:
  Display *m_display;
  Window m_window;
};

//! One fill of the clipboard cache, on the window given, reading what the owner serves
class Reader
{
public:
  Reader(Display *display, Window window) : m_clipboard(display, window, kClipboardClipboard)
  {
    m_clipboard.open(0);
  }
  bool has(IClipboard::Format format)
  {
    return m_clipboard.has(format);
  }
  std::string get(IClipboard::Format format)
  {
    return m_clipboard.get(format);
  }

private:
  XWindowsClipboard m_clipboard;
};

void XWindowsClipboardTests::silentOwner_givesUpAfterOneUnansweredRequest()
{
  // declared first, the display is closed last: the owner is gone before its window is
  X11Display display;
  // the owner takes the selection and never answers a request
  LateOwner owner("CLIPBOARD");
  Reader reader(display.get(), display.window());
  QElapsedTimer timer;
  timer.start();
  const bool hasText = reader.has(IClipboard::Format::Text);
  const qint64 elapsed = timer.elapsed();
  qInfo("silent owner: one read took %lld ms", elapsed);
  QVERIFY(!hasText);
  QVERIFY2(elapsed <= kSilentReadMs, qPrintable(QString("one read took %1 ms").arg(elapsed)));
}

void XWindowsClipboardTests::lateAnswers_areNotReadAsTheNextRequestsData()
{
  X11Display display;
  // every answer comes too late for its own request, in time for the next one
  LateOwner owner("CLIPBOARD");
  owner.answerIn(kTooLate, "late");
  Reader reader(display.get(), display.window());
  QElapsedTimer timer;
  timer.start();
  const bool hasText = reader.has(IClipboard::Format::Text);
  const qint64 elapsed = timer.elapsed();
  qInfo("late owner: one read took %lld ms", elapsed);
  QVERIFY(!hasText);
  QVERIFY2(elapsed <= kSilentReadMs, qPrintable(QString("one read took %1 ms").arg(elapsed)));
}

void XWindowsClipboardTests::answersHeldThroughAFill_areNotReadByTheNext()
{
  X11Display display;
  LateOwner owner("CLIPBOARD");
  Reader reader(display.get(), display.window());
  // a first fill asks an owner that holds every answer
  const bool firstHasText = reader.has(IClipboard::Format::Text);
  QVERIFY(!firstHasText);
  // the owner lets go of what it held before it starts to answer the next fill
  // held answers come 150 ms after the request, the owner's own 100 ms after it
  owner.answerIn(100ms, "fresh");
  owner.releaseHeld(150ms, "held");
  // a cache filled once is not read again: the next fill is that of a fresh reader, on the same window
  Reader next(display.get(), display.window());
  const bool hasText = next.has(IClipboard::Format::Text);
  const std::string text = next.get(IClipboard::Format::Text);
  QVERIFY(hasText);
  QCOMPARE(text, std::string("fresh"));
}

void XWindowsClipboardTests::slowOwner_isAskedWithinABudget_andTheNextFillIsClean()
{
  X11Display display;
  // every request is answered 600 ms after it was asked: within the second a
  // request is given, however loaded the machine
  LateOwner owner("CLIPBOARD");
  owner.answerIn(kSlowAnswer, "slow");
  Reader reader(display.get(), display.window());
  QElapsedTimer timer;
  timer.start();
  const bool hasHTML = reader.has(IClipboard::Format::HTML);
  const bool hasText = reader.has(IClipboard::Format::Text);
  const qint64 elapsed = timer.elapsed();
  qInfo("slow owner: one fill took %lld ms, html=%d text=%d", elapsed, hasHTML, hasText);
  QVERIFY2(elapsed <= kFillLimitMs, qPrintable(QString("one fill took %1 ms").arg(elapsed)));
  // the first targets came; the third had less time left than its answer takes
  QVERIFY(hasHTML);
  QVERIFY(!hasText);

  // the owner answers at once again: the next fill is not disturbed by what the last one left behind
  owner.answerIn(50ms, "fresh");
  Reader next(display.get(), display.window());
  const bool nextHasText = next.has(IClipboard::Format::Text);
  const std::string text = next.get(IClipboard::Format::Text);
  QVERIFY(nextHasText);
  QCOMPARE(text, std::string("fresh"));
}

void XWindowsClipboardTests::ownerAnsweringIn200ms_isReadWhole()
{
  X11Display display;
  // every request is answered 200 ms after it was asked: a slow but steady owner
  LateOwner owner("CLIPBOARD");
  owner.answerIn(kSteadyAnswer, "steady");
  Reader reader(display.get(), display.window());
  QElapsedTimer timer;
  timer.start();
  const bool hasHTML = reader.has(IClipboard::Format::HTML);
  const bool hasText = reader.has(IClipboard::Format::Text);
  const std::string text = reader.get(IClipboard::Format::Text);
  const qint64 elapsed = timer.elapsed();
  qInfo("steady owner: one fill took %lld ms, html=%d text=%d", elapsed, hasHTML, hasText);
  QVERIFY2(elapsed <= kFillLimitMs, qPrintable(QString("one fill took %1 ms").arg(elapsed)));
  // the first and the last target asked for came alike
  QVERIFY(hasHTML);
  QVERIFY(hasText);
  QCOMPARE(text, std::string("steady"));
}

void XWindowsClipboardTests::ownerThatSlowsDown_cannotHoldAReadingPastItsLimit()
{
  X11Display display;
  // the first three requests take 600 ms each and the fourth 700 ms: when the
  // fifth is asked for, a third of a second is left of the reading, and its
  // answer is still five seconds out
  LateOwner owner("CLIPBOARD");
  owner.answerIn(kSlowAnswer, "slow");
  owner.answerNth(4, 700ms, "later");
  owner.answerNth(5, 5000ms, "too late");
  Reader reader(display.get(), display.window());
  QElapsedTimer timer;
  timer.start();
  const bool hasHTML = reader.has(IClipboard::Format::HTML);
  const bool hasText = reader.has(IClipboard::Format::Text);
  const qint64 elapsed = timer.elapsed();
  qInfo("slowing owner: one fill took %lld ms, html=%d text=%d", elapsed, hasHTML, hasText);
  // what was asked for in time came; the request that ran out of the reading's
  // time ended the reading at its limit, not at the answer's
  QVERIFY(hasHTML);
  QVERIFY(!hasText);
  QVERIFY2(elapsed >= kFillFloorMs, qPrintable(QString("one fill took only %1 ms").arg(elapsed)));
  QVERIFY2(elapsed <= kFillLimitMs, qPrintable(QString("one fill took %1 ms").arg(elapsed)));
}

QTEST_MAIN(XWindowsClipboardTests)
