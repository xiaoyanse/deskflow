/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

//! The core is told of every new copy on the clipboard of X11, also when the
//! owner window stays the same from one copy to the next.

// the headers of Qt come before those of X11: their macros collide
#include "common/Settings.h" // must include first

#include <QTest>

#include "arch/Arch.h"
#include "base/EventQueue.h"
#include "base/Log.h"
#include "deskflow/AppUtil.h"
#include "base/Event.h"
#include "deskflow/Clipboard.h"
#include "deskflow/clipboardpaste/CopiedFileList.h"
#include "deskflow/IClipboard.h"
#include "deskflow/IComputer.h"
#include "platform/XWindowsComputer.h"

#include <X11/X.h>
#include <X11/Xatom.h>
#include <X11/Xlib.h>

#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>
#include <poll.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {

//! The smallest number of a private display; the desktop of this account is below
constexpr int kMinDisplayNumber = 1000;

//! What a claim of the clipboard holds: a target, the name of the type it is given
//! as, and the bytes
struct Offer
{
  const char *target;
  const char *typeName;
  std::string bytes;
};

//! What the owner holds for a target
struct Held
{
  Atom type;
  const std::string *bytes;
};

//! One claim the owner process makes
struct Step
{
  std::vector<Offer> offers; //!< what the claim holds
  bool newWindow = false;    //!< whether the claim is made with a window made for it
  bool exitAfterClaim = false; //!< whether the owner ends soon after the claim, as a closed program
};

