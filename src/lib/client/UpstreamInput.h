/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "base/Event.h"
#include "base/EventTypes.h"
#include "arch/Arch.h"

#include <cstdint>
#include <functional>

class EventQueueTimer;
class IEventQueue;
class ServerProxy1_9;
class ServerProxy1_11;

// full definition in deskflow/IPlatformComputer.h
enum class LocalMode : std::uint8_t;

//! Local input and edge hits sent upstream (protocol 1.9 and later)
/*!
Implements the client side of the reverse-control send rules: the edge hit
messages with their resend cadence while the local cursor rests in the jump
zone, the forwarding of local input while this computer relays, and the
cursor placement when the server sends this computer back to Watch.

The class does not know the client: the three things it needs from the
outside are injected as accessor functions at construction (the current
1.9 proxy, which may be null, the current local mode, and absolute cursor
placement).  The event handlers are registered on and removed from an event
target supplied by the owner.
*/
class UpstreamInput
{
public:
  /*!
  \p events is the event queue used for the resend timer and handlers.
  \p proxy returns the active 1.9 proxy or null; \p localMode returns the
  current local mode; \p moveCursor warps the local cursor to an absolute
  position.
  */
  UpstreamInput(
      IEventQueue *events, std::function<ServerProxy1_9 *()> proxy, std::function<LocalMode()> localMode,
      std::function<void(int32_t, int32_t)> moveCursor
  );
  ~UpstreamInput();

  //! @name manipulators
  //@{

  //! Register the platform event handlers on \p target
  void addHandlers(void *target);

  //! Unregister the platform event handlers from \p target
  /*!
  Also forgets the session state: the hit memory, the in-zone flag and the
  resend timer.
  */
  void removeHandlers(void *target);

  //! Forget the current hit and stop the resend timer
  void reset();

  //! Stop the resend timer and the in-zone tracking
  /*!
  Keeps the remembered hit, which the return to Watch needs.
  */
  void cancelZoneTracking();

  //! Apply the consequences of a local mode change
  /*!
  Called by the client whenever the server assigned a mode: returning to
  Watch places the cursor, leaving Watch cancels the zone tracking.
  */
  void handleModeChange(LocalMode mode, bool backToWatch);

  //! Use \p now as the clock of the local input rate limit
  /*!
  Tests inject their own clock; the default is the arch clock.
  */
  void setClock(std::function<double()> now);

  //! Put the cursor one pixel inside the remembered hit
  /*!
  Called when the server sends this computer back to Watch: the cursor
  returns to the last reported hit, moved one pixel towards the centre of
  the screen, so pushing out again hits the edge at once and a jitter does
  not.  A following enter moves the cursor again to its own position.
  */
  void placeCursorForReturnToWatch();

  //@}

private:
  void handleLocalEdgeHit(const Event &event);
  void handleEdgeResendTimer();
  void scheduleEdgeResend();
  void cancelEdgeResendTimer();
  void handleLocalKeyDown(const Event &event);
  void handleLocalKeyUp(const Event &event);
  void handleLocalKeyRepeat(const Event &event);
  void handleLocalButtonDown(const Event &event);
  void handleLocalButtonUp(const Event &event);
  void handleLocalMotion(const Event &event);
  void handleLocalWheel(const Event &event);
  void handleLocalActivity(const Event &event);

  // last edge hit reported by the platform, kept for the resends and for
  // the return to Watch
  deskflow::EdgeHitInfo m_lastEdgeHit;
  bool m_hasLastEdgeHit = false;
  bool m_inEdgeZone = false;
  uint32_t m_edgeResendsSent = 0;
  EventQueueTimer *m_edgeTimer = nullptr;

  // the last local input activity report and when it was made
  bool m_activitySent = false;
  double m_activityTime = 0.0;

  IEventQueue *m_events = nullptr;
  std::function<ServerProxy1_9 *()> m_proxy;
  std::function<double()> m_now = [] { return Arch::time(); };
  std::function<LocalMode()> m_localMode;
  std::function<void(int32_t, int32_t)> m_moveCursor;
};
