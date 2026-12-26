# XRecomp 0.19.13

<!-- Highlights: what changed, what works, known problems. Written by hand, kept across updates. -->

## Changes

<!-- release:changes start (generated from the commits; rewritten on every push to main) -->

### App

- one icon and one word for each action, no text cut in the new interface (8e39612e)
- the A hint follows the row in Storage, long questions over two lines, clear posters on square screens (10f49d7b)
- a row's name whole above its value, long help and footer notes fit on square screens (8e740530)
- the second screen shows the before and after names under a game's picture (febc037e)
- a game's state is whole under its poster in French (2d110832)

### APU

- no sample-limit interrupt, DirectSound resets the DSPs on it (6c7ef855)

### Bottom screen gallery

- Souvenirs (60374157)
- Companion (1647bf44)
- Reflection, in the test builds (d5b89af0)

### Compat

- a film in the video overlay is not a hang (f8ff8b7c)
- a desktop run keeps one clock when the title restarts itself (93e16e0f)

### Detached parts

- no more pixels than the picture has, drawn once a round (98581634)

### disasm

- about a tenth faster, the same output (1dcb0fc1)
- a function behind a switch's tables is no longer demoted to an alias (65e6aff0)

### Display

- a frame at the address the title scans out is the one shown (b8140368)

### GL

- a texture the title rewrites and sets again is looked at again (afb465ba)

### GPU geometry cache

- vertices rewritten between two draws of a frame are seen (45c3713b)

### Guest stacks

- coroutines made of setjmp and longjmp run (2a9fa6be)

### Kernel

- a buffer in the tiled aperture is guest memory (65954f2c)
- an unbuffered read on an asynchronous handle answers STATUS_PENDING (f170682f)
- a transfer on an asynchronous handle leaves its position alone (a2cb3438)
- a read refused at the end of the file leaves the status block alone (842a3ac0)

### kernel_ksync test

- the writer holds the lock until the reader is seen waiting (8cc0f60b)

### macOS

- one guest thread at a time, for titles lifted there (872d3e43)

### Pacing

- a title with its own 30 fps limiter is no longer divided to 20 (a9a593f4)

### recomp

- a function whose only flag setter is cmpxchg8b declares its snapshot (5f4227ee)

### Software rasteriser

- a flat plane has one depth (d96bcf34)

### Title template

- C++ is on when the Vulkan renderer is asked for without frame generation (b5a28260)

### VkDrivers test

- another file's hash is always another one (20e657e1)

### Vulkan

- running out of GPU memory no longer loses surfaces for good (e8809f39)
- the log says when validation is on (ab464d91)

### Vulkan test

- flat-shaded batches give OpenGL's picture (74380a8d)

### Other

- USB and video registers trap again on hosts with 16 KB pages (a182e3aa)
- An Xbox 360 disc is named as one; coroutines on longjmp documented (e1728963)
- Threads below normal priority give way to the others (Linux, Android) (a9d3d4c8)
- Flat-shaded batches run their vertex program on the GPU (81850ece)
- Lifted code calls the APU's registers, no fault for each access (cc86c909)
- SSE min and max against zero give the x86's answer on arm64 (6c514b06)
- Lifted code calls every APU register it knows, and those it walks to (44c8f437)

<!-- release:changes end -->
