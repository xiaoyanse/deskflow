# Bidirectional Control: Tasks

Size: every task is under 40 minutes. Each lists files, dependencies, acceptance check and how it
is verified. "Unit" means a headless Qt Test added in the same task. The implementer commits
nothing; the resident teammate commits per the plan in section 9. The contract for every signature
and rule is in `design.md` sections 3 to 6 and 10.

## 1. Protocol and settings (group A)

| ID | Task | Files | Depends | Acceptance | Verify |
|---|---|---|---|---|---|
| A1 | Document the 1.9 messages including the `NoDirection` meaning of `UEDG` | `docs/dev/protocol_reference.md` | none | Table lists every code, direction, payload and the validation rule | Review |
| A2 | Setting `core/bidirectionalControl`, checkbox in the server settings dialog | `src/lib/common/Settings.h`, `Settings.cpp`, `src/lib/gui/dialogs/SettingsDialog.h`, `SettingsDialog.cpp`, `SettingsDialog.ui` | none (key landed on feature/bidir-settings) | Default false; toggle persists and restarts the core | Unit in `SettingsTests.cpp`; manual with GUI |

## 2. Shared abstraction (group B)

| ID | Task | Files | Depends | Acceptance | Verify |
|---|---|---|---|---|---|
| B1 | `LocalMode`, `IPlatformComputer::setLocalMode`, empty implementations in all platform classes | landed on feature/bidir-platform | none | Builds on all platforms | Build |
| B2 | `Computer::setLocalMode`, `localMode`, role- and mode-dependent `getJumpZoneSize` | landed on feature/bidir-platform | B1 | Primary always returns the platform value | Unit on the branch |
| B3 | Edge test `EdgeZoneShape`, `EdgeZoneHit`, `getEdgeZoneHit`; events renamed to `LocalEdgeHit` and `LocalInputActivity` | landed on feature/bidir-edge | none | No old event name remains | Unit on the branch |
| B4 | `Computer::releaseAllInput` and `holdInjectedKeys`; `KeyState::updateKeyState` keeps the four tables while held and aligns the counts on release | `src/lib/deskflow/Computer.h`, `Computer.cpp`, `KeyState.h`, `KeyState.cpp` | B1 | Code change only; its behaviour is verified by T12 | Build |
| B5 | `KeyState` test double in the unit tests, with the server-key to local-key map and a refresh that polls | `src/unittests/deskflow/FakeKeyState.h`, `FakeKeyState.cpp`, `KeyStateHoldTests.cpp` (new), `src/unittests/deskflow/CMakeLists.txt` | none | The double builds and its poll result can be set | Unit |

## 3. Server (group C)

Every C task from C3 on is verified on the fixture of T2. T2 must have landed before its verification step. `Server` is a concrete class: there is no stand-in for it.

