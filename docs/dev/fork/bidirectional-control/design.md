# Bidirectional Control: Design

Companion to `proposal.md`. Line references are to the upstream `dev` code at the time of writing.
Statements are marked **Fact** (read in code) or **Assumption** (not verified on a machine).

## 1. Where the one-way assumption lives today

- **Fact** The server is the only origin of input. `Server` listens to its own platform events and to hotkeys (`src/lib/server/Server.cpp:69-121`) and relays everything to the active computer (`Server.cpp:1541-1615`, `1886-1893`).
- **Fact** A secondary only consumes. `ServerProxy` parses downstream messages (`src/lib/client/ServerProxy.cpp:216-325`) and turns them into `Computer::fake*` calls (`src/lib/client/Client.cpp:271-309`, `src/lib/deskflow/Computer.cpp:222-270`). Upstream it sends only hello, keep-alive, clipboard and screen-info messages.
- **Fact** Windows loads the hook library and sets hook modes only for the server role (`src/lib/platform/MSWindowsComputer.cpp:97`, `194-200`, `245`, `306`); `MSWindowsHook::install` fails when the library was not initialised (`MSWindowsHook.cpp:655-657`), and hook messages from a secondary are dropped in `onPreDispatch` (`MSWindowsComputer.cpp:876-880`).
- **Fact** In the low-level hooks an injected event is let through only when the process is not the primary (`MSWindowsHook.cpp:485-488`, `632-635`). The fake-input marker key is recognised later, inside the keyboard handler (`344-358`). In every other case a key posts a message to the main thread (`425`, `447`) and so does every motion in watch mode (`615`). A primary in relay mode eats all events, including those injected by other programs (`450-472`, `568-571`).
- **Fact** The primary never injects into itself: the key, button and wheel calls of `PrimaryClient` are empty, although `keyDown` and `keyRepeat` already take a language argument (`src/lib/server/PrimaryClient.cpp:142-156`).
- **Fact** macOS picks the event tap callback once, by role (`src/lib/platform/OSXComputer.mm:703-721`); the tap runs on its own thread (`727-739`) and the callback decides by `m_isOnComputer` whether to swallow an event (`1738-1742`). Injected events are posted at the same tap (`499`, `582`).
- **Fact** A Windows secondary that is not being controlled keeps a window under the cursor so the local mouse stays usable (`MSWindowsDesks.cpp:625-633`).
- **Fact** Switching is written against "the active computer": `mapToNeighbor`, `onMouseMoveSecondary` and `switchComputer` (`Server.cpp:588-631`, `1714-1884`, `402-515`). The switch decision state (`isSwitchOkay`, delay timer, double tap, `788-868`) exists once and is fed by the primary's own motion and by motion relayed to a secondary (`1847`); it is cleared by `noSwitch` (`872`, `1809-1836`). While the cursor is elsewhere the primary's own motion is discarded (`1622-1625`). The delay timer is started only when none is running or the side changed (`829-833`).
- **Fact** The server enters relay only through its own leave: `PrimaryClient::leave` hides and freezes the cursor and switches the hook (`PrimaryClient.cpp:111-114`, `MSWindowsComputer.cpp:280-319`, `OSXComputer.mm:819-834`). It returns to local operation only through `PrimaryClient::enter` (`PrimaryClient.cpp:102-109`, `MSWindowsComputer.cpp:237-246`). `switchComputer` calls leave only on the computer the cursor is on (`Server.cpp:459-465`).
- **Fact** The secondary knows nothing about the layout; it only receives options (`Client.cpp:323-362`).

## 2. Architecture and data flow

The server stays the single arbiter. It owns the layout, the cursor position and two new pieces of state: the controller and the entry record. Every secondary reports local input to the server over its existing connection; there are no new connections, listeners or trust relationships.

Terms:
- **Home computer**: the computer the controller is sitting at.
- **Controller**: the computer whose edge hit started the current control session. It is in Relay until the session ends.
- **Entry record**: for the cursor computer, the computer and the side through which the controller entered it. It is the way back home.
- **Local mode** of a computer, set by the server:
  - `Watch`: local input works locally and physical motion is watched for edge hits. Every computer that is not relaying is in Watch, including one that is being driven.
  - `Relay`: local input is captured and sent upstream.
  - `Suppress`: local input is discarded; each physical local event is reported. Only the server uses it, while another computer controls it.

| Situation | Server | A | B | Controller | Cursor |
|---|---|---|---|---|---|
| Cursor on S, nobody else controlling | Watch | Watch | Watch | S | S (home) |
| Forward control, cursor on A | Relay | Watch (driven) | Watch | S | A |
| A pushes to its edge facing S | Suppress | Relay | Watch | A | S |
| A controls B | Watch | Relay | Watch (driven) | A | B |
| A returns home from S | Watch | Watch | Watch | A | A (home) |
| B hits its edge facing S while A controls B | Suppress | Watch | Relay | B | S |

A driven computer is in Watch, but its edge detection runs on physical events only. Injected motion never produces an edge hit (section 6).

