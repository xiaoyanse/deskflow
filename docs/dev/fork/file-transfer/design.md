# Design: Cross-computer file transfer (drop window)

Protocol 1.10. Fork issue: #3. Revision 6 (final). Paths are relative to the repository root.

## 1. Architecture
- The window lives in the GUI process; the transfer lives in the core process. Only
  core holds the encrypted links (src/lib/net/SecureSocket.cpp) and the computer list
  (src/lib/server/Server.cpp:326).
- GUI to core: the existing named-pipe IPC (src/lib/gui/ipc/IpcClient.cpp,
  src/lib/deskflow/ipc/IpcServer.cpp). Control messages and the feature settings travel
  there. File bytes never do.
- Core components: `FileTransferManager` (both roles: owns transfers and settings),
  `FileSender`, `FileReceiver`, and on the primary only `FileRelay`.

## 2. Data flow (sender A to target B)
1. GUI: user drops a file, clicks a target. GUI sends `fileSend=` + base64url(JSON
   `{target, path}`) to core. The window hides and the switch pause is released at once.
2. A core: checks the file is regular and under the limit, sends an offer to B (through
   the primary if A is a secondary computer).
3. B core: checks size, ask policy and free disk space, reserves a temp file in the
   receive folder, replies accept with an initial credit, or a reject.
4. A streams chunks within the credit. B writes, hashes, and acknowledges each chunk.
   Either side may change the credit with a window update.
5. A sends its computed digest at the end. B compares, picks the final name at that
   moment, renames, and reports the final name. Both GUIs show the result.

## 3. Protocol messages (1.10)
Format tool: integers of 1, 2 or 4 bytes in a fixed byte order, length-prefixed
strings, integer vectors (src/lib/deskflow/ProtocolUtil.cpp:143-201, :26-41, :466-478).
There is no raw-byte format and no 8-byte integer. Hard limit on a string: 1 MB
(ProtocolTypes.h:140). All multi-byte fields are `uint32_t`/`uint16_t` on both ends.

| Code | Direction | Fields | Meaning |
|---|---|---|---|
| FTOF | sender to receiver | id %4i, sizeHi %4i, sizeLo %4i, name %s | Offer. Name is sanitised UTF-8, max 255 bytes. |
| FTAR | receiver to sender | id %4i, result %1i, credit %2i | 0 accept, 1 busy, 2 denied or offline, 3 too large, 4 no space, 5 ask timed out. |
| FTCH | sender to receiver | id %4i, index %4i, length %2i, then exactly `length` raw bytes | One chunk, at most 8192 bytes. |
| FTAK | receiver to sender | id %4i, index %4i | Chunk received and written. |
| FTAU | receiver to sender | id %4i, credit %2i | Window update; may be sent at any time, credit may be 0. |
| FTEN | sender to receiver | id %4i, chunks %4i, digest %1I | End of data; digest must be exactly 32 bytes. |
| FTDN | receiver to sender | id %4i, status %1i, finalName %s | Landed (0) or failed: 1 digest, 2 disk, 3 cancelled, 4 stalled, 5 peer gone. |
| FTCL | either | id %4i, reason %1i | Cancel: 0 user, 1 error, 2 stalled, 3 peer gone. |
| FTLQ | secondary to primary | none | Request target list. |
| FTLI | primary to secondary | count %2i, edges %1i, then `count` times name %s | Targets: peers negotiated at 1.10 or later. Edges: bitmask of this computer's sides that have a neighbour. |
| FTLX | primary to secondary | count %2i, edges %1i, cells %2i, then `cells` times (index %1i, column %1i, row %1i), then the names as FTLI has them | The list of FTLI with the place of each computer, in columns and rows from the primary. Peers negotiated at 1.11 only; a list with no place is FTLI. Column and row travel by 8 (0 to 16). The index is that of a name, or `count` for the computer that asked. |
| FSWP | secondary to primary | lease %2i | Pause edge switching for this connection; 0 releases. |

Rules:
- Id is a 4-byte value chosen by the sender per connection; 0 is invalid. Ids of
  finished transfers are not reused in one connection. One active transfer per
  connection and direction.
- Raw chunk body: the header is read with the format tool, then the body with a small
  `readExact` helper that loops on `stream->read`; written with `stream->write`.
- 64-bit file size travels as two 4-byte fields, high word first. Chunk count needs
  only 4 bytes (a 4-byte index covers 256 TiB of 8 KiB chunks).
- FTLI limits: at most 64 names, each at most 255 bytes. The reader takes the names one
  at a time in a loop, not as one concatenated string. A count above 64 or a longer name
  makes the message a bad message, which is discarded after it has been consumed.
