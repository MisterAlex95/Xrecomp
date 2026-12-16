# XRecomp 0.19.8

<!-- Highlights: what changed, what works, known problems. Written by hand, kept across updates. -->

Privacy of the reports about a failed Prepare (« Send report », and the automatic ones when turned on).

- **A Prepare failure report no longer names your files or folders.** Its message and the attached `prepare.log` now
  say `<path>/<name>.iso` where your game's path, a document's `content://` address or a network share was written,
  names with spaces and accents included, and the game's file name is masked wherever it appears. When the log cannot
  be masked or read, the report goes without it, and a missing log no longer stops « Send report ». The log is still
  at most 256 KB (its first 32 KB and its end). The same on the Mac launcher.
- Game and « Report a problem » reports drop the folders of `content://` and network addresses too, as the privacy text
  says.

Known: a name written alone in a log, with no path and no game file type, can still get through; the app's own folders
and the toolkit's file names (`default.xbe`, `x.py`) stay, they are what the report is for. Reports waiting to be sent
from before the update keep the old masking. Not checked on a device yet.

## Changes

<!-- release:changes start (generated from the commits; rewritten on every push to main) -->

### Prepare reports

- no folder or file name of the player's in the message and prepare.log (a500b1c0)

<!-- release:changes end -->
