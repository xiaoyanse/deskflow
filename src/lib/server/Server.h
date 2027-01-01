/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2025 Deskflow Developers
 * SPDX-FileCopyrightText: (C) 2012 Synergy App Ltd
 * SPDX-FileCopyrightText: (C) 2002 Chris Schoeneman
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include "base/DirectionTypes.h"
#include "base/Event.h"
#include "base/Stopwatch.h"
#include "common/NetworkProtocol.h"
#include "deskflow/Clipboard.h"
#include "deskflow/ClipboardTypes.h"
#include "deskflow/KeyTypes.h"
#include "deskflow/KeyTypes.h"
#include "deskflow/MouseTypes.h"
#include "server/Config.h"
#include "server/EdgeSwitchArbiter.h"

#include <climits>
#include <map>
#include <mutex>
#include <set>
#include <vector>

class BaseClientProxy;
class EventQueueTimer;
class PrimaryClient;
class InputFilter;
namespace deskflow {
class Computer;
}
class IEventQueue;
class Thread;
class ClientListener;
class ServerPeerObserver;
struct ServerPasteState;
namespace deskflow::clipboardpaste {
class CopiedFileList;
class PasteRefTable;
class PasteSource;
}

//! Deskflow server
/*!
This class implements the top-level server algorithms for deskflow.
*/
class Server
{
  using ServerConfig = deskflow::server::Config;

public:
  //! Lock cursor to computer data
  class LockCursorToComputerInfo : public EventData
  {
  public:
    enum State
    {
      kOff,
      kOn,
      kToggle
    };

    explicit LockCursorToComputerInfo(State state = kToggle) : m_state(state)
    {
      // do nothing
    }
    ~LockCursorToComputerInfo() override = default; // do nothing

  public:
    State m_state;
  };

  //! Switch to computer data
  class SwitchToComputerInfo : public EventData
  {
  public:
    explicit SwitchToComputerInfo(const std::string &computer) : m_computer(computer)
    {
      // do nothing
    }
    ~SwitchToComputerInfo() override = default; // do nothing

  public:
    std::string m_computer;
  };

  //! Switch in direction data
  class SwitchInDirectionInfo : public EventData
  {
  public:
    explicit SwitchInDirectionInfo(Direction direction) : m_direction(direction)
    {
      // do nothing
    }
    ~SwitchInDirectionInfo() override = default; // do nothing

  public:
    Direction m_direction;
  };

  //! Computer connected data
  class ComputerConnectedInfo
  {
  public:
    explicit ComputerConnectedInfo(std::string computer) : m_computer(computer)
    {
      // do nothing
    }

  public:
    std::string m_computer; // was char[1]
  };

  //! Keyboard broadcast data
  class KeyboardBroadcastInfo : public EventData
  {
  public:
    enum State
    {
      kOff,
      kOn,
      kToggle
    };

    explicit KeyboardBroadcastInfo(State state = kToggle) : m_state(state)
    {
      // do nothing
    }
    KeyboardBroadcastInfo(State state, const std::string &computers) : m_state(state), m_computers(computers)
    {
      // do nothing
    }
    ~KeyboardBroadcastInfo() override = default; // do nothing

  public:
    State m_state;
    std::string m_computers;
  };

  /*!
  Start the server with the configuration \p config and the primary
  client (local computer) \p primaryClient.  The client retains
  ownership of \p primaryClient.
  */
  Server(ServerConfig &config, PrimaryClient *primaryClient, deskflow::Computer *computer, IEventQueue *events);
  Server(Server const &) = delete;
  Server(Server &&) = delete;
  ~Server();

  Server &operator=(Server const &) = delete;
  Server &operator=(Server &&) = delete;

  //! @name manipulators
  //@{

  //! Set configuration
  /*!
  Change the server's configuration.  Returns true iff the new
  configuration was accepted (it must include the server's name).
  This will disconnect any clients no longer in the configuration.
  */
  bool setConfig(const ServerConfig &);

  //! Add a client
  /*!
  Adds \p client to the server.  The client is adopted and will be
  destroyed when the client disconnects or is disconnected.
  */
  void adoptClient(BaseClientProxy *client);

  //! Disconnect clients
  /*!
  Disconnect clients.  This tells them to disconnect but does not wait
  for them to actually do so.  The server sends the disconnected event
  when they're all disconnected (or immediately if none are connected).
  The caller can also just destroy this object to force the disconnection.
  */
  void disconnect();