Data flow, A pushes its mouse to the edge facing S:
1. A's physical mouse enters the jump zone. The client remembers this hit (side and position) and sends `UEDG`.
2. The server validates the message, finds the neighbour on that side and asks the arbiter slot of A. No neighbour or not yet: nothing changes at all. Yes: the previous session is ended by `endControl(takeover)`, A gets `UCTL 1` (plus `CLEAVE` if the cursor was on A), the server records A as controller and calls `switchComputer(neighbour)`. The cursor appears on S; S enters Suppress.
3. In Relay, A sends key, button, wheel and motion messages. The server injects them on S, passing the language field down. Injected events do not echo.
4. Any physical local input on S ends the session (`endControl(reclaim)`); S returns to Watch and works normally. A receives `UCTL 0` and puts its own cursor back one pixel inside its remembered hit.
5. A moves the cursor out of S through the side opposite to the entry side: `endControl(home)`, then `CINN` on A.

## 3. Control state machine (server side)

State: `m_active` (cursor computer), `m_controller`, the entry record, the tracked buttons and one arbiter slot per computer, the server included. Server handlers run on the event thread. The initial state is "cursor on S, controller S", which is exactly today's forward control.

| # | Trigger | Guard | Effect |
|---|---|---|---|
| E1 | `UEDG` with a side, from X (a secondary, or S) | Setting on; X is a 1.9 connection; X is not the controller; valid fields; connected neighbour on that side; the slot of X says now | `endControl(takeover)`; if X is a secondary: `UCTL 1` to X, plus `CLEAVE` if the cursor is on X; if X is S and the cursor is elsewhere: S runs its own leave, so it enters relay; `m_controller = X`; entry record = (X, side); `switchComputer(neighbour)` |
| E2 | `UEDG` from X | Any guard of E1 fails | Nothing changes: no timer, double tap or mode of any computer is touched |
| E3 | `UEDG` with no side, from X | None | Cancels the pending delay in the slot of X and records that the cursor of X left the zone, which is what makes the next hit of X a second tap. The double-tap arming stays. Nothing else |
| M1 | Controller's motion leaves the cursor computer on the side opposite to the entry side | An entry record exists | `endControl(home)`, then `CINN` to the controller |
| M2 | Controller's motion leaves the cursor computer on any other side | Feature on: the slot of the controller says now for delay and double tap; the corner lock is judged on the cursor computer, as today. Feature off: the existing `isSwitchOkay`, as today | `switchComputer(neighbour)`, entry record updated; no neighbour: cursor clamped, as today |
| T4 | Physical local input on S while S is in Suppress | None | `endControl(reclaim)`; `m_controller = S`; S returns to Watch; the triggering event is dropped |
| T5 | The controller or the cursor computer is removed | None | `endControl(disconnect)`. Cursor on a secondary: the existing jump to S (`forceLeaveClient`). Cursor on S: S returns to Watch and operates the cursor |
| T6 | Hotkey on S: switch, toggle, lock, broadcast | As today | The person at S takes over: `endControl(reclaim)`, `m_controller = S`, then the hotkey action itself, as today. If that action sends the cursor to another computer, S ends in relay |
| T7 | Screen saver starts on S | Controller is a secondary | Existing jump to S (`Server.cpp:1488-1501`), `endControl(screenSaver)`, and `m_activeSaver` is cleared so the end of the screen saver does not jump back (`1506-1527`). With the server as controller today's behaviour is unchanged |

How the two S paths are wired:
- S's own edge while the cursor is elsewhere: `onMouseMovePrimary` no longer discards that motion (`Server.cpp:1622-1625`); it becomes an E1 hit with X = S, decided by the slot of S. On that path the function only judges the edge: it does not update the recorded cursor position, which belongs to the computer the cursor is on (`1628-1637`). S's own edge while the cursor is on S is today's path, unchanged, coordinates included.
- An accepted hit of that kind makes S run its own leave before `switchComputer`, because `switchComputer` only leaves the computer the cursor is on and S would otherwise stay visible in watch mode, sending keys but no motion.
- M2 with the feature on no longer calls `isSwitchOkay`. Delay and double tap come from the slot of the controller. The corner lock is still read from the options of the cursor computer and tested against the cursor position on it (`Server.cpp:836-858`), so forward control with the feature on behaves as before. With the feature off, M2 is exactly today's code.
- When the cursor leaves the edge on the M2 path, the server makes the call on the controller's slot that E3 makes for an edge hit: cancel the delay wait, record that the cursor left the zone, keep the double-tap arming. With the feature on this replaces the two things `noSwitch` does on that path today (`Server.cpp:872`, `1685`, `1809-1836`). Without it, forward control with the feature on and double tap enabled could never switch away, because the second tap would never be armed.
- After T6 the controller is S with no entry record, so every side uses M2 and S gets home by adjacency, as the server operator does today.

`endControl(reason)` is the single exit for every session. In this order:
1. On the cursor computer, release every button the server relayed as down, and every key. On S this is a new call, `releaseAllInput`; on a secondary it is `CLEAVE` through `Computer::leave`, as today.
2. Clear the injected-key hold on S (section 5).
3. Send `UCTL 0` to the controller if it is a connected secondary.
4. Set `m_controller` to none and clear the entry record.

`settlePrimary()` runs at the end of every row above, after the row has set the controller and moved the cursor. It puts S in the state that matches where the cursor is and who controls, and does nothing when S is already there:
- Cursor on S, controller S: S in Watch, through its enter path.
- Cursor on S, another computer controls: S in Suppress.
- Cursor elsewhere, controller S: S in relay, through its leave path.
- Cursor elsewhere, another computer controls: S back to local operation, through its enter path.