| ID | Task | Files | Depends | Acceptance | Verify |
|---|---|---|---|---|---|
| C1 | Protocol codes and version, `Server` entry points with empty bodies, `ClientProxy1_9`, case 9 | landed on feature/bidir-proto | none | Builds; no behaviour change | CI on the branch |
| C2 | `EdgeSwitchArbiter`: one slot per computer with two time settings (switch delay, double-tap window); delay started only when none runs or the side changed; second tap only after a leave message, switching at once inside the window also while a delay runs; with both on, a resting mouse switches once at the end of the delay; leave cancels the delay and keeps the arming; freshness rule on timeout for secondary sources only; lock refuses hits and timeouts; cancel, clear | `src/lib/server/EdgeSwitchArbiter.h`, `EdgeSwitchArbiter.cpp` (new), `src/unittests/server/EdgeSwitchArbiterTests.cpp` (new), `src/unittests/server/CMakeLists.txt` | none | Every rule above has a case, including the two settings both being applied | Unit |
| C3 | `onUpstreamEdgeHit`: validation, E1, E2, E3, guards, for a secondary and for S as the hit source; S's own edge while the cursor is elsewhere is fed here, makes S run its own leave, and does not update the cursor position record | `src/lib/server/Server.cpp`, `ClientProxy1_9.cpp` | C1, C2, B2; verified after T2 | Rows E1 to E3 hold from both kinds of source; a hit from the controller is ignored | Unit: T3, T4 |
| C4 | Entry record, M1 home, M2 with delay and double tap from the slot of the controller when the feature is on, corner lock still judged on the cursor computer, unchanged when off; `avoidJumpZone` for every computer | `src/lib/server/Server.cpp` | C3; verified after T2 | Rows M1 and M2 hold with an asymmetric layout; a locked corner on the cursor computer gives the same result with the feature on and off | Unit: T6 |
| C5 | `endControl`, `settlePrimary`, `onClientRemoved` in both `removeClient` and `removeOldClient`, T4, T5, T6, T7, tracked buttons, slot cleared on removal | `src/lib/server/Server.cpp` | C3, C2; verified after T2 | Rows T4 to T7 hold from every removal path including the close timeout; after any row S is in the mode that matches cursor and controller; a reconnect starts with an empty slot | Unit: T7, T8 |
| C6 | Keep-alive pin: `ClientProxy1_9` overrides both `setHeartbeatRate` and `resetHeartbeatRate` to 3 s with death after two misses; the server sends `kOptionHeartbeat` 2000 to it, passing the switch in (`core/bidirectionalControl` on only) | `src/lib/server/ClientProxy1_9.h`, `ClientProxy1_9.cpp`, `Server.cpp` | C1; verified after T2 | The values handed to the timers are the same after the options were set and after they were reset: 3 s with two misses on the server, 2 s on the client; a 1.8 client gets today's options; with the switch off the pin does not apply | Unit: T9. Real timing in G3 |
| C7 | Primary client: local injection with the language field passed on, Suppress, `releaseAllInput`, hold | `src/lib/server/PrimaryClient.h`, `PrimaryClient.cpp` | B4; verified after T2 | Keys, buttons, wheel and motion reach the platform; the language reaches `fakeKeyDown` and `fakeKeyRepeat` | Unit: T11 |
| C8 | Remaining entry points: controller check, button tracking, motion on S | `src/lib/server/Server.cpp` | C4, C7; verified after T2 | Input from a non-controller is ignored | Unit: T3, T6 |
| C9 | Fill the entry-point bodies left empty by C1 | same files as C3 to C8 | C3 to C8 | No empty body remains | Build |

## 4. Client (group D)

| ID | Task | Files | Depends | Acceptance | Verify |
|---|---|---|---|---|---|
| D1 | `ServerProxy1_9` senders and `UCTL` parsing; case 9 in `Client::setupComputer` | landed on feature/bidir-proto | none | Wire bytes match the formats | Unit in `src/unittests/client/ServerProxyTests.cpp` |
| D2 | Off after the handshake; mode on each `UCTL`; key-state reset on return to Watch | `src/lib/client/Client.h`, `Client.cpp` | D1, B2 | Platform receives the mode; nothing is sent in Off | Unit |
| D3 | Send rule: hit on entering, no-side hit on leaving, next hit only after leaving, 100 ms for the first second then back-off to 2000 ms; remembers the last hit | `src/lib/client/Client.cpp`, `src/unittests/client/ClientEdgeSendTests.cpp` (new) | D2, B3 | Sequences of enter, stay, leave, re-enter produce the expected messages | Unit |
| D4 | Forward platform events as `U*` | `src/lib/client/Client.cpp` | D3 | Each platform event produces one message with the same values | Unit |
| D5 | Return to Watch: on `UCTL 0`, at once, put the cursor one pixel inside the remembered hit; a following `CINN` moves it again to its own position | `src/lib/client/Client.cpp`, `src/unittests/client/ClientEdgeSendTests.cpp` | D2, D3 | The point is inside the screen and outside the zone on each of the four sides | Unit |

## 5. Platform (group E)

