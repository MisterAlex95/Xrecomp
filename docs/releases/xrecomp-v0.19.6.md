# XRecomp 0.19.6

<!-- Highlights: what changed, what works, known problems. Written by hand, kept across updates. -->

Two changes from a failure report sent from the app (XRECOMP-13: a GameCube disc that stayed black).

- **A note when an unprepared game runs far below speed**: a console game started without being prepared runs in
  its interpreter. On a slow phone a heavy one (a GameCube disc at 7 % speed) can show nothing for minutes, which
  looked broken. After 15 s of play, a speed under half for 10 s in a row now shows « Not prepared: running at N %
  speed. Prepare it for a playable speed. » at the top of the screen for a few seconds, once per run.
- **Resume no longer brings back a black start (GameCube)**: leaving such a game before its first picture saved
  that point, and every Resume started black again. The automatic slot is now written only once the game has shown
  a picture. One resumed without a picture is dropped, so the next start boots the game afresh.

Known: both were built from the report's log and tested on our own test programs, not on that device or disc. The
speed of an unprepared GameCube game on slow phones is unchanged: prepare it. The black screen of D3D8 4361 Xbox
titles stays until XBA-349 is done.

## Changes

<!-- release:changes start (generated from the commits; rewritten on every push to main) -->

### GameCube

- no automatic slot before the first picture; a note when an unprepared game runs far below speed (f1fd9ee8)

<!-- release:changes end -->