//! A copy as the upper layer sees it after the core told of it
struct Seen
{
  std::string data;     //!< what the upper layer would send
  std::string fileName; //!< the first file of a copied file list, if the copy is one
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

int onIoError(Display *)
{
  _exit(2);
}

//! Which of two file descriptors has something to read before \p timeoutMs is over: bit 1
//! the first, bit 2 the second, 0 none
int readable(int first, int second, int timeoutMs)
{
  pollfd readers[2] = {{first, POLLIN, 0}, {second, POLLIN, 0}};
  if (poll(readers, 2, timeoutMs) <= 0) {
    return 0;
  }
  return ((readers[0].revents & POLLIN) != 0 ? 1 : 0) | ((readers[1].revents & POLLIN) != 0 ? 2 : 0);
}

//! Reads \p size bytes whole; false when the other end closed
bool readWhole(int fd, void *buffer, size_t size)
{
  auto *next = static_cast<unsigned char *>(buffer);
  while (size > 0) {
    const ssize_t got = read(fd, next, size);
    if (got <= 0) {
      return false;
    }
    next += got;
    size -= static_cast<size_t>(got);
  }
  return true;
}

//! The time of the server now, as the time stamp of a property change of \p window
Time serverTime(Display *display, Window window)
{
  XChangeProperty(display, window, XA_ATOM, XA_ATOM, 32, PropModeReplace, nullptr, 0);
  XFlush(display);
  for (;;) {
    XEvent event;
    XNextEvent(display, &event);
    if (event.type == PropertyNotify && event.xproperty.window == window && event.xproperty.atom == XA_ATOM) {
      return event.xproperty.time;
    }
  }
}

//! Notes that \p offer is what is answered to its target
void hold(Display *display, const Offer &offer, std::map<Atom, Held> &held)
{
  held[XInternAtom(display, offer.target, False)] = {XInternAtom(display, offer.typeName, False), &offer.bytes};
}

//! Gives the reader \p request what is held for what it asks, or that there is nothing
void answer(Display *display, const XSelectionRequestEvent &request, const std::map<Atom, Held> &held)
{
  XEvent reply{};
  reply.xselection.type = SelectionNotify;
  reply.xselection.display = request.display;
  reply.xselection.requestor = request.requestor;
  reply.xselection.selection = request.selection;
  reply.xselection.target = request.target;
  reply.xselection.time = request.time;
  const auto found = held.find(request.target);
  if (found != held.end() && request.property != None) {
    XChangeProperty(
        display, request.requestor, request.property, found->second.type, 8, PropModeReplace,
        reinterpret_cast<const unsigned char *>(found->second.bytes->data()),
        static_cast<int>(found->second.bytes->size())
    );
    reply.xselection.property = request.property;
  } else {
    reply.xselection.property = None;
  }
  XSendEvent(display, request.requestor, False, NoEventMask, &reply);
  XFlush(display);
}

//! Runs in the forked owner: claims the clipboard on command, as many times as
//! asked, and answers the readers. 'c' on the pipe is the next claim; the time of
//! it is written back. 'r' on the pipe lets the clipboard go without an owner,
//! the window of the owner kept, and is said back the same way. Anything else,
//! or no claim left, ends the owner.
[[noreturn]] void runOwner(const std::vector<Step> &steps, int commandFd, int replyFd)
{
  XSetIOErrorHandler(&onIoError); // a lost display ends the owner, quietly
  const auto display = std::unique_ptr<Display, decltype(&XCloseDisplay)>(XOpenDisplay(nullptr), XCloseDisplay);
  if (display == nullptr) {
    _exit(2);
  }
  const int xfd = ConnectionNumber(display.get());
  const Atom clipboard = XInternAtom(display.get(), "CLIPBOARD", False);
  // the time of the claim, as the clipboard of X11 is asked for it
  std::array<Offer, 2> always{{{"TIMESTAMP", "INTEGER", ""}, {"TEXT", "STRING", "always"}}};
  Window window = None;
  size_t next = 0;
  std::map<Atom, Held> held;
  for (const Offer &offer : always) {
    hold(display.get(), offer, held);
  }
  // what is asked for while a command is handled is answered at once
  const auto answerRequests = [&] {
    while (XPending(display.get()) > 0) {
      XEvent event;
      XNextEvent(display.get(), &event);
      if (event.type == SelectionRequest) {
        answer(display.get(), event.xselectionrequest, held);
      }
    }
  };
  for (;;) {
    if (XPending(display.get()) == 0) {
      const int ready = readable(commandFd, xfd, -1);
      if ((ready & 1) != 0) {
        char command = 0;
        if (!readWhole(commandFd, &command, 1)) {
          _exit(0);
        }
        if (command == 'r') {
          XSetSelectionOwner(display.get(), clipboard, None, CurrentTime);
          XFlush(display.get());
          if (write(replyFd, "r", 1) != 1) {
            _exit(2);
          }
          answerRequests();
          continue;
        }
        if (command != 'c' || next >= steps.size()) {
          _exit(0);
        }
        const Step &step = steps[next++];
        if (window == None || step.newWindow) {
          window = XCreateSimpleWindow(display.get(), DefaultRootWindow(display.get()), 0, 0, 1, 1, 0, 0, 0);
          XSelectInput(display.get(), window, PropertyChangeMask);
        }
        const Time time = serverTime(display.get(), window);
        always[0].bytes.assign(reinterpret_cast<const char *>(&time), 4);
        for (const Offer &offer : step.offers) {
          hold(display.get(), offer, held);
        }
        XSetSelectionOwner(display.get(), clipboard, window, time);
        XFlush(display.get());
        // the core may ask at once for what is held
        const uint32_t told = XGetSelectionOwner(display.get(), clipboard) == window ? time : 0;
        const auto *bytes = reinterpret_cast<const unsigned char *>(&told);
        if (write(replyFd, bytes, 4) != 4) {
          _exit(2);
        }
        if (step.exitAfterClaim) {
          // what was asked for already is answered; then the owner is gone
          for (int left = 200; left > 0; left -= 20) {
            if ((readable(commandFd, xfd, 20) & 2) != 0) {
              while (XPending(display.get()) > 0) {
                XEvent event;
                XNextEvent(display.get(), &event);
                if (event.type == SelectionRequest) {
                  answer(display.get(), event.xselectionrequest, held);
                }
              }
            }
          }
          _exit(0);
        }
      }
    }
    answerRequests();
  }
}

//! A process of this test that owns the clipboard as asked, stopped by its destructor
class SelectionOwner
{
public:
  //! Must be made on the thread of the event loop, before the loop runs: the
  //! owner is forked from there, while no other thread is alive.
  explicit SelectionOwner(std::vector<Step> steps) : m_steps(std::move(steps))
  {
    int command[2];
    int reply[2];
    if (pipe(command) != 0 || pipe(reply) != 0) {
      return;
    }
    m_pid = fork();
    if (m_pid == 0) {
      close(command[1]);
      close(reply[0]);
      runOwner(m_steps, command[0], reply[1]); // never returns
    }
    close(command[0]);
    close(reply[1]);
    m_commandFd = command[1];
    m_replyFd = reply[0];
  }