- The list the primary sends names this computer too, first, unless the GUI of this
  computer asked: a secondary picks its target from that list. There is one edges
  byte for the whole list, so this computer is listed with the sides that have a
  neighbour and the GUI cannot centre on it alone. Known display deviation, to be
  settled with the drop window placement (decided 2026-12-30; the payload stays).
- Chunk 8 KiB, default credit 16, so at most 128 KiB in flight.
- The secondary sends a 4-byte no-op reply after every message it parses
  (src/lib/client/ServerProxy.cpp:200-214). Per chunk that is 8 bytes of body framing,
  12 bytes of header and 8 bytes of reply: 28 of 8192 bytes, about 0.3%.
- Legacy codes DFTR and DDRG (ProtocolTypes.cpp:47-48) are not reused.
- Every 1.10 code is parsed to its full length by both proxies. When the feature is
  off, the file messages are parsed and discarded. A 1.10 code is never passed to the
  parent class, because an unknown code makes the caller drain the stream in 4-byte
  steps (src/lib/server/ClientProxy1_0.cpp:124-133), which can end mid-message and drop
  the keyboard and mouse events that follow, or disconnect.
- With the feature off the peer is answered at once instead of waiting for a timeout:
  FTLQ gets an empty FTLI (count 0), FTOF gets FTAR result 2.
- FSWP is honoured whether or not the feature switch is on. The request is harmless
  and expires by itself within 30 seconds, and the switches on two computers may
  differ: with the primary's switch off, a user opening the drop window on a secondary
  would otherwise be switched away while dragging.

Parsing pattern (server side): `ClientProxy1_10` rewrites `parseMessage` and returns
`bool`, the form used by ClientProxy1_0.cpp:124-133 and :166-184; false means "unknown
code". `ClientProxy1_8` has no parser of its own. Client side:
`ServerProxy1_10::parseMessage` returns `ConnectionResult`, as ServerProxy1_8.cpp:35-69.

Version negotiation: `kProtocolMinorVersion` becomes 10 (ProtocolTypes.h:48); add case
10 in ClientProxyUnknown.cpp:142-182 and Client.cpp:476-488. Classes are
`ClientProxy1_10` : `ClientProxy1_9` and `ServerProxy1_10` : `ServerProxy1_9`.
Stock 1.8 and 1.9 peers keep working. The application version is bumped with it
(ProtocolTypes.h:45).

## 4. Streaming, backpressure, memory
- `TCPSocket::write` never blocks; it appends to a first-in, first-out unbounded output
  buffer under a mutex (src/lib/net/TCPSocket.cpp:138-167), and the encrypted socket
  reuses it (src/lib/net/SecureSocket.cpp:175-222). Backpressure comes from the sender.
- Sender rule: no more than `credit` chunks beyond the highest acknowledged index.
- Lowering the credit does not retract chunks already sent. The receiver must accept
  and write every chunk up to the credit that was in force when they were sent, and
  discards anything beyond it.
- Receiver: acknowledges after the chunk is written and hashed; sends FTAU to lower the
  credit to 0 while the disk is slow and to raise it again afterwards. The sender stops
  at once on a lower credit and resumes on a higher one.
- Disk I/O runs on a worker thread. The worker reports back only through a Qt signal on
  a QObject connected with `Qt::QueuedConnection`, the form used by
  src/lib/deskflow/ipc/CoreIpc.cpp:15-20. The worker never calls `addEvent` on the
  event queue: it writes its pending list without a lock (EventQueue.cpp:208-209).
- Memory per transfer, independent of file size. Receiver: up to 1 MB pulled from the
  socket per read round (TCPSocket.cpp:23, :316) plus the chunks in flight when the
  credit was lowered, 128 KiB at the default credit, so about 1.2 MB. Sender: the
  read-ahead buffer plus the socket output buffer, about 0.5 MB.

## 5. Timeouts and integrity
- Sender: 30 seconds without FTAK or FTAU for an active transfer: send FTCL reason 2,
  drop the transfer, report an error to the GUI.
- Receiver: 30 seconds without FTCH for an active transfer: delete the temp file, send
  FTDN status 4, report an error. While the receiver itself holds the credit at 0, its
  idle timer is suspended, so a slow disk cannot fail its own transfer. While the
  credit is 0 the receiver repeats FTAU (credit 0) every 10 seconds, which keeps the
  sender's timer from firing; the receiver's timer restarts when it raises the credit.
- The credit cannot stay at 0 for ever. If the receiver has held it at 0 for 5 minutes
  in total, the transfer fails as "disk stuck": temp file deleted, FTDN status 2,
  error reported to the GUI.
- A late chunk or ack, and an FTAU for an unknown or finished id, are parsed and
  discarded, never treated as a protocol error. The same holds on the relay.
- Ask policy: 30 seconds, then FTAR result 5.
- Peer disconnect: the primary relay tells the other end with FTCL reason 3 and FTDN
  status 5; each end cleans up its own transfer and temp file.