The last line covers the two cases that had no path: a secondary takes over the forward control of S (E1), and a hotkey sends the cursor to another computer (T6). The third line covers a hotkey that sends the cursor away while S stays the controller. Today only the first line exists, inside `switchComputer` and `forceLeaveClient`; `settlePrimary` makes it explicit for all four.

Removal paths. Today the disconnect event (`Server.cpp:1293`, via `removeActiveClient` `2007`), a close (`closeClient` `1950`), a layout change (`setConfig` `205`, via `closeClients` `1985`) and a total disconnect (`disconnect` `286`, via `closeClients`) all pass through `removeClient` (`1929`). The close timeout (`handleClientCloseTimeout` `1308`) goes through `removeOldClient` (`2018`), which does not. Required change: both `removeClient` and `removeOldClient` call one function, `Server::onClientRemoved`, which runs T5 when the removed client is the controller or the cursor computer and always clears the arbiter slot of that client. A client that reconnects under the same name starts with an empty slot.

Arbiter (`EdgeSwitchArbiter`, `src/lib/server/`, pure logic). It never calls `isSwitchOkay` and never decides the corner lock for M2. One slot per computer, holding a switch delay and a double-tap state with the same meaning as the primary's:
- A slot has two independent time settings, the switch delay and the double-tap window (today `m_switchTwoTapDelay`). Both are set when the arbiter is wired.
- Switch delay: the timer is started only when none is running or the side changed, as today (`Server.cpp:829-833`). A repeated hit on the same side while waiting does not restart it.
- Double tap: the first hit arms the slot. A hit counts as the second tap only if a "left the zone" message from that computer came in between; a repeated hit while the cursor stayed at the edge is not a second tap. A second tap inside the double-tap window switches at once, whether or not a delay timer is running.
- Both enabled: the delay wait runs as usual. A mouse that rests at the edge switches once when the timer fires, as today and as in checklist step 16. A second valid tap inside the double-tap window switches immediately.
- When the timer fires for a secondary source, the arbiter switches only if the neighbour is still connected and a hit from that computer was received recently: within the last 250 ms, or within twice the longest interval observed between its last two hits, whichever is larger. This covers a lost "left the zone" message and a client that has backed off.
- For the server's own hit the timer switches when it fires, as today (`Server.cpp:1280-1291`), with only the neighbour check. The primary's hook reports only when the mouse moves (`MSWindowsHook.cpp:599-618`), so a mouse resting at the edge produces no fresh hit; a freshness rule there would stop every switch with a delay set.
- Corner lock for an edge hit is read from the options of the hit computer, with the global options as fallback (`Server.cpp:838-841`). "Lock to computer" (Scroll Lock) refuses a hit and also refuses the timeout.
- A refused or delayed hit touches no other slot.

Client send rule: `UEDG` when the physical cursor enters the zone; `UEDG` with no side when it leaves; the next `UEDG` only after it has left. While it stays inside it repeats every 100 ms for the first second, then backs off 200, 400, 800, 1600, 2000 ms. The client cannot tell a dead edge from a pending delay, so the fast phase covers the usual delays and the arbiter's freshness rule covers the rest.

Return to Watch: the client keeps its last local hit (side, x, y). On `UCTL 0` it puts its own cursor on that point moved one pixel towards the centre of the screen, so the cursor is just outside the zone. It does not wait to see whether a `CINN` follows: when one does, `Client::enter` moves the cursor again to the position in `CINN` (`Client.cpp:219-228`), which is what the home path needs. Pushing out again re-enters the zone and takes control at once; a small jitter does not.

## 4. Protocol messages (minor version 1.9)

`kProtocolMinorVersion` becomes 9 (`src/lib/deskflow/ProtocolTypes.h:48`). The hello exchange already negotiates the lower of the two versions (`src/lib/client/Client.cpp:696-703`, `src/lib/server/ClientProxyUnknown.cpp:140-189`). All codes are four characters plus payload.

| Code | Direction | Payload | Meaning |
|---|---|---|---|
| `UCTL` | server to client | `%1i` mode | Local mode: 0 Watch, 1 Relay, 2 Off. A 1.9 client starts in Off after the handshake. Sent before the `CLEAVE` or `CINN` it qualifies |
| `UEDG` | client to server | `%2i%2i%2i` direction, x, y | Physical cursor entered the jump zone on side `direction`; `NoDirection` means it left the zone |
| `UMVR` | client to server | `%2i%2i` dx, dy | Relative motion while in Relay |
| `UKEY` | client to server | `%2i%2i%2i%s` id, mask, button, lang | Key down; same fields as `DKDL` |
| `UKUP` | client to server | `%2i%2i%2i` | Key up |
| `UKRP` | client to server | `%2i%2i%2i%2i%s` | Key repeat |
| `UMBD`, `UMBU` | client to server | `%1i` button | Mouse button down and up |
| `UMWL` | client to server | `%2i%2i` | Mouse wheel |

