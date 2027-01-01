/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "deskflow/clipboardpaste/CopiedFileList.h"

#include <QElapsedTimer>
#include <QTest>

#include <X11/Xatom.h>
#include <X11/Xlib.h>

#include <csignal>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include <sys/select.h>
#include <sys/wait.h>
#include <unistd.h>

using namespace deskflow::clipboardpaste;

namespace {

//! The smallest number of a private display; the desktop of this account is below
constexpr int kMinDisplayNumber = 9900;

//! One format the owner holds, and the bytes it gives for it
struct Offer
{
  const char *target;
  std::string bytes;
};

//! What the owner of the selection does with a request
enum class Reply
{
  Give,   //!< writes the bytes it holds
  Refuse, //!< answers that it has nothing in that format
  Ignore  //!< reads the request and never answers
};

int onIoError(Display *)
{
  _exit(2);
}

//! Whether the display has something to read before \p timeoutMs is over
bool waitReadable(Display *display, int timeoutMs)
{
  fd_set readers;
  FD_ZERO(&readers);
  FD_SET(ConnectionNumber(display), &readers);
  timeval wait{};
  wait.tv_sec = timeoutMs / 1000;
  wait.tv_usec = (timeoutMs % 1000) * 1000;
  return select(ConnectionNumber(display) + 1, &readers, nullptr, nullptr, &wait) > 0;
}

//! Runs in the forked owner: owns the clipboard for up to a quarter minute
[[noreturn]] void ownSelection(const std::vector<Offer> &offers, Reply reply)
{
  int exitCode = 2;
  XSetIOErrorHandler(&onIoError); // a lost display ends the owner, quietly
  const auto display =
      std::unique_ptr<Display, decltype(&XCloseDisplay)>(XOpenDisplay(nullptr), XCloseDisplay);
  if (display == nullptr) {
    _exit(exitCode);
  }
  const Window window = XCreateSimpleWindow(display.get(), DefaultRootWindow(display.get()), 0, 0, 1, 1, 0, 0, 0);
  const Atom clipboard = XInternAtom(display.get(), "CLIPBOARD", False);
  // the bytes of each offer, by the atom of its target
  std::map<Atom, const std::string *> held;
  for (const Offer &offer : offers) {
    held[XInternAtom(display.get(), offer.target, False)] = &offer.bytes;
  }
  const Atom utf8 = XInternAtom(display.get(), "UTF8_STRING", False);
  XSetSelectionOwner(display.get(), clipboard, window, CurrentTime);
  XFlush(display.get());
  if (XGetSelectionOwner(display.get(), clipboard) == window) {
    exitCode = 0;
    // answers until it is stopped, so that the reader may ask more than once
    // Xlib may have queued a request while it wrote: the socket alone is not looked at
    while (XPending(display.get()) > 0 || waitReadable(display.get(), 15000)) {
      XEvent event;
      XNextEvent(display.get(), &event);
      if (event.type != SelectionRequest) {
        continue;
      }
      const XSelectionRequestEvent &request = event.xselectionrequest;
      XEvent answer{};
      answer.xselection.type = SelectionNotify;
      answer.xselection.display = request.display;
      answer.xselection.requestor = request.requestor;
      answer.xselection.selection = request.selection;
      answer.xselection.target = request.target;
      answer.xselection.time = request.time;
      if (reply == Reply::Ignore) {
        continue;
      }
      const auto bytes = held.find(request.target);
      if (reply == Reply::Give && bytes != held.end() && request.property != None) {
        XChangeProperty(
            display.get(), request.requestor, request.property, utf8, 8, PropModeReplace,
            reinterpret_cast<const unsigned char *>(bytes->second->data()), static_cast<int>(bytes->second->size())
        );
        answer.xselection.property = request.property;
      } else {
        answer.xselection.property = None;
      }
      XSendEvent(display.get(), request.requestor, False, NoEventMask, &answer);
      XFlush(display.get());
    }
  }
  _exit(exitCode);
}

//! A process of this test that owns the clipboard, stopped by its destructor
class SelectionOwner
{
public:
  explicit SelectionOwner(std::vector<Offer> offers, Reply reply = Reply::Give) : m_offers(std::move(offers))
  {
    m_pid = fork();
    if (m_pid == 0) {
      ownSelection(m_offers, reply); // never returns
    }
  }

  SelectionOwner(const SelectionOwner &) = delete;
  SelectionOwner &operator=(const SelectionOwner &) = delete;

  ~SelectionOwner() { stop(); }

  pid_t pid() const { return m_pid; }