  //! Store ClientListener pointer
  void setListener(ClientListener *p)
  {
    m_clientListener = p;
  }

  //! Pause every edge switch for \p seconds; zero or less releases at once
  void setSwitchPaused(double seconds);

  //@}
  //! @name accessors
  //@{

  //! Get the network protocol
  /*!
  Returns the network protocol used by the server.
  */
  std::string protocolString() const;

  //! True while a switch pause lease runs
  bool isSwitchPaused() const;

  //! Get number of connected clients
  /*!
  Returns the number of connected clients, including the server itself.
  */
  uint32_t getNumClients() const;

  //! Get the list of connected clients
  /*!
  Set the \c list to the names of the currently connected clients.
  */
  void getClients(std::vector<std::string> &list) const;
  void sendConnectedClientsIpc() const;

  //! The sides of the primary that have a neighbour, as DirectionMask bits;
  //! a pause or a lock does not change them
  uint32_t getPrimaryNeighbourSides() const;

  //! Set the observer told of clients that join or leave; not owned
  void setPeerObserver(ServerPeerObserver *observer);

  //! The layout the server runs by; null before one is set. Read-only, and
  //! read on the event thread only.
  const ServerConfig *getConfig() const
  {
    return m_config;
  }
  size_t getMaximumClipboardSizeBytes() const;

  //@}

  //! @name the file reference of a paste
  //@{
  /// setCopiedFileList makes \p list the reader of the files the system
  /// clipboard names as copied; the reader of the platform until then. The
  /// list is owned from then on.
  void setCopiedFileList(std::unique_ptr<deskflow::clipboardpaste::CopiedFileList> list);

  /// The table of the copies this computer made; the source of a paste answers
  /// from it
  deskflow::clipboardpaste::PasteRefTable &pasteRefTable();
  /// Forgets the copy this computer made; call when a peer goes away
  void invalidatePasteSource();

  /// G6: removes the file reference from every cached clipboard and forgets
  /// the pending marks of the references
  void clearFileReferences();

  /// The bytes of the file reference cached for clipboard \p id; empty if none
  std::string clipboardFileReference(ClipboardID id) const;
  /// Whether the primary is the owner of the cached clipboard \p id
  bool isClipboardOwnedByPrimary(ClipboardID id) const;
  /// The name of the owner of the cached clipboard \p id; empty before a grab
  const std::string &clipboardOwnerName(ClipboardID id) const;

  /// The source of a paste request; it answers from pasteRefTable()
  deskflow::clipboardpaste::PasteSource &pasteSource();

  /// setPasteKeyObserver sets who is told of each key of the local user, down
  /// and up, before the key goes on; not owned, may be null
  void setPasteKeyObserver(std::function<void(KeyID, KeyModifierMask, bool)> observer);

  /// updatePasteKeyGrab has the platform watch the paste keys while, and only
  /// while, the paste is on and the primary computer has its own keyboard.
  /// Call it when either switch of the paste changes while the server runs
  void updatePasteKeyGrab();
  //@}

public:

  //! @name upstream input
  //@{

  //! Local cursor of \p source entered a jump zone
  void onUpstreamEdgeHit(BaseClientProxy *source, Direction direction, int32_t x, int32_t y);
  //! Key down on \p source
  void
  onUpstreamKeyDown(BaseClientProxy *source, KeyID id, KeyModifierMask mask, KeyButton button, const std::string &lang);
  //! Key up on \p source
  void onUpstreamKeyUp(BaseClientProxy *source, KeyID id, KeyModifierMask mask, KeyButton button);
  //! Key repeat on \p source
  void onUpstreamKeyRepeat(
      BaseClientProxy *source, KeyID id, KeyModifierMask mask, int32_t count, KeyButton button, const std::string &lang
  );
  //! Mouse button down on \p source
  void onUpstreamMouseDown(BaseClientProxy *source, ButtonID id);
  //! Mouse button up on \p source
  void onUpstreamMouseUp(BaseClientProxy *source, ButtonID id);
  //! Mouse wheel on \p source
  void onUpstreamMouseWheel(BaseClientProxy *source, int32_t xDelta, int32_t yDelta);
  //! Relative mouse move on \p source
  void onUpstreamMouseMove(BaseClientProxy *source, int32_t dx, int32_t dy);
  //! Local input was made on \p source while it was controlled
  void onUpstreamLocalInputActivity(BaseClientProxy *source);

  //@}

private:
  // get canonical name of client
  std::string getName(const BaseClientProxy *) const;