Design notes:
- `CINN`, `CLEAVE` and the downstream `D*` input messages are reused unchanged. The server ignores `U*` below 1.9 and never sends `UCTL` to it.
- Validation at parse time: `UEDG` direction must be one of the four sides or `NoDirection`, and x and y must lie inside the sender's shape grown by the jump zone. Anything else is dropped and logged. Key and button fields stay two-byte values and are masked before use (`KeyState.cpp:799`, `914`).
- Unknown codes follow the existing handling, so a 1.10 server stays compatible. 1.10 features are `ClientProxy1_10` and `ServerProxy1_10` subclasses gated on the negotiated version.
- No layout is sent to secondaries. The server decides every switch.
- The version bump must land in the same change as both 1.9 proxy classes (`ClientProxyUnknown.cpp:185-188`).
- Dead connections. **Fact** Keep-alive runs in both directions at 3 s with death after three misses (`ClientProxy1_3.cpp:25`, `ServerProxy.cpp:50`, `73-76`). The server's options can override the rate: `kOptionHeartbeat` is added when the heartbeat setting is on (`Config.cpp:537-538`, default 5000 ms, `Settings.cpp:381-382`) and applied on both sides (`ClientProxy1_0.cpp:362-367`, `ServerProxy.cpp:787`), which gives about 15 s. With the feature on the server pins both ends. On a 1.9 connection `ClientProxy1_9` overrides both `setHeartbeatRate`, which today writes death as rate times three (`ClientProxy1_3.cpp:57-61`), and `resetHeartbeatRate`, which restores 3 times 3 and runs on every options reset (`52-55`, `ClientProxy1_0.cpp:345`): 3 s with death after two misses, about 6 s, whatever `kOptionHeartbeat` says. The server also adds `kOptionHeartbeat` = 2000 to the options it sends to that client, so the client's alarm is 2 s times three. On death each side runs its own exit: the server `onClientRemoved` (T5), the client `cleanupComputer`, `disable()` and Off (`Client.cpp:540-546`). The pin takes effect only while `core/bidirectionalControl` is on; with the setting off, keep-alive behaves as today (1.8), even though two machines on this fork negotiate 1.9 regardless of the switch.

## 5. Change list by layer

Paths are relative to `src/`. Landed on `feature/bidir-settings`, `-edge`, `-platform`, `-proto` and `-fake`: the setting key, the edge test, `LocalMode` and the platform interface, the protocol codes, the `Server` entry points and the 1.9 proxies, and a fake platform class for tests. They stay compatible; the only extension is the `NoDirection` meaning of `UEDG`. Upstream input stays "the proxy calls the server entry point": the base `parseMessage` is not const (`ClientProxy1_0.h:60`), so no event and no event data structure is needed for it.

Protocol: `lib/deskflow/ProtocolTypes.h`, `.cpp`; `docs/dev/protocol_reference.md`.
Server: `lib/server/Server.{h,cpp}` (E1 to E3, M1, M2, T4 to T7, `endControl`, `settlePrimary`, `onClientRemoved`, tracked buttons, entry record, validation, keep-alive pin); new `lib/server/EdgeSwitchArbiter.{h,cpp}`; `lib/server/PrimaryClient.{h,cpp}` (local injection with the language field, Suppress, `releaseAllInput`); `lib/server/ClientProxy1_9.{h,cpp}` (both keep-alive overrides).
Client: `lib/client/Client.{h,cpp}` (`setupComputer` case 9, `Client.cpp:476-488`; platform event handlers; `UCTL`; send rule; return to Watch); `lib/client/ServerProxy.{h,cpp}`, `ServerProxy1_9.{h,cpp}`. The client reads no setting.
Shared: `lib/deskflow/IPlatformComputer.h`, `lib/base/EventTypes.h`, `lib/deskflow/EdgeZone.{h,cpp}`, `lib/deskflow/Computer.{h,cpp}`, `lib/deskflow/KeyState.{h,cpp}`.
Platform: `lib/platform/MSWindowsComputer.{h,cpp}`, `MSWindowsDesks.{h,cpp}`, `MSWindowsHook.{h,cpp}`; `lib/platform/OSXComputer.h`, `.mm`.
Settings and GUI: `lib/common/Settings.h`, `lib/gui/dialogs/SettingsDialog.{h,cpp,ui}`.

### Platform interface (landed part)

`Direction` is the enum in `src/lib/base/DirectionTypes.h`. `setLocalMode` is pure virtual in `PlatformComputer`, so every platform class implements it; Linux keeps an empty one.

```cpp
// src/lib/deskflow/IPlatformComputer.h
enum class LocalMode : uint8_t { Off, Watch, Relay, Suppress };
virtual void setLocalMode(LocalMode mode) = 0;

// src/lib/base/EventTypes.h, namespace deskflow
struct EdgeHitInfo {
  Direction direction;
  int32_t x;
  int32_t y;
};
  LocalEdgeHit,       // data: pointer to EdgeHitInfo
  LocalInputActivity, // no data

// src/lib/deskflow/Computer.h
void setLocalMode(LocalMode mode);
LocalMode localMode() const;
int32_t getJumpZoneSize() const; // primary: always the platform value; secondary: 0 in Off, else the platform value

// edge test, as landed in feature/bidir-edge
struct EdgeZoneShape { int32_t x; int32_t y; int32_t width; int32_t height; };
struct EdgeZoneHit { Direction horizontal; Direction vertical; bool isOnEdge() const; Direction direction() const; };
EdgeZoneHit getEdgeZoneHit(int32_t x, int32_t y, const EdgeZoneShape &shape, int32_t zoneSize);
```