| ID | Task | Files | Depends | Acceptance | Verify |
|---|---|---|---|---|---|
| E1 | Windows: load hooks on first Watch whatever `core/useHooks` says; zone and mode after `init`; post `DESKFLOW_MSG_SWITCH` to every desk thread | `src/lib/platform/MSWindowsComputer.cpp`, `MSWindowsDesks.cpp` | B1, D2 | A desktop-mode client reports edge hits | Real machine |
| E2 | Windows: injected events are exempt only in Suppress or when the local mode is not Off; the fake-input marker key is recognised before the exemption. Changes behaviour with the feature off if landed alone, so it merges with the other platform tasks | `src/lib/platform/MSWindowsHook.h`, `MSWindowsHook.cpp` | none; merges in wave 3 | With the feature off, injected input is eaten in relay mode and takes part in the edge check in watch mode, as today; `fakeInputBegin` and `fakeInputEnd` still work | Real machine |
| E3 | Windows: Suppress hook mode | `src/lib/platform/MSWindowsHook.h`, `MSWindowsHook.cpp` | E1 | Physical input on S is dropped and reported once per event | Real machine |
| E4 | Windows: route secondary hook messages; `deskEnter` and `deskLeave` branch on mode; Relay enter and leave | `src/lib/platform/MSWindowsComputer.cpp`, `MSWindowsDesks.cpp` | E1 | Cursor hidden and centred in Relay | Real machine |
| E5 | macOS: single callback by mode, atomic mode, thread rules | `src/lib/platform/OSXComputer.h`, `OSXComputer.mm` | B1 | Watch passes through, Relay consumes, no data race warnings | Real machine |
| E6 | macOS: own-process filter in every mode except Off; Relay warps to centre | `src/lib/platform/OSXComputer.mm` | E5 | No echo of injected input | Real machine |

Delivery review notes (2026-12-29):
- E5: the design says the tap thread no longer reads the local online state; the implementation still reads it, but as an atomic value.
- E6: whether the cursor is visible in Watch mode while the secondary is offline is left to the real-machine checklist to confirm.

## 6. Test foundation (group T)

`Server` cannot be replaced by a stand-in, so tests run on the real `Server` over the fake platform landed on `feature/bidir-fake`. T1 and T2 build the fixture and are serial. From T3 on every task has its own source file, so they run in parallel; each starts only when T2 and the server task it covers have landed. The unit tests are in `src/unittests/server/` unless stated.