  // get the sides of the primary computer that have neighbors
  uint32_t getActivePrimarySides() const;

  // ends the switch pause and gives the primary its live edges back
  void clearSwitchPaused();

  // the lease of the switch pause is over
  void handleSwitchPauseTimeout();

  // returns true iff mouse should be locked to the current computer
  // according to this object only, ignoring what the primary client
  // says.
  bool isLockedToComputerServer() const;

  // returns true iff mouse should be locked to the current m_computer
  // according to this object or the primary client.
  bool isLockedToComputer() const;

  // the arbiter refuses every hit while the switch is paused or the cursor
  // locked: its lock is the gate of the edge hit and motion paths
  bool isSwitchRefused() const
  {
    return isSwitchPaused() || isLockedToComputer();
  }

  // returns the jump zone of the client
  int32_t getJumpZoneSize(const BaseClientProxy *) const;

  // change the active m_computer
  void switchComputer(BaseClientProxy *, int32_t x, int32_t y, bool forScreenSaver);

  // jump to computer
  void jumpToComputer(BaseClientProxy *);

  // convert pixel position to fraction, using x or y depending on the
  // direction.
  float mapToFraction(const BaseClientProxy *, Direction, int32_t x, int32_t y) const;

  // convert fraction to pixel position, writing only x or y depending
  // on the direction.
  void mapToPixel(const BaseClientProxy *, Direction, float f, int32_t &x, int32_t &y) const;

  // returns true if the client has a neighbor anywhere along the edge
  // indicated by the direction.
  bool hasAnyNeighbor(const BaseClientProxy *, Direction) const;

  // lookup neighboring computer, mapping the coordinate independent of
  // the direction to the neighbor's coordinate space.
  BaseClientProxy *getNeighbor(const BaseClientProxy *, Direction, int32_t &x, int32_t &y) const;

  // lookup neighboring computer.  given a position relative to the
  // source computer, find the computer we should move onto and where.
  // if the position is sufficiently far from the source then we
  // cross multiple computers.  if there is no suitable computer then
  // return nullptr and x,y are not modified.
  BaseClientProxy *mapToNeighbor(BaseClientProxy *, Direction, int32_t &x, int32_t &y) const;

  // adjusts x and y or neither to avoid ending up in a jump zone
  // after entering the client in the given direction.
  void avoidJumpZone(const BaseClientProxy *, Direction, int32_t &x, int32_t &y) const;

  // test if a switch is permitted.  this includes testing user
  // options like switch delay and tracking any state required to
  // implement them.  returns true iff a switch is permitted.
  bool isSwitchOkay(BaseClientProxy *dst, Direction, int32_t x, int32_t y, int32_t xActive, int32_t yActive);

  // update switch state due to a mouse move at \p x, \p y that
  // doesn't switch computers.
  void noSwitch(int32_t x, int32_t y);

  // stop switch timers
  void stopSwitch();

  // start two tap switch timer
  void startSwitchTwoTap();

  // arm the two tap switch timer if \p x, \p y is outside the tap zone
  void armSwitchTwoTap(int32_t x, int32_t y);

  // stop the two tap switch timer
  void stopSwitchTwoTap();

  // returns true iff the two tap switch timer is started
  bool isSwitchTwoTapStarted() const;

  // returns true iff should switch because of two tap
  bool shouldSwitchTwoTap() const;

  // start delay switch timer
  void startSwitchWait(int32_t x, int32_t y);

  // stop delay switch timer
  void stopSwitchWait();

  // returns true iff the delay switch timer is started
  bool isSwitchWaitStarted() const;

  // returns the corner (ScreenSwitchCornerMasks) where x,y is on the
  // given client.  corners have the given size.
  uint32_t getCorner(const BaseClientProxy *, int32_t x, int32_t y, int32_t size) const;

  // true iff the cursor computer has a locked corner at x,y
  bool isCornerLocked(const BaseClientProxy *computer, int32_t x, int32_t y) const;

  // stop relative mouse moves
  void stopRelativeMoves();

  // send computer options to \c client
  void sendOptions(BaseClientProxy *client) const;

  // process options from configuration
  void processOptions();