  SelectionOwner(const SelectionOwner &) = delete;
  SelectionOwner &operator=(const SelectionOwner &) = delete;

  ~SelectionOwner() { stop(); }

  bool isForked() const { return m_pid > 0; }

  //! Makes the next claim; the time the owner took the clipboard, 0 when it did not
  uint32_t claim()
  {
    if (m_pid <= 0 || write(m_commandFd, "c", 1) != 1 || (readable(m_replyFd, m_replyFd, 3000) & 1) == 0) {
      return 0;
    }
    uint32_t time = 0;
    return readWhole(m_replyFd, &time, 4) ? time : 0;
  }

  //! Lets the clipboard go without an owner, with the window of the owner kept:
  //! the change is told of by the server, as none made by a window that goes is
  //! not. False when the owner was gone.
  bool release()
  {
    char said = 0;
    return m_pid > 0 && write(m_commandFd, "r", 1) == 1 && (readable(m_replyFd, m_replyFd, 3000) & 1) != 0 &&
           readWhole(m_replyFd, &said, 1) && said == 'r';
  }

  //! Ends the owner by the process it is
  void stop()
  {
    if (m_pid <= 0) {
      return;
    }
    int status = 0;
    if (waitpid(m_pid, &status, WNOHANG) == 0 && write(m_commandFd, "s", 1) != 1) {
      kill(m_pid, SIGTERM);
    }
    pid_t waited = 0;
    do {
      waited = waitpid(m_pid, &status, 0);
    } while (waited < 0 && errno == EINTR);
    close(m_commandFd);
    close(m_replyFd);
    m_pid = -1;
  }

private:
  std::vector<Step> m_steps;
  pid_t m_pid = -1;
  int m_commandFd = -1;
  int m_replyFd = -1;
};

//! A list of two files in the standard format
Offer twoFiles(const char *first, const char *second)
{
  return {"text/uri-list", "UTF8_STRING", std::string("file:///tmp/") + first + "\r\nfile:///tmp/" + second + "\n"};
}

//! One claim that holds one file list
Step copyOf(Offer offer)
{
  return Step{{offer}};
}

//! A line of text, in the formats of text the core reads
Step textLine(const char *text, bool newWindow = false)
{
  return Step{{{"TEXT", "STRING", text}, {"STRING", "STRING", text}}, newWindow};
}

} // namespace

class XWindowsSelectionNotifyTests : public QObject
{
  Q_OBJECT

private:
  TestAppUtil m_appUtil; // before anything that asks the app
  Arch m_arch;
  Log m_log;
  std::unique_ptr<EventQueue> m_events;
  std::unique_ptr<XWindowsComputer> m_computer;
  std::mutex m_seenMutex;
  std::vector<Seen> m_seen; // written on the thread of the event loop

  //! Forgets the core and what it told.
  void dropCore()
  {
    m_computer.reset();
    m_events.reset();
    m_seen.clear();
  }

  //! Builds the core of the \p isPrimary computer on the private display; what it
  //! tells of the clipboard is noted as the upper layer would read it.
  void buildCore(bool isPrimary)
  {
    m_seen.clear();
    m_events = std::make_unique<EventQueue>();
    m_computer = std::make_unique<XWindowsComputer>(nullptr, isPrimary, m_events.get());
    // the key maps are read when the product enables the computer
    m_computer->updateKeyMap();
    m_computer->updateKeyState();
    m_events->addHandler(EventTypes::ClipboardGrabbed, m_computer->getEventTarget(), [this](const Event &e) {
      const auto *info = static_cast<IComputer::ClipboardInfo *>(e.getData());
      Seen seen;
      // as the upper layer does once told: the clipboard is read for what is to be sent
      Clipboard clipboard;
      m_computer->getClipboard(info->m_id, &clipboard);
      seen.data = clipboard.marshall();
      const auto files = deskflow::clipboardpaste::makeCopiedFileList()->read();
      if (!files.empty()) {
        seen.fileName = files.front().name;
      }
      const std::lock_guard lock(m_seenMutex);
      m_seen.push_back(seen);
    });
  }