### New declarations (not landed)

```cpp
// src/lib/deskflow/Computer.h
void releaseAllInput();      // key up for every key and button down on this computer, local or injected
void holdInjectedKeys(bool); // keeps injected key state across key-state refreshes while true

// src/lib/server/PrimaryClient.h
void releaseAllInput();
void holdInjectedKeys(bool);

// src/lib/server/EdgeSwitchArbiter.h, class deskflow::server::EdgeSwitchArbiter
enum class Decision { SwitchNow, Wait, Armed, Refuse };
Decision hit(const std::string &source, Direction side, bool cornerLocked, double now);
Decision timeout(const std::string &source, double now); // SwitchNow or Refuse
void cancel(const std::string &source);
void clear(const std::string &source);
```

`hit` and `timeout` take the source name, so the arbiter can apply the freshness rule to secondary sources only. It has no corner input for M2: that lock stays with the cursor computer.

Injected-key hold. **Fact** `KeyState::updateKeyState` zeroes four tables and refills the physical one from polling (`KeyState.cpp:746-760`): the physical counts `m_keys`, the synthetic counts `m_syntheticKeys`, the key-to-client map `m_keyClientData` and the server-key map `m_serverKeys`. Releasing an injected key decrements `m_keys` and `m_syntheticKeys` together (`912-913`). It is called on `Computer::enable`, on leaving the primary (`Computer.cpp:102`, `456`) and on a Windows desk or layout change (`MSWindowsComputer.cpp:1585`). Invariant while held: all four tables are kept, and for every local key the physical count is not smaller than the synthetic count. When the hold is released, the physical counts are aligned to the retained synthetic counts (the larger of the polled value and the synthetic count) and the modifier state is recomputed. `fakeAllKeysUp` zeroes per key and takes the modifiers from one poll (`946-955`), so calling it in `endControl` leaves no count behind. Whether Windows reports an injected key as pressed to polling is a real-machine question (section 12). This invariant is tested on a test double of `KeyState`, not on the fake platform (section 10).

### Server entry points (landed part, with the guards of this version)

```cpp
// src/lib/server/ClientProxy1_9.h
class ClientProxy1_9 : public ClientProxy1_8 {
  ClientProxy1_9(const std::string &name, deskflow::IStream *adoptedStream, Server *server, IEventQueue *events);
  bool parseMessage(const uint8_t *code) override;
  void setHeartbeatRate(double rate, double alarm) override; // pinned: 3 s, death after two misses
  void resetHeartbeatRate() override;                         // pinned the same way
};

// src/lib/server/Server.h, public section
void onUpstreamEdgeHit(BaseClientProxy *source, Direction direction, int32_t x, int32_t y);
void onUpstreamKeyDown(BaseClientProxy *source, KeyID id, KeyModifierMask mask, KeyButton button, const std::string &lang);
void onUpstreamKeyUp(BaseClientProxy *source, KeyID id, KeyModifierMask mask, KeyButton button);
void onUpstreamKeyRepeat(BaseClientProxy *source, KeyID id, KeyModifierMask mask, int32_t count, KeyButton button, const std::string &lang);
void onUpstreamMouseDown(BaseClientProxy *source, ButtonID id);
void onUpstreamMouseUp(BaseClientProxy *source, ButtonID id);
void onUpstreamMouseWheel(BaseClientProxy *source, int32_t xDelta, int32_t yDelta);
void onUpstreamMouseMove(BaseClientProxy *source, int32_t dx, int32_t dy);

// src/lib/server/Server.h, private section
void endControl(ControlEndReason reason);
void settlePrimary();
void onClientRemoved(BaseClientProxy *client);
void onLocalInputActivity();
```

| Member | Semantic and precondition |
|---|---|
| `onUpstreamEdgeHit` | E1, E2 or E3 by the guards of section 3. A hit from the current controller is always ignored, so a repeated or stale `UEDG` cannot toggle it |
| `onUpstreamKeyDown`, `onUpstreamKeyUp`, `onUpstreamKeyRepeat` | Call the existing `onKeyDown(id, mask, button, lang, nullptr)`, `onKeyUp` and `onKeyRepeat` (`Server.cpp:1541-1597`), which pass the language on. Precondition: `source == m_controller` and `source` is in Relay; ignored otherwise |
| `onUpstreamMouseDown`, `onUpstreamMouseUp` | Call `onMouseDown` and `onMouseUp` (`1599-1615`) and update the tracked buttons. Same precondition |
| `onUpstreamMouseWheel` | Calls `onMouseWheel` (`1886-1893`). Same precondition |
| `onUpstreamMouseMove` | Cursor on a secondary: `onMouseMoveSecondary(dx, dy)` (`1714-1884`) after M1 is checked, with M2 decided as in section 3. Cursor on S: a private path that moves the cursor and checks M1, M2 and the clamp. Same precondition |
| `onLocalInputActivity` | T4. Precondition: cursor on S and `m_controller` is another computer |

## 6. Platform layer