- Both sides compute SHA-256 while streaming. A digest that is not 32 bytes is rejected
  before it is used.
- The receiver counts bytes on the stream. One byte more than the declared size ends
  the transfer with FTCL reason 1.
- The final name only exists after a successful check and a non-overwriting rename.

## 6. File names
Applied on the sender (for the offer) and again on the receiver. On the receiver the
final name is chosen at rename time, after the digest check, so a collision created
while the transfer ran is still handled. The temp file is the only file during transfer.
1. Take the last path element only. The full path never leaves the sender.
2. Replace `/ \ : * ? " < > |` and control characters with `_`.
3. Replace Unicode format characters (category Cf, for example the right-to-left
   override) with `_`, so an extension cannot be faked.
4. Normalise to Unicode NFC.
5. Reserved Windows names (CON, PRN, AUX, NUL, COM1-9, LPT1-9, CONIN$, CONOUT$) get a
   `_` prefix. A name such as `COM1 .txt` is treated as reserved too.
6. Truncate to 180 bytes without splitting a character, then trim trailing dots and
   spaces again. A name that is empty after trimming becomes `unnamed`; a name that
  merely starts with a dot or underscore is left alone.
7. Collision: `name (1).ext` up to `name (9999).ext`, else fail with FTDN status 2.

## 7. Security
- Receive folder: set per computer and pushed by the GUI as an absolute path (section
  8). Core joins that folder with the sanitised name.
- No network message carries a path, and no local IPC command other than `fileSettings`
  carries a folder.
- Size limit: 64-bit, checked on the sender before the offer and on the receiver.
- Known gap: the local IPC has no authentication and allows any local user
  (IpcServer.cpp:34). The handshake on that channel is only a version-string
  comparison, which any local process can pass. The gate in section 8 therefore only
  stops accidental sends from programs that are not the GUI; it is not a security
  boundary. In service mode another local process can still change the receive folder
  or answer "receive?" on the user's behalf. Closing this needs per-user access control
  on the local pipe, which is a later item, not part of v1.
- What limits the damage in v1: send commands carry a path to read, never a path to
  write to; the core accepts regular files only; file commands are ignored while the
  feature is off; a pause of edge switching lasts at most 30 seconds.

## 8. Settings and local IPC
- The core does not read the switch, the limit, the ask policy or the receive folder
  from any settings file. It holds them in memory, all "off", until it receives
  `fileSettings=` + base64url(JSON `{enabled, receiveDir, askBeforeReceive, maxSizeMb}`)
  on a connection that has completed the handshake (the `hello` exchange,
  IpcServer.cpp:119-151). The same message on a connection that has not handshaken is
  ignored. This removes the service-mode settings problem: the core looks for settings
  in its own account's directory (src/lib/common/Settings.cpp:70-89).
- Channel (existing): after each core start the GUI creates a `CoreIpcClient` and
  connects to the core pipe (src/lib/gui/core/CoreProcess.cpp:446-486). On its
  `connected` signal (CoreProcess.cpp:473-475), which the client raises only after the
  handshake succeeded (src/lib/gui/ipc/IpcClient.cpp:178-191), the GUI sends the
  settings with `IpcClient::sendMessage` (IpcClient.h:56). It sends again when a
  settings key changes and after every reconnect. Both process modes use this channel.
  Core-to-GUI messages already enter the GUI through one handler
  (CoreProcess.cpp:627-664), which new commands join.
- A deployment without a GUI therefore runs with the feature off. This is the default
  that makes "default on" safe with respect to settings.
- Other messages: GUI to core `fileSend`, `fileCancel`, `fileTargetsRequest`,
  `fileReceiveReply`, `switchPause` (seconds, 0 releases). Core to GUI
  `fileTransferState`, `fileTargets`, `fileReceiveRequest`, `switchPauseState`.
- `fileTargets` may carry `places`, an array of `name`, `col`, `row` and `isSelf`:
  where each computer is, in columns and rows from the primary, at most 8 apart.
  The core leaves the key out while it knows no layout; the GUI reads a missing
  key or an invalid entry as no places. The entry with `isSelf` is no target.
- Encoding: `command=` + base64url without padding, so no `=` and no newline occur in
  the arguments (IpcServer.cpp:112, IpcClient.cpp:131).
- IPC fixes required: the server drops a read without a newline (IpcServer.cpp:72-76);
  add a per-socket partial buffer and throw it away on disconnect. The server queues
  messages while no client is connected (IpcServer.cpp:166-172); file and pause
  messages must not queue, and the queue is capped at 16 lines, keeping the newest
  per command.
- `CoreIpcServer::processCommand` only knows `stop` (CoreIpcServer.cpp:30-41). It gets
  one signal per command family, wired by the app objects to `FileTransferManager`.

