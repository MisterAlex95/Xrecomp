# XRecomp 0.19.10

<!-- Highlights: what changed, what works, known problems. Written by hand, kept across updates. -->

One change from a report sent from the app (XRECOMP-17).

- **Closing a game from the recent apps is no longer counted as a failure (Xiaomi, HyperOS / MIUI)**: these systems
  record a game swiped away from the recent apps (or cleared with the clear-all button) as an unnamed end, « reason
  13 ». The app counted those runs as abnormal in its automatic reports, and a report about the last game came out as
  an error. They now read « closed from recents », count as a normal exit, and a report you send about such a game is
  marked as information, with its log as before. Crashes, « not responding », low-memory kills and the system's own
  cleaning are still reported as they were.

Known: this does not change whether a game runs. Tested with unit tests, not on a device.

## Changes

<!-- release:changes start (generated from the commits; rewritten on every push to main) -->

### Reports

- a game swiped away from recents is the player's close (XRECOMP-17) (c11944f3)

<!-- release:changes end -->
