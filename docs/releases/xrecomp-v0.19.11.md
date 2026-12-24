# XRecomp 0.19.11

<!-- Highlights: what changed, what works, known problems. Written by hand, kept across updates. -->

Original Xbox: several games that stopped at start, or soon after, now go further. The fixes are general, none is for
one game.

- **Damaged discs start**: one bad or displaced entry in a disc's directory no longer refuses the whole disc or loses a
  file (Morrowind, Max Payne).
- **Early Xbox games no longer freeze at the first frames**: the graphics library is recognised on more versions, the
  first ones included, and waits on the screen's current line now end (Crash Bandicoot: The Wrath of Cortex, Jet Set
  Radio Future, Max Payne, Project Gotham Racing, Soul Calibur II).
- **Controller data no longer overwrites a game's memory** (Project Gotham Racing, Halo 2).
- **Halo 2 no longer leaves before its first picture**: it plays its intro and answers the controller in its menu.
- **Picture**: GTA San Andreas fills the screen again instead of its left part, Beyond Good & Evil's menu has its labels
  and its scene again, and flat shading is drawn.
- **Reports**: a game that stops on its own error now says which one in its log.

What was tested:

- On an AYN Thor: GTA San Andreas only, full picture in the menus, the intro movie and in game, before the last picture
  fix (Beyond Good & Evil's), which was checked on a computer only.
- On a computer, without a screen, with simulated button presses, as each fix was made: Crash Bandicoot, Jet Set Radio
  Future, Soul Calibur II, Morrowind, Max Payne, Project Gotham Racing and Dead or Alive 3 each held a 3-minute run,
  Halo 2 held 90 seconds. **This means they start and keep running, not that they are playable**: nobody has played
  them yet on this version, and their picture, sound and speed are not checked.

## Known problems

- None of these games but GTA San Andreas has been tried on an Android device with this version.
- Halo 2 has not been tried in a mission.
- On a damaged disc, a file whose entry cannot be read stays missing.
- The colour of flat-shaded surfaces follows OpenGL's rules and has not been compared with a console.

## Changes

<!-- release:changes start (generated from the commits; rewritten on every push to main) -->

### Compat

- collect.py, one text report of what a stopped title left (7f13b5ca)
- an early exit names the log's reason (fcf43d33)
- a whole round on another computer in one command (XBA-62) (167bb447)
- a run is timed on the monotonic clock, and the Mac kept awake (XBA-62) (4eb16a77)

### Compat collector

- what a spinning loop waits on, and late hangs reached (b486b74d)

### D3D

- the GPU semaphore from the GPU's own state, on any XDK build (XBA-349) (20beb23c)
- the device by its shape on builds whose layout moved, and the first XDKs' swap count (XBA-364, XBA-365) (79058db0)
- keep the swaps and the fence event that come before the device is found (XBA-364) (75c8665a)
- the first XDKs' fence event is set by method 0x310 (XBA-364) (010744ca)

### Disc

- one damaged directory entry no longer stops the game (XBA-363) (2c211c99)
- say what is damaged, and keep what a bad link no longer reaches (XBA-363) (b12310bf)
- a table past the image's end is read as far as it goes (XBA-363) (7ae639f0)
- find the entry that moved past its table's last sector (XBA-363) (8866ba65)

### Kernel

- a partition's cluster size is what its FATX header says (096e9b12)

### NV2A

- the scanline register advances (XBA-364) (12516b4f)
- the scanline runs through the blank, and a title reads this moment's (XBA-364) (5650ca5f)
- flat shading, a primitive in its provoking vertex's colour (XBA-120) (0ceae5ca)
- a flip shows the frame, not a bigger texture drawn on the way (7e8577aa)
- a clear keeps to its rectangle, a flip shows the frame rather than the next scene (9bd80852)

### OHCI

- a report for a heap buffer goes to the heap, not to the window's page (XBA-364) (14d173ba)
- a transfer for a buffer on the title's stack goes to the stack (377e7984)

### Platform

- VirtualProtect covers every page the range touches (a1ac6003)

### SEH

- a C++ exception's type, message and callers in the log (XBA-364) (a2c739cf)

### Tests

- the arm64 job's fault address and shader compile times (XBA-366, XBA-330) (571a205f)

<!-- release:changes end -->