  //! Waits until the owner has the clipboard of the display of this test
  bool waitUntilOwner()
  {
    if (m_pid <= 0) {
      return false;
    }
    const auto display =
        std::unique_ptr<Display, decltype(&XCloseDisplay)>(XOpenDisplay(nullptr), XCloseDisplay);
    if (display == nullptr) {
      return false;
    }
    const Atom clipboard = XInternAtom(display.get(), "CLIPBOARD", False);
    for (int i = 0; i < 100; ++i) {
      if (XGetSelectionOwner(display.get(), clipboard) != None) {
        return true;
      }
      QTest::qWait(50);
    }
    return false;
  }

private:
  //! Ends the owner by the process it is, and takes note of its exit
  void stop()
  {
    if (m_pid <= 0) {
      return;
    }
    int status = 0;
    kill(m_pid, SIGTERM);
    pid_t waited = 0;
    do {
      waited = waitpid(m_pid, &status, 0);
    } while (waited < 0);
    m_pid = waited == m_pid && WIFEXITED(status) ? -WEXITSTATUS(status) : -1;
  }

  std::vector<Offer> m_offers;
  pid_t m_pid = -1;
};

//! Whether the display is a private one that was started for this test
bool isPrivateDisplay()
{
  const QByteArray display(qgetenv("DISPLAY"));
  if (!display.startsWith(':')) {
    return false;
  }
  const int number = display.mid(1).toInt();
  return number >= kMinDisplayNumber;
}

} // namespace

class X11CopiedFilesTests : public QObject
{
  Q_OBJECT

private Q_SLOTS:
  //! The display is private: these tests never touch the clipboard of a desktop
  void init() { QVERIFY(isPrivateDisplay()); }

  void readerIsSupportedAndEmptyWithoutOwner()
  {
    const auto reader = makeCopiedFileList();

    QVERIFY(reader->isSupported());
    QVERIFY(reader->read().empty());
  }

  void readsUriList()
  {
    SelectionOwner owner(std::vector<Offer>{
        {"text/uri-list", "file:///tmp/%E6%8A%A5%E5%91%8A%20one.txt\r\nfile:///tmp/two.txt\n"}});
    QVERIFY(owner.waitUntilOwner());

    const auto files = makeCopiedFileList()->read();

    QCOMPARE(files.size(), std::size_t{2});
    QCOMPARE(files.at(0).path, std::string("/tmp/报告 one.txt"));
    QCOMPARE(files.at(0).name, std::string("报告 one.txt"));
    QCOMPARE(files.at(1).name, std::string("two.txt"));
  }

  void fallsBackToGnomeFormat()
  {
    // the holder has the desktop's own format only, so the standard list is refused
    SelectionOwner owner(
        std::vector<Offer>{{"x-special/gnome-copied-files", "copy\nfile:///tmp/one.txt\n"}});
    QVERIFY(owner.waitUntilOwner());

    const auto files = makeCopiedFileList()->read();

    QCOMPARE(files.size(), std::size_t{1});
    QCOMPARE(files.front().name, std::string("one.txt"));
  }

  void bothFormatsGiveTheStandardList()
  {
    SelectionOwner owner(std::vector<Offer>{
        {"text/uri-list", "file:///tmp/standard.txt\n"},
        {"x-special/gnome-copied-files", "copy\nfile:///tmp/gnome.txt\n"}}
    );
    QVERIFY(owner.waitUntilOwner());

    const auto files = makeCopiedFileList()->read();

    QCOMPARE(files.size(), std::size_t{1});
    QCOMPARE(files.front().name, std::string("standard.txt"));
  }

  void gnomeCutIsNotACopy()
  {
    SelectionOwner owner(
        std::vector<Offer>{{"x-special/gnome-copied-files", "cut\nfile:///tmp/one.txt\n"}});
    QVERIFY(owner.waitUntilOwner());

    QVERIFY(makeCopiedFileList()->read().empty());
  }

  void refusedRequestIsEmpty()
  {
    // the owner has the clipboard but holds nothing in either format
    SelectionOwner owner(std::vector<Offer>{{"text/plain;charset=utf-8", "not a file list\n"}});
    QVERIFY(owner.waitUntilOwner());

    QElapsedTimer timer;
    timer.start();
    const auto files = makeCopiedFileList()->read();

    QVERIFY(files.empty());
    QVERIFY(timer.elapsed() < 1500);
  }

  //! An owner that never answers must not hold the calling thread
  void silentOwnerTimesOut()
  {
    SelectionOwner owner(std::vector<Offer>{{"text/uri-list", ""}}, Reply::Ignore);
    QVERIFY(owner.waitUntilOwner());

    QElapsedTimer timer;
    timer.start();
    const auto files = makeCopiedFileList()->read();
    const qint64 elapsedMs = timer.elapsed();

    QVERIFY(files.empty());
    QVERIFY2(elapsedMs >= 1500, qPrintable(QString::number(elapsedMs)));
    QVERIFY2(elapsedMs < 3500, qPrintable(QString::number(elapsedMs)));
  }
};

QTEST_GUILESS_MAIN(X11CopiedFilesTests)
#include "X11CopiedFilesTests.moc"
