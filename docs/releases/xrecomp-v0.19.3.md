# XRecomp 0.19.3

<!-- Highlights: what changed, what works, known problems. Written by hand, kept across updates. -->

A fix from a crash report sent from the app since 0.19.2.

- **N64 on a Vulkan 1.1 GPU** (Retroid Pocket Classic, XRECOMP-10): every N64 game, and its shader warm-up,
  crashed at start. Below Vulkan 1.2, paraLLEl-RDP read the host query reset feature without enabling its
  extension, then called the missing reset function. The extension is now enabled, and timestamps stay off when
  that function is missing. A new test (`n64_rdp_vulkan_vk11`) runs the RDP tests on the Vulkan 1.1 path.
- **Crash reports**: the top frame now comes from the crashed game's own backtrace, not the first one in the
  crash buffer. A crash through a NULL pointer (« <unknown> ») now names its first caller. Reports also carry the
  GPU's Vulkan version and the SoC.

Known: the black screen of D3D8 4361 titles stays until XBA-349 is done.

## Changes

<!-- release:changes start (generated from the commits; rewritten on every push to main) -->

### N64 Vulkan RDP

- no NULL call at start on a Vulkan 1.1 GPU; crash reports name the caller (3ee302e7)

<!-- release:changes end -->