Rules for both platforms:
- Edge detection runs on physical motion only.
- `setLocalMode` is called from event handlers and must not dispatch events itself. The default mode is Off; `disable()` returns to Off; `enter()` re-applies the stored mode.
- On the way into Relay the cursor is hidden and moved to the centre. On the way back to Watch without a `CINN` the client places the cursor one pixel inside its remembered hit (section 3).

### Windows
- **Fact** `core/useHooks` has no default and the client passes it as false (`src/lib/deskflow/ClientApp.cpp:110`). Hooks are installed only on `DESKFLOW_MSG_SWITCH` (`MSWindowsDesks.cpp:687-713`), which is sent only on a desk change (`869`); a desk thread installs nothing at start (`649-677`). `MSWindowsHook::init` resets mode and zone (`MSWindowsHook.cpp:103-110`). `deskEnter` and `deskLeave` branch on `m_isPrimary`, fixed at construction (`MSWindowsDesks.cpp:536`, `570`, `625`).
- Changes: when the server sets Watch, load the library, then set zone and mode (after `init` has reset them), then post `DESKFLOW_MSG_SWITCH` to every desk thread, whatever `core/useHooks` says. `deskEnter` and `deskLeave` branch on the mode. The hook mode follows `LocalMode`, not `m_isOnComputer`.
- Injected events. The exemption becomes: an injected event is let through, neither eaten nor reported, only when the hook mode is Suppress, or when the local mode is not Off. Otherwise today's behaviour: the primary in relay mode eats every event, injected or not, and in watch mode injected motion takes part in the edge check. With the feature off the local mode is always Off, so nothing changes. In the keyboard hook the fake-input marker key is recognised before the exemption is applied, so `g_fakeServerInput` and `PrimaryClient::fakeInputBegin` and `fakeInputEnd` (`PrimaryClient.cpp:38-50`) keep working.
- Suppress: a fourth hook mode that eats physical events and posts one activity message per event. Injected events pass.
- **Assumption** Low-level hooks install correctly for a secondary process in service mode.
- **Assumption** `deskLeave` for a secondary (`MSWindowsDesks.cpp:625-646`) behaves well when the secondary is the one relaying.

### macOS
- **Fact** The tap callback is chosen at creation and runs on its own thread; the callback reads `m_isOnComputer` (`OSXComputer.mm:703-721`, `727-739`, `1738-1742`). `leave` hides the cursor but does not move it (`819-834`). The jump zone is 1 pixel (`301-304`).
- Changes: one callback for both roles that dispatches on the mode. The mode is a `std::atomic<LocalMode>`: only the event thread writes it (in `setLocalMode`), the tap thread only reads it. The tap thread decides pass or consume and posts events; everything that changes the cursor (hide, show, warp, associate) stays on the event thread, triggered by an event the tap posts. `m_isOnComputer` is no longer read on the tap thread.
- Injected events: in every mode except Off an event whose source process is this process is returned untouched and not reported (`kCGEventSourceUnixProcessID`). In Off the callback is today's pass-through.
- Relay: hide, disassociate and warp the cursor to the centre.
- **Assumption** A secondary can create the tap with the permissions it already requests.
- **Assumption** Own-injected events carry this process id in the tap.

## 7. Edge cases

| Case | Behaviour |
|---|---|
| Any way a session ends | `endControl`: tracked buttons and all keys released on the cursor computer, hold cleared, `UCTL 0` to the controller. Covers takeover, reclaim, home, hotkey, disconnect, layout change and screen saver start |
| Session ends while the cursor is not on S | `settlePrimary` puts S back into local operation, or into relay when S stays the controller (a hotkey that sends the cursor away) |
| S hits its own edge while the cursor is elsewhere | E1 with X = S: S runs its own leave and enters relay; the cursor record of the other computer is not touched |
| Key-state refresh while S is suppressed | The four key tables are kept and aligned on release (section 5) |
| Edge hit with no usable neighbour | E2: no change at all, including other slots' pending delay and double tap. The client backs off after the first second |
| Delay and double tap | Per computer, two independent time settings. The delay timer is not restarted by a repeated hit; for a secondary source it switches only with a fresh hit; for the server's own hit when it fires, as today; cancelled when the source reports that it left the zone. A second tap counts only after such a message and switches at once inside the double-tap window. "Lock to computer" refuses both |
| Forward control with the feature on | Corner lock judged on the cursor computer, as before; only delay and double tap move to the controller's slot |
| Controller repeats or delays a `UEDG` | Ignored while it is the controller |
| Returning to Watch | The cursor is placed one pixel inside the remembered hit; pushing out again takes control at once, a jitter does not |
| Hotkey on S during a session | T6: the person at S takes over, the old controller is released |
| Asymmetric layout | Home is the side opposite the entry side, never a lookup by name |
| Controller lost while the cursor is on a secondary | T5: jump to S as today; S operates the cursor |
| Controller lost while the cursor is on S | T5: S returns to Watch and operates the cursor |
| Reconnect under the same name | Empty arbiter slot |
| Screen saver start and end | T7 |
| Locked session or UAC secure desktop | Existing desk logic (`MSWindowsDesks.cpp:827-869`). Such a computer cannot take over until it returns |
| macOS Secure Input | Existing notification path (`Server.cpp:478-488`) |
| Sleep and wake | Suspend disconnects the client (`Client.cpp:734-743`): T5 on the server, Off on the client |
| Connection lost | Keep-alive pin (section 4); each side exits on its own |
| Invalid `UEDG` | Dropped at parse time |
| Button lock for a secondary controller | The tracked upstream buttons replace the local button state, so a drag by A locks the cursor as a drag by the server operator does |
| Clipboard, hotkeys | Unchanged; both stay with the server. Hotkeys of S are not triggered by injected keys, which never enter the event pipeline |
| Feature off | No `UCTL`, `U*` ignored, keep-alive and hook behaviour as today; a 1.9 secondary stays in Off, loads no hooks and behaves as 1.8 |