  // event handlers
  void handleShapeChanged(BaseClientProxy *client);
  void handleClipboardGrabbed(const Event &event, BaseClientProxy *client);
  void handleClipboardChanged(const Event &event, BaseClientProxy *client);
  void handleKeyDownEvent(const Event &event);
  void handleKeyUpEvent(const Event &event);
  void handleKeyRepeatEvent(const Event &event);
  void handleButtonDownEvent(const Event &event);
  void handleButtonUpEvent(const Event &event);
  void handleMotionPrimaryEvent(const Event &event);
  void handleMotionSecondaryEvent(const Event &event);
  void handleWheelEvent(const Event &event);
  void handleSwitchWaitTimeout();
  void handleClientDisconnected(BaseClientProxy *client);
  void handleClientCloseTimeout(BaseClientProxy *client);
  void handleSwitchToComputerEvent(const Event &event);
  void handleSwitchInDirectionEvent(const Event &event);
  void handleToggleComputerEvent(const Event &);
  void handleKeyboardBroadcastEvent(const Event &event);
  void handleLockCursorToComputerEvent(const Event &event);

  // event processing
  void onClipboardChanged(const BaseClientProxy *sender, ClipboardID id, uint32_t seqNum);
  /// The cached clipboard \p id as the active secondary may have it: without
  /// the file reference of another secondary, which \p spare then holds
  const IClipboard *clipboardForSecondary(ClipboardID id, Clipboard &spare) const;
  /// Registers what the system clipboard names as copied and puts the
  /// reference on the clipboard the primary just read; nothing while the
  /// feature is off
  void noteOwnCopy(ClipboardID id, Clipboard &clipboard);
  void onScreensaver(bool activated);
  void onKeyDown(KeyID, KeyModifierMask, KeyButton, const std::string &, const char *computers);
  void onKeyUp(KeyID, KeyModifierMask, KeyButton, const char *computers);
  void onKeyRepeat(KeyID, KeyModifierMask, int32_t, KeyButton, const std::string &);
  void onMouseDown(ButtonID);
  void onMouseUp(ButtonID);
  bool onMouseMovePrimary(int32_t x, int32_t y);

  // local motion of the server while the cursor is on another computer:
  // judges the edge only and leaves the cursor position record alone
  bool onPrimaryEdgeWhileAway(int32_t x, int32_t y);

  void onMouseMoveSecondary(int32_t dx, int32_t dy);
  void onMouseWheel(int32_t xDelta, int32_t yDelta);

  // add client to list and attach event handlers for client
  bool addClient(BaseClientProxy *);

  // remove client from list and detach event handlers for client
  bool removeClient(BaseClientProxy *);

  // close a client
  void closeClient(BaseClientProxy *, const char *msg);

  // close clients not in \p config
  void closeClients(const ServerConfig &config);

  // close all clients whether they've completed the handshake or not,
  // except the primary client
  void closeAllClients();

  // remove clients from internal state
  void removeActiveClient(BaseClientProxy *);
  void removeOldClient(BaseClientProxy *);

  // force the cursor off of \p client
  void forceLeaveClient(const BaseClientProxy *client);

  // bidirectional control: edge hits
  //@{

  // true for the server and for a connected client of protocol 1.9
  bool isConnectedEdgeSource(BaseClientProxy *source) const;

  // true while a repeated hit of \p source must be ignored, so that the
  // computer which just took control cannot take it back again.  Only a
  // controller with an entry record counts: the server forwarding control has
  // none, so its own edge hit is still accepted
  bool isEdgeSourceControlling(BaseClientProxy *source) const;

  // the hit lies on a side and inside the shape of \p source, grown by the
  // jump zone
  bool isEdgeHitValid(const BaseClientProxy *source, Direction direction, int32_t x, int32_t y) const;

  // the neighbour of a hit, and where the cursor lands on it.  nullptr when
  // no connected computer is on that side
  BaseClientProxy *
  mapEdgeHit(BaseClientProxy *source, Direction direction, int32_t x, int32_t y, int32_t &nx, int32_t &ny);

  // asks the slot of \p source: switch now, wait for the delay, or nothing
  void decideEdgeHit(BaseClientProxy *source, Direction direction, int32_t x, int32_t y);

  // starts or moves the delay timer of a waiting source
  void startEdgeWait(BaseClientProxy *source, Direction direction, int32_t x, int32_t y);

  void cancelEdgeWait(const std::string &name);

  // the source left the jump zone: ends its delay, keeps the double tap armed
  void onEdgeLeft(BaseClientProxy *source);

  // the delay timer of one source fired
  void handleEdgeWaitTimeout(const Event &event);

  // the hit is accepted: \p source becomes the controller and the cursor
  // moves straight to \p neighbour
  void
  startControlFromEdge(BaseClientProxy *source, Direction direction, BaseClientProxy *neighbour, int32_t x, int32_t y);

