# Pushbuffer Executor

> Part of the [Documentation Index](../INDEX.md)

A title that statically links the XDK's Direct3D never calls the toolkit's
D3D8 layer. It writes NV2A methods into a pushbuffer and kicks the GPU, and the
only way to see its frames is to execute that pushbuffer. `RECOMP_PB_SCAN`
surveys it; `RECOMP_PB_EXEC` executes it, on the NV2A poll thread, into guest
memory with a CPU rasteriser or into a render back end the game project
registers (`nv2a_backend.h`).

The rasteriser itself — vertex programs (`nv2a_vsh_interp.c`), register
combiners (`nv2a_combiner.c`), four texture stages, near-plane clipping and a
threaded fill (`nv2a_pb_exec.c`) — arrived in v0.13.0. This page covers what
sits around it, in the order the problems appeared while bringing up
*X-Men Legends*: reading the ring, answering the title while it runs,
fixed-function transform and lighting, anti-aliased surfaces, and the back-end
interface.

## Reading the Pushbuffer Like the DMA Engine

The executor used to walk the bytes between the previous and the current
`DMA_PUT` in a straight line, following `CALL`s since v0.13.0 but still treating
each PUT-to-PUT span on its own:

| Case | Straight-line behaviour |
|---|---|
| `JUMP` | ended the span; the target was read only if it was a `CALL`'s |
| PUT below the last PUT (the ring wrapped) | the ring's bounds were learned from the PUTs seen, so the first lap lost a segment and every later wrap scanned "a little short of the end" |
| the title writes `DMA_GET` | not noticed |

XDK D3D sends state blocks as CALLs into pre-built pushbuffers and the ring
wraps many times a second, so every lost segment is state the executor never
saw: wrong textures, world-space geometry pushed through D3D's
two-instruction pre-transformed program (`mov oPos, v0; mov oT0, v9`).

`nv2a_pb_scan.c` now keeps its own GET — a physical address, like the register
— and walks the way the DMA engine does: it follows `JUMP` (old and new style),
`CALL` and `RETURN` (one level of subroutine, as on NV2A), and stops when GET
reaches PUT. The ring's wrap is itself a JUMP back to the start, so following
it replaces learning the ring's bounds. A jump or call outside RAM means the
walk is out of step; it snaps GET to PUT and logs `[PB] bad target ...` with
the last commands it decoded. If the title moves GET itself (XDK D3D resets the
ring by writing `DMA_PUT` and `DMA_GET` together) the walker resyncs, and it
starts at the title's first GET, so device state sent before the first
kickoff — the depth function, for one — is not lost.

`tests/nv2a_pb_walk` checks the walk with a stubbed executor: `CALL` and
`RETURN`, `JUMP`, non-increasing methods, a resync, and a bad target.

## Answering the Title While It Runs

XDK D3D asks the GPU questions while it submits, and the executor has to
answer them from inside the walk, because the thread that executes the ring is
the thread that would otherwise answer.

- **Kickoff.** Every kickoff sets `0x100410` bit 16 and spins until it clears.
  With the bits cleared only between passes of the poll loop, one pass can be a
  whole rendered frame, so a level load — thousands of kickoffs — looked
  frozen. The walker now clears them every 256 words
  (`xbox_Nv2aAckBusyBits`) under `RECOMP_PB_WALK=dma`. The segment scan does
  not: there the kickoff is answered at the top of each pass, so the title
  stays one kick ahead of the executor. Answered mid-segment too (tried for
  *Fable*, after every draw batch), the title ran further ahead, saw the GPU
  behind by `DMA_GET` (published when a segment ends), took D3D's "GPU far
  behind" path and waited in the `0x400B10` loop below, which the segment
  scan does not latch: frozen after 1115 flips.
