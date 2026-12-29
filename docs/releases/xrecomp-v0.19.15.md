# XRecomp 0.19.15

<!-- Highlights: what changed, what works, known problems. Written by hand, kept across updates. -->

## Changes

<!-- release:changes start (generated from the commits; rewritten on every push to main) -->

### Compat report

- the renderer is named when it is Vulkan (84e778dd)

### Cube maps

- faces drawn as targets are copied by the GPU (2a16ff02)

### Divide error

- the report gives the guest stack (a3816021)

### Draw signatures

- the stencil and cull state are said (5995f103)

### Fixed function

- a batch with no normal array is lit too (14a8c28d)

### Guest threads

- one at the top priority runs alone, as on the console (df5b4390)
- they stay on one core when Android pauses it (4c0e7c79)
- any raise of its own priority lets a thread run alone (e5251b6a)
- one suspended by another stops (a6e2b676)
- a suspended one leaves its critical sections first (33de1aa4)
- a loop that only waits sleeps (9eaf66b5)

### libchdr's zstd

- the fix of CVE-2026-124851 is backported (9001417f)

### Library check

- the game the library shows is offered alone (1c1a467d)

### Readme

- the 23 games checked on an AYN Thor, with every setting's speed (179d6030)

### Save states

- the game waits for the copy of its memory alone (0f8cf8fc)
- the capture's buffer is kept until it is really too small (727ce877)

### Test park_chain

- its threads start one after the other (465b8c6d)

### Textures

- a heap word after the last level no longer sends them again (cdac7524)
- one long unchanged is looked at an eighth a frame (224cebe9)

### Vertex programs

- a far limit past the zeta format cuts nothing (a7532636)

### Vulkan

- a small target is drawn ahead of the frame it interrupts (0cd9a1dd)

<!-- release:changes end -->
