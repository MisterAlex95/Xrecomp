# XRecomp 0.19.7

<!-- Highlights: what changed, what works, known problems. Written by hand, kept across updates. -->

One fix, from a failure report sent from the app (XRECOMP-14: an Xbox game whose Prepare stopped at the analysis).

- **An Xbox game with a lot of code no longer stops its Prepare by running out of memory mappings** (« ANALYSE_FAILED:
  tools.disasm failed (exit -11) », or exit -6): the analysis decoded a whole code section at once, which on Android can use up what one process may
  map. It now decodes in small batches. What it finds is the same, and it needs less memory on such games.

Known: the crash was reproduced with the app's own tools on Android 13's and Android 17's system libraries, in an
emulator and with a test program of ours, not on the phone or with the game of the report. If a Prepare still stops
there, please send its log (« Share log »). Games already prepared keep working: Home
says « Prepared by an older version of the app », and there is no need to prepare them again for this.

## Changes

<!-- release:changes start (generated from the commits; rewritten on every push to main) -->

### disasm

- decode in bounded batches; a large title no longer kills it on Android (4902bf6b)

<!-- release:changes end -->
