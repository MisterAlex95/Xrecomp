# XRecomp 0.19.4

<!-- Highlights: what changed, what works, known problems. Written by hand, kept across updates. -->

A fix from a failure report sent from the app since 0.19.3.

- **PlayStation 2 discs** (XRECOMP-11): a PS2 disc in a library folder was listed as a PS1 game, and its Prepare
  failed with « PSX.EXE not on the disc ». A PS2 disc is the same kind of volume as a PS1 one; it is now told
  apart by its `SYSTEM.CNF` (`BOOT2`). XRecomp does not run PS2 games: the library lists such a disc on its own
  line under the grid, a Prepare of one says what the disc is, and no failure report is sent for it. A library
  that already shows one as a PS1 game is corrected by the first scan after the update.

Known: a PS2 disc as a `.chd` is listed under « Other files », without the PS2 line. The black screen of D3D8
4361 titles stays until XBA-349 is done.

## Changes

<!-- release:changes start (generated from the commits; rewritten on every push to main) -->

### PS1

- a PlayStation 2 disc is named as one, not prepared as a PS1 game (8cdce217)

<!-- release:changes end -->