## 9. Drop window
- A `QWidget` with `Qt::Tool`, frameless, always-on-top. It accepts exactly one local
  URL that is a regular file; the layout grid's internal drag format is rejected.
- Summon: tray menu entry (src/lib/gui/MainWindow.cpp:702-709). There is no system-wide
  hotkey in the GUI; existing shortcuts are window-scoped (MainWindow.cpp:1114-1123).
- Interaction: a drop shows the file name and one button per target. The window stays
  open after the drop and the switch stays paused, because the cursor is still needed
  to click a target. Clicking a target starts the send, hides the window at once and
  releases the pause, so the user can never be stranded away from the local computer.
- Auto-hide: 10 seconds without a drop, Escape, or hide from the tray. Hiding releases
  the switch pause.
- Position: on the monitor under the cursor, inset at least 96 px from that monitor's
  four edges, not from the bounding rectangle of all monitors. Sides with a neighbour
  (the `edges` bits from FTLI, or the layout on the primary) get a larger inset,
  192 px, and are avoided as anchor sides; the window is anchored to a side without a
  neighbour, nearest the cursor, or centred if every side has one.
- Platform notes (to verify): on macOS a window from another app is not visible over a
  full-screen space unless the app is activated; always-on-top is not honoured by
  exclusive full-screen games; coordinates across monitors with mixed scale factors.

## 10. Edge-switch pause
- `Server` gets `m_switchPaused` and a lease expiry timer per connection.
- The pause is its own state, `isSwitchPaused()`. It is not folded into
  `isLockedToComputer()`: that path switches the primary to relative mouse mode
  (Server.cpp:1744) and logs a misleading Scroll Lock message (Server.cpp:379).
- Five paths must honour it:
  1. Edge detection: `isSwitchOkay` (Server.cpp:788-868) returns false and calls
     `stopSwitch` when paused.
  2. Switch delay: `handleSwitchWaitTimeout` (Server.cpp:1280-1291).
  3. Hotkey "switch to computer": `handleSwitchToComputerEvent` (Server.cpp:1317-1327).
  4. Hotkey "switch in direction": `handleSwitchInDirectionEvent` (Server.cpp:1329-1342).
  5. `jumpToComputer`, which paths 3 and 4 both call: it refuses while paused. This is
     a second gate in case a later change adds a new caller.
  Paths 2 to 4 jump without passing `isSwitchOkay`.
- `getActivePrimarySides` (Server.cpp:338-359) returns 0 while paused, so the primary is
  reconfigured with no live edges (the existing call at Server.cpp:1439) and the Windows
  hook stops trapping the cursor.
- Cross-computer: the secondary core sends FSWP with a 30 second lease; the GUI renews
  every 10 seconds while the window is shown. Expiry or disconnect clears the pause.
  If the primary's event loop stalls for over 30 seconds the pause lapses until the
  next renewal.
- FSWP is honoured regardless of the feature switch on the primary and on the
  secondary that sends it; only a peer negotiated below 1.10 cannot send it.

## 11. Relay between secondary computers
- `FileRelay` on the primary maps (source connection, id) to (destination connection,
  id); the destination id is chosen by the relay. All file messages are forwarded with
  the id rewritten. The relay parses every message fully before forwarding.
- The relay generates no acknowledgements. It forwards the destination's FTAK and FTAU
  unchanged, so the window is end to end and its memory is bounded by 128 KiB.
- Offline target, or a peer below 1.10: the primary answers FTAR result 2.
- If either peer disconnects, the relay tells the other end with FTCL reason 3.

## 12. Sharing the connection with input
- One TCP connection carries input and file data. The delay to keyboard and mouse
  messages is set by the number of file bytes queued ahead of them, not by chunk size.
- Mitigations: 8 KiB chunks, a 128 KiB window (credit 16), FTAU down to 0, TCP_NODELAY
  (TCPSocket.cpp:285). A second connection is not opened in v1. On the relayed leg the
  queue of a relayed transfer can add to that of the primary's own transfer.
- Estimated worst-case added latency, 128 KiB queued: about 10 ms on a 100 Mbit/s link,
  about 52 ms on a 20 Mbit/s link. For comparison, 512 KiB would give about 41 ms and
  205 ms, which is why the window was lowered.
- Acceptance, direct transfer (design 15, step 12): extra keyboard and mouse latency
  during a transfer, against the same machine when idle, at most 20 ms on a
  100 Mbit/s wired LAN and at most 80 ms on a 20 Mbit/s wireless link. Median of 20
  samples.
- Acceptance, transfer relayed through the primary (design 15, step 13): the limits are
  doubled, at most 40 ms and at most 160 ms. There is no separate, smaller window for
  relayed transfers in v1.
- If a target fails, lower the default credit first and re-measure.