| ID | Task | Files | Depends | Acceptance | Verify |
|---|---|---|---|---|---|
| T1 | Streams and helpers: two-way in-memory stream (a proxy sends `QInfo` on construction, so a shape must be fed back), write and re-post helpers, event loop driver, `AppUtil` stand-in | `src/unittests/server/FakeStreams.h`, `FakeStreams.cpp`, `FakeAppUtil.h` (new), `CMakeLists.txt` | C1, feature/bidir-fake merged | Bytes written on one side can be read on the other; the driver dispatches pending events | Unit |
| T2 | Fixture and smoke test: real `EventQueue`, `Computer`, `PrimaryClient`, `Server`, a `ServerConfig` layout with S, A and B, two `ClientProxy1_9` on the streams; add helpers on the fake platform if it cannot emit `LocalEdgeHit` or `LocalInputActivity`; a helper that reads back the mode of S's fake platform | `src/unittests/server/RealServerFixture.h`, `RealServerFixture.cpp`, `ServerSmokeTests.cpp` (new) | T1 | S motion at the edge produces `CINN` on A; the shapes of A and B are not zero | Unit |
| T3 | Edge hits, part 1: E1 from an idle secondary, from the cursor computer, from S while the cursor is elsewhere; one hit moves the cursor straight to the neighbour; input from a non-controller is ignored | `ServerEdgeHitTests1.cpp` (new) | T2, C3, C8 | Rows E1. After S's own hit with the cursor elsewhere, the fake platform of S is in relay and the cursor position recorded for the other computer is unchanged | Unit |
| T4 | Edge hits, part 2: E2 with no neighbour, unconnected neighbour and locked leaves another slot intact; E3; controller's own and stale hits ignored; invalid fields dropped | `ServerEdgeHitTests2.cpp` (new) | T2, C3 | Rows E2, E3 | Unit |
| T5 | Arbiter through the real `Server`: no restart on a repeated hit, restart on a new side, for a secondary source the timeout needs a fresh hit also after a lost leave message and after back-off, for S's own hit the timeout switches when it fires, double tap with and without a delay at the same time, leave keeps the arming, lock refuses the timeout, corner lock from the hit computer | `ServerArbiterTests.cpp` (new) | T2, C3, C2 | Each arbiter rule of design section 3, with and without the freshness rule by source | Unit |
| T6 | Motion: M1 with an asymmetric layout; M2 through the slot with the feature on and through `isSwitchOkay` with it off, same result for a locked corner on the cursor computer; M2 clamped with no neighbour; M2 locked with an upstream mouse button held; with the feature on and double tap enabled, forward control switches away on the second push, and the delay wait is cancelled when the cursor leaves the edge | `ServerMotionTests.cpp` (new) | T2, C4, C8 | Rows M1, M2 and the extra branches; the corner lock does not depend on the feature setting | Unit |
| T7 | Session end, part 1: T4 with keys and a button held (order of release calls only), T6 hotkey with the cursor sent to another computer and with it kept on S, T7 screen saver start and end | `ServerSessionEndTests1.cpp` (new) | T2, C5, C7 | Rows T4, T6, T7. After the hotkey the fake platform of S is back in the local mode when the cursor went away, and in relay when S still controls | Unit |
| T8 | Session end, part 2: T5 from every removal path including the close timeout, with the cursor on a secondary and on S; a secondary taking over the forward control of S; slot cleared on removal and on reconnect under the same name | `ServerSessionEndTests2.cpp` (new) | T2, C5 | Row T5 and the empty slot. After the takeover of S's forward control the fake platform of S is back in the local mode | Unit |
| T9 | Keep-alive: asserts the values handed to the timers on both ends, after the options were set and again after they were reset, and that a 1.8 client gets today's options. No real waiting | `ServerKeepAliveTests.cpp` (new) | T2, C6 | 3 s with two misses on the server, 2 s on the client, both times | Unit |
| T10 | Client: send rule with fast phase and back-off; return-to-Watch point on four sides; `CINN` position wins after home | `src/unittests/client/ClientEdgeSendTests.cpp` | D3, D5 | As specified | Unit |
| T11 | Injection: an upstream key with a language reaches `fakeKeyDown` and `fakeKeyRepeat`; `releaseAllInput` is called in `endControl` | `ServerInjectionTests.cpp` (new) | T2, C7, C8 | Language and release call observed | Unit |
| T12 | Injected-key hold on the `KeyState` double: a refresh during hold keeps the four tables; release aligns the counts | `src/unittests/deskflow/KeyStateHoldTests.cpp` | B4, B5 | Invariant of design section 5 | Unit |

## 7. Real-machine pass (group G)

| ID | Task | Files | Depends | Acceptance | Verify |
|---|---|---|---|---|---|
| G1 | Phase 1: checklist steps 1 to 8 | none | all of the above | All pass on Windows and macOS; a note per step | Design section 11 |
| G2 | Phase 2: steps 9 to 15, including the state of S in steps 13 and 14 | none | G1 | All pass | Checklist |
| G3 | Edge cases: steps 16 to 24, including the corner lock of step 16 and the dead-link timing of step 21 | none | G2 | All pass | Checklist |
| G4 | Performance: step 25 | none | G2 | No visible lag; CPU close to forward control | Checklist |

## 8. Parallelism

- The fixture is the gate: T1, then T2. C3 to C8 can be written before T2 but cannot be verified before it.
- One owner per file at a time: `Server.cpp` (C3 to C6, C8, C9), `Client.cpp` (D2 to D5), `MSWindowsComputer.cpp` (E1, E4), `ClientEdgeSendTests.cpp` (D3, D5, T10).
- Server test tasks use one source file each, so T3 to T9 and T11 run in parallel.
- Independent streams that can run at once: A, B4, B5, C2, C6, C7, D3, E5.
- Serial inside a stream: C3, C4, then C8, C5, C9. D2, D3, then D4 and D5, then T10.

## 9. Merge plan

One pull request per wave, each green on Fork CI before the next:
1. Landed branches merged in their own order (settings, edge, platform, proto, fake), then A1, A2, B4, B5, T12, C2. No behaviour change; default stays off.
2. Fixture, client rules and server logic: T1, T2, D2 to D5, C3 to C9, T3 to T11. Default stays off.
3. Platforms: E1 to E6, E2 among them. Default stays off.
4. Acceptance record for G1 to G4 attached to Issue #2. The default is flipped to on only by a separate decision.
