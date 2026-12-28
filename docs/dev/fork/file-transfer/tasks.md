# Tasks: Cross-computer file transfer (drop window)

Gate level: L3. Required evidence:
- [ ] Key-path unit tests pass
- [ ] Integration tests with real proxy classes over in-memory streams pass
- [ ] Manual checklist (design.md section 15) done on Windows and macOS, with latency numbers
- [ ] Compatibility check: stock 1.8 and 1.9 peers still connect
- [ ] Fork CI green

Legend: RC = reverse control (protocol 1.9). Tasks marked **after RC** edit files that
RC also edits and merge after RC. All others are independent. Every task: build the
affected target and run its own test. Each task is sized for 40 minutes or less.

## Group A: file handling (independent)
- [ ] A1 Shared test stream: move `MemoryStream` out of the anonymous namespace of
  `ClipboardChunksTests.cpp` into a shared unittest header. Files:
  `src/unittests/shared/MemoryStream.h` (new), `src/unittests/deskflow/ClipboardChunksTests.cpp`.
  Deps: none. Verify: existing test passes.
- [ ] A2 File name sanitising, rules 1 to 4. Files: `src/lib/deskflow/filetransfer/FileNames.h/.cpp`,
  `CMakeLists.txt` (new), `src/unittests/deskflow/FileNamesTests.cpp` (register in
  `src/unittests/deskflow/CMakeLists.txt`). Deps: A1. Verify: `FileNamesTests`.
- [ ] A3 File name sanitising, rules 5 to 7 (reserved names incl. CONIN$/CONOUT$ and
  `COM1 .txt`, truncation then re-trim, collision suffix). Files: same. Deps: A2.
- [ ] A4 File name edge cases: long name whose truncation ends in a dot; normal name
  starting with dot or underscore stays as is. Files: `FileNamesTests.cpp`. Deps: A3.
- [ ] A5 Codec for FTOF, FTAR, FTCL, FTLQ, FSWP, FTAU. Files: `FileMessages.h/.cpp`.
  Deps: A1. Done when: round trip; size above 4 GB with `uint32_t` fields; string over
  1 MB throws. Verify: `FileMessagesTests`.
- [ ] A6 Codec for FTLI: count-prefixed names read one at a time in a loop; at most 64
  names of at most 255 bytes each; above either limit is a bad message. Files: same.
  Deps: A5. Done when: 64 names and a name containing a comma round trip; 65 names or
  a 256-byte name is rejected. Verify: `FileMessagesTests`.
- [ ] A7 Codec for FTCH, FTAK, FTEN, FTDN with `readExact`. Files: same. Deps: A6. Done
  when: body of any length up to 8192 round trips; digest not 32 bytes is rejected.
  Verify: `FileMessagesTests`.
- [ ] A8 Sender credit rule with a pluggable source, default credit 16. Files:
  `FileSender.h/.cpp`. Deps: A7. Done when: never more than `credit` ahead; stops on
  lower credit, resumes on higher. Verify: `FileSenderTests`.
- [ ] A9 Sender idle timeout and cancel. Files: `FileSender.cpp`. Deps: A8. Done when:
  30 s without ack or window update cancels with reason 2. Verify: `FileSenderTests`
  with a fake clock.
- [ ] A10 Receiver state machine with a pluggable sink. Files: `FileReceiver.h/.cpp`.
  Deps: A3, A7. Done when: offer to landed driven by messages; final name chosen at
  rename. Verify: `FileReceiverTests`.
- [ ] A11 Receiver faults: bad digest, overrun by one byte, cancel, write error.
  Files: `FileReceiver.cpp`. Deps: A10. Verify: `FileReceiverTests`.
- [ ] A12 Receiver window control: credit to 0 and back; chunks already in flight when
  the credit drops are still written; idle timer suspended while credit is 0; FTAU
  heartbeat every 10 s while credit is 0. Files: `FileReceiver.cpp`. Deps: A11.
  Verify: `FileReceiverTests`.
- [ ] A13 Credit-0 cap: 5 minutes at credit 0 fails as "disk stuck" (temp file
  deleted, status 2). Files: `FileReceiver.cpp`. Deps: A12. Verify: `FileReceiverTests`
  with a fake clock.
- [ ] A14 Receiver idle timeout and late messages: 30 s idle removes the temp file and
  sends status 4; a late chunk, a late ack or a window update for an unknown id is
  discarded. Files: `FileReceiver.cpp`. Deps: A13. Verify: `FileReceiverTests`.