## 13. Change list by layer
Protocol (after 1.9; shared with reverse control: ProtocolTypes.h/.cpp,
ClientProxyUnknown.cpp, Client.cpp, Server.cpp):
- src/lib/deskflow/ProtocolTypes.h, .cpp: 1.10 codes; minor version 10.
- src/lib/server/ClientProxy1_10.h/.cpp (new); ClientProxyUnknown.cpp (case 10).
- src/lib/client/ServerProxy1_10.h/.cpp (new); Client.cpp (case 10).
- src/lib/server/CMakeLists.txt, src/lib/client/CMakeLists.txt.
Core logic (no dependency on 1.9):
- src/lib/deskflow/filetransfer/: FileNames, FileMessages, FileSender, FileReceiver,
  FileSettings, FileSessionTypes (new); CMakeLists.txt (new). Session layer (section
  18): FileMessageSink, FileMessageRouter, FileEncodedMessages, FileSendEngine,
  FileWorkerSendEngine, FileReceiveEndpoint, FileSendEndpoint (all new).
- src/lib/server/FileTransferManager.h/.cpp, FileRelay.h/.cpp (new);
  src/lib/client/FileTransferManager.h/.cpp (new).
- src/lib/server/Server.h/.cpp: pause state, five gated paths, sides while paused,
  relay hooks. Shared with reverse control.
- src/lib/deskflow/ServerApp.cpp, ClientApp.cpp: create the manager and wire IPC signals.
IPC:
- src/lib/deskflow/ipc/IpcServer.cpp/.h (partial buffer, bounded queue, handshake
  check for file commands); CoreIpcServer.h/.cpp (commands, signals).
- src/lib/gui/ipc/CoreIpcClient.h/.cpp; src/lib/gui/core/CoreProcess.h/.cpp (send
  settings on connect, on change, on reconnect).
GUI:
- src/lib/gui/widgets/DropWindow.h/.cpp, src/lib/gui/core/FileTransferController.h/.cpp.
- src/lib/gui/MainWindow.h/.cpp (tray entry, routing, notifications).
- src/lib/gui/dialogs/SettingsDialog.cpp/.ui (file transfer tab).
Settings:
- src/lib/common/Settings.h/.cpp: `fileTransfer/enabled` (off until the GUI batch, then
  on), `receiveDir`, `askBeforeReceive`, `maxSizeMb`, `windowAutoHideSeconds`.
Tests: section 14.

## 14. Test strategy and CI
- Framework: Qt Test, one source per test, registered with `create_test`
  (src/unittests/CMakeLists.txt:5-54). `MemoryStream` moves out of the anonymous
  namespace of ClipboardChunksTests.cpp into a shared test header.
- `ServerTests` today only constructs two structs (ServerTests.cpp:12-21). There is no
  Server fixture. A primary fake and a secondary fake must be built first (tasks D0a,
  D0b); that work is larger than a single task, so it is split.
- Unit: name rules, including truncation ending in a dot, `COM1 .txt`, a normal name
  starting with a dot or underscore; codec round trip for each code, sizes above 4 GB,
  32-byte digest only, string over 1 MB rejected, target names containing commas, a
  target list with 65 names or a 256-byte name rejected; credit rule (default 16) with
  a window falling to 0 and rising again, and chunks already in flight when the credit
  drops; receiver faults (bad digest, overrun by one byte, cancel, write error); both
  idle timeouts, including a suspended receiver timer, the 10 second FTAU heartbeat and
  the 5 minute cap at credit 0; `isSwitchPaused` blocks all five paths and releases
  after expiry.
- Regression for stream sync: with the feature off, every 1.10 code sent to each proxy
  is consumed to its exact length and the next message is still parsed.
- Integration over memory streams with real proxy classes: end to end; corrupted chunk;
  cancel followed by a late chunk, a late ack and a late window update; relay with the
  destination disconnecting (sender receives FTCL reason 3); mixed versions: 1.10
  primary with a 1.8 secondary, 1.10 secondary with a 1.8 primary and with a 1.9
  primary (key and mouse still working, empty target list); FSWP honoured while the
  primary's feature switch is off; with the feature off, FTLQ answered with an empty
  list and FTOF answered with result 2.
- IPC: file commands are refused from a connection that has not handshaken and
  accepted from one that has; the core ignores file commands until `fileSettings`
  arrives and honours them after (service-mode switch evidence).
- Not covered by automation: memory streams skip packet framing and TCP, so the
  head-of-line queueing cannot be measured in CI; nor can real drag and drop, window
  placement or always-on-top. These are manual steps with numbers.
- CI: `fork-ci.yml` calls `run-tests` (ctest over build/src/unittests, offscreen,
  2 minute limit). Its "no unexpected repo changes" step runs before the tests
  (fork-ci.yml:131-141), so tests that write to disk do not trip it.

