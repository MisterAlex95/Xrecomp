# XRecomp 0.19.14

<!-- Highlights: what changed, what works, known problems. Written by hand, kept across updates. -->

## Changes

<!-- release:changes start (generated from the commits; rewritten on every push to main) -->

### Frame cap

- two flips in one segment are paced one by one (6ee5586d)

### Frame cap Off

- the title's own rate, not an unlimited one (aa7fc4b9)

### Kernel

- a virtual memory reservation starts on 64 KB, a decommit stays in it (09d25979)
- KeTickCount advances every millisecond, on its own thread (42a98189)

### Library check

- a game run from its disc image is measured (97b77569)
- a game's other image is prepared, then booted (f0070c9f)

### NV2A

- compressed volume textures are decoded (721d01a8)
- SET_ZMIN_MAX_CONTROL's depth clamp (c71b7b78)
- the emission term of fixed-function lighting (3cdabaa6)
- drop a variable nothing uses (4686ffd3)
- a vertex the float rounding puts just past the far plane is drawn (5576c877)
- 16-bit clear values are 5:6:5, and a texture clamps at its own edge in a larger target (69cb0684)

### Present

- a flip before the frame's copy keeps the picture shown (4e1ab4fb)

### Save states

- the game's picture in every slot (0446685a)

<!-- release:changes end -->