  //! Runs the event loop of the core while \p act runs on another thread. \p act ends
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
      for (int i = 0; i < 1500 && !done; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
      }
      if (!done) {
        m_events->addEvent(Event(EventTypes::Quit));
      }
    });
    m_events->loop();
    actor.join();
    limit.join();
  }

  //! Waits \p ms.
  static void sleep(int ms)
  {
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
  }

  //! Plays \p steps on the display, each claim with its own time stamp. The core
  //! takes the clipboard first when \p coreOwnsFirst. Gives what the core told and
  //! the times of the claims.
  bool play(bool isPrimary, bool coreOwnsFirst, const std::vector<Step> &steps, std::vector<Seen> &seen,
            std::vector<uint32_t> &claimTimes)
  {
    dropCore();
    buildCore(isPrimary);
    SelectionOwner owner(steps);
    if (!owner.isForked()) {
      qWarning("the owner process was not started");
      return false;
    }

    runLoop([&] {
      if (coreOwnsFirst) {
        m_computer->setClipboard(kClipboardClipboard, nullptr);
        sleep(300);
      }
      for (size_t i = 0; i < steps.size(); ++i) {
        claimTimes.push_back(owner.claim());
        sleep(500);
      }
      if (coreOwnsFirst) {
        // the core takes the clipboard back, as it does when a clipboard of
        // another computer is set on this one
        m_computer->setClipboard(kClipboardClipboard, nullptr);
        sleep(300);
      }
      sleep(300);
    });
    owner.stop();

    // every claim was made, with the time of the server at that moment
    if (claimTimes.size() != steps.size()) {
      qWarning("the owner was asked for %zu claims and answered %zu", steps.size(), claimTimes.size());
      return false;
    }
    for (const uint32_t time : claimTimes) {
      if (time == 0) {
        qWarning("the owner could not take the clipboard");
        return false;
      }
    }
    const std::lock_guard lock(m_seenMutex);
    seen = m_seen;
    return true;
  }

  //! Whether the copy of a file list is one the upper layer would send: the rule of
  //! the primary computer is to send what differs from what it sent before.
  static int sendsOfUnchangedData(const std::vector<Seen> &seen)
  {
    int sends = 0;
    std::string sent;
    for (const Seen &copy : seen) {
      if (copy.data != sent) {
        sent = copy.data;
        ++sends;
      }
    }
    return sends;
  }

private Q_SLOTS:
  void initTestCase();
  void cleanupTestCase();

  void sameWindow_primary_toldOfBothCopies_afterTheCoreWasOwner();
  void sameWindow_primary_toldOfBothCopies_withoutAnOwnerBefore();
  void sameWindow_secondary_toldOfBothCopies();
  void otherWindow_toldOnceEach_neverTwice();
  void coreTakesClipboard_isNotToldOfItself();
  void ownerGone_isNotATell_andACopyAfterItIsTold();
  void ownerReleased_isNotATell_andACopyAfterItIsTold();
  void sameContentAgain_toldTwice_sentOnce();
};

void XWindowsSelectionNotifyTests::initTestCase()
{
  // never the display of a person: the clipboard here is taken by the tests
  const QByteArray display(qgetenv("DISPLAY"));
  QVERIFY2(display.startsWith(':'), "DISPLAY must be a private display number");
  const int number = display.mid(1).toInt();
  QVERIFY2(number >= kMinDisplayNumber, "only a private display of 1000 and up is allowed");
  qInfo("display %s, the core and the owner of the tests act on it", display.constData());
}

