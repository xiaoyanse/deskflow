/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

//! The passive grab of the paste keys on the primary computer of X11.

// the headers of Qt come before those of X11: their macros collide
#include "common/Settings.h" // must include first

#include <QTest>

#include "arch/Arch.h"
#include "base/EventQueue.h"
#include "base/Log.h"
#include "deskflow/AppUtil.h"
#include "deskflow/IKeyState.h"
#include "deskflow/KeyTypes.h"
#include "platform/XWindowsComputer.h"

#include <X11/X.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <X11/extensions/XTest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <functional>
#include <atomic>
#include <memory>
#include <mutex>
#include <thread>
#include <span>
#include <vector>

namespace {

//! The key of the product for the letter V, the first file of a paste
constexpr KeyID kKeyV = 0x0076;

//! What a key may take from the injection to the window, in milliseconds
constexpr double kMaxLatencyMs = 100.0;

//! The bits the mouse buttons take in the state of a key: Button1Mask to Button5Mask
constexpr unsigned int kAllButtons = 0x1F00;

using Clock = std::chrono::steady_clock;

//! A key as the test window got it: down, key code, X state
struct WindowKey
{
  bool down;
  KeyCode code;
  unsigned int state;
};

//! A key as the core was told of it: down, key id, and the modifiers with it
struct ToldKey
{
  bool down;
  KeyID key;
  KeyModifierMask mask;
};

//! What one chord came to
struct ChordResult
{
  int toldDown = 0;     //!< times the core was told of the press
  int toldUp = 0;       //!< times the core was told of the release
  int windowDown = 0;   //!< presses the window got
  int windowUp = 0;     //!< releases the window got
  bool lockState = false; //!< the press came with the lock that was on
  KeyModifierMask toldMask = 0; //!< the modifiers the press was told with
  unsigned int buttonState = 0; //!< the mouse buttons held when the press came
  double latencyMs = -1.0; //!< injection of the press to the window getting it
};

//! What the core asks the app for: layouts and the language of the keyboard
class TestAppUtil : public AppUtil
{
public:
  int run() override
  {
    return 0;
  }

  std::vector<std::string> getKeyboardLayoutList() override
  {
    return {"en"};
  }

  std::string getCurrentLanguageCode() override
  {
    return "en";
  }
};

//! Where the error handler of chordIsFree() puts what it saw
int *s_conflict = nullptr;

//! Notes a refused grab: another client holds the chord.
int noteConflict(Display *, XErrorEvent *error)
{
  if (s_conflict != nullptr && error->error_code == BadAccess) {
    *s_conflict = 1;
  }
  return 0;
}

class XWindowsPasteGrabTests : public QObject
{
  Q_OBJECT

private:
  TestAppUtil m_appUtil; // before anything that asks the app
  Arch m_arch;
  Log m_log;

  Display *m_test = nullptr; // the second connection: the window and the keys
  Window m_window = None;
  std::unique_ptr<EventQueue> m_events;
  std::unique_ptr<XWindowsComputer> m_computer;
  std::mutex m_toldMutex;
  std::vector<ToldKey> m_told; // written on the thread of the event loop
  std::vector<WindowKey> m_windowKeys; // written on the thread that injects

  //! Runs the event loop of the core while \p act runs on another thread, as the
  //! product does: the keys the core queues are told from there. \p act ends
  //! with a Quit event; a limit ends the loop should \p act hang.
  void runLoop(const std::function<void()> &act)
  {
    std::atomic<bool> done{false};
    std::thread actor([this, &act, &done] {
      act();
      m_events->addEvent(Event(EventTypes::Quit));
      done = true;
    });
    std::thread limit([this, &done] {
      for (int i = 0; i < 1200 && !done; ++i) {
        sleep(10);
      }
      if (!done) {
        m_events->addEvent(Event(EventTypes::Quit));
      }
    });
    m_events->loop();
    actor.join();
    limit.join();
  }

