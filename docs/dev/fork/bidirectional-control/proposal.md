# Bidirectional Control

Proposal for letting every computer in the layout control the others with its own keyboard and mouse.
Tracked in fork Issue #2. Architecture: fixed hub (the server) plus a reverse channel.

## Goal

A person at any computer can move the cursor onto any adjacent computer by moving the mouse to the
screen edge, exactly as the server operator does today. Existing forward control keeps working.

## In scope

- Windows and macOS only. Every computer in the layout runs this fork.
- Edge switching with the existing grid layout and neighbour links.
- A secondary computer controlling the server, and controlling another secondary computer.
- A secondary computer taking control while another computer is being operated remotely; keys and
  mouse buttons held by the previous controller are released.
- Any local keyboard or mouse input on the server takes control back immediately.
- A reliable way back home for the controller, and clean release of held keys and buttons on every
  way a control session can end.
- Protocol minor version 1.9, reserved for this feature. 1.10 is left for cross-computer file transfer.

## Out of scope

- Linux, Wayland and libei platforms.
- Interoperability with upstream or other Synergy derivatives.
- Layout editing, discovery, or per-computer addresses in the configuration.
- Changes to clipboard, file transfer, or drag and drop behaviour.
- More than one person driving the cursor at the same time.

## Gate level: L3

This change touches the main switching path (`Server::switchComputer` and its callers) and the
cross-computer protocol (new messages, minor version bump), so it is L3 by the objective triggers.
Exit requires: unit tests on the switching state machine and protocol, a real-machine pass on
Windows and macOS against the checklist in `design.md`, and code evidence for each item.

## Acceptance criteria

1. Forward control works as before when the feature is on, and is unchanged when it is off.
2. With server S and secondary A: pushing A's mouse to the edge facing S in one continuous motion
   puts the cursor on S, and A's keyboard and mouse operate S. No second push is needed.
3. While A operates S, any keyboard or mouse input on S returns control to S at once.
4. With S, A and B: while A operates S or B, B's mouse touching its own screen edge puts the cursor
   straight onto B's neighbour in that direction and B controls it; any keys or mouse buttons A
   was holding on the previous computer are released.
5. An edge hit with no usable neighbour on that side changes nothing at all.
6. A secondary running 1.8 code behaves exactly as today. With the server setting off, every
   computer behaves exactly as today.
7. No stuck keys or buttons after any switch, takeover, return home, reclaim, disconnect or screen
   saver start.
8. The controller can always get back to its own computer by moving the cursor back out through the
   side it came in by, whatever the layout.

## Phases

- Phase 1, two computers: A controls S, S takes control back. Deliverable user value.
- Phase 2, three computers: A controls B, B takes over from A, key and button release on takeover.

## Rollback

- Setting `core/bidirectionalControl` on the server (default off). When off, the server sends no
  control messages and ignores takeover requests, so no secondary captures local input. Secondaries
  have no setting of their own; they act on what the server tells them. Behaviour is that of 1.8.
- A 1.8 secondary negotiates minor version 8 in the hello exchange and gets the existing proxy; it
  is never asked for input. A 1.9 secondary talking to a 1.8 server selects the 1.8 proxy and never
  captures input.
- No persistent data or migration is involved; clearing the setting restores the old behaviour.
