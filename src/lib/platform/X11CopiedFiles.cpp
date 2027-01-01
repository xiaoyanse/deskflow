/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-exception
 */

#include "deskflow/clipboardpaste/CopiedFileList.h"

#include <X11/Xatom.h>
#include <X11/Xlib.h>

#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <sys/select.h>
#include <vector>

namespace deskflow::clipboardpaste {
namespace {

//! How long the clipboard owner may take to answer, for the whole read
constexpr auto kReadTimeout = std::chrono::milliseconds(2000);

//! The most a file list may hold; more is refused rather than read in parts
constexpr unsigned long kMaxListBytes = 1024 * 1024;

struct Target
{
  const char *name;
  bool isGnome;
};

//! In the order to ask for: the standard list first, the desktop's own second
constexpr Target kTargets[] = {
    {"text/uri-list", false},
    {"x-special/gnome-copied-files", true},
};

class Deadline
{
public:
  explicit Deadline(std::chrono::milliseconds timeout) : m_end(Clock::now() + timeout) {}

  //! Milliseconds left, or less than zero once they are over
  long long remainingMs() const
  {
    return std::chrono::duration_cast<std::chrono::milliseconds>(m_end - Clock::now()).count();
  }

private:
  using Clock = std::chrono::steady_clock;
  Clock::time_point m_end;
};

using DisplayPtr = std::unique_ptr<Display, decltype(&XCloseDisplay)>;

//! Whether the display has something to read before \p timeoutMs is over
bool waitReadable(Display *display, long long timeoutMs)
{
  fd_set readers;
  FD_ZERO(&readers);
  FD_SET(ConnectionNumber(display), &readers);
  timeval wait{};
  wait.tv_sec = static_cast<time_t>(timeoutMs / 1000);
  wait.tv_usec = static_cast<suseconds_t>((timeoutMs % 1000) * 1000);
  const int result = select(ConnectionNumber(display) + 1, &readers, nullptr, nullptr, &wait);
  return result > 0;
}

//! The text the owner wrote to \p property, if that is a small UTF8_STRING
std::optional<std::string> readProperty(Display *display, Window window, Atom property, Atom utf8)
{
  Atom type = None;
  int format = 0;
  unsigned long items = 0;
  unsigned long left = 0;
  unsigned char *data = nullptr;
  // the property is deleted, so that the owner is not left waiting for that
  const Status status = XGetWindowProperty(
      display, window, property, 0, static_cast<long>(kMaxListBytes / 4), True, AnyPropertyType, &type, &format,
      &items, &left, &data
  );
  if (status != Success || data == nullptr) {
    return std::nullopt;
  }
  const std::unique_ptr<unsigned char, decltype(&XFree)> owner(data, XFree);
  // a list that comes in parts (INCR), in another type, or too large is not read
  if (type != utf8 || format != 8 || left != 0) {
    return std::nullopt;
  }
  return std::string(reinterpret_cast<const char *>(data), items);
}

/**
 * @brief requestSelection asks the owner of \p selection for \p target. Nothing
 * if the owner refuses, is gone, or has not answered by the \p deadline.
 */
std::optional<std::string> requestSelection(
    Display *display, Window window, Atom selection, const char *target, Atom property, const Deadline &deadline
)
{
  XConvertSelection(display, selection, XInternAtom(display, target, False), property, window, CurrentTime);
  XFlush(display);
  while (true) {
    const long long left = deadline.remainingMs();
    // the reply may already be queued by Xlib: only the socket is waited for
    if (left <= 0 || (XPending(display) == 0 && !waitReadable(display, left))) {
      return std::nullopt;
    }
    // everything that came is read, so that only unread input is waited for
    while (XPending(display) > 0) {
      XEvent event;
      XNextEvent(display, &event);
      if (event.type != SelectionNotify || event.xany.window != window) {
        continue;
      }
      if (event.xselection.property == None) {
        return std::nullopt;
      }
      return readProperty(display, window, event.xselection.property, XInternAtom(display, "UTF8_STRING", False));
    }
  }
}

//! The file list of the X11 clipboard, read on a display of its own
class X11CopiedFiles final : public CopiedFileList
{
public:
  bool isSupported() const override { return true; }

  std::vector<PasteSourceFile> read() override
  {
    const DisplayPtr opened(XOpenDisplay(nullptr), XCloseDisplay);
    Display *const display = opened.get();
    if (display == nullptr) {
      return {};
    }
    const Atom clipboard = XInternAtom(display, "CLIPBOARD", False);
    if (XGetSelectionOwner(display, clipboard) == None) {
      return {};
    }
    const Window window = XCreateSimpleWindow(display, DefaultRootWindow(display), 0, 0, 1, 1, 0, 0, 0);
    if (window == None) {
      return {};
    }
    std::vector<PasteSourceFile> files;
    const Deadline deadline(kReadTimeout);
    for (const Target &target : kTargets) {
      const Atom property = XInternAtom(display, target.name, False);
      const auto text = requestSelection(display, window, clipboard, target.name, property, deadline);
      if (!text) {
        continue; // refused, gone, or too late for this read
      }
      files = target.isGnome ? parseGnomeCopiedFiles(*text) : parseUriList(*text);
      break;
    }
    XDestroyWindow(display, window);
    return files;
  }
};

} // namespace

std::unique_ptr<CopiedFileList> makeCopiedFileList()
{
  return std::make_unique<X11CopiedFiles>();
}

} // namespace deskflow::clipboardpaste