## 15. Manual acceptance checklist (real machines)
Setup: three machines, P (primary, Windows), B (Windows), C (macOS), all on this build,
TLS enabled. Repeat with P on macOS and C on Windows.

1. Stock 1.8 client connects to P and shares keyboard and mouse.
2. On P, drag one file from Explorer into the drop window, click B. The file appears in
   B's receive folder; hashes match; B shows a notification; A shows B's final name.
3. Send the same file again. The second file has ` (1)` in its name.
4. Repeat 2 and 3 starting from B and from C.
5. Drop a file on B and target C. It arrives on C.
6. Drag slowly along every edge of P while the drop window is shown. No switch. Press a
   configured "switch to computer" hotkey: no switch. Press a "switch in direction"
   hotkey: no switch. Hide the window; edge, delay and both hotkeys work again.
7. Show the window on B, then move to B's edge. No switch. Force-close the GUI on B;
   within 30 seconds switching works again.
8. Cancel a large transfer at about 50 percent. Nothing lands and no temp file remains.
9. Turn on "ask every time". Decline, then accept. The file lands only after accept.
10. Send a file larger than the limit. Refused before any data is sent.
11. Receive folder read-only. Clear failure message, nothing left behind.
12. Latency, direct transfer: run a large transfer from P to B over a 100 Mbit/s wired
    LAN and over a 20 Mbit/s wireless link. Extra keyboard and mouse latency at most
    20 ms and 80 ms.
13. Latency, relayed transfer: run a large transfer from B to C, relayed by P, on the
    same two networks. Extra latency at most 40 ms and 160 ms.
14. Pause the sender's process for over 30 seconds mid-transfer. Both ends report a
    stalled transfer and no temp file remains.
15. Turn the feature off on P and keep it on at B. Show the drop window on B and drag
    toward B's edge: P still pauses switching, B's keyboard and mouse keep working and
    the link stays up. B's target list is empty, so a dropped file is not sent.
16. Feature off on P, on with B as sender: B's target list is empty and a send to P is
    refused at once, not after a timeout.
17. Two local monitors, the right one lower than the left: summon the window on the
    right monitor. It does not touch that monitor's top edge.
18. Raise the limit and send a file larger than 4 GB. Hashes match.

## 16. Open assumptions
- Service mode: the core runs as SYSTEM and must read the dropped file and write into
  the user's folder. Settings are covered by section 8; file access is not. If it
  fails, the send is refused with a clear message.
- Always-on-top, the macOS full-screen case, and notifications without signing.
- Pause latency from tray click to the primary honouring the flag.
- The latency budgets in section 12 are estimates until measured.
- Whether the core streams are packet-framed on both sides; the overhead figure assumes
  they are.
- Qt coordinates across monitors with mixed scale factors.
- Whether Qt's rename refuses to overwrite on both platforms.
- Device-name variants with superscript digits (for example `COM` followed by a
  superscript one), which Windows also treats as a device name.
- The colon in file names on macOS: the rules replace `:` with `_`, which should be
  enough, but this is not verified on a Mac.
- Per-user access control on the local pipe (section 7) is not designed yet.

## 17. Message framing across split arrivals

### Problem
A message can reach a proxy in several pieces: an 8 KB chunk body arrives as
several TCP segments, or a four byte code as one byte and three. The proxy
reads what is there, reads again, gets zero bytes and takes that for the end
of the stream. The socket reports input ready only when its buffer goes from
empty to non-empty, so the half message left behind raises no further event.
What happens next depends on the message:

- A 1.10 file message is rewritten into a protocol error and the connection
  is closed.
- A message of the base protocol is cut short without anyone noticing.
  `ProtocolUtil::readf` catches `IOException` and returns false
  (`ProtocolUtil.cpp:85-105`), the throw of `ProtocolUtil::read`
  (`ProtocolUtil.cpp:433`) never leaves it, and 27 of the 30 `readf` calls in
  the proxies ignore the result. The parser goes on with the fields it has,
  some of them never set, and the stream stays in the middle of the message.
- A code of one to three bytes is logged as an incomplete message and the
  connection is closed.

No exception escapes the data handlers today. If one did, it would pass
`EventQueue::dispatchEvent` and `EventQueue::loop`, which do not catch, up
to the catch in `App::run` (`App.cpp:103`), and the core would stop with an
error exit code.

Reading on the multiplexer thread and parsing on the event thread rules out
waiting inside a read.

### Approach
An unfinished message is rolled back and parsed again from its code once more
input is available.

1. A thin stream wrapper, `net/ReplayStream`, sits around the stream handed
   to a proxy. It keeps the bytes it has handed to the parser since the start
   of the current message.
