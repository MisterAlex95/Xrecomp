# XRecomp 0.19.5

<!-- Highlights: what changed, what works, known problems. Written by hand, kept across updates. -->

A fix from a failure report sent from the app since 0.19.4.

- **Prepare on Android 11** (XRECOMP-12): every Prepare failed within a second with « PACK_INVALID: the pack made
  is not usable ». The program Prepare is started with (`setsid`) behaves differently on Android 11 than on later
  versions: the app took it for a Prepare that had ended, and stopped listening before it had begun. It is now
  waited for. Android 12 and later were not affected.
- **Clearer failures**: a Prepare that ends without a result and without a pack is reported as `NO_RESULT`, with
  what was seen of it, not as an invalid pack; `PACK_INVALID` names the check that failed.

Known: this was found from the report's log and Android 11's sources, and not run on an Android 11 device;
whether a whole Prepare then completes there is not confirmed. The black screen of D3D8 4361 titles stays until
XBA-349 is done.

## Changes

<!-- release:changes start (generated from the commits; rewritten on every push to main) -->

### Prepare

- it no longer ends before it starts on Android 11 (setsid -w); an exit without a result is not « PACK_INVALID » (87fb051e)

<!-- release:changes end -->