- **Kickoff as events.** A title override of D3D's kickoff wait can call
  `xbox_Nv2aKickWait(reg, mask)` (*Fable*'s `sub_008556D0` does): the title
  sleeps until the ack thread clears the bit and the ack thread, with nothing
  to walk, sleeps until the next kick, instead of both polling (in *Fable*'s
  Oakvale 85 % of the main thread and 7-18 % of the executor). Every wait is
  timed (1 ms, `RECOMP_ACK_IDLE_US`), so a lost wake-up costs that much. The
  `DMA_PUT` store that follows the wait wakes nothing, so the ack thread
  yields for up to 200 us after an ack that released the title.
- **Fence mirrors.** A project that registers `xbox_Nv2aMirrorFence` has the
  poll thread copy the title's "submitted" fence into its "consumed" one. The
  walk now follows every CALL and JUMP, so a pass can be long, and a mirror
  ticked only between passes lags the title by a whole walk. D3D then takes its
  fence wait, which a mirrored fence cannot satisfy (Burnout 3 hung there at its
  first menu). `xbox_Nv2aAckBusyBits` ticks the mirrors as well, so they keep
  pace from inside the walk.
- **Semaphore.** `BACK_END_WRITE_SEMAPHORE_RELEASE` (`0x1D70`) writes its value
  where `nv2a_pb_set_semaphore_target()` was told, once everything before it
  has run. `SET_SEMAPHORE_OFFSET` is not added: in *X-Men Legends* it held
  `0xFF000000` at times. With no target handed over, the executor resolves it
  as the GPU does (`sem_resolve`, XBA-349): the handle of
  `SET_CONTEXT_DMA_SEMAPHORE` (`0x01A4`) is looked up in RAMHT (RAMIN, where
  `NV_PFIFO_RAMHT` `0x2210` says), its entry names the DMA object, and the
  object gives the page and the limit; `SET_SEMAPHORE_OFFSET` is added there,
  and refused past the limit. The title's D3D writes all of it itself, so no
  device layout is needed: D3D8 4361 (*Crash Bandicoot: The Wrath of Cortex*),
  whose device the D3D service does not find, stopped after one flip without
  it. D3D8 5849 leaves handle 8, page `0x1000`, limit `0x20`, which is the
  `0x80001000` its device holds. Only under the DMA walk and never over a
  mirrored fence; `RECOMP_SEMAPHORE_DMA=0` turns it off. Test:
  `tests/nv2a_pb_semaphore`. How a title's fence wait uses it is in
  [D3D8LTCG Device Context](d3d8ltcg-device-context.md#when-something-does-read-the-pushbuffer).
- **Method `0x0310` on subchannel 5.** D3D's `KickOff` ends every kick with it,
  carrying `((pushbuffer address * 8 | fence & 0x1F) << 2) | wrap & 3`. The
  GPU latches it in PGRAPH `0x400B10`, and D3D waits for the fence bits there.
  The executor latches the value. Without it `0x400B10` read 0 and the wait
  ended only when the semaphore was a multiple of 32.
- **Scanline.** `NV_PCRTC_RASTER` (`0x600808`) is the line being scanned out,
  and all that D3D's `GetRasterStatus` reads: 0, or a line past the shown
  buffer's height, means "in vertical blank". Nothing scans out here, so it
  read 0 for ever and a title waiting for the blank to be over spun without a
  kernel call. It now runs from each vblank through every line of the frame,
  the blank's included (`nv2a_raster_line.h`). The poll thread stores it once
  per pass; lifted code that reads the register gets the line of that moment
  (`xbox_NvRasterAt`), since a title may wait for a window of a few lines.
  Test: `tests/nv2a_raster_line`.
- **`DMA_GET`.** It is the GPU's fetch pointer — nothing at or past it has been
  read — and D3D's fence wait relies on that: when its fence is far enough
  ahead of GET it patches a "wake me" software method into the pushbuffer at
  the fence and sleeps on an event. GET used to move only when a walk reached
  PUT, so it lagged the executor by up to a whole kick; D3D then patched
  commands the executor had already passed and slept for good. The walker now
  publishes its position before every command, and finishes on PUT. A GET that
  is not the value it last wrote means the title moved it (the ring reset), and
  the walk follows it rather than overwriting it.

## Switches Read Once

The NV2A poll thread paid for `getenv()` on every method — it scans the whole
environment, and a 3D frame is millions of methods. Debug switches are read
once, and the answer "not set" is cached as well as "set": a cache that only
remembered "set" ran `getenv` on every pass of the default path, where neither
`RECOMP_PB_SCAN` nor `RECOMP_PB_EXEC` is set. The method inventories (the
survey's and the unhandled-method ranking) are indexed by method instead of
searched: the survey's search was about 40% of the thread in a *X-Men Legends*
level.

## Fixed-Function Transform

Batches drawn with `SET_TRANSFORM_EXECUTION_MODE` (`0x1E94`) on "fixed" used to
count as "not screen-space" and be skipped unless their positions already
happened to be pixels:

```
rasterised 0 triangles; 8073 batches skipped as not screen-space
```

D3D uploads a composite matrix — world × view × projection × viewport — with
methods `0x0680`–`0x06BC`, and a viewport offset with `0x0A20`–`0x0A2C`, which
the executor keeps in the constant file at `c[59]`. With a composite matrix
uploaded and a fixed-function mode, `ffp_vertex()` transforms attribute 0,
divides by w and adds the offset, and hands the result on in the shape a vertex
program produces. So a fixed-function batch shares everything after the
transform with a program batch: near-plane clipping, the four texture stages,
the combiners and the depth buffer. The 16 floats apply as
`clip[i] = Σ M[4i+j] · pos[j]` (translation in `M[3]`, `M[7]`, `M[11]`),
**not** as a row vector times the matrix; the other order puts every vertex
near `(0, 0)`. `RECOMP_FFP_TRACE` prints the matrix and a few raw and
transformed vertices, which is how the order was found.

Inline batches (`INLINE_ARRAY` and `SET_VERTEX4F`, which D3D's Begin/End and
`DrawPrimitiveUP` produce) go through the same transform. They used to be left
to the screen-space guess, which skipped *KOTOR*'s whole GUI: unit quads under a
composite matrix of `640 0 0 0 / 0 -480 0 480`. `RECOMP_FFP_INLINE=0` brings
the old reading back and `=2` transforms only the inline batches the guess
would skip; both are an A/B switch for one release.

Texture coordinates are taken from the attribute streams as they are, with no
texture-coordinate generation or texture matrix; there is no fog coordinate,
specular, or point sprite.

### Lighting

With `SET_LIGHTING_ENABLE` on, the diffuse colour is computed per vertex from
the normal and up to eight lights, and the vertex's own colour stream is
ignored unless `SET_COLOR_MATERIAL` routes it in. Using the colour stream
anyway is what drew every lit mesh — characters, streets — black. XDK D3D
pre-multiplies the material into the light colours and folds emission and
ambient into `SCENE_AMBIENT_COLOR`, so the hardware sum is

```
colour = scene_ambient + Σ atten_i · (ambient_i + diffuse_i · max(0, N·L_i))
```

in eye space, alpha from `SET_MATERIAL_ALPHA`. When `SET_COLOR_MATERIAL` takes
the ambient from the vertex, D3D leaves the scene's ambient light in
`SET_MATERIAL_EMISSION`, and vertex colour × emission is added: all the light a
mesh with baked vertex lighting gets (Ninja Gaiden Black's rocks). Its emission
field, when it names the vertex, puts the vertex colour in `scene_ambient`'s place. The registers are read from a
mirror of the last value written to every 3D-class method (`s_reg`), because
lights and material colours are the kind of state the executor does not model
one field at a time. Normals go through the model-view matrix itself rather than
the inverse transpose (exact for rotations and uniform scale); there is no
specular, no spot cone, no back-face colour and no skinning.

### Normals facing away

Some meshes store normals that face away from the camera, and that is
authentic: a write watch traced the road normal `(0, -1, 0.03)` to the title's
file reader (*X-Men Legends*), and it equals `(v1-v0)×(v2-v0)` of the first
triangle. The model-view matrix mirrors (determinant −1) and culling is off, so
with `max(0, N·L)` those surfaces got only the ambient term.

What makes such a mesh look right on hardware is not established:
*X-Men Legends* writes `0x17C4` (two-sided lighting) as 0, and xemu uses front
colours only. So by default `lit_color` lights the normal as stored.
`RECOMP_FFP_FLIP_NORMALS` flips an eye-space normal that points away from the
eye instead — two-sided lighting with the back material equal to the front, per
vertex and not per face. It is a compatibility option, not hardware behaviour:
a game project sets it for a mesh it has seen need it, so it cannot change how
another title is lit. Check against xemu or hardware if a surface ever looks
lit from the wrong side.

## Anti-Aliased Surfaces

With multisampling on, the surface is 2× (or 2×2) the logical size, and
`SET_SURFACE_FORMAT` bits 12–15 say which. The executor used the logical
640-pixel width with the real 5120-byte pitch, got 8 bytes per pixel, and wrote
`0 pixels`. The clip rectangle is now scaled by that factor, and so are the
positions that come out of a vertex program or the composite matrix (the
viewport the title programs is in logical pixels). The near-plane clipper takes
its viewport scale and offset from the same place, so clipped triangles land
where unclipped ones do. The framebuffer window takes every other pixel of a
2×-wide surface instead of showing it black, and the host-side depth buffer is
wide enough for 1280×960.

## Which Surface a Flip Shows

`FLIP_STALL` names no surface. The executor shows one drawn since the previous
flip (`note_drawn`), chosen by what the display can scan (`frame_rank`), then by
size: a linear surface with the pitch `AvSetDisplayMode` gave (doubled when it
is anti-aliased), then any other linear surface, then a swizzled one. By size
alone, a title that draws 640x480 frames and also a 1024x512 texture had the
texture shown, its picture in the left 640 of 1024 columns
(`tests/nv2a_ffp_backend`, `nv2a-present-surface`).

Sizes are compared without the anti-aliasing (`frame_size`), and at equal size
the surface that has none wins: D3D may stall for the flip after the next
anti-aliased scene is drawn, and Beyond Good & Evil then showed that scene
instead of the frame, without the menu labels it adds to the frame.
A whole frame at the address `AvSetDisplayMode` named (`held_is_display`) keeps its place whatever is drawn
after it: Psychonauts copies its scene there first and then runs its glow through surfaces of the same shape.

A flip can come before the frame is in the display's buffer (`flip_before_copy`): Soulcalibur II now and then flips
between its 640x825 scene and the copy that shrinks it. The console goes on scanning out the frame before, so nothing is
shown for that flip and the window keeps its picture.

## Index Width

The index list was `uint16_t` and held 4096 entries, but `DRAW_ARRAYS` starts
are 24-bit, so vertices past 65535 wrapped to the start of the buffer and big
batches were cut short. Indices are 32-bit now, batches may hold 65536, and
`ARRAY_ELEMENT32` (`0x1808`) is handled. An index comes from the pushbuffer, so
`fetch_attr` checks every vertex read against guest memory (ordinary RAM and the
contiguous window); a read outside it returns no vertex and the batch is dropped.
`SET_VERTEX_DATA_ARRAY_FORMAT` size 7
(`3W`) reads as three components.

## Render Back Ends

`nv2a_backend.h` is the interface. A game project registers `clear`, `draw` and
`flip`, and receives:

- the colour surface and its anti-aliasing factor;
- triangle lists in surface pixels, **already clipped at the near plane** by the
  executor, with per-vertex colour, `1/w`, and texel-space UVs — whichever path
  produced them (program, fixed-function or pre-transformed);
- the texture the batch samples (`nv2a_backend_decode_texture` decodes every
  format the executor can sample), with its mip level count and filter word;
- blend, alpha, depth, colour-mask, cull and stencil state in the NV2A's own
  enum values.

All calls come from the NV2A poll thread, one at a time, so a back end can
create its window and device lazily and pump messages from `flip`.

Things a back end should get right. These come from a Direct3D 11 back end
written against this interface for one title; that back end is not in this
tree, so treat them as advice from one implementation, not as tested behaviour
of the code here:

- **Window z is compared as it is.** `SET_CLIP_MIN`/`MAX` only clip. A title
  narrows the range for a low-detail layer so it is cut off near the eye; a back
  end that rescales each draw's z over its own range makes that layer about 237
  times deeper (the figure from that back end's title) and puts it in front of
  everything near.
- **Stencil.** A title can mark pixels with a stencil-writing mesh and then draw
  a full-screen quad that only the marked pixels pass. A back end that ignores
  `stencil_*` draws that quad over the whole surface.
- **Cull from projected positions.** D3D11 decides facing after clipping, so a
  triangle that reaches behind the eye keeps its true winding; the NV2A decides
  from the projected, mirrored one. Decide culling per triangle from the
  projected screen positions and draw with the rasteriser's culling off.

A back end that sets `NV2A_BACKEND_CAP_PIXEL` in `Nv2aBackend.caps` also gets,
per batch, `Nv2aBatch.full` (each vertex with both colours, the fog factor,
the four stages' texture coordinates and clip-space w) and `Nv2aBatch.pixel`
(the register combiners, all four texture stages with their stage-program
mode, the fog colour, the clip-plane modes, and which of the CPU
rasteriser's three colour rules applies: combiners, stage 0 × diffuse, or the
screen-space path's texel-or-flat-colour). `nv2a_backend_texture_bytes` gives
the guest bytes a texture occupies, for hashing. The GL back end
(`src/gpu`, [gpu-backend.md](gpu-backend.md)) is built on it. Without the
flag a back end sees stage 0 and the diffuse colour, as before.

The executor reports `[GPU] render X ms/frame` next to the fps line: wall time
spent drawing per frame (batches, clears, the present sync), whichever path
draws.

## Switches

| Variable | Does |
|---|---|
| `RECOMP_PB_SCAN` | read-only survey of the pushbuffer; ranks what is not implemented |
| `RECOMP_PB_EXEC` | execute it |
| `RECOMP_PB_WALK=dma` | walk the pushbuffer like the DMA engine (JUMPs, wraps, GET per command, the `0x0310` latch) instead of scanning each submitted segment; see [The DMA Walk Is Opt-In](#the-dma-walk-is-opt-in) |
| `RECOMP_PB_RUNS=0` | send every word through the dispatcher; see [Data Words by Runs](#data-words-by-runs) |
| `RECOMP_PB_EXEC_VERBOSE` | per-batch trace |
| `RECOMP_FFP_TRACE` | composite matrix and sample vertices of the first fixed-function batches |
| `RECOMP_TEX_BILINEAR` | the CPU rasteriser blends the four nearest texels of every textured pixel instead of taking the nearest one, whatever `SET_TEXTURE_FILTER` asked for. All three sampling paths: pixel-position batches, the perspective path and the register-combiner stages. Off by default: nearest texel. No mip levels, so a minified texture is not blurred by level. A GPU back end has its own filtering and is not affected |
| `RECOMP_TEX_ANISO` | `8` or `16`: anisotropic filtering on the CPU rasteriser, implies `RECOMP_TEX_BILINEAR`. Up to that many bilinear taps along the longer of a pixel's two texel gradients, so a floor or wall seen at a slant averages along its stretched axis instead of aliasing. Any other value leaves it off. Gradients are exact per triangle for pixel-position batches and taken one pixel over on the perspective path, which costs two more texture-coordinate evaluations per pixel, so it is slower. No mip levels. Off by default |
| `RECOMP_FFP_INLINE` | `1` (default) inline fixed-function batches go through the composite matrix; `0` the old screen-space guess; `2` transform only the inline batches the guess would skip. A/B switch for one release |
| `RECOMP_FFP_FLIP_NORMALS` | light the side of a fixed-function mesh that faces the viewer, even when the title left two-sided lighting off. Not hardware behaviour: a compatibility option for a game project to turn on, off by default |
| `RECOMP_STRIP_ALT_WINDING` | emit every odd triangle of a triangle strip with its first two vertices swapped, so all of a strip's triangles wind the same way, as a strip does on hardware. Off by default: the executor emits `(i, i+1, i+2)` for every `i`. A back end that culls, or lights two-sided, from the winding drops or back-lights every second strip triangle without it |

## Data Words by Runs

Most of a frame's words are data: index lists (`0x1800`, `0x1808`), vertices written into the stream (`0x1818`) and
vertex program constants (`0x0B80`-`0x0BFC`). None has an effect beyond its place in a buffer and the register file, so
both walks hand such a run to `nv2a_pb_exec_run` in one call instead of one dispatcher call a word. The run stops at
PUT, at the end of RAM or at the header's count; any other method, a trace, or `RECOMP_PB_RUNS=0` goes word by word.
`tests/nv2a_pb_run` compares the executor's whole state after random streams both ways, in both walks.

## The DMA Walk Is Opt-In

`RECOMP_PB_WALK=dma` turns on the DMA-engine walk; without it the executor
scans each segment between the previous `DMA_PUT` and the new one, as it did
before the walk existed.

The walk is the more faithful of the two, and that is the reason it is opt-in.
Told exactly how far the GPU has got (`DMA_GET` per command and the `0x0310`
latch), XDK D3D's fence code takes its "GPU far behind" path: it patches a
software method (`NO_OPERATION` with a value) into the pushbuffer and sleeps on
an event that the GPU's interrupt for that method sets. Until the runtime
delivers that interrupt, a title that runs under the segment scan can freeze
under the walk on the first screen whose pushbuffer makes the walk long
enough. Burnout 3 did, at its Crash Nav menu, with the main thread in
`KeWaitForSingleObject` under D3D's fence wait.

Turn the walk on for a project that delivers the GPU's software-method
interrupt, or to bring up a title the segment scan draws wrongly. For the fence
wait that is method 5: a software-method hook that sets the fence event with
`xbox_KeSetGuestEvent()` (see [D3D Software Methods](#d3d-software-methods)),
D3D built the event itself, which is a guest event by default (with
`RECOMP_TITLE_KEVENTS=0`, that one event adopted with `xbox_KeAdoptGuestEvent()`:
the D3D service does so for a device it found at run time). The walk is the
default in a title project: the D3D service (`src/kernel/recomp_d3d_service.c`)
sets `RECOMP_PB_WALK=dma` unless something already did, since D3D8LTCG's fence
wait spins on the 0x0310 latch (PGRAPH 0x400B10), which only the walk keeps
honest (it was the `profiles/xdk/d3d8ltcg` layer's choice). `RECOMP_PB_WALK=scan`
keeps the segment scan.

## The Segment Scan Follows Jumps

The default walk (`nv2a_pb_scan_segment`, called from the NV2A poll loop) runs
the commands between the previous `DMA_PUT` and the new one. It used to stop at
the first top-level `JUMP` and to treat a PUT below the previous one as a wrap
whose bounds it learned from the lowest and highest PUT seen. Both lost
commands:

| Case | What was lost |
|---|---|
| XDK `D3DDevice_RunPushBuffer`: a `JUMP` from the ring into a recorded pushbuffer, which ends with a `JUMP` back to the word after the first one | everything from the jump to PUT, up to 30 KB per jump in *Fable*, with the visibility reports (`GET_REPORT`) the title then waits on for good (`sub_0012F7F0`) |
| a wrap whose `JUMP` to the ring's base lies beyond every PUT seen before | the commands between the highest PUT and the jump (22 KB at once in *Fable*) |

The walk now goes from the previous PUT to the new one following every `JUMP`
(old and new style), so a wrap is just a jump to the ring's base. At the top
level it ends when it arrives exactly at PUT — an external pushbuffer can sit
above PUT, and after a wrap the whole walk does. A title that moved `DMA_GET`
itself (XDK D3D's ring reset writes it with PUT) has the walk start at that GET.
`CALL`/`RETURN` are unchanged (one level).

A walk that never arrives at PUT is dropped and counted (`[PB] ... walks that
missed PUT` in the report; the first one also logs `[PB] runaway segment walk
(...)`): a top-level jump taken twice in one walk — same word, same target,
which a ring consumed once per kick never does; it is the shape of a re-run
pushbuffer whose return `JUMP` still holds the previous run's target, see
[D3D Software Methods](#d3d-software-methods) — a jump outside RAM, or 0x100000
words without reaching PUT.

`tests/nv2a_pb_walk` checks it: a recorded pushbuffer and its return jump (new
and old style), a wrap beyond every earlier PUT, a return jump patched by a
software method, an unpatched one (stopped, counted), a jump to itself, a jump
outside RAM; each method is executed exactly once.

## D3D Software Methods

XDK D3D uses `NV097_NO_OPERATION` (`0x0100`) with a non-zero value as a
software method: the GPU stops and raises a PGRAPH interrupt, and D3D's handler
reads the value from PGRAPH (`TRAPPED_DATA_LOW`, `0x400708`). The low five bits
say which method, the rest is its payload. Seen in *Fable* (dispatcher
`sub_00859C40`):

| Type | Handler does |
|---|---|
| 1 | swap bookkeeping: the flip hold uses its interval (`nv2a_flip_hold.c`) |
| 5 | `KeSetEvent` on a fence event: the one D3D's `BlockOnTime` sleeps on, with no timeout, after patching this method in at the fence it waits for when the GPU is more than 0x2000 bytes behind. Often a KEVENT D3D built itself (no `KeInitializeEvent`), a guest event by default (`RECOMP_TITLE_KEVENTS=0` turns that off); a hook sets it with `xbox_KeSetGuestEvent()` (`kernel.h`) |
| 6, 7 | `D3DDevice_InsertCallback`: calls `[0x401A88]` with `[0x40186C]` (methods `0x1D8C`/`0x1D90` pushed just before: PGRAPH's ZSTENCILCLEARVALUE and COLORCLEARVALUE). the D3D service queues `routine(context)` on the DPC path (`xbox_DpcQueueGuestCall`, refused when the routine is not code); `RECOMP_D3D_CALLBACKS=0` leaves them unserviced |
| 8, 9 | PGRAPH RDI writes, a register poke: GPU-internal state the executor does not read (it keeps its own), so the D3D service acknowledges them; the first payloads are printed (`[D3D] software method 8 ...`). Seen: *Fable* ~30 a frame in-world, *Burnout 3* ~80 a second in a race, *Black* 1 x 8 and 12 x 9 at start |
| 0xC, 0xD, 0xE | deferred `RunPushBuffer`: patch the return `JUMP` (and fixups) of a recorded pushbuffer that is run again before the GPU passed its previous run |

The 0xC–0xE ones matter for the walk: until the handler has run, the recorded
pushbuffer's last word still jumps back to where its previous run came from,
and the walk loops (see [The Segment Scan Follows Jumps](#the-segment-scan-follows-jumps)).

The executor calls a hook the game project registers,
`nv2a_pb_set_software_method_hook()` (`nv2a_backend.h`), for every software
method except the swap, on the executor thread, before it reads the next
pushbuffer word — the GPU waits for the handler on the console too. The
title template registers the XDK D3D service's (`src/kernel/recomp_d3d_service.c`,
formerly the profile layer `profiles/xdk/d3d8/d3d8.c`): it services 0xC–0xE
exactly as D3D's RunPushBuffer helper does (*Fable*'s `sub_00855860`) and
answers 5 with `xbox_KeSetGuestEvent()` on the fence event (*Burnout 3*), on
the device it finds at run time. The report counts
what was serviced and, by type, what was not (`[GPU] software methods: ...`).

**RunPushBuffer nodes (0xC–0xE).** The payload names a node
`{ return target | flags, next, slot, fixups, base }`: `slot` is the recorded
pushbuffer's last word (its return `JUMP`, `base + size - 4`), `base` its first,
`fixups` the caller's `D3DFixup` list (`{ size, offset, bytes }` entries to
`base + offset`, ended by size `0xFFFFFFFF`, applied when flag bit 29 is set),
`next` the following node of the chain. For a device found at run time the
service checks each write against that structure, not against where D3D's
callers keep their data. Each guard, what it refuses, and why it holds:

| Guard (report name) | Refused | Why it holds |
|---|---|---|
| node (`nodes`) | a node whose 20 bytes are not in mapped guest memory (low RAM per `xbox_GetMappedSize`, or the contiguous window); the chain stops there, nothing written | 0xD nodes are in D3D's table inside the device (the image), 0xC/0xE nodes in the ring (`payload \| 0x80000000`), and `next` names one or the other; anything else is a misread layout. It used to read any address. |
| slot (`slots`) | a return slot whose 4 bytes are not in the contiguous window; the chain stops there | the GPU runs the pushbuffer, so it is contiguous memory (`CreatePushBuffer`, or a title's own contiguous buffer); a node whose slot is not was not built by `RunPushBuffer`, so its `next` is no better. It also refused before, silently after four lines; now the end of the window is checked too (a slot at `0x83FFFFFE` straddled it). |
| fixup list (`fixup lists`) | the list may be anywhere in mapped guest memory (they are on the title's heap: *Fable*'s at `0x0129xxxx`), each entry at most 64 KB, the list at most 1 MB; every destination inside the node's own pushbuffer (`base <= to`, `to + size <= slot`, no wrap). A refused list stops at the entry refused (earlier entries stay applied, the return `JUMP` is patched anyway) | WP-A, below |
| pending count (`pending counts`) | on a build whose RunPushBuffer offsets the layout table does not confirm, a count that does not read as one (0, or above 4096) is left alone | the offset is the fallback's guess there, and decrementing a dword that is not the count corrupts the device. On a confirmed layout (D3D8LTCG 5849) the count is decremented as D3D's handler does, whatever it reads. |
| chain (`chains`) | a chain longer than 4096 nodes is cut (also with the device given) | each node's `next` is set to -1 as it is taken, so a cycle ends by itself; only a chain through garbage gets that far. |

The first four refusals of each kind are printed (`[D3D] RunPushBuffer method
...`), and every one is counted in the report line, one suffix per kind with a
non-zero count: `[GPU] software methods: ...; fixup lists refused 3; slots
refused 1` (`recomp_d3d_describe_refusals`, handed to the executor with
`nv2a_pb_set_software_method_refusals`). A method the mask leaves out, or one
that comes before the device is known, is not serviced and is counted under
`not serviced (type:count)` in the same line. The semaphore watch prints a GPU
semaphore pointer it does not hand over because it is not in the contiguous
window (`[D3D] device ...: GPU semaphore pointer ... not handed over`, first
four); it reads the device found or given directly (a static), and only with
`RECOMP_D3D_DEVICE_PTR` alone what the slot holds.
A build whose ring or semaphore moved is found by shape once the executor has
resolved the semaphore (`recomp_d3d_scan_shape`, XBA-365): the device is the
one address a dword of the image names whose first dword lies in a ring its
first dwords give, which holds the semaphore's address and the event pair.
`[D3D] ... device layout read from its shape: ring +0x.., semaphore +0x..,
fence event +0x..` says what was read. RunPushBuffer's pending count is then
left alone, and method 0xD stays unserviced.
D3D8 builds before 4000 number their methods `0x300 | 4 * n`. Of those, `0x304`
(one per swap) is serviced: their Swap waits for a count of finished swaps that
only D3D's interrupt handler advances (`early_method`, XBA-364). `0x310` sets the
fence event, as 5 does later: without it a wait for a fence far behind never ends.
A swap or a fence event that comes before the device is found is kept and answered
once it is (`settle`): the first two swaps do.
When no device is found, the log says so after 10 s, with the semaphore the
executor resolved by itself and `[D3D] layout hints for the table: semaphore
pointer 0x..., event pair 0x...`: where the image holds the semaphore's address
and D3D's two events, what a new `k_layouts` entry needs. The fence event and
RunPushBuffer stay unserviced for that title until then.
`next` is taken with an atomic exchange: the title links a new node with a
compare-exchange on it from its own thread. An earlier rule (XBA-80 to 98bb6bb)
asked for the *list* to be in the contiguous window, which
dropped every deferred list of *Fable* silently: sub-meshes drawn in two passes
then showed the other pass's texture for a frame or two. With the device given
(`RECOMP_D3D_DEVICE[_PTR]`) the writes are unchecked, as D3D's handler does.
`tests/recomp_d3d_service` covers the accepted list, each refused destination,
oversized and endless lists, a chain of two nodes and the given device; and
for the other guards (WP-C) the slot at the window's last word and straddling
its end, a node past the window and a `next` outside guest memory, a node of
D3D's table named by `next`, a 4097-node chain, the pending count on an
unconfirmed and a confirmed layout, the report suffix, the semaphore watch,
`RECOMP_D3D_DEVICE` alone (variant `devonly`: every method serviced, not
searched for) and `RECOMP_D3D_SW_METHODS=0x1000` (variant `swmask`: 0xD and 0xE
left unserviced).

### Why not the title's own handler

Delivering the interrupt to the title's D3D (PGRAPH_INTR, NSOURCE, the trapped
method and data, PMC_INTR_0 bit 12, then its ISR and DPC) would service every
type without a per-title hook. It does not work against this runtime yet:

- D3D's DPC (`sub_008595E0` in *Fable*) loops while its PGRAPH handler returns
  non-zero, and that handler returns PGRAPH_INTR as read back after its
  write-1-to-clear acknowledgement. The NV2A registers are plain memory here:
  writing the value back leaves it set, so the DPC re-runs the method (patches
  twice, decrements D3D's pending count twice) and never leaves. The vblank
  gets away with a watcher thread because its ack is a visible change; this one
  writes the value that is already there. It needs a trapped PGRAPH page or a
  write-1-to-clear model.
- The DPC is shared with the vblank, which the timer thread delivers; running
  it synchronously on the executor thread races that delivery (both mask and
  unmask `PMC_INTR_EN_0`), and the executor thread has no guest stack or TIB.

What the D3D service services without any title address (XBA-80, XBA-94): 5 and
0xC–0xE on the device it finds, 8 and 9 acknowledged, 6 and 7 queued as a
guest call at DPC level (a KDPC from a small pool, typed so `kernel_run_dpc`
calls the routine with its one argument, cdecl, registers put back after).