- [ ] A15 Worker thread with a queued Qt signal hand-off, no `addEvent` from the worker.
  Files: `FileSender.cpp`, `FileReceiver.cpp`. Deps: A9, A14. Verify: `FileSenderTests`
  with a slow source.

## Group B: local IPC (independent)
- [ ] B1 Per-socket partial buffer, dropped on disconnect. Files:
  `src/lib/deskflow/ipc/IpcServer.cpp/.h`. Deps: none. Done when: a split message is
  handled once; a leftover without newline is dropped on disconnect. Verify: new
  `IpcServerTests`.
- [ ] B2 Bounded queue: file and pause messages never queue; others capped at 16. Files:
  `IpcServer.cpp`. Deps: B1. Verify: `IpcServerTests`.
- [ ] B3 GUI-side encoder (base64url without padding) and client send functions. Files:
  `src/lib/gui/ipc/CoreIpcClient.h/.cpp`. Deps: none. Verify: `CoreIpcClientTests`.
- [ ] B4 Core-side decoder and commands `fileSettings`, `fileSend`, `fileCancel`,
  `fileTargetsRequest`, `fileReceiveReply`, `switchPause`; each refused unless the
  connection has handshaken. Files: `CoreIpcServer.h/.cpp`. Deps: B1, B3.
  Verify: `IpcServerTests`.

## Group C: settings (independent)
- [ ] C1 Keys and defaults: `enabled` off, the other four. Files:
  `src/lib/common/Settings.h/.cpp`. Deps: none. Verify: extend `SettingsTests`.
- [ ] C2 `FileSettings` value type in core and "all off until pushed" behaviour. Files:
  `src/lib/deskflow/filetransfer/FileSettings.h/.cpp`. Deps: B4. Verify: `FileSettingsTests`.

## Group D: pause state in Server (after RC; Server.cpp is shared with RC)
- [ ] D0a Test fixture, part 1: a fake primary computer for `Server` (shape, jump zone,
  lock state). Files: `src/unittests/server/ServerFixture.h/.cpp` (new),
  `src/unittests/server/CMakeLists.txt`. Deps: none. Verify: `ServerTests` builds with it.
- [ ] D0b Test fixture, part 2: a fake secondary client proxy and a `Server` built from
  both fakes. Files: same. Deps: D0a. Verify: `ServerTests` builds and runs one case.
- [ ] D1 `m_switchPaused`, `isSwitchPaused()`, lease timer; gate `isSwitchOkay` and
  `getActivePrimarySides`. Files: `src/lib/server/Server.h/.cpp`. Deps: C2, D0b, RC.
  Verify: `ServerPauseTests`.
- [ ] D2 Gate `handleSwitchWaitTimeout`, `handleSwitchToComputerEvent`,
  `handleSwitchInDirectionEvent`, and `jumpToComputer` as a second gate. Files:
  `Server.cpp`. Deps: D1. Verify: `ServerPauseTests` for all five paths and for
  release after lease expiry.
- [ ] D3 Wire IPC `switchPause` on the primary role and FSWP per connection. FSWP is
  honoured regardless of the feature switch. Files: `Server.cpp`, `ClientProxy1_10.cpp`,
  `FileTransferManager`. Deps: D2, E3, F1. Verify: `ServerPauseTests` case "FSWP with
  the feature off still pauses".

## Group E: protocol (after RC)
- [ ] E1 Codes and version. Files: `ProtocolTypes.h/.cpp`, `ClientProxyUnknown.cpp`,
  `Client.cpp`. Deps: RC, A7. Done when: case 10 selects the new classes. Verify: proxy tests.
- [ ] E2 `ServerProxy1_10`: parse all 1.10 codes to full length, never fall back for
  them, discard file messages while off. Files: `src/lib/client/ServerProxy1_10.h/.cpp`,
  `src/lib/client/CMakeLists.txt`. Deps: E1. Verify: `ServerProxy1_10Tests`.
- [ ] E3 `ClientProxy1_10`: `bool parseMessage`, same rule; FSWP always dispatched.
  Files: `src/lib/server/ClientProxy1_10.h/.cpp`, `src/lib/server/CMakeLists.txt`.
  Deps: E1. Verify: `ClientProxy1_10Tests`.
- [ ] E4 Peer version accessor on the server proxy, set from the hello. Files:
  `ClientProxy1_0.h/.cpp`, `ClientProxyUnknown.cpp`. Deps: E1. Verify: `ClientProxyTests`.

## Group F: core managers
- [ ] F1 `src/lib/server/FileTransferManager.h/.cpp`, wired in `ServerApp.cpp`, without
  relay; with the feature off it answers FTLQ with an empty list and FTOF with result
  2. Deps: A15, C2, E3. Verify: `FileTransferManagerTests` with fake proxies.