void XWindowsSelectionNotifyTests::cleanupTestCase()
{
  dropCore();
}

//! A file manager keeps one owner window: the second copy is told as the first is.
void XWindowsSelectionNotifyTests::sameWindow_primary_toldOfBothCopies_afterTheCoreWasOwner()
{
  std::vector<Seen> seen;
  std::vector<uint32_t> claimTimes;
  const std::vector<Step> steps{copyOf(twoFiles("one.txt", "1b.txt")), copyOf(twoFiles("two.txt", "2b.txt"))};
  QVERIFY2(play(true, true, steps, seen, claimTimes), "the owner did not play the copies");

  QCOMPARE(seen.size(), std::size_t{2});
  // the two claims are two copies, each with its own time
  QVERIFY(claimTimes.at(0) != claimTimes.at(1));
  // and at each tell the list of the copy of that moment is what is read
  QCOMPARE(seen.at(0).fileName, std::string("one.txt"));
  QCOMPARE(seen.at(1).fileName, std::string("two.txt"));
}

//! The same with nobody owning the clipboard before the first copy.
void XWindowsSelectionNotifyTests::sameWindow_primary_toldOfBothCopies_withoutAnOwnerBefore()
{
  std::vector<Seen> seen;
  std::vector<uint32_t> claimTimes;
  const std::vector<Step> steps{copyOf(twoFiles("one.txt", "1b.txt")), copyOf(twoFiles("two.txt", "2b.txt"))};
  QVERIFY2(play(true, false, steps, seen, claimTimes), "the owner did not play the copies");

  QCOMPARE(seen.size(), std::size_t{2});
  QVERIFY(claimTimes.at(0) != claimTimes.at(1));
  QCOMPARE(seen.at(0).fileName, std::string("one.txt"));
  QCOMPARE(seen.at(1).fileName, std::string("two.txt"));
}

//! A secondary computer is told of a new copy on its own clipboard the same way.
void XWindowsSelectionNotifyTests::sameWindow_secondary_toldOfBothCopies()
{
  std::vector<Seen> seen;
  std::vector<uint32_t> claimTimes;
  const std::vector<Step> steps{copyOf(twoFiles("one.txt", "1b.txt")), copyOf(twoFiles("two.txt", "2b.txt"))};
  QVERIFY2(play(false, false, steps, seen, claimTimes), "the owner did not play the copies");

  QCOMPARE(seen.size(), std::size_t{2});
  QVERIFY(claimTimes.at(0) != claimTimes.at(1));
  QCOMPARE(seen.at(0).fileName, std::string("one.txt"));
  QCOMPARE(seen.at(1).fileName, std::string("two.txt"));
}

//! The owner goes from the core to a window, then to another: each change is told
//! once, also the one for which a SelectionClear comes as well.
void XWindowsSelectionNotifyTests::otherWindow_toldOnceEach_neverTwice()
{
  std::vector<Seen> seen;
  std::vector<uint32_t> claimTimes;
  const std::vector<Step> steps{textLine("first", true), textLine("second", true)};
  QVERIFY2(play(true, true, steps, seen, claimTimes), "the owner did not play the copies");

  QCOMPARE(seen.size(), std::size_t{2});
  QVERIFY(claimTimes.at(0) != claimTimes.at(1));
  QVERIFY(!seen.at(0).data.empty());
  QVERIFY(seen.at(0).data != seen.at(1).data);
}

//! The core taking the clipboard, as it does when the clipboard of another computer
//! is set on this one, is not a copy of this computer.
void XWindowsSelectionNotifyTests::coreTakesClipboard_isNotToldOfItself()
{
  std::vector<Seen> seen;
  std::vector<uint32_t> claimTimes;
  const std::vector<Step> steps{textLine("copied", true)};
  QVERIFY2(play(true, true, steps, seen, claimTimes), "the owner did not play the copy");

  // told of the copy, and that once: neither claim of the core is told
  QCOMPARE(seen.size(), std::size_t{1});
}