## 8. Security and performance

- No new listener, port, address or certificate. Every message travels on the existing TLS connection; the trust model (`src/lib/net/SecureSocket.cpp:433`, `496-506`) is unchanged.
- The setting exists only on the server. A secondary already accepts injected input from the server it trusts; sending its own input when that server asks lets no one new control anything. A compromised trusted secondary can also send input to the server, only with the feature on. The setting defaults to off.
- Watch mode uploads only edge hits, never motion. A hit that is ignored costs at most ten messages per second for one second, then one per two seconds per computer.
- `SecureSocket::secureAccept` and `secureConnect` use a function-static `retry` (`SecureSocket.cpp:418`, `476`). Not hit with one connection per process; must be fixed before any multi-connection design.

## 9. Settings

- `core/bidirectionalControl`, boolean, default `false`, in `Settings::Core` and the valid-key list. Server only.
- When on, the server sends `UCTL 0` to each 1.9 secondary after its handshake and accepts `U*`. When off, it sends no `UCTL` and ignores `U*`.
- A secondary has no setting. A checkbox in the server settings dialog exposes it and restarts the core process.

## 10. Test strategy

**Fact** Tests use Qt Test, one source file per test, registered by `create_test` (`src/unittests/CMakeLists.txt:5-54`). Fork CI runs `ctest` with `QT_QPA_PLATFORM=offscreen` on `windows-2022`, `ubuntu-latest` and `macos-15` (`.github/actions/run-tests/action.yml:18-30`, `.github/workflows/fork-ci.yml:54`, `62`, `69`, `141`). `test-package` only runs `--version`.

**Fact** `Server` is a concrete, non-virtual class (`src/lib/server/Server.h:41`) and proxy tests pass `(Server *)0x1` (`src/unittests/server/ClientProxyTests.cpp:104`). A stand-in for `Server` is impossible: server-side tests run the real `Server`.

Building blocks:
- Fake platform: landed on `feature/bidir-fake`. It implements the whole platform interface and is its own key state (reported by the review; about 50 methods, `getKeyState` returns itself). `Computer` needs only an `IPlatformComputer *` and `isPrimary()` (`Computer.cpp:48-60`). It records the mode it was put in, which the tests below assert on.
- Streams and helpers, new: a two-way in-memory stream (a proxy sends `QInfo` as soon as it is constructed, `ClientProxy1_0.cpp:46`, so a secondary has no shape until an answer is fed back); helpers that write to a stream, re-post `StreamInputReady` and run the event loop; a stand-in for `AppUtil`, which the key handling of `Server` calls (`Server.cpp:1233`), modelled on `ClientProxyTests.cpp:27`.
- Fixture, new: the real `EventQueue` on top of those streams (the pattern of `ClientListenerTests.cpp:23`), the real `Computer`, `PrimaryClient` and `Server`, a `ServerConfig` layout that contains the primary's name (`Server.cpp:53`) and two `ClientProxy1_9`.
- Key-state double, new, in `src/unittests/deskflow`: a test double of `KeyState` for the injected-key hold. The fake platform cannot test it: its key-state refresh is a no-op and it has no map from server key to local key. On the fixture, tests about releasing held keys check the order of calls only.

Each scenario test has its own source file, so they can be written in parallel. They start only after the fixture has landed.

Headless tests, each mapped to the state machine:
- Edge hits, part 1: E1 from an idle secondary, from the cursor computer, and from S while the cursor is elsewhere (the slot of S). One hit moves the cursor straight to the neighbour. After S's own hit the fake platform of S is in relay, and the cursor position recorded for the other computer is unchanged.
- Edge hits, part 2: E2 with no neighbour, with an unconnected neighbour, and while locked leaves another slot's pending delay and double tap intact. E3 cancels. The controller's own and stale `UEDG` are ignored. Invalid fields are dropped.
- Arbiter through the real `Server`: the timer is not restarted by a repeated hit on the same side and is restarted when the side changes; for a secondary source the timeout does not switch without a fresh hit, also after a lost "left the zone" message and after the client has backed off; for S's own hit the timeout switches when it fires; double tap: a repeated hit while the cursor stayed is not a second tap, a hit after a "left the zone" message is; with both settings on, a resting mouse switches once at the end of the delay and a second valid tap switches at once; a "left the zone" message cancels the delay but keeps the arming; "lock to computer" refuses the timeout; both time settings are applied; corner lock taken from the hit computer's options.
- Motion: M1 home through an asymmetric layout. M2 through the slot with the feature on and through `isSwitchOkay` with it off, with the same outcome for a locked corner on the cursor computer. M2 with no neighbour clamps the cursor. M2 with an upstream mouse button held locks the cursor.
- Session end, part 1: T4 with keys and a button held on S (call order). T6 hotkey: afterwards the fake platform of S is back in the local mode when the cursor went to another computer, and in relay when S still controls. T7 start and end.
- Session end, part 2: T5 from every removal path including the close timeout, with the cursor on a secondary and on S. A secondary taking over the forward control of S leaves the fake platform of S back in the local mode. The slot is cleared on removal and on reconnect under the same name.
- Keep-alive: the unit test asserts the values handed to the timers on both ends, after the options were set and again after they were reset, and that a 1.8 client gets today's options. The real timing is on the real-machine list.
- Client: send rule with the fast phase and back-off; the return-to-Watch point is one pixel inside the remembered hit on each of the four sides; after `UCTL 0` plus `CINN` the `CINN` position wins.
- Injection: an upstream key with a language reaches `fakeKeyDown` and `fakeKeyRepeat` of the fake platform.
- `EdgeSwitchArbiter` as a pure class. Key-state invariant on the `KeyState` double: a refresh during hold keeps the four tables and release aligns the counts.

