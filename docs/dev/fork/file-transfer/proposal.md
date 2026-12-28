# Proposal: Cross-computer file transfer (drop window)

Fork issue: #3. Decision date: 2026-12-29. Revision 3 (final).
Protocol minor version: 1.10.

## Goal
Let the user drag one file from the file manager into a small drop window and send it
to any other computer in the layout. The file lands in that computer's receive folder,
with progress, cancel and an integrity check.

## In scope (v1)
- Windows and macOS; both directions; every computer runs this fork's build.
- One regular file per transfer, any size. Progress, cancel, integrity check, no
  overwrite on name collision. Receive folder is fixed per computer.
- Computer-to-computer transfers are relayed through the primary (server) computer.
- Default: accept automatically and notify after the file lands. A setting switches to
  "ask every time".
- Protocol 1.10: ask-then-send handshake, chunks, acknowledgements, window updates,
  cancel, idle timeouts, errors.
- Edge-switch pause while the drop window is shown.

## Out of scope (later versions)
Multiple files, folders, resumable transfers, direct client-to-client connections,
Linux, system-wide "file drag in progress" detection, a global hotkey for the window,
per-user access control on the local IPC.

## Gate level: L3
This adds messages to the cross-computer protocol and a new flag on the primary's
switch decision. Both are cross-module protocol changes under the gate rules.
Required evidence: key-path unit tests, integration tests with real proxy classes over
in-memory streams, manual end-to-end on real Windows and macOS machines with numeric
input-latency results, and a check that unmodified 1.8 and 1.9 peers still connect.

## Acceptance criteria (matches issue #3)
1. Drag one file from Explorer or Finder into the drop window, pick a target, the file
   arrives in the target's receive folder byte-identical (SHA-256 equal).
2. A same-named file already in the folder is never overwritten; the new file gets a
   numeric suffix. The sender is told the final name.
3. Progress and a working cancel button are visible on the sender.
4. A corrupted, cancelled, stalled or interrupted transfer leaves no partial file with
   the final name, and both ends report it.
5. File dropped on computer B for computer C arrives via the primary computer.
6. Dragging to the window never triggers a computer switch while the window is shown:
   not at an edge, not by the switch delay, not by either kind of switch hotkey.
7. On the primary, a stock 1.8 client still connects and works for keyboard and mouse.
8. Disabling the feature in settings hides the window and sends nothing, and the core
   ignores every file message. The request to pause switching still works.
9. During a direct transfer, extra keyboard and mouse latency is at most 20 ms on a
   100 Mbit/s wired LAN and at most 80 ms on a 20 Mbit/s wireless link. During a
   transfer relayed through the primary the limits are 40 ms and 160 ms.

## Phases
1. Transfer channel: pick a file with a button, send primary to secondary. No drag yet.
2. Drop window, tray entry, switch pause.
3. Progress, cancel, timeouts, notifications, settings page.
4. Relay between two secondary computers.
5. Thumbnail layout inside the window (drop onto a computer's cell).

## Rollback and defaults
- The switch, the size limit, the ask policy and the receive folder are set in the GUI
  and pushed to the core over the local IPC. Until the GUI has pushed them the core
  behaves as if the feature were off. That is what makes it safe to default on.
- Default of `fileTransfer/enabled`: off until the batch that lands the GUI lands, and
  that same batch changes the default to on. Batches before it run with the default off.
- Turning the setting off hides the tray entry and the window, stops local sends, and
  makes the core parse and discard every file message. The protocol version stays at
  1.10 after release; it is not rolled back, because peers negotiate per connection.

## Known gap
The local IPC has no authentication. In Windows service mode another local process can
still change the receive folder or answer "receive?" for the user. Closing this needs
per-user access control on the local pipe and is left for a later version.

## Dependency
Reverse control takes protocol 1.9 and edits the same shared files. This feature's
proxy classes extend the 1.9 classes, so its proxy work merges after 1.9. File handling,
name sanitising and the receive logic do not depend on 1.9 and can be built first.