  //! Holds \p code down, or lets it up.
  void hold(KeyCode code, bool down)
  {
    XTestFakeKeyEvent(m_test, code, down, CurrentTime);
    XSync(m_test, False);
  }

  //! Holds mouse \p button down, or lets it up again.
  void holdButton(unsigned int button, bool down)
  {
    XTestFakeButtonEvent(m_test, button, down, CurrentTime);
    XSync(m_test, False);
  }

  //! Presses and releases \p code on the private display.
  void tap(KeyCode code)
  {
    hold(code, true);
    sleep(50);
    hold(code, false);
    sleep(50);
  }

  //! Waits \p ms.
  static void sleep(int ms)
  {
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
  }

  //! Reads what the test window got into the record.
  void takeWindowKeys()
  {
    XEvent event;
    while (XCheckMaskEvent(m_test, KeyPressMask | KeyReleaseMask, &event)) {
      m_windowKeys.push_back({event.type == KeyPress, event.xkey.keycode, event.xkey.state});
    }
  }

  //! How many keys the core was told so far.
  size_t toldCount()
  {
    const std::lock_guard lock(m_toldMutex);
    return m_told.size();
  }

  //! How many of the keys the core was told since \p first are \p key as \p down.
  //! The modifiers of the first of them are put in \p mask, when given.
  int toldSince(size_t first, KeyID key, bool down, KeyModifierMask *mask = nullptr)
  {
    const std::lock_guard lock(m_toldMutex);
    const auto isKey = [&](const ToldKey &t) { return t.key == key && t.down == down; };
    const auto all = static_cast<int>(std::ranges::count_if(m_told, isKey));
    const auto before = static_cast<int>(std::ranges::count_if(std::span(m_told).first(first), isKey));
    if (mask == nullptr) {
      return all - before;
    }
    *mask = 0;
    for (const ToldKey &t : std::span(m_told).subspan(first)) {
      if (isKey(t)) {
        *mask = t.mask;
        break;
      }
    }
    return all - before;
  }

  //! Waits up to 2 s for the window to get the key \p code as \p down.
  bool windowGot(KeyCode code, bool down)
  {
    for (int i = 0; i < 400; ++i) {
      takeWindowKeys();
      const auto got = std::ranges::any_of(m_windowKeys, [&](const WindowKey &k) {
        return k.code == code && k.down == down;
      });
      if (got) {
        return true;
      }
      sleep(5);
    }
    return false;
  }

  //! Plays the chord \p modifier with \p key: modifier down, key down for
  //! \p holdMs, key up, modifier up. Must run inside runLoop().
  ChordResult playChord(KeyCode modifier, KeyCode key, KeyID keyId, int holdMs = 100)
  {
    ChordResult r;
    const size_t first = toldCount();
    takeWindowKeys();
    m_windowKeys.clear();
    hold(modifier, true);
    sleep(50);
    const auto pressed = Clock::now();
    hold(key, true);
    r.latencyMs = windowGot(key, true)
                       ? std::chrono::duration<double, std::milli>(Clock::now() - pressed).count()
                       : -1.0;
    sleep(holdMs);
    hold(key, false);
    windowGot(key, false);
    sleep(50);
    hold(modifier, false);
    sleep(250);
    const std::vector<WindowKey> keys = m_windowKeys;
    m_windowKeys.clear();
    const auto isDown = [&](bool down) {
      return static_cast<int>(
          std::ranges::count_if(keys, [&](const WindowKey &k) { return k.code == key && k.down == down; })
      );
    };
    r.windowDown = isDown(true);
    r.windowUp = isDown(false);
    r.lockState = std::ranges::any_of(keys, [&](const WindowKey &k) {
      return k.code == key && k.down && (k.state & maskOf(XKeysymToKeycode(m_test, XK_Num_Lock))) != 0;
    });
    for (const WindowKey &k : keys) {
      if (k.code == key && k.down) {
        r.buttonState |= k.state & kAllButtons;
      }
    }
    r.toldDown = toldSince(first, keyId, true);
    r.toldUp = toldSince(first, keyId, false);
    toldSince(first, keyId, true, &r.toldMask);
    return r;
  }