2. A read that comes back with fewer bytes than were asked for does not
   return them. The wrapper rolls the message back and throws
   `MessageIncompleteException`. The parser stops at the first field it did
   not get, so the existing parse functions need no change. The exception
   does not derive from `IOException`: `ProtocolUtil::readf` would swallow
   it and report a failed read.
3. The next read serves the kept bytes first and the wrapped stream after
   them. The proxy calls `endMessage()` when a message is parsed; a message
   that was parsed completely is then forgotten, a rolled back one is kept.
4. The exception carries its reason. `Starved` means the stream ran empty and
   the message may be parsed again later. `TooLarge` and `TimedOut` mean the
   caller closes the connection.
5. The kept message is bounded by `MaxMessageBytes` (4 MiB; the protocol
   allows 1 MiB strings). One message has a total time limit,
   `MessageTimeout` (10 s), counted from the first byte handed to its first
   parse attempt. Progress does not extend either limit. Both are checked when
   a message is rolled back, never by a timer, so a peer that trickles a
   message byte by byte costs at most that much replaying.

### Constraints for the implementation in the proxies
- `handleData` catches `MessageIncompleteException`, rolls back and returns
  when the reason is `Starved`. If the wrapped stream still holds input, the
  message is parsed again at once: `PacketStreamFilter`, which is on the path
  of both proxies, returns one packet per read and so reports a short read
  while more is waiting. Every round of that loop must take at least one more
  byte from the wrapped stream; a round that takes none returns and waits for
  the next input ready event. `ReplayStream::hasNewInput()` says whether
  there is one to take.
- `TooLarge` and `TimedOut` are treated as protocol errors.
- `endMessage()` follows every message that was parsed completely. Without
  it the next message is read behind the previous one, reported as incomplete
  and parsed again from that message's code, which repeats its side effects;
  the record also grows until the byte limit ends the connection.
- `discardMessage()` follows the loop that drains an unknown code. Without
  it the drained bytes are replayed on the next input ready event.
- `isReady()` and `getSize()` count the kept bytes. The places that use them
  to ask whether more input is waiting keep their meaning:
  `ServerProxy.cpp:663` and `:696` (compress a motion while more follows) and
  `Client.cpp:763` (raise another input ready event for what is still
  pending). A rolled back message counts as pending input there, which is
  what they should do.
- Every parse function has to be checked for the order of reading fields and
  acting on them. Where a message acts after some of its fields and then
  reads on, a replay repeats the action. Such places have to be listed before
  the wrapper goes live.
- An unknown message is drained to find the next boundary. The drained bytes
  are kept like any other and have to be dropped explicitly, or the next input
  event replays the unknown message until the time limit ends the connection.
  `ReplayStream::discardMessage()` is the call for that.

### Trade-offs
- A half message no longer ends the connection. A peer that closes behind a
  half message still does: the input shutdown event of the wrapped stream is
  forwarded and handled as before.
- Every replay copies the bytes of the message again. For the sizes the
  protocol allows this is small next to reading them.
- The time limit is a wall clock on a single message, so a slow but honest
  link can lose a connection that the old code lost anyway.
- A closed stream answers like an empty one. The wrapper keeps the half
  message until the connection ends and takes it with `close()` or
  `shutdownInput()`.
- The handshake (`ClientProxyUnknown`, `Client::handleHello`) is not covered
  and keeps its behaviour.

### Where the server puts the filter on
`ClientProxyUnknown::handleData` wraps the stream in `ReplayStream` after it
has read the hello reply and removed its own handlers from the stream, and
before `initProxy` creates the versioned proxy. The proxy is then handed the
filter and owns it; the chain of ownership behind it is unchanged.

The filter is put on only for a version that `initProxy` has a proxy for
(`hasProxyFor`, which must be changed together with the switch in
`initProxy`). It is not taken back off when `initProxy` fails: `ReplayStream`
adopts the stream it wraps by default and has no way to release it, so
deleting the filter deletes the stream, and the code that reports the failure
to the peer would write to freed memory. The listener would not find the
socket either, since it looks for a filter that did not adopt its stream. A
peer of an unsupported version therefore meets the stream it had before, and
its connection ends as it did without the filter.

## 18. Session layer
The session layer sits between the proxies and the transport classes (design 1,
13). It is the same code on the primary and on a secondary; the managers only
wire it to a connection. All of it lives in src/lib/deskflow/filetransfer/.
- `FileMessageSink` is the outlet of a connection: the eleven send methods of a
  1.10 proxy, by name. `ProxyFileMessageSink<Proxy>` forwards to the send
  methods of `ServerProxy1_10` and of `ClientProxy1_10` alike, so neither
  proxy changed. `FileEncodedMessages` turns the encoded bytes of the worker
  back into a typed message for the sink.