- [ ] F2 `FileRelay.h/.cpp`: id rewrite, forward acks and window updates only. Files:
  `src/lib/server/FileRelay.h/.cpp`. Deps: F1. Verify: `FileRelayTests`. **after RC**
- [ ] F3 Relay failure paths: offline or below-1.10 target; either peer disconnecting.
  Files: `FileRelay.cpp`. Deps: F2. Verify: `FileRelayTests`.
- [ ] F4 `src/lib/client/FileTransferManager.h/.cpp`, wired in `ClientApp.cpp`. Deps: F1.
  **after RC** for ClientApp.
- [ ] F5 Ask policy with 30 s timeout and free-space check. Files: client manager.
  Deps: F4. Verify: manager tests.
- [ ] F6 Target list with `edges`, only peers at 1.10 or later. Files: both managers.
  Deps: E4, F4. Verify: manager tests.

## Group G: integration tests (after RC)
- [ ] G1 End to end over memory streams with real proxies; corrupted chunk. Deps: F1,
  F4, E2, E3. Verify: `FileTransferIntegrationTests`.
- [ ] G2 Cancel then late chunk, late ack and late window update; window to 0 and back.
  Files: same test. Deps: G1.
- [ ] G3 Relay with destination disconnecting; three endpoints end to end. Deps: F3, G1.
- [ ] G4 Feature off: every 1.10 code consumed to exact length, stream stays in sync;
  FSWP still pauses; FTLQ gets an empty list, FTOF gets result 2. Files:
  `ServerProxy1_10Tests`, `ClientProxy1_10Tests`. Deps: E2, E3, F1.
- [ ] G5 Mixed versions: 1.10 primary with 1.8 secondary; 1.10 secondary with 1.8 and
  with 1.9 primary. Deps: G1. Verify: integration tests.
- [ ] G6 File commands refused before the IPC handshake, accepted after; core ignores
  them until `fileSettings` arrives (service-mode switch evidence). Deps: B4, F1.
  Verify: `IpcServerTests`.

## Group H: GUI (independent of RC)
- [ ] H1 `FileTransferController`: encode commands, decode state, expose properties.
  Files: `src/lib/gui/core/FileTransferController.h/.cpp`. Deps: B3. Verify: `FileTransferControllerTests`.
- [ ] H2 Send settings after the `connected` signal (post-handshake), on settings
  change, on reconnect. Files: `src/lib/gui/core/CoreProcess.h/.cpp`. Deps: B3, C1.
  Verify: `CoreProcessTests`.
- [ ] H3 `DropWindow`: accept one local file, target buttons, progress view, cancel.
  Files: `src/lib/gui/widgets/DropWindow.h/.cpp`. Deps: H1. Verify: build, manual drop.
- [ ] H4 Placement function: inset from the monitor under the cursor, 96 px, 192 px on
  sides with a neighbour. Files: `DropWindow.cpp`. Deps: H3. Verify: `DropWindowPlacementTests`.
- [ ] H5 Pause lifecycle: pause on show, renew every 10 s, release on hide and on send;
  hide on send. Files: `FileTransferController.cpp`, `DropWindow.cpp`. Deps: H3, D3.
- [ ] H6 Tray entry and routing. Files: `MainWindow.h/.cpp`, `CoreProcess.cpp`. Deps: H5.
- [ ] H7 Notifications on completion and on receive. Files: `MainWindow.cpp`. Deps: F4, H6.
- [ ] H8 Settings tab. Files: `SettingsDialog.cpp/.ui`. Deps: C1.
- [ ] H9 Flip the default of `fileTransfer/enabled` to on. Files: `Settings.cpp`. Deps:
  H8 and all of H landed in the same batch.

## Parallelism and order
- Parallel from day one: A, B, C, D0a, H1, H2. H3 and H4 follow H1.
- Serial chains: A1 then A2 to A15; B1 then B2 then B4; E1 then E2 to E4; D0a then D0b
  then D1 then D2 then D3; F1 then F2 to F6; G after E, D, F.
- Merge plan into dev:
  1. Groups A, B, C, D0a, D0b, H1 to H4 (no protocol change; default off).
  2. After RC merges: E, D1 to D3, F, G (channel complete; manual steps 1 to 5, 7 to
     11, 14 to 16, 18).
  3. H5 to H9 (drop window complete; steps 2, 6, 12, 13, 17). Default turns on only here.
- Done for every task: own tests pass, warning-free build, new files in CMake, no change
  outside listed files.