  //! The X mask of the lock of the key \p code, 0 when it is on no modifier.
  unsigned int maskOf(KeyCode code) const
  {
    unsigned int mask = 0;
    if (auto *map = XGetModifierMapping(m_test)) {
      for (int i = 0; i < 8; ++i) {
        for (int j = 0; j < map->max_keypermod; ++j) {
          if (map->modifiermap[i * map->max_keypermod + j] == code) {
            mask |= 1u << i;
          }
        }
      }
      XFreeModifiermap(map);
    }
    return mask;
  }

  //! True when this connection can take V with Control and \p modifiers: the
  //! core does not hold the chord. Must run inside runLoop().
  bool chordIsFree(unsigned int modifiers, int *conflict)
  {
    *conflict = 0;
    s_conflict = conflict;
    const auto previous = XSetErrorHandler(&noteConflict);
    const Window root = DefaultRootWindow(m_test);
    const KeyCode v = XKeysymToKeycode(m_test, XK_V);
    XGrabKey(m_test, v, modifiers, root, 0, GrabModeAsync, GrabModeAsync);
    XSync(m_test, 0);
    XSetErrorHandler(previous);
    s_conflict = nullptr;
    XUngrabKey(m_test, v, modifiers, root);
    XSync(m_test, 0);
    return *conflict == 0;
  }

  //! Builds the core of the primary computer on the private display.
  void buildCore()
  {
    m_events = std::make_unique<EventQueue>();
    m_computer = std::make_unique<XWindowsComputer>(nullptr, true, m_events.get());
    // the key maps are read when the product enables the computer
    m_computer->updateKeyMap();
    m_computer->updateKeyState();
    m_events->addHandler(EventTypes::KeyStateKeyDown, m_computer->getEventTarget(), [this](const Event &e) {
      const auto *info = static_cast<IKeyState::KeyInfo *>(e.getData());
      const std::lock_guard lock(m_toldMutex);
      m_told.push_back({true, info->m_key, info->m_mask});
    });
    m_events->addHandler(EventTypes::KeyStateKeyUp, m_computer->getEventTarget(), [this](const Event &e) {
      const auto *info = static_cast<IKeyState::KeyInfo *>(e.getData());
      const std::lock_guard lock(m_toldMutex);
      m_told.push_back({false, info->m_key, info->m_mask});
    });
  }

  //! Forgets the core and what it was told.
  void dropCore()
  {
    m_computer.reset();
    m_events.reset();
    m_windowKeys.clear();
  }

private Q_SLOTS:
  void initTestCase();
  void cleanupTestCase();