  // drops the arbiter slot and the delay of a client that is removed
  void forgetEdgeSource(BaseClientProxy *client);

  //! why a control session ends; the order of endControl() is the same for all
  enum class ControlEndReason : uint8_t
  {
    Takeover,
    Home,
    Reclaim,
    Disconnect,
    ScreenSaver
  };

  // the single exit of a session: releases the input on the computer the
  // cursor is on, lifts the injected-key hold, gives the controller back to
  // watch mode and clears the controller and the entry record
  void endControl(ControlEndReason reason);

  // the mouse buttons the controller still holds down, as a release mask
  uint16_t relayedButtonMask() const;

  // sends kMsgCReleaseInput to the secondary the cursor is on, when it speaks
  // 1.11 and is still connected; nothing on S or on an older secondary
  void releaseOnCursorSecondary(uint16_t buttonMask);

  // a client was removed: the disconnect row for its session, and its slot
  void onClientRemoved(BaseClientProxy *client);

  // physical input on S while another computer controls it: T4.  The event
  // that reports it is dropped
  bool suppressLocalInput();
  void onLocalInputActivity();

  // a hotkey of S: the person at S takes over before the action runs
  void takeOverByHotkey();

  // puts the server in the mode that matches cursor and controller, with the
  // feature on only
  void settleAfterRow();

  // puts the server in the local mode that matches cursor and controller
  void settlePrimary();

  // the computer whose slot decides controller motion: the controller, or the
  // server while nobody controls
  BaseClientProxy *motionController() const;

  // true when motion leaves the cursor computer on the side opposite to the
  // entry record: the way back to the controller
  bool isHomeSide(Direction dir) const;

  // ends the session and enters the controller: M1
  void sendControllerHome(Direction side, int32_t x, int32_t y);

  // asks the slot of the controller about motion that leaves the cursor
  // computer towards \p neighbour: M2.  True when the caller switches
  bool decideMotionSwitch(Direction dir, BaseClientProxy *neighbour, int32_t xc, int32_t yc);

  // starts the delay timer of a waiting motion hit.  True when the delay is
  // already over and the caller switches
  bool startMotionWait(Direction dir, BaseClientProxy *neighbour);

  // the cursor left the edge or the hit was refused: what a leave message does
  // to the slot of \p controller
  void leaveMotionEdge(const std::string &controller);

  // drops the delay timer of a motion hit, if any
  void cancelMotionWait();

  // the delay timer of a motion hit fired
  void handleMotionWaitTimeout();

  // switches by controller motion and settles the server afterwards
  void switchByMotion(BaseClientProxy *neighbour, int32_t x, int32_t y);

  // hands the switch delay and the double tap window to the arbiter
  void syncEdgeArbiter();

  //@}

  //! @name upstream input
  //@{

  // true only for the controller while it relays, and only with the feature
  // on: every other upstream key, button and motion message is ignored
  bool isRelayingController(const BaseClientProxy *source) const;

  // relative motion of the controller while the cursor is on the server:
  // M1, M2 and the clamp, then the cursor is moved
  void moveOnPrimaryByUpstream(int32_t dx, int32_t dy);

  //@}

private:
  class ClipboardInfo
  {
  public:
    ClipboardInfo() = default;

  public:
    Clipboard m_clipboard;
    std::string m_clipboardData;
    std::string m_clipboardOwner;
    uint32_t m_clipboardSeqNum = 0;
  };
  // Order suggested by clang

  // the Primary Computer Client
  PrimaryClient *m_primaryClient = nullptr;

  // the client with focus
  BaseClientProxy *m_active = nullptr;

  // current configuration
  ServerConfig *m_config = nullptr;

  // input filter (from m_config);
  InputFilter *m_inputFilter = nullptr;

  // state saved when screen saver activates
  BaseClientProxy *m_activeSaver = nullptr;

  BaseClientProxy *m_switchComputer = nullptr;
  double m_switchWaitDelay = 0.0;
  EventQueueTimer *m_switchWaitTimer = nullptr;

  // delay for double-tap computer switching
  double m_switchTwoTapDelay = 0.0;

  // server computer
  deskflow::Computer *m_computer;

  IEventQueue *m_events = nullptr;
  size_t m_maximumClipboardSize = INT_MAX;
  ClientListener *m_clientListener = nullptr;
  Stopwatch m_switchTwoTapTimer;