- `FileMessageRouter<Messages>` implements the eleven methods of the receiver
  interface of a proxy and hands each message to the endpoint of its
  direction: offer, chunk and data end to the receive endpoint; accept, window
  update, ack and result to the send endpoint; cancel to both. `fileQuery`,
  `fileList` and `switchPause` stay pure: they belong to the manager, which
  subclasses the router.
- Each connection has one `FileReceiveEndpoint` and one `FileSendEndpoint`.
  Their state is used from one thread, the event thread. They tell their owner
  what happened through callback structs, `ReceiveReports` and `SendReports`
  (`setReports`); a report that is not set is not made. The manager wraps them
  into its own signals.
- Reading the file and taking its digest stay on the worker thread.
  `FileSendEndpoint` depends on the small interface `FileSendEngine` and gets
  it from a factory; `FileWorkerSendEngine` is the one of the product and
  wraps `FileTransferWorker`, whose queued signals become the callbacks of the
  engine on the thread of the endpoint. The tests use an engine that runs a
  `FileSender` on the calling thread.
- The proxy has a gate of its own (`setFileTransferEnabled`), apart from the
  switch of the endpoints. The manager opens both.

Receive endpoint:
- Idle. An offer is answered at once. The answer is FTAR 0 (accept) when the
  feature is on, no transfer is running and the size is within the limit;
  otherwise FTAR 2 while the feature is off, 1 while a transfer runs, 3 above
  the limit, and 4 when the temp file cannot be reserved. A refused offer
  makes no sink and touches no file. The results of FTAR are: 0 accept,
  1 busy, 2 denied or offline, 3 too large, 4 no space, 5 ask timed out.
- Receiving. A `FileReceiver` writes, acknowledges and checks the data.
  - Data end and the check passes: FTDN 0 with the final name; back to
    Idle, reported as finished.
  - Digest, length or chunk count wrong: FTDN 1. One byte more than declared:
    FTCL reason 1 and no FTDN. 30 seconds without a chunk: FTDN 4. The temp
    file is gone in each case.
  - The peer cancels: FTDN 3. This computer cancels: FTCL reason 0.
  - The connection ends: the temp file is dropped and nothing is sent.
- The owner that asks before receiving holds the offer back and calls
  `onOffer` once the user agreed, or `rejectOffer` (FTAR 2, or 5 when the ask
  timed out). The endpoint has no ask state; `rejectOffer` only counts the id
  as answered.

Send endpoint:
- Idle. `sendFile` offers the file when the feature is on, no transfer is
  running and the size is within the limit; a request that cannot start is
  reported at once as failed (Disabled, Busy or TooLarge) with the id 0 and
  puts nothing on the wire.
- Active: the offer was sent. The peer accepts: the data is streamed inside
  the credit. The peer refuses: reported as Rejected with the FTAR result,
  nothing more is sent. 30 seconds without FTAK or FTAU: FTCL reason 2. The
  source fails: FTCL reason 1. The peer cancels: reported with its reason.
  This computer cancels: FTCL reason 0. The connection ends: nothing is sent.
- Awaiting result: the data and its digest were sent. The report of the peer
  (FTDN) ends the transfer, finished with the final name of the peer or failed
  with the status. Thirty seconds without a report fail the transfer as
  NoResult and free the endpoint, because the sender no longer watches the
  time once the data is sent.

Rules of the session layer:
- Ids grow strictly with every transfer of a connection and direction: the
  send endpoint counts from 1 and never reuses an id, and the receive endpoint
  answers an offer only when its id is above the highest id it answered. The
  relay chooses the ids of the destination leg the same way.
- A message of an id that is not running, or one that arrives after its
  transfer ended, is ignored; it is never a protocol error (design 5).
- Turning the feature off while a transfer runs cancels it as the user of this
  computer would: the temp file is removed, FTCL reason 0 is sent, and both
  endpoints report a cancel, not a failure. An offer that arrives afterwards
  is answered FTAR 2.
- Known gap: `FileReceiver` has no entry for a cancel by this computer, only
  for one of the peer. The receive endpoint composes it: it drops the temp
  file through the sink it made, sends FTCL and releases the receiver. This
  stays registered as an interface gap; `FileReceiver` is unchanged.
- The core thread runs no Qt event loop. `App::run` calls `appUtil().run()`
  from the `QThread::started` slot, and that ends in the blocking loop of the
  `EventQueue`; `QThread::exec()` never starts there. The endpoints therefore
  live on a thread where a queued Qt signal is never delivered. The product
  must use `FileEventQueueSendEngine`: the worker's signals go to a relay on
  the thread of the Qt application, which posts them as
  `EventTypes::CoreThreadCommand` to the event queue, and the callbacks run on
  the thread of the queue. `FileWorkerSendEngine` is correct only for an
  endpoint on a thread with a Qt event loop, which the unit tests have. The
  commands of the GUI take the same event: the IPC server raises its signals
  on the thread of the Qt application.