  void grab_tellsTheCore_andGivesTheKeysToTheWindow();
  void grab_coversShiftInsert();
  void grab_coversNumLock();
  void grab_coversAMouseButtonHeld();
  void heldKey_systemRepeat_isGivenBackEachTime();
  void noGrab_tellsNothing_andTheWindowGetsTheKeys();
  void releasedGrab_tellsNothing();
  void takenChord_givesUpWithoutHarm();
  void takenChord_thenFree_isTaken();
  void keyboardTakenByTheCore_releasesTheGrab_andEnterTakesItAgain();
};

void XWindowsPasteGrabTests::initTestCase()
{
  // never the display of a person: the keys here are injected
  const QByteArray display(qgetenv("DISPLAY"));
  QVERIFY2(display.startsWith(':'), "DISPLAY must be a private display number");
  const int number = display.mid(1).toInt();
  QVERIFY2(number >= 1000, "the tests inject keys: only a private display of 1000 and up is allowed");
  qInfo("display %s, window of the tests and the core are built on it", display.constData());

  m_test = XOpenDisplay(nullptr);
  QVERIFY(m_test != nullptr);
  const Window root = DefaultRootWindow(m_test);
  XSetWindowAttributes attr;
  attr.override_redirect = 1;
  m_window = XCreateWindow(m_test, root, 0, 0, 200, 200, 0, 0, InputOutput, nullptr, CWOverrideRedirect, &attr);
  QVERIFY(m_window != None);
  XMapWindow(m_test, m_window);
  XSelectInput(m_test, m_window, KeyPressMask | KeyReleaseMask);
  XSync(m_test, 0);
  XSetInputFocus(m_test, m_window, RevertToPointerRoot, CurrentTime);
  XSync(m_test, 0);
  qInfo("connected to the display: connection %p, test window 0x%lx", static_cast<void *>(m_test), m_window);
}

void XWindowsPasteGrabTests::cleanupTestCase()
{
  dropCore();
  if (m_test != nullptr) {
    XDestroyWindow(m_test, m_window);
    XCloseDisplay(m_test);
    m_test = nullptr;
  }
}

void XWindowsPasteGrabTests::grab_tellsTheCore_andGivesTheKeysToTheWindow()
{
  buildCore();
  m_computer->setPasteKeyGrab(true);
  const KeyCode v = XKeysymToKeycode(m_test, XK_V);
  const KeyCode ctrl = XKeysymToKeycode(m_test, XK_Control_L);
  ChordResult r;
  runLoop([&] { r = playChord(ctrl, v, kKeyV); });

  // the core was told of the letter, down and up in a pair
  QCOMPARE(r.toldDown, 1);
  QCOMPARE(r.toldUp, 1);
  // and the window that had the focus got both as if nobody watched
  QCOMPARE(r.windowDown, 1);
  QCOMPARE(r.windowUp, 1);
  qInfo("Ctrl+V: press reached the window %.1f ms after the injection", r.latencyMs);
  QVERIFY2(r.latencyMs >= 0.0 && r.latencyMs < kMaxLatencyMs, "the key came late or never");
}

void XWindowsPasteGrabTests::grab_coversShiftInsert()
{
  const KeyCode insert = XKeysymToKeycode(m_test, XK_Insert);
  QVERIFY(insert != 0);
  ChordResult r;
  runLoop([&] { r = playChord(XKeysymToKeycode(m_test, XK_Shift_L), insert, kKeyInsert); });

  QCOMPARE(r.toldDown, 1);
  QCOMPARE(r.toldUp, 1);
  QCOMPARE(r.windowDown, 1);
  QCOMPARE(r.windowUp, 1);
  qInfo("Shift+Insert: press reached the window %.1f ms after the injection", r.latencyMs);
  QVERIFY2(r.latencyMs >= 0.0 && r.latencyMs < kMaxLatencyMs, "the key came late or never");
}

void XWindowsPasteGrabTests::grab_coversNumLock()
{
  const KeyCode num = XKeysymToKeycode(m_test, XK_Num_Lock);
  QVERIFY2(num != 0 && maskOf(num) != 0, "the display has no Num Lock on a modifier");
  ChordResult r;
  runLoop([&] {
    tap(num); // Num Lock goes on
    r = playChord(XKeysymToKeycode(m_test, XK_Control_L), XKeysymToKeycode(m_test, XK_V), kKeyV);
    tap(num); // and off again
  });

  // the key came with Num Lock on, was told in a pair, and reached the window
  QVERIFY(r.lockState);
  QCOMPARE(r.toldDown, 1);
  QCOMPARE(r.toldUp, 1);
  QCOMPARE(r.windowDown, 1);
  QCOMPARE(r.windowUp, 1);
  qInfo("Ctrl+V with Num Lock: press reached the window %.1f ms after the injection", r.latencyMs);
  QVERIFY2(r.latencyMs >= 0.0 && r.latencyMs < kMaxLatencyMs, "the key came late or never");
}

//! A mouse button that is held while the paste key is pressed is no modifier:
//! the chord is told to the core with the modifiers of the chord alone, and the
//! window gets the key.
void XWindowsPasteGrabTests::grab_coversAMouseButtonHeld()
{
  // a core of its own: the core of the test before is let go first
  dropCore();
  buildCore();
  m_computer->setPasteKeyGrab(true);
  const KeyCode v = XKeysymToKeycode(m_test, XK_V);
  const KeyCode ctrl = XKeysymToKeycode(m_test, XK_Control_L);
  const KeyCode insert = XKeysymToKeycode(m_test, XK_Insert);
  const KeyCode shift = XKeysymToKeycode(m_test, XK_Shift_L);
  QVERIFY(insert != 0);

  // [button][0]: V with Control, [button][1]: Insert with Shift
  std::array<std::array<ChordResult, 2>, 5> r;
  // a lock that is on is told with the key, as with any key
  runLoop([&] {
    for (unsigned int button = 1; button <= 5; ++button) {
      holdButton(button, true);
      r[button - 1][0] = playChord(ctrl, v, kKeyV);
      r[button - 1][1] = playChord(shift, insert, kKeyInsert);
      holdButton(button, false);
      sleep(100);
    }
  });

  // a lock that is on is told with the key, as with any key
  const KeyModifierMask locks = KeyModifierCapsLock | KeyModifierNumLock | KeyModifierScrollLock;
  for (unsigned int button = 1; button <= 5; ++button) {
    const auto name = qPrintable(QString("mouse button %1").arg(button));
    const auto &v = r[button - 1][0];
    const auto &insert = r[button - 1][1];
    // the presses came with that button held: the state of the key says so
    QVERIFY2(v.buttonState == (1u << (button + 7)), name);
    QVERIFY2(insert.buttonState == (1u << (button + 7)), name);
    // each chord was told in a pair and reached the window
    // the button is not among the modifiers the press was told with
    QVERIFY2((v.toldMask & ~locks) == KeyModifierControl, name);
    QVERIFY2((insert.toldMask & ~locks) == KeyModifierShift, name);
    QVERIFY2(v.toldDown == 1, name);
    QVERIFY2(v.toldUp == 1, name);
    QVERIFY2(v.windowDown == 1, name);
    QVERIFY2(v.windowUp == 1, name);
    QVERIFY2(insert.toldDown == 1, name);
    QVERIFY2(insert.toldUp == 1, name);
    QVERIFY2(insert.windowDown == 1, name);
    QVERIFY2(insert.windowUp == 1, name);
  }
}

void XWindowsPasteGrabTests::heldKey_systemRepeat_isGivenBackEachTime()
{
  // held long enough for the repeat of the server (660 ms, then 25 a second)
  ChordResult r;
  runLoop([&] {
    r = playChord(XKeysymToKeycode(m_test, XK_Control_L), XKeysymToKeycode(m_test, XK_V), kKeyV, 1500);
  });

  QVERIFY2(r.windowDown >= 2, "the window did not get the repeats of the held key");
  QCOMPARE(r.windowUp, r.windowDown);
  // every press, repeats included, is told down and up: no press stays held
  QCOMPARE(r.toldDown, r.windowDown);
  QCOMPARE(r.toldUp, r.toldDown);
  qInfo("held key: %d presses to the window, each told in a pair", r.windowDown);
}

void XWindowsPasteGrabTests::noGrab_tellsNothing_andTheWindowGetsTheKeys()
{
  dropCore();
  buildCore();
  ChordResult r;
  runLoop([&] { r = playChord(XKeysymToKeycode(m_test, XK_Control_L), XKeysymToKeycode(m_test, XK_V), kKeyV); });

  QCOMPARE(r.toldDown, 0);
  QCOMPARE(r.toldUp, 0);
  QCOMPARE(r.windowDown, 1);
  QCOMPARE(r.windowUp, 1);
}

void XWindowsPasteGrabTests::releasedGrab_tellsNothing()
{
  m_computer->setPasteKeyGrab(true);
  m_computer->setPasteKeyGrab(false);
  ChordResult r;
  runLoop([&] { r = playChord(XKeysymToKeycode(m_test, XK_Control_L), XKeysymToKeycode(m_test, XK_V), kKeyV); });

  QCOMPARE(r.toldDown, 0);
  QCOMPARE(r.windowDown, 1);
  QCOMPARE(r.windowUp, 1);
}

void XWindowsPasteGrabTests::takenChord_givesUpWithoutHarm()
{
  const KeyCode v = XKeysymToKeycode(m_test, XK_V);
  const unsigned int numMask = maskOf(XKeysymToKeycode(m_test, XK_Num_Lock));
  QVERIFY(numMask != 0);

  // another program has V with Control.  The core lets the whole chord go
  // here and says so: one "could not grab the paste keys" warning is expected.
  XGrabKey(m_test, v, ControlMask, DefaultRootWindow(m_test), 0, GrabModeAsync, GrabModeAsync);
  XSync(m_test, 0);
  m_computer->setPasteKeyGrab(true);
  int conflict = 1;
  int freeWithoutLock = -1;
  ChordResult r;
  runLoop([&] {
    // the core gave the whole chord up, not half of it
    freeWithoutLock = chordIsFree(ControlMask | numMask, &conflict) ? 1 : 0;
    // with Num Lock on the chord is nobody's: the window gets it, the core is not told
    tap(XKeysymToKeycode(m_test, XK_Num_Lock));
    r = playChord(XKeysymToKeycode(m_test, XK_Control_L), v, kKeyV);
    tap(XKeysymToKeycode(m_test, XK_Num_Lock));
  });
  QCOMPARE(freeWithoutLock, 1);
  QCOMPARE(conflict, 0);

  QCOMPARE(r.toldDown, 0);
  QCOMPARE(r.windowDown, 1);
  QCOMPARE(r.windowUp, 1);

  XUngrabKey(m_test, v, ControlMask, DefaultRootWindow(m_test));
  XSync(m_test, 0);
}

void XWindowsPasteGrabTests::takenChord_thenFree_isTaken()
{
  ChordResult r;
  runLoop([&] {
    m_computer->setPasteKeyGrab(true);
    r = playChord(XKeysymToKeycode(m_test, XK_Control_L), XKeysymToKeycode(m_test, XK_V), kKeyV);
  });

  QCOMPARE(r.toldDown, 1);
  QCOMPARE(r.toldUp, 1);
  QCOMPARE(r.windowDown, 1);
  QCOMPARE(r.windowUp, 1);
}

void XWindowsPasteGrabTests::keyboardTakenByTheCore_releasesTheGrab_andEnterTakesItAgain()
{
  m_computer->setPasteKeyGrab(true);
  QVERIFY(m_computer->canLeave());
  m_computer->leave();
  // the whole keyboard is the core's now: no chord is held one by one
  int conflict = 1;
  int free = -1;
  ChordResult r;
  runLoop([&] { free = chordIsFree(ControlMask, &conflict) ? 1 : 0; });
  QCOMPARE(free, 1);
  QCOMPARE(conflict, 0);

  // back on its own computer: the grab is there again
  m_computer->enter();
  runLoop([&] { r = playChord(XKeysymToKeycode(m_test, XK_Control_L), XKeysymToKeycode(m_test, XK_V), kKeyV); });
  QCOMPARE(r.toldDown, 1);
  QCOMPARE(r.toldUp, 1);
  QCOMPARE(r.windowDown, 1);
  QCOMPARE(r.windowUp, 1);
}

} // namespace

QTEST_GUILESS_MAIN(XWindowsPasteGrabTests)
#include "XWindowsPasteGrabTests.moc"