//! The same content claimed again is told again, and the rule of the upper layer on
//! the primary computer keeps it from being sent again.
void XWindowsSelectionNotifyTests::sameContentAgain_toldTwice_sentOnce()
{
  std::vector<Seen> seen;
  std::vector<uint32_t> claimTimes;
  const std::vector<Step> steps{textLine("same"), textLine("same")};
  QVERIFY2(play(true, false, steps, seen, claimTimes), "the owner did not play the copies");

  // two claims with their own times, each told
  QCOMPARE(seen.size(), std::size_t{2});
  QVERIFY(claimTimes.at(0) != claimTimes.at(1));
  // what is read is the same, and not nothing
  QVERIFY(!seen.at(0).data.empty());
  QCOMPARE(seen.at(1).data, seen.at(0).data);
  // the primary computer sends what differs from what it sent before
  QCOMPARE(sendsOfUnchangedData(seen), 1);
}

//! The owner of the copy lets the clipboard go, as a clipboard manager does when
//! it clears it: the server tells of the change, with no owner. That is not a
//! copy, nothing makes the upper layer read again, and a copy made after it, by
//! the same window, is told as any other.
void XWindowsSelectionNotifyTests::ownerReleased_isNotATell_andACopyAfterItIsTold()
{
  dropCore();
  buildCore(true);
  const std::vector<Step> steps{copyOf(twoFiles("one.txt", "1b.txt")), copyOf(twoFiles("next.txt", "1b.txt"))};
  SelectionOwner owner(steps);
  QVERIFY2(owner.isForked(), "the owner process was not started");

  std::vector<uint32_t> claimTimes;
  bool released = false;
  runLoop([&] {
    m_computer->setClipboard(kClipboardClipboard, nullptr);
    sleep(300);
    claimTimes.push_back(owner.claim());
    sleep(500);
    released = owner.release();
    sleep(500);
    claimTimes.push_back(owner.claim());
    sleep(500);
  });
  owner.stop();

  QVERIFY2(released, "the owner did not let the clipboard go");
  // both claims were made, each with the time of the server at that moment
  QCOMPARE(claimTimes.size(), std::size_t{2});
  QVERIFY(claimTimes.at(0) != 0);
  QVERIFY(claimTimes.at(1) != 0);
  QVERIFY(claimTimes.at(0) != claimTimes.at(1));

  std::vector<Seen> seen;
  {
    const std::lock_guard lock(m_seenMutex);
    seen = m_seen;
  }
  // told of the two copies alone: the clipboard left without an owner in between
  // is not told, so nothing read the empty clipboard in its place
  QCOMPARE(seen.size(), std::size_t{2});
  QCOMPARE(seen.at(0).fileName, std::string("one.txt"));
  QCOMPARE(seen.at(1).fileName, std::string("next.txt"));
  dropCore();
}

//! The program of the copy is closed and the clipboard is left without an
//! owner: that is not a copy, and nothing makes the upper layer read again.
//! The server sends no notification of an owner that goes with its window: the
//! change it does tell of, with no owner, is the test before.
void XWindowsSelectionNotifyTests::ownerGone_isNotATell_andACopyAfterItIsTold()
{
  std::vector<Seen> seen;
  std::vector<uint32_t> claimTimes;
  Step closing = textLine("kept", true);
  closing.exitAfterClaim = true;
  const std::vector<Step> first{closing};
  QVERIFY2(play(true, true, first, seen, claimTimes), "the owner did not play the copy");

  // told of the copy alone: the owner going is not told, so what the upper layer
  // read at the tell is what it keeps
  QCOMPARE(seen.size(), std::size_t{1});
  QVERIFY(!seen.at(0).data.empty());

  // and a copy made after that, by a new program, is told as any other
  const std::vector<Step> next{copyOf(twoFiles("next.txt", "1b.txt"))};
  claimTimes.clear();
  QVERIFY2(play(true, false, next, seen, claimTimes), "the owner did not play the copy");

  QCOMPARE(seen.size(), std::size_t{1});
  QCOMPARE(seen.front().fileName, std::string("next.txt"));
}

QTEST_GUILESS_MAIN(XWindowsSelectionNotifyTests)
#include "XWindowsSelectionNotifyTests.moc"
