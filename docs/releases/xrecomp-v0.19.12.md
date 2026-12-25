# XRecomp 0.19.12

<!-- Highlights: what changed, what works, known problems. Written by hand, kept across updates. -->

## Changes

<!-- release:changes start (generated from the commits; rewritten on every push to main) -->

### A game's page in the new interface

- its picture, its saved games, a tile for each thing (5f9ecac8)

### Android

- the Xbox's renderers get the release flags of the rest of the runtime (8a1555ce)
- the executor and the renderers are compiled with a profile of the bench (1030b794)

### Benchmark

- the Xbox's CPU time by thread role, renderer totals, an optimisation switch (89236548)
- Compare plays one state with each optimisation on and off (bad402f5)

### Bottom screen

- preparing texts stay centred next to the battery (86246c40)
- one way of counting stages, the whole height used (87db0e61)
- the picture and one main action, like the drawings (4e73f094)
- the pad wakes the launcher's panel, like a finger (eed42331)
- a gallery of panels, their order, one budget (b8cf7ae8)

### Bottom screen gallery

- Ambience (919fe683)
- Disc (e82afa8f)
- Controller (b3437874)
- Filters (a924dc16)
- Detached parts (46bda3db)
- Touch surface (7b86a40e)

### CI

- Android only, no macOS, Linux or Windows build published (738d0e65)
- a small arm64 job for the checks only an arm64 CPU shows (ad4de8c5)

### Consoles without a window

- a quit is never dropped (3bff7926, XBA-368)

### Detached parts

- the document says several, moving and covered (69d7bd6e)
- a part chosen since the panel was opened keeps it lit (b2a573c3)

### Docs

- what each console needs, and Android handhelds (estimates) (ec4f46e3)

### Game settings upright

- everything above the hints on a 16:9 screen (917b7a1f)

### In-game menu

- the setting just changed stays in sight (c9805d6a)

### Launcher

- light look, upright, and sizes for a finger, in the new interface (5fba9b8c)
- errors in plain words, their technical detail folded, in the new interface (71e27c9d)
- no grey or green focus frame, focus kept on Play, readable text over a portrait picture (d7ca9f2d)

### Launcher tests

- a finished download's import may already run after launch (f3bbf001)

### Library

- a game's real state, behind the new interface's setting (07cfef2d)

### Library upright

- tabs under the picture, the picture in full colour (85ee89e2)
- the last rows stay at the bottom, none hidden above a gap (cc450873)

### New interface

- the Xbox's Vulkan driver under the renderer, in Expert (f0b87740)

### NOTICE

- glslang in the APK's list (cc34b49c)

### NV2A

- less work repeated for every object drawn (b78bfddf)
- textures decoded a row or a block at a time (a318a020)

### NV2A GL

- the geometry caches retire old entries instead of starting over (4d7ef74b)

### NV2A Vulkan

- first image, behind RECOMP_GPU=vulkan (25e27361)
- triangles, textures, combiners, depth and stencil (79aab229)
- vertex programs, fixed function and visibility counts on the GPU (32e1e6e7)
- shaders and pipelines kept on disk, made off the drawing thread (30f16683)
- the pipeline states both threads look at are atomic everywhere (bd263752)

### NV2A walk

- index lists, inline vertices and constants go to the executor by runs (537a2174)

### Picture filters

- Old film, Neon and Pocket console (42358f8f)

### Preparing screen

- the percentage in large, and the four steps under it (15bef6b2)

### Profiles

- a line under each name, what it does and what it costs; French screens in tests have French dates (9bef5334)

### README

- pictures and clips in the new style (adf055ca)

### Test

- every text over a game's picture is legible, whatever its colours (4475ee27)

### The bottom screen of the new interface

- a panel for every screen (dfe9b1d7)

### Top screen

- library, game page, settings and in-game menu follow the boards (03b44397)

### Vulkan

- a frame reaches the window without the CPU copying it (4d39f086)
- descriptor sets of textures are kept, and a batch binds its sets in one call (df2a2be5)
- the GPU's own time in the Benchmark (b111ec2d)

### Vulkan driver tests

- a directory each, they run at the same time (d7f2a3ae)

### Vulkan picture tests

- a picture with nothing in it fails, whichever side (a19c8734)

### Xbox only

- a French word the title guard refuses (a156c8d1)

### Xbox renderers

- swizzled surfaces and textures copied in 4x4 squares (77216d14)

### xbox_state_test

- wait until every thread has left the state's call (f7c59aa1)

### Other

- glslang 16.7.0, cut to GLSL to SPIR-V (b6255ce4)
- Vulkan (experimental) in the app's Renderer setting, and as a pass of Compare (19cf5032)
- The app shows the Xbox only for now (9be9814f)
- The Vulkan layer under the Xbox's renderer, for any console: src/vk (d77534fd)
- The renderer bench measures Vulkan too, and frames go to a window as in the app (245d2f36)
- Library in rows, in the new interface (e5ee45c3)
- The Xbox's Vulkan renderer runs on the driver the player chose (46db78ba)
- Game settings by profile, with before and after, in the new interface (83cd2f1a)
- In-game menu as a band, large pictures of the saves, and the rows on the second screen (8d854e58)
- README written again for players, in English and French, with new pictures and clips of the new interface (1f7015f7)
- The new interface is the default (c6e303cf)
- Text stays legible over a white, black or vivid picture (34e25417)

<!-- release:changes end -->