Real machine only: injection echo on both platforms; third-party injected input with the feature off; the fake-input marker after the hook change; edge hits caused by injected motion on a driven computer; hooks in service mode; cursor placement after Relay; key-state refresh during suppression and whether Windows polls an injected key as pressed; the time it takes to notice a dead link.

## 11. Real-machine acceptance checklist

Run on Windows and macOS, in both roles, with TLS on. Each step must pass with no stuck keys.

1. Feature off: forward control behaves as today; a secondary's mouse at its own edge does nothing; while the cursor is on a secondary, input injected by another program on S is still eaten.
2. S and A, feature on: push A's mouse in one continuous motion to the edge facing S. The cursor appears on S one pixel inside the edge; A's keyboard, mouse and wheel act on S; A's own applications do not react.
3. Type and move on S for a minute: control is not taken back by S's own injections.
4. Press a key, click and scroll on S. Control returns to S on the first event.
5. After step 4 A's cursor is one pixel inside its edge. A small jitter does nothing; pushing out again takes control at once.
6. A drives the cursor back from S to A. The cursor returns to A; A's mouse works at once.
7. Hold Shift and a mouse button on A while moving from A to S, then move the mouse on S. Nothing stays pressed on S.
8. On a side of A with no computer, push A's mouse to that edge: nothing changes. Push again on the side facing S: it switches on the first push.
9. S, A and B adjacent: A pushes to the edge facing B in one motion; type; drive back to A.
10. While A operates B, B's mouse touches its own edge facing S in one motion. The cursor appears on S and B controls it; anything A held on B is released.
11. S drives the cursor from S across A towards B. A never takes over when the cursor crosses its edge.
12. Asymmetric layout where the computer behind the entry side is not A: A still gets home through the side opposite its entry side.
13. While A operates S, move S's own mouse to an edge with a neighbour: S takes control there, its cursor is hidden and frozen, and both motion and keys reach the neighbour. With a switch delay set, resting the mouse at the edge still switches when the delay is over.
14. While A controls B, press a switch hotkey on S: the hotkey acts, A is released, S is usable again or relays as its position requires, and S can get back to itself.
15. While A operates S, B's mouse touches an edge with a neighbour; B controls it and S works locally again.
16. Switch delay on, double tap on: takeovers from a secondary respect both, and holding the mouse at the edge switches once when the delay is over. With the feature on and off, a locked corner on the cursor computer stops forward control the same way.
17. "Lock to computer" on: no takeover until it is off.
18. A takes over S, holds a key on S, then the operator of S moves the mouse: control returns to S and the key is released.
19. Lock the session on a secondary while it controls another computer; unlock and continue.
20. Sleep a secondary while it is the controller; S works locally again; wake it.
21. Pull the network cable while A controls B and while A controls S, with the heartbeat setting on and off: each side recovers within about 10 seconds and nothing stays pressed.
22. Start the screen saver on S while a secondary controls another computer; confirm the cursor is on S and nothing jumps back when it ends.
23. Change the layout while a secondary is the controller; nothing stays pressed.
24. Run with a 1.8 secondary in the layout; it never takes over.
25. Check CPU use and input latency against today's forward control.

## 12. Open assumptions

1. On Windows a secondary in service mode can install the low-level hooks, and posting `DESKFLOW_MSG_SWITCH` to running desk threads installs them.
2. A one-pixel jump zone is a reliable takeover signal, with the leave-before-next rule and the one-pixel placement.
3. On macOS a secondary has the permissions needed for the tap, own-injected events carry this process id, and reading raw deltas works in the client process.
4. Six seconds is fast enough to notice a dead link, and the heartbeat option sent to 1.9 clients does not disturb 1.8 clients.
5. On Windows an injected key is or is not reported as pressed by polling; the hold invariant must hold either way.
6. Key mapping is correct in the new direction, and the extra hop before a switch is not noticeable.
7. The fake platform can emit `LocalEdgeHit` and `LocalInputActivity`; if it cannot, the fixture task adds the helpers.
8. `PrimaryClient::enter` used while the cursor is elsewhere puts S back into local operation without moving the shared cursor; to be confirmed on a real machine in checklist steps 13 to 15.