  // Name of computer broadcasting the keyboard events
  std::string m_keyboardBroadcastingComputers;

  // all clients (including the primary client) indexed by name
  using ClientList = std::map<std::string, BaseClientProxy *>;
  using ClientSet = std::set<BaseClientProxy *>;
  ClientList m_clients;
  ClientSet m_clientSet;

  // all old connections that we're waiting to hangup
  using OldClients = std::map<BaseClientProxy *, EventQueueTimer *>;
  OldClients m_oldClients;

  // clipboard cache
  ClipboardInfo m_clipboards[kClipboardEnd];

  // what a paste of a file needs: the reader of the system clipboard, the
  // table of the copies, and which cached clipboard holds a reference
  std::unique_ptr<ServerPasteState> m_paste;

  // used in hello message sent to the client
  NetworkProtocol m_protocol = NetworkProtocol::Barrier;

  // the sequence number of enter messages
  uint32_t m_seqNum = 0;

  // current mouse position (in absolute computer coordinates) on
  // whichever computer is active
  int32_t m_x;
  int32_t m_y;

  // last mouse deltas.  this is needed to smooth out double tap
  // on win32 which reports bogus mouse motion at the edge of
  // the computer when using low level hooks, synthesizing motion
  // in the opposite direction the mouse actually moved.
  int32_t m_xDelta = 0;
  int32_t m_yDelta = 0;
  int32_t m_xDelta2 = 0;
  int32_t m_yDelta2 = 0;

  int32_t m_xSaver;
  int32_t m_ySaver;

  // state for delayed computer switching
  int32_t m_switchWaitX;
  int32_t m_switchWaitY;

  int32_t m_switchTwoTapZone = 3;

  // common state for computer switch tests.  all tests are always
  // trying to reach the same computer in the same direction.
  Direction m_switchDir = Direction::NoDirection;

  bool m_switchTwoTapEngaged = false;
  bool m_switchTwoTapArmed = false;

  // relative mouse move option
  bool m_relativeMoves = false;

  // flag whether or not we have broadcasting enabled and the computers to
  // which we should send broadcasted keys.
  bool m_keyboardBroadcasting = false;

  // guard multi lock warnings
  mutable std::mutex m_lockWarningMutex;
  mutable bool m_shownLockWarning = false;

  // computer locking (former scroll lock)
  bool m_lockedToComputer = false;
  bool m_defaultLockToComputerState = false;
  bool m_disableLockToComputer = false;
  bool m_enableClipboard = true;

  // The delay timer of one edge hit source and the hit it waits for
  struct EdgeWait
  {
    EventQueueTimer *timer = nullptr;
    Direction side = Direction::NoDirection;
    int32_t x = 0;
    int32_t y = 0;
  };

  // How the controller entered: the controller and the side of its own edge
  // the hit came from.  Motion off the opposite side of the cursor computer is
  // the way back home.  Empty without a session, and while the server
  // forwards control
  struct EntryRecord
  {
    BaseClientProxy *computer = nullptr;
    Direction side = Direction::NoDirection;
  };

  // The delay timer of one motion hit of the controller and the switch it waits
  // for; also the event target of the timer
  struct MotionWait
  {
    EventQueueTimer *timer = nullptr;
    BaseClientProxy *controller = nullptr;
    BaseClientProxy *computer = nullptr;
    BaseClientProxy *neighbour = nullptr;
    Direction side = Direction::NoDirection;
    int32_t x = 0;
    int32_t y = 0;
  };

  // side of the last motion hit that did not switch; NoDirection once the
  // cursor left that edge
  Direction m_motionSide = Direction::NoDirection;

  bool m_bidirectionalControl = false;
  // told of clients that join or leave; not owned
  ServerPeerObserver *m_peerObserver = nullptr;
  deskflow::server::EdgeSwitchArbiter m_arbiter;

  bool m_switchPaused = false;
  // The lease timer of the switch pause; also the event target of the timer
  struct SwitchPause
  {
    EventQueueTimer *timer = nullptr;
  };
  SwitchPause m_switchPause;

  // by source name; also the event target of every delay timer
  std::map<std::string, EdgeWait> m_edgeWaits;

  // the computer whose edge hit started the session; the server while it
  // forwards control, none after endControl()
  BaseClientProxy *m_controller = nullptr;

  // mouse buttons the server relayed as down for the controller and has not
  // seen released; cleared with the session
  std::set<ButtonID> m_relayedButtons;

  EntryRecord m_entry;
  MotionWait m_motionWait;
};
