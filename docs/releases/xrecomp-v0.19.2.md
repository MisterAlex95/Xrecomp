# XRecomp 0.19.2

<!-- Highlights: what changed, what works, known problems. Written by hand, kept across updates. -->

Fixes and diagnostics from the problem reports sent from the app since 0.19.1.

- **Prepare reports**: a Prepare that fails before the lifter starts (toolkit missing, hash mismatch, I/O error
  while installing) now writes its stack trace to prepare.log, the file attached to « Send report » and to the
  automatic report. These reports carried the exception's message only (XRECOMP-6).
- **Xbox titles with an unknown D3D build** (Crash Bandicoot: The Wrath of Cortex, D3D8 4361, black screen after
  one frame, XBA-349): the log now says which software methods the GPU executor left unserviced, when the D3D
  service still has no device after 10 s, and the semaphore releases that came before any target. Diagnostics
  only: the next report from that title says what is missing; the game itself is not fixed yet.

Known: the black screen of D3D8 4361 titles stays until XBA-349 is done.

## Changes

<!-- release:changes start (generated from the commits; rewritten on every push to main) -->

### D3D service and executor

- say an unknown build's unserviced software methods and a device never found (bfb8a68e, XBA-349)

### Executor

- say a GPU semaphore release that comes with no target (ee7a27d7, XBA-349)

### Prepare

- a failure before tools.prepare keeps its stack trace in prepare.log (94e0fa4f)

<!-- release:changes end -->
