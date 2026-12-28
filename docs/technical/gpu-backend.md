# GPU Back End (XBA-27)

The pushbuffer executor ([pushbuffer-executor.md](pushbuffer-executor.md))
renders on the CPU by default. In a 3D scene that is the frame-rate limit: on
Fable in-world, 41 % of the executor's time goes to the vertex-program
interpreter and 47 % to the rasteriser, on one thread. The GPU back end moves
the per-pixel half (rasteriser, texturing, register combiners, depth, stencil,
blending) to OpenGL. `RECOMP_GPU=1` selects it; it is the default on Android
(XBA-119, `RECOMP_GPU=0` keeps the CPU rasteriser), the CPU rasteriser stays
the default on desktop and is unchanged. `RECOMP_GPU=vulkan` is a second GPU
back end being written ([Vulkan](#vulkan-experimental)); everything else on this
page is about the OpenGL one.

Stages: **7a** interface (done), **7b** GL back end with CPU-transformed
vertices (done), **7c** vertex programs in GLSL (7c-lite done: programs in
GLSL, attributes gathered on the CPU), **7d** surfaces and readback, **7e**
presenting from the GPU. The last section lists what 7c–7e have to do.

## Layout

| File | Role |
|---|---|
| `src/kernel/nv2a_backend.h` | The interface. `NV2A_BACKEND_CAP_PIXEL` gives a back end the full vertex (`Nv2aVertexFull`) and the pixel state (`Nv2aPixelState`) with every batch; `zpass_read` returns visibility-test counts. |
| `src/gpu/nv2a_gl.c` | The back end: render targets, texture cache, state, draws, readback, queries. |
| `src/gpu/nv2a_gl_shader.c` | Combiner program → fragment shader, one per pipeline key. No GL calls. |
| `src/gpu/nv2a_gl_vsh.c` | Vertex program (nv2a_vsh_interp.c encoding) → GLSL vertex shader, one per program hash. No GL calls. |
| `src/gpu/nv2a_gl_scale.c` | Internal resolution policy (which targets scale) and rectangle rounding. No GL calls. |
| `src/gpu/nv2a_gl_context.c` | Headless context: CGL (macOS), EGL pbuffer or surfaceless (Android, Linux); loss detection. |
| `src/gpu/nv2a_rt.h` | A colour surface in guest memory: its layout, its pixels to and from RGBA8, what the guest CPU changed. Used by both back ends; no graphics API. |
| `src/gpu/nv2a_gpu.c` | Which back end draws (`RECOMP_GPU`): Vulkan, with OpenGL behind it, or OpenGL. |
| `src/gpu/nv2a_vk.c`, `nv2a_vk_pipe.c`, `nv2a_vk_tex.c`, `nv2a_vk_geom.c` | The Vulkan back end ([below](#vulkan-experimental)), on [the Vulkan layer](vulkan-layer.md) (`src/vk/`). |
| `src/gpu/vk_shaders/`, `nv2a_vk_spv.h` | Its fixed shaders and their SPIR-V, written by `tools/gen_vk_shaders.sh`. |
| `src/gpu/nv2a_gl_api.h` | GL headers per platform: `OpenGL/gl3.h`, `GLES3/gl3.h`, libepoxy. |
| `tests/nv2a_gl_shader` | 400 random combiner programs through the generated shaders, each pixel compared with `nv2a_rc_eval`. |
| `tests/nv2a_gl_scale` | The internal resolution policy (0x121 / 0x2121 back buffer, swizzled and depth-only targets), the scale sticking to a scaled target's memory (Burnout 3's HUD clip and menu scissor, promotion, other pitch / swizzled), scissor rounding at 2.25, visibility count scaling, `RECOMP_GPU_SCALE_TARGETS` parsing, the variable that sets the scale (`RECOMP_GPU_SCALE` over `RECOMP_UPSCALE`, XBA-237). |
| `tests/nv2a_gl_upscale` | One pushbuffer scene (clears, a clip-rectangle clear, a smooth triangle, a quad under a surface clip, size-4 points, a line) through the real executor at 1x, 2x and 4x (XBA-237): host frames of 640n x 480n that, averaged n x n, match the 1x picture (edge pixels only), points of n² times the pixels, lines n thick where the context has wide lines, and guest read-backs of 640x480 that match 1x and write nothing past the surface; the scale taken from `RECOMP_UPSCALE`. |
| `tests/nv2a_gl_vsh` | 600 random vertex programs plus ILU/a0 edge cases through the translator (transform feedback), compared with `nv2a_vsh_interp.c`; eight deliberate translator mutations must be caught. |
| `src/kernel/nv2a_coverage.c` | What is not drawn, by name (XBA-120): the NV2A texture format table, xemu's method names, the registry the report and the status file read. |
| `tests/nv2a_coverage` | The executor over a fake guest memory: the format table against the decoder, method names, each gap counted once per batch and reaching the status file. |
| `tests/nv2a_gl_coverage` | Pushbuffer methods through the real executor into the back end (GL and forced GLES 3.0), pixels read back: points and lines from the screen-space, fixed-function and vertex-program paths, point sprites; then mip chains, cube and volume textures, the added formats (XBA-120). |
| `tests/nv2a_gl_backend` | The back end itself (nv2a_gl.c included) on a real context and a fake guest memory: guest CPU writes into targets (clean, dirty, host present, scaled 16-bit, swizzled, none), the scratch depth growing, an anti-aliased surface presented. `-cpu-writes-off` runs the same cases with `RECOMP_GPU_CPU_WRITES=0` and expects them wrong. |
| `tests/nv2a_vk_backend` | The same scenes through the OpenGL and the Vulkan back end, the same bytes wanted; no Vulkan driver, and a device lost between two frames, both ending on OpenGL; no error from the Vulkan validation layer. |

The GL tests are built twice on Linux: for desktop GL 3.3 core and, with
`NV2A_GL_FORCE_ES=1` (nv2a_gl_api.h), for the GLES 3.0 path Android runs
(GLSL ES header, GLES read formats, `GL_ANY_SAMPLES_PASSED`), through
libepoxy on an EGL ES context; the `-es` entries run with Mesa held to GLES
3.0 (`MESA_GLES_VERSION_OVERRIDE=3.0`). In a container Mesa's EGL finds no
display: every GL test sets `EGL_PLATFORM=surfaceless`, so CI runs them on
llvmpipe instead of skipping (before XBA-119 they all skipped there).

One code path for desktop GL 3.3 core / macOS 4.1 core and GLES 3.0: the
GLSL is the common subset of `#version 330 core` and `#version 300 es`, and
the version line is chosen at run time (`nv2a_gl_glsl_header`). What the two
do not share is asked for at run time: S3TC (`GL_EXT_texture_compression_s3tc`),
depth clamp (core on desktop, `GL_EXT_depth_clamp` on GLES, else clamped in
the vertex shader), border clamp (core on desktop and GLES 3.2,
`GL_EXT/OES_texture_border_clamp` before), exact occlusion counts
(`GL_SAMPLES_PASSED` on desktop, `GL_ANY_SAMPLES_PASSED` on GLES). The
start-up line `[GPUGL] S3TC on|off, depth clamp on|off, border clamp on|off`
says which.

## Threading

The executor calls `clear`, `draw`, `flip` and the present hook on its own
thread, one call at a time. GL contexts are bound to a thread, so the back
end's context is **created on the executor thread at its first call and stays
current there**. It has no window (CGL headless context, EGL pbuffer); it
renders into framebuffer objects only. No other thread makes a GL call.

The SDL presenter keeps its own renderer on the main thread (Metal on macOS,
GLES on Android) and is fed exactly as with the CPU rasteriser: through guest
memory (or, with host present, the back end's own pixels at their own size:
"Host present" below). At `FLIP_STALL` the executor calls the back end's present hook
(`nv2a_backend_register_with_present`) before it snapshots the frame for the
window and for `RECOMP_FB_DUMP`, with the surface the flip presents. The
hook reads back that surface only -- see "Present" below. So the presenter,
the perf overlay, frame dumps and the Android surface need no change, and
the CPU and GPU paths can be compared frame against frame.

### Present

Only the presented surface is read back at a flip, and by default one frame
late: `glReadPixels` into a pixel pack buffer at flip N, mapped at flip N+1,
when the GPU has long finished frame N, and the window is handed frame N's
surface (whose bytes have just landed in guest memory) at flip N+1. The
executor is the bottleneck in-world (it walks frame N+1 while the GPU draws
frame N); a synchronous read made it wait at every flip for the GPU to
finish the frame, and on a tiler it also ends the render pass early. The
cost is one frame of display latency, invisible at 30 fps next to the
title's own input latency. A frame dump (`RECOMP_FB_DUMP_FLIPS`, the
periodic report's dump with `RECOMP_FB_DUMP`; without it the report arms
nothing) needs the frame it names in guest memory, so a flip
that dumps reads synchronously; so does every flip with
`RECOMP_GPU_PRESENT=sync`. A presented surface that was not drawn since its
last read-back is shown as it is.

Every other target stays on the GPU until something needs its bytes in
guest memory:

- a texture the GPU cannot sample it as (another format or shape, an
  offset inside it: "Render to texture" below) -- read back before the
  batch;
- its eviction (least recently drawn, 32 targets) or a change of its bytes
  per pixel;
- an out-of-memory reset of the GL objects (targets reseed from guest
  memory);
- `RECOMP_GPU_READBACK=all`: every target drawn since the last flip, at the
  flip, as before 7d -- for a title whose CPU reads its render targets
  (a save-game thumbnail read with `Lock`, a CPU post-process). Nothing
  traps guest CPU reads of a target: a title that reads one without
  sampling it on the GPU sees the bytes of the last read-back.

In Oakvale that is one read-back a frame (was 16 before 7d, 9 after direct
sampling). Measured on the M1 Max, back to back: the present costs 1.5 % of
the executor's samples asynchronously and 2.8 % with `RECOMP_GPU_PRESENT=sync`;
render time is the same within noise (19-20 ms/frame), because the
visibility reports resolved just before the present already wait for the
GPU there. Where reports do not drain the GPU first (a title without
visibility tests, `RECOMP_GPU_ZPASS=always`) and on a tiler, the
synchronous read is the one that waits for the whole frame.

#### Host present

With an SDL window, the presented target can skip guest memory altogether
(`RECOMP_GPU_PRESENT=host`; on by itself when `RECOMP_GPU_SCALE` is above 1,
since guest memory only holds 640x480). At flip N `gl_present` reads the
target at its **real GL size** into one of two pack buffers of its own
(`host_issue`); at flip N+1 it maps that buffer (`host_map`) and hands the
pointer back in `Nv2aPresentSurface.host_px` / `host_w` / `host_h` /
`host_pitch` / `host_format` (`NV2A_HOST_FORMAT_BGRX8888` from desktop GL's
`GL_BGRA` read, `NV2A_HOST_FORMAT_RGBX8888` from GLES's `GL_RGBA`), while flip
N+1's read goes into the other buffer. `FLIP_STALL` then calls
`xbox_FramebufferWindowPresentHost(px, w, h, pitch, format)` instead of
`xbox_FramebufferWindowPresent(va, pitch)` (src/gpu never calls src/video);
the window copies the pixels into a slot before the call returns, and
`gl_flip` unmaps the buffer. With `RECOMP_GPU_PRESENT=sync` (or frame
generation forcing it) the frame is read and mapped at its own flip.

- **Where the size comes from**: one accessor, `rt_present_source(r, &w, &h)`,
  returns the framebuffer and the real GL size of target `r`'s guest area
  (`r->w x r->h`), origin (0, 0), top row first: `r->fbo` and
  round(w·sc) x round(h·sc) for a target drawn at an internal resolution
  (see below), the guest size at 1x. Nothing else in the present asks for
  a target's size.
- **Guest memory**: a host frame does not clear `dirty` (guest bytes stale);
  "host frame issued" is tracked apart (`s_rt_host_serial`, the target's
  write serial at its last host read: a target not drawn since is not read
  again and the window keeps its frame). The native copy happens at every
  flip only with `RECOMP_GPU_READBACK=present` (or `=all`); otherwise the
  target is read back on demand like any other (texture fallback, eviction,
  out-of-memory reset). Guest CPU reads of the front buffer (a `Lock`) then
  see the bytes of the last read-back.
- **Not host frames**: headless runs (the presenter never called
  `nv2a_gl_set_display_size`: no host read-back at all), a flip that dumps
  (`RECOMP_FB_DUMP`, `_FLIPS`: synchronous native read-back into guest memory,
  the dump files are unchanged and 640x480), and frames the guest CPU wrote
  (no GPU target at the presented address). The window switches between
  guest and host frames from one flip to the next; a pending host frame is
  dropped when a guest frame comes between.
- **The window** (fb_present_sdl.c): slots carry width, height, pitch and SDL
  pixel format (general, so a frame pacer can feed them the same way);
  `xbox_FramebufferWindowPresentHost` has the same lifecycle hold and
  close handshake as the guest present. The streaming texture is re-created
  when the size or format changes (`[FBWIN] texture WxH` is logged); a host
  frame is filtered linearly unless it maps 1:1 onto the letterboxed
  rectangle, guest frames stay nearest. `SDL_RenderSetLogicalSize(640, 480)`
  is kept, so letterboxing and the perf overlay are unchanged.
  `xbox_FramebufferDumpBmp` (the companion's Screenshot) writes the shown
  frame at its own size. The Win32 GDI window takes no host frames (a stub
  returning 0) and never sets a display size.
- **Frame generation** (`RECOMP_LSFG=1`, [Frame Generation](framegen.md#presenter)):
  host frames go to the pacer (`framegen_pacer_submit_format`, BGRX or RGBX at
  their own size) instead of a slot, and the window shows the pacer's real and
  generated frames from its timed FIFO; the generator reopens when the size
  changes. The `[FBWIN] host frames ...: copy` figure is then the pacer's
  submit (copy and conversion) on the executor.
- **Cost** (M1 Max, 1x, Fable intro to Oakvale, windowed): read-back issue +
  map 0.16-0.24 ms/frame on the executor, the window's copy 0.045-0.055
  ms/frame (`[GPUGL] host present: ...` and `[FBWIN] host frames ...: copy`
  lines, every 600 frames). Picture: the same frame through both paths
  (target read back synchronously into guest memory next to the host read)
  differs by at most 7/255, mean 1.8-2.4/255 -- the X1R5G5B5 rounding of the
  guest path, which host frames do not have.

#### Present of an anti-aliased surface

The SDL window reads a guest frame as 640 pixels a row of pitch / 640 bytes.
A title that presents its anti-aliased back buffer as is (1280 samples a
row: AA 2x1 or 2x2 of the 640x480 frame) cannot go through guest memory: a
32-bit one was refused ("8 bytes a pixel"), a 16-bit 2x1 one read as 32-bit
garbage, with either rasteriser. With a window, the GL back end hands such a
surface (`nv2a_gl_present_needs_host`: pitch != 640 x bytes per pixel) over
as a host frame whatever `RECOMP_GPU_PRESENT` says, resolved on the GPU
first: when its format has an anti-aliasing mode and it is 1280 wide and/or
960 high (`nv2a_gl_aa_factors`), a linear blit to half size along each
doubled axis -- an exact box filter over the 2 or 4 samples -- into a
texture of its own (`s_aa_tex`), read back at 640x480 times the internal
scale. Fable's 0x2121 binding (640 real pixels) and Burnout 3's HUD clip are
not touched. Headless runs and frame dumps keep the full surface in guest
memory. The `[GPUGL] host present` line counts the resolved frames.

#### Zero-copy present

Stage 7e (XBA-308), on by default in a window; `RECOMP_GPU_ZERO_COPY=0`
restores the read-back paths above. The host present costs a `glReadPixels`
into a pack buffer, a map, a copy into the window's slot and an
`SDL_UpdateTexture` per frame (about 12 MB moved at 2.25x) plus one frame of
latency; zero-copy replaces all four with one GPU blit and shows the flip's
own frame.

- **Sharing.** `xbox_HostWindowMain` calls `nv2a_gl_present_share` once its
  renderer exists, with SDL's context current: the back end takes that EGL
  display and context (`nv2a_gl_context_share_window`) and creates its own
  context in the same share group, without reset notification (a share group
  must agree on it; the window's context has none). Needs SDL's `opengl` or
  `opengles2` renderer on EGL with the back end's client API (GLES on
  Android, desktop GL on Linux, where the window then sets
  `SDL_VIDEO_X11_FORCE_EGL`) and a context with sync objects (GL 3.2 /
  GLES 3.0, checked on `GL_VERSION`). macOS (Metal), another API, a refused
  share or `RECOMP_STATUS` (the compat runner hashes every frame) keep the
  read-back. The mode is logged once when the context is created:
  `[GPUGL] present: zero-copy (...)` or `[GPUGL] present: read-back (<why>)`.
- **Hand-over** (`src/video/fb_gpu_frame.h`). At a flip the window can take
  as a texture (`gpu_frames_wanted`, asked on the executor thread), the
  present hook returns an `XboxFbGpuFrame` as `host_px` with
  `NV2A_HOST_FORMAT_GPU` and pitch 0, so the executor calls
  `xbox_FramebufferWindowPresentHost` as usual (the lifecycle hold and the
  perf timing stay where they were; `nv2a_pb_exec.c` is unchanged). The
  window, under its present lock, calls `render(slot)`: the back end waits
  for the window's release fence of that slot (bounded, 100 ms), blits the
  presented target (`present_source`: the same source a host frame reads,
  anti-aliasing resolved) into the slot's own RGBA8 texture (re-allocated
  when the size changes), inserts an acquire fence and flushes. The slot is
  published like a pixel frame (`[FBWIN] zero-copy frames WxH`).
- **Draw.** The main loop waits for the acquire fence (bounded) and draws the
  texture inside SDL's renderer through `present_shader_draw_legacy`: the
  picture shader's program, or the area program with one tap and the
  filter SDL would use (nearest at 1:1, else linear), so the picture is the
  read-back one pixel for pixel. Every state SDL caches is put back
  (program, buffers, attributes, viewport, scissor, blend, active unit, the
  texture of unit 0), then the perf overlay and the shader badge go over it
  through SDL as before; a release fence follows each draw.
- **Read-back where pixels are needed.** `gpu_frames_wanted` says no, and the
  frame comes through the paths above, while frame generation runs (the
  pacer takes pixels; `RECOMP_GPU_PRESENT=sync` is forced as before), the
  video overlay is up (it composes on the CPU), or the letterbox zoom is on
  (`RECOMP_ASPECT_ZOOM` scans pixels); a frame refused at the last moment is
  read back synchronously (`pixels()`). Frame dumps (`sync`) and headless
  runs never use it. Screenshots, the overlay's first picture and save-state
  thumbnails (`xbox_FramebufferDumpBmp`, `fbwin_last_frame`) read the slot's
  texture back on the main thread; another thread asks it and waits up to
  2 s. Guest memory is not refreshed at a flip (as under host present, also
  at 1x now): `RECOMP_GPU_READBACK=present` restores that for a title whose
  CPU reads its front buffer.
- **Loss.** `SDL_RENDER_DEVICE_RESET` (the window's context re-created)
  turns zero-copy off for the run and tells the back end
  (`nv2a_gl_present_window_lost`), which drops its GL objects at the next
  flip as after a lost context and creates its next context alone. A lost
  back-end context does the same. The slot textures survive
  `gl_reset_objects` otherwise (a save-state load), since the window may
  still be drawing one. Pause and resume (Home and back) keep both
  contexts; the flip waits in the lifecycle hold as before.
- **Log.** Every 600 frames `[GPUGL] zero-copy present: N frames at WxH,
  x ms/frame (blit + fence), n read back for the window, n fence timeouts`
  replaces the `[GPUGL] host present` and `[FBWIN] host frames ...: copy`
  lines.
- **Tests.** `tests/nv2a_gl_upscale` step 6: the slot texture after
  `render` and the frame's `pixels()` equal the host frame exactly at 1x,
  2x, 4x (GL and GLES). `tests/fb_present_sdl` `gpu` / `gpuoverlay` /
  `gpuscan` (Linux, a display): a producer context in the window's share
  group, the window's picture identical to the same frame given as pixels,
  a screenshot from the guest thread, the shader badge, the perf overlay
  and scanlines over a zero-copy frame; under `opengles2` the desktop GL
  back end cannot share and the same picture comes as pixels.

Rejected for 7b: a command queue to a GL thread (one more copy of every
batch, and the executor would have to wait for readbacks anyway); a context
shared with the presenter (SDL's renderer owns its context, is Metal on
macOS, and sharing with it is stage 7e's problem, not a prerequisite).

`RECOMP_GPU` is read by `xbox_HostWindowMain` (fb_present_sdl.c) before the
guest starts, windowed or headless, which registers the back end; the
executor must be on (`RECOMP_PB_EXEC`). Unset, it means the platform's
default (`gpu_selected` in nv2a_gl.c): on for Android, off elsewhere. If the
context cannot be created (no EGL display, no GLES 3.0 config, a context the
driver refuses) the back end unregisters itself at its first call, logs
`[GPUGL] no GL context: falling back to the CPU rasteriser`, and the CPU
rasteriser draws; the executor does not call a back end again once it has
unregistered inside a call (the raw-batch retry did, through NULL, before
XBA-119).

## Internal resolution

`RECOMP_GPU_SCALE` (default 1): 2, 3, a decimal 1-4, or `auto`. Unset, the
setting every console shares decides (XBA-237): `RECOMP_UPSCALE` (Android:
Settings › Graphics › Internal resolution, « All consoles », or a game's
own) = 1, 2 or 4, 8 drawing at 4 (`nv2a_gl_scale_choose`, logged as
`internal scale 2.00 (RECOMP_UPSCALE=2; ...)`); `RECOMP_GPU_SCALE` wins
when set, as `RECOMP_N64_UPSCALE` does for the N64. `auto` fits
the window's drawable height: `nv2a_gl_set_display_size(w, h)` (nv2a_gl.h)
is called by the SDL presenter with `SDL_GetRendererOutputSize` once its
renderer exists and before the guest starts, and `ensure_init` reads it:
scale = height / 480, at most 3 (1080 -> 2.25, 1440x1080 shown 1:1; a
default Mac window on a Retina display -> 3), 1 headless; any scale is held
to `GL_MAX_TEXTURE_SIZE / 640`. The choice is logged:
`[GPUGL] internal scale 2.25 (RECOMP_GPU_SCALE=auto, window drawable
2400x1080; max texture 16384)`. The parsed value is `s_scale` in
nv2a_gl.c (`scale_from_env`). Above 1 the window is fed host frames
(Present, above) read at the target's real size through
`rt_present_source`.

What scales: the frame-buffer class of render targets is drawn at s_scale
times its guest size. Positions need no change: a vertex program's `oPos`
and the CPU-transformed vertices are in surface pixels, mapped against the
target's **logical** size (`u_vp` = 2 / gw, 2 / gh), so a viewport of
round(gw·n) x round(gh·n) over a texture that size scales them
continuously; half-pixel conventions, text and HUD stay as the title drew
them, sharper. No title patching, no shader changes.

Which targets (`nv2a_gl_scale.c`, no GL, tested by `tests/nv2a_gl_scale`),
decided from the colour surface when a batch binds it:

1. **Frame-buffer class → n**: a linear (not swizzled) colour surface whose
   real size (clip origin + size, real pixels) is 640x480 (the presenter's
   frame, `NV2A_GL_FRAME_W/H`) or 640x480 times its anti-aliasing factor.
   The key is real pixels: Fable binds its back buffer as
   `SET_SURFACE_FORMAT` 0x2121 (AA 2x2, logical clip 320x240) once a frame
   and 0x121 (640x480) otherwise -- the same pixels; keying on the logical
   size re-created the target twice a frame (13.8–14.9 ms, 49 fps in the
   prototype).
2. **Everything else → 1**: swizzled and power-of-two effect targets
   (Fable's bloom, noise, the 256² scene copy the bump-env pass reads), and
   depth-only targets (the 768² shadow map).
3. `RECOMP_GPU_SCALE_SHADOW=1` scales depth-only targets too;
   `RECOMP_GPU_SCALE_TARGETS=WxH[,WxH]` adds real sizes to the frame class.
4. **Depth follows colour**: depth textures are keyed by (zeta address,
   scale), so zeta 0 (the scratch depth) used by a scaled and a native
   target has one of each. The 640x480 minimum stays logical.
5. A batch with every colour channel masked and no colour target yet (the
   depth-only framebuffer) takes its colour surface's scale.
6. **The scale sticks to a scaled target's memory**
   (`nv2a_gl_target_scale`): a linear surface bound on memory that already
   has a scaled target with the same bytes per pixel and pitch keeps that
   target's scale, whatever its clip -- a sub-rectangle of a frame-class
   surface is the frame. Burnout 3 binds its 640x480 back buffer with clip
   0,0 640x480 for its post-process quads and 0,16 640x448 for its HUD
   (menus: other scissor rectangles, 160,16 480x447); keyed on the clip
   alone the target went 1 -> 2 -> 1 twice a frame (120 rescales per 60
   frames) and the presented target was the 1x one. Never down: a native
   target later bound as frame class is promoted (re-created once) and
   stays. Swizzled surfaces, another pitch and depth-only passes follow
   rules 1-5; a title that only ever binds its back buffer through a
   sub-rectangle stays native. All four callers (`rt_get`,
   `bind_depth_only`, both draw paths' `s_draw_sc`) go through
   `surface_scale`, so draw, depth and target agree.
   `RECOMP_GPU_SCALE_STICKY=0` turns the rule off, for comparison.

How the rest follows (`nv2a_gl.c`): `GlRT.w/h/gw/gh` and `GlDepth.w/h` stay
in guest pixels; `GlRT.sc` / `GlDepth.sc` give the scale and every GL size
is round(logical·sc): texture creation, `rt_grow`, the feedback copy
(`break_feedback`), the viewport and the scissor (`set_view`: both edges
rounded, round(x·sc) .. round((x+w)·sc), so adjacent rectangles stay
adjacent), the clear's invalidate rectangle. The polygon offset factor is
multiplied by the target's scale (it multiplies the depth slope per pixel,
and a pixel at scale n covers 1/n of a guest pixel); the units are not, and
depth-only targets keep the factor. Visibility counts on desktop GL are
exact samples, n² times more: each query keeps its target's scale and its
count is divided by sc², rounded, at least 1 when any sample passed (GLES
reports 1 either way). A target whose scale changes (a native target
promoted, memory reused at another pitch; neither seen in Fable or
Burnout 3's race) goes back through guest memory and is re-created
("target rescales").

**Scratch texture unit.** A batch binds its stage textures before its
target (`bind_stage_textures`, then `bind_target`), so anything that binds
a texture in between must not use the active unit -- the stage bound last
would sample it. Creating, uploading to or copying into a texture
(target creation and `rt_grow`, depth creation, seeding, resolves,
`tex_upload`) binds through `sh_tex_scratch`, on unit `SH_UNITS` (4),
which no stage samples; stage binds make their own unit active
(`sh_active`). Burnout 3's white centre at scale 2 was this: the back
buffer, re-created at another scale while stage 1 held the bloom, became
the composite's bloom texture, seeded with the previous final frame, a
frame fed back into itself every frame. `rt_free` also drops the stage
entries pointing at the freed target (`s_stage_rt`).

The **native resolve** of a scaled target (`rt_resolve`: a guest-size
texture + FBO, linear `glBlitFramebuffer` through `sh_blit`, cached by the
target's write serial) serves what needs guest-size pixels:

- read-back to guest memory (`rt_readback`, the guest-path present's
  `pbo_issue`): guest memory always holds the native picture in its own
  format, so headless runs, `RECOMP_FB_DUMP` and the guest-memory present
  show a supersampled 640x480;
- a native target sampling a scaled one (Fable's bloom and scene copy read
  the back buffer), which would otherwise under-filter n² texels per pixel
  (`RECOMP_GPU_SCALE_RESOLVE=0` samples the scaled texture instead, for
  comparison); a scaled target sampling a scaled one reads it directly.
  Texture coordinates stay logical either way (`tscale` from gw/gh);
- seeding: guest bytes go up at guest size into the resolve and are blitted
  up (nearest), and the resolve then holds the exact guest picture.

In Oakvale that is two resolves a frame plus one for a guest-path present.
At 2x the linear blit is an exact 2x2 box filter; at 3x it samples the
centre texel of each 3x3 block (the guest's own sample position).
`RECOMP_GPU_SCALE_DUMP=1` writes the presented target at its real size as
`<RECOMP_FB_DUMP>S<n>.bmp` at every dumping flip, next to the 640x480 dumps.
With a scale above 1 the start-up line `[GPUGL] scaled targets at 2.00:
frame 640x480 -> 1280x960, ...` and a statistics line `[GPUGL] internal
scale 2.00: N resolves, N seed blits, N target rescales, N depth
re-creations` (every 600 frames, 60 with `RECOMP_GPU_VERBOSE`) are logged;
rescales and depth re-creations stay 0 in steady state. At scale 1 nothing
changes: no GL call more.

Not scaled yet (nothing sends them on this path today; comments at
`apply_state` and `gl_clear`): points and lines, `SET_WINDOW_CLIP_*`,
`SET_CLEAR_RECT`. Guest CPU reads of a scaled target see the native
read-back, as at scale 1. Eviction of a scaled target loses its resolution
(it reseeds from guest memory). Memory: about 17 MB more at 2x, 36 MB at 3x
for Fable.

Measured (M1 Max, Fable, boot through the intro to Oakvale, 2026-11-11):
0 target rescales and 0 depth re-creations over whole runs at 2, 2.25 and
3; 3 resolves a frame in Oakvale headless (two for the effect targets,
one for the guest-memory present; a host present skips the last), none on
the title screen windowed; no GL errors. Render time against scale 1 back to back, in-world 5 s
windows: 7.50 vs 7.78 ms/frame (+0.28 mean, -0.03 to +0.64 per window, a
shared and noisy machine), 57.6-59.8 fps both. 2.25 and 3 (run in
parallel): 7.85-7.92 ms. Windowed at 2: `[FBWIN] texture 1280x960`, host
present 0.17-0.19 ms/frame. The native (guest-memory) dump differs from
scale 1 by 5.5/255 mean at 2 (mostly cloud animation and supersampled
edges), 3.5 at 2.25, 0.14 at 3. At scale 1, 45 of 54 windows of 60
presents on the title screen had exactly the same count of every GL entry
point as the build without this work (an interposer counting 86
functions; the rest differ by timing), and no blit or extra query at all.
RECOMP_GPU_FAKE_RESET (lost and oom) at scale 2 recovers on the title
screen (the back buffer reseeds by blit).

Measured (M1 Max, Burnout 3 PAL, boot through the menus to a Silver Lake
race on a pad script, headless, 335 s, 2026-11-11), with the sticky rule
and the scratch unit: 0 target rescales, 0 depth re-creations and no
`rescaled` line over whole runs at 2, 2.02 and 2.25; the presented target
1280x960 / 1293x970 / 1440x1080; 14 colour targets; race brightness (mean
luma of the native dumps) 52-92 at 2.02, 52-85 at 2.25, 59-83 at 2, against
53-92 at scale 1; about 59 fps at every scale. Before: at 2, 120 rescales
per 60 frames, the race white from the centre (luma 202-226), the
presented target 640x464 (native). With the scratch unit alone
(`RECOMP_GPU_SCALE_STICKY=0`) the picture is right but the rescales stay
(120 per 60 frames, presented 640x464). Fable at 2 and 2.25 is unchanged:
the same targets, 0 rescales, the same statistics, last dumps within
0.3/255 of the build without these rules (that build against itself:
0.33-0.37/255).

Launcher: Settings › Graphics › **Internal resolution (GPU renderer)**: Auto
(the profile's choice: 1 for now, no title sets it), 1× (original), 2×, 3×,
Fit the screen (`auto`). The default stays 1 until the device check.

## Aspect modes

The console renders 640x480 whatever the screen. A title can still make
16:9 pictures: it widens its camera and draws the 3D scene anamorphically,
squeezed into 640x480 (Fable: profiles/titles/4d5300d1, the camera's aspect
override), so the frame is right once stretched to 16:9; its menus and
full-screen movies stay 4:3, and its story movies are 16:9 letterboxed
inside 4:3. The SDL presenter therefore picks a shape per frame
(`src/video/aspect_policy.{c,h}`, pure C, `tests/aspect_policy`):

| Class | Shown | When |
|---|---|---|
| NORMAL | 4:3, logical size 640x480 (as before) | `RECOMP_ASPECT=4:3`; menus, logos, HUD-only frames |
| WIDE | whole frame stretched to 16:9, logical 1280x720 | title declared wide and the frame drew >= `RECOMP_ASPECT_MIN_TRIS` (5000) triangles, two frames of hysteresis; or `RECOMP_ASPECT=16:9` for a title that never declared (a plain stretch) |
| ZOOM | rows 60-419 (scaled by h/480) at 16:9 | wide policy and a NORMAL frame letterboxed for 6 frames in a row: every 4th row of 0-55 and 424-479, every 8th pixel, all channels <= 24; crop from the first picture row in 56-64 (movies start at 61) else 60; leaves at the first frame that is not letterboxed |

API (`video_player.h`): `xbox_AspectSetting()` (RECOMP_ASPECT: 0 auto, 1
4:3, 2 16:9, every configuration), `xbox_FramebufferWindowSetWide(int)`
(the title, any thread), `xbox_FramebufferWindowFrameTris(uint32_t)` (the
executor at each flip, next to `xbox_FramebufferWindowFrameStats`: the
triangles `draw_primitive` was handed since the last flip, from the
primitive type and vertex count, so the CPU rasteriser and the GL back end's
fixed-function and vertex-program batches count alike). The Win32 window
has no-op stubs; the unit tests that link the executor stub the call.

Presenter (`fb_present_sdl.c`): each published frame is classed in
`publish()` (or, under frame generation, when it is submitted to the pacer;
the FIFO entry takes the latest class when it reaches the sink) and the
slot carries class and crop rows. The main loop switches
`SDL_RenderSetLogicalSize` between 640x480 and 1280x720 when the shown
frame's class changes, copies the crop rectangle for ZOOM, and picks the
filter from the current logical aspect: nearest for a 640x480 NORMAL frame
(as before) or when the shown part maps 1:1 onto the letterboxed
rectangle, linear otherwise. The perf overlay scales with the logical
height. `xbox_FramebufferDumpBmp` (the Android companion's screenshot)
writes the shown shape: WIDE resampled linearly along x to round(h·16/9)
(1440x1080 -> 1920x1080, 640x480 -> 853x480), ZOOM cropped then the same
(1440x810 from 1080 rows). `RECOMP_FB_DUMP` and headless runs are
untouched (raw 640x480 guest frames; no classification without a window).

Internal resolution in WIDE: the scale stays uniform (2.25 on the Thor:
1440x1080 stretched 1.33x horizontally, linear, slightly soft along x). A
non-uniform scale (1920x1080 rendered) would need the 640x480 assumptions
to move (`FB_W/FB_H` in fb_present_sdl.c, `NV2A_GL_FRAME_W/H` in
nv2a_gl_scale.h, the auto scale's /480 and 640 cap in nv2a_gl.c); later.

Measured (M1 Max, Fable, windowed, RECOMP_GPU=1 RECOMP_GPU_SCALE=2.25
RECOMP_ASPECT=16:9, wide declared by a test build of the title patch,
2026-11-11): logos and title screen NORMAL (2 and 552 triangles), the
intro story movie `NORMAL -> ZOOM (1440x1080, rows 135-944)` with 1440x810
screenshots, the AutoSave cutscene `ZOOM -> WIDE (226876 triangles)`, the
pause menu `WIDE -> NORMAL (316 triangles)` and back `NORMAL -> WIDE
(361176 triangles)`, gameplay screenshots 1920x1080 with correct
proportions. `RECOMP_ASPECT=4:3`: one `- -> NORMAL` line, every screenshot
1440x1080. `RECOMP_ASPECT=16:9` without the declaration: every frame WIDE,
1920x1080. With frame generation (RECOMP_LSFG=1, MoltenVK) the FIFO frames
are shown and dumped ZOOM (1440x810) during the movie.

## Frame cap

A menu frame costs the GL back end 2–3 ms, and a front end that does not pace
itself (Fable's title, menus and pause screen) then flips 200–280 times a
second: the GPU and two cores busy for frames nobody sees, which on a
handheld is battery and heat. `RECOMP_GPU_FPS_CAP` (default 60 on macOS and
Android, 0 = off; off by default elsewhere, where a game project's own back
end may present with vsync) holds a back end that draws to that many flips
per second of host time:

- `FLIP_STALL`, after the present hook, the window snapshot and the back
  end's `flip`, books the frame's slot on an absolute schedule 1/cap s apart
  (`flip_cap_book`, nv2a_pb_exec.c);
- the executor sleeps until the slot before it walks the next segment
  (`flip_cap_wait`, from `nv2a_pb_exec_flip_poll` at the top of the ack
  loop). The segment holding the flip finishes first, so `DMA_GET` reaches
  `PUT` and the title builds its next frame while the executor sleeps. A
  second flip in the same segment waits for the first one's slot before it
  is shown: they used to go by together, and the next pair two periods
  later, an uneven 60 fps;
- absolute, so a sleep that wakes late (macOS wakes an ordinary thread's
  nanosleep 3–5 ms late) shortens the next one and the average stays at the
  cap without spinning; a frame that took longer than a whole period is not
  held at all (its slot is the flip itself) and the schedule restarts from
  there, so slow frames (Fable in-world) pay no sleep and the next frames do
  not run uncapped to catch up.

It is independent of `RECOMP_FLIP_PACING` (the flip hold on the guest
vblank clock), which still applies after it. The `[GPU] frame cap` report
line gives the waits, the time slept, how late the sleeps woke, and how
many frames took longer than a period (not held: the title, not the cap,
was the limit for those). `nv2a_pb_exec_flip_cap_until_ns()` (nv2a_flip_hold.h)
returns the wake time while the executor sleeps, so a guest wait loop that
polls GPU progress can sleep until then rather than spin.

Measured on the M1 Max, Fable title screen, `sample` of the executor (ack)
thread, back to back on a shared machine (load 13–15):

| | fps | executor on CPU | of which yield polling | process (top) |
|---|---|---|---|---|
| `RECOMP_GPU_FPS_CAP=0` (today with `RECOMP_PACING=off`) | 143–240 | 96 % | 60 % | 146 % |
| default (60) | 59.8 (quiet machine), 40 under load | 54 % | 36 % | 98 % |

Draw work drops from 36 % to 18 % of a core. The rest is the ack loop's
`Sleep(0)` polling between segments and the guest's own spin in
`sub_00855520` (it waits for `DMA_GET == DMA_PUT` and an idle PGRAPH),
both outside the flip point: blocking the ack thread on `PUT` changes and a
yield in that wait are separate work (WP5). Under load, the title's own
frame time, not the cap, held the capped run at 40 fps.

### Pacing from the title: RECOMP_PACING=auto (XBA-107, XBA-135)

The default since WP4, on every host and both renderers (`RECOMP_PACING`
unset means auto; `RECOMP_PACING=off` restores the fixed cap, the A/B
switch): `RECOMP_PACING=auto` picks the cap's rate at every flip instead of
a fixed `RECOMP_GPU_FPS_CAP`. It replaced the profile values that did the
same per title (the RenderWare layer's 60, Burnout 3's
`RECOMP_FLIP_PACING=1` on the desktop rasteriser, Fable's Android 30). The rule is in `src/kernel/frame_pacing.h` (pure,
header-only); the executor feeds it the swaps and the flips
(`pacing_cap_at_flip` in nv2a_pb_exec.c) and books the slots as above.

- **The title's ask.** Each XDK Swap carries its presentation interval in
  the software-method 1 NOP (bits 0-2, DEFAULT read as ONE; bit 3
  IMMEDIATE). The ask is the vblank rate divided by the interval the title
  used most over its last 60 swaps: 60 for ONE, 30 for TWO; 50 / 25 at a
  PAL-I mode's 50 Hz (the vblank rate is measured from the guest vblank
  count, so it follows XBA-121's video standard). An IMMEDIATE title was
  never held by the console: the display's rate bounds it
  (`RECOMP_DISPLAY_HZ`, set by the SDL presenter).
- **The adaptive divisor**, for a title free to run below its ask: the
  highest rate of the form base / k (base: the vblank rate, or the
  display's for IMMEDIATE; integral; at least 15 fps) that the measured
  frame cost sustains. The frame cost is flip to flip minus what the
  executor slept at the cap. Every 0.5 s: more than 20 % of frames late for
  their slot two windows in a row (about a second) steps down to the
  highest rate whose period holds the 90th percentile cost with 10 % to
  spare; at most 2 % late and the 90th percentile within 80 % of a higher
  rate's period for two windows steps up. A cost measured while the
  executor sleeps hides the title's CPU work done during the sleep, so a
  step up is a probe: one that falls back within 10 s doubles the wait
  before the next (4 s up to 64 s). The schedule is absolute, so the flips
  are evenly spaced: a steady 30, not a rate wandering between 20 and 40.
- **Guest time.** Vblanks keep the console's rate whatever the flip rate
  (the kernel's paced schedule runs on the host clock): logic that counts
  vblanks or reads a timer keeps its speed at 30. Logic that advances once
  per flip does not, so a title *locked to its ask* is never divided.
  Judged from 20 s after the first flip (logos, movies), over 5 s windows:
  locked as soon as a window has at least 90 % of its swaps asking a fixed
  interval and the title held that rate on at least 90 % of its frames
  (Burnout 3: interval ONE at 60 in its front end, so a heavy race scene
  later stays at 60 rather than running in slow motion at 30); free only
  after six windows in a row that do not hold (WP4: 30 s; one slow movie
  window under host load had Burnout 3 judged free and divided on the
  Mac). The verdict is then kept. Until judged, a fixed-interval title runs at its
  ask; an IMMEDIATE title is free from the start. `RECOMP_PACING_LOCK=1` /
  `=0` forces the verdict. The judgement is a heuristic: a title whose
  logic follows real time but that holds its ask over one window (light
  menus, a movie: Fable's front end at 60 with its title layer's shorter
  sleep) is judged locked, so it is never divided and gets no frame
  generation, even if a later scene cannot hold the ask (Thor check, WP4);
  a flip-locked title that holds its ask in none of six windows (a host
  far too slow, or loaded: the WP4 Mac runs under a load average above
  100) is judged free and divided, which puts it in slow motion.
- **What wins.** A set `RECOMP_GPU_FPS_CAP` (the launcher's Frame cap 30 /
  60 / Off, or a profile's `env_default`) turns auto off and keeps the
  fixed cap (`[GPU] pacing auto off: RECOMP_GPU_FPS_CAP=... wins`). Except
  Off (`0`): that is `ask`, since a console swap never beat the vblanks it
  named, and titles count on it (Beyond Good & Evil's clock steps at least
  10 ms a frame: at 168 fps it ran 1.9 times too fast). No limit at all, for
  measurements, takes `RECOMP_PACING=off` too.
  Unlike the fixed cap, auto also paces the CPU rasteriser (Burnout 3's
  `RECOMP_FLIP_PACING=1` on the desktop rasteriser was removed for it).
  `RECOMP_PACING=ask` keeps the ask and never divides.
- **Frame generation** (`RECOMP_LSFG=1`, WP4) waits for the verdict: the
  cap is not lowered and frames are shown as without it until then; a
  title judged locked to an ask above frame generation's cap (30 at 60 Hz,
  2x) is held without it while it asks for that, any other gets it from
  the verdict on, with that cap bounding auto's rate
  ([framegen.md](framegen.md#titles-locked-to-the-flip-rate)). Log: `[GPU]
  frame generation held off: the title holds the 60 fps it asks for
  (locked to it), ...` or `[GPU] frame generation on: ...`.

Logs: `[GPU] pacing: 30 fps (frames miss their slot: lower even rate; ask 60
fps: 60 Hz vblank, interval 1)` on every change and verdict, and in each
`[GPU]` report `[GPU] pacing 30 fps: ask 60 fps (...), adaptive, frame cost p90
21.3 ms, 41% of frames missed their slot` before the usual `[GPU] frame cap`
line.

Rates on the displays the targets have: a 60 Hz panel and a fixed interval:
60, 30, 20, 15. A 120 Hz panel (AYN Thor): the same rates for a fixed
interval (2, 4, 6, 8 refreshes each, all even), and for IMMEDIATE 120, 60,
40, 30, 24, 20, 15. A 90 Hz panel would not show 60 evenly (1.5 refreshes);
nothing filters for it yet. PAL 50 Hz on a 60 Hz panel cannot be even at
50 or 25 (the console's PAL 60, XBA-121's default, avoids it).

Synthetic titles (tests/frame_pacing, simulation with a vsynced window;
tests/nv2a_ffp_backend `nv2a-pacing-*`, the executor itself), against
the profile values auto replaced (removed in WP4):

| Synthetic title | auto | profile value before WP4 |
|---|---|---|
| 10 ms, interval ONE | 60, judged locked | RenderWare `RECOMP_GPU_FPS_CAP=60` |
| 20 ms, ONE | 60 until judged free (50 s), then 30 | Fable `env_default_android` 30 |
| 20 ms, IMMEDIATE | 30 within 1.5 s | Fable 30 |
| 40 ms | 20, even | 30 cap: ~25, uneven |
| 12-22 ms varying | 30, no change in 2 min | 30 |
| 9 ms, then 18 ms (flip-locked) | 60 kept, not divided | RenderWare 60 |

In every steady case the flips' standard deviation is under 2 ms (wake-up
jitter of up to 1 ms included). What the window shows also depends on where
the host schedule falls against the panel's refresh: flips close to a
refresh edge land on either side of it, and the presents' standard deviation
then reaches 5-11 ms at a steady 30 in the simulation. tests/frame_pacing
checks the presents with the edge half a refresh from the flips (sd 0.00 in
every steady case); the next section keeps them there.

### Flips in phase with the display (XBA-136)

Under `RECOMP_PACING=auto` (and `=ask`), the executor moves each booked
slot so the frame lands at a fixed phase of the display's refresh. Off
switch: `RECOMP_PACING_ALIGN=0`. Pieces:

- **The display's grid** (`src/video/display_clock.h`, pure): a reference
  time and the measured refresh period, from vsync samples. It locks after
  8 samples whose mean residual is under a 20th of a refresh. It drops
  outliers, takes a skipped vsync as a sample n refreshes later, and
  restarts after 8 rejects in a row or when the nominal rate changes by more
  than 1 % (a panel switching 120 -> 60 Hz). Its `gen` changes with each new
  grid. Sources:
  - Android (`display_vsync_android.c`): a thread with its own ALooper and
    AChoreographer. On Android 13+ (looked up at run time; the app's
    minimum is API 30) it uses `AChoreographer_postVsyncCallback`, and the
    sample is the preferred frame timeline's *deadline*, the latch edge
    itself. On Android 11-12 it uses `AChoreographer_postFrameCallback64`'s
    vsync tick. The refresh-rate callback (API 30) gives the nominal
    period. It takes a callback every refresh until locked, then one every
    100 ms.
  - Desktop (`fb_present_sdl.c`): the return time of a vsynced
    `SDL_RenderPresent` that blocked for at least 2 ms, since it waited for
    the refresh. A present that never blocks gives no grid. Neither does a
    variable-refresh display, whose returns form no grid. No source with
    `RECOMP_PRESENT_VSYNC=0`.
  The presenter publishes the grid to the executor
  (`nv2a_pb_exec_display_clock`, a seqlock), together with its mean time
  from a flip's publish to its present call
  (`nv2a_pb_exec_present_latency`). Both renderers present through the
  same window, so the GPU back end and the CPU rasteriser are aligned
  alike. The Windows presenters and headless runs publish nothing, so
  nothing changes there.
- **The aligner** (`frame_pacing_align_slot` in `frame_pacing.h`, pure,
  called from `flip_cap_book`). It predicts the frame's present call:
  slot + the mean slot -> flip time of the frames held at the cap + the
  presenter's flip -> present time. It moves the slot so that call falls
  at `RECOMP_PACING_ALIGN`'s phase of the grid (0.5 by default: half a
  refresh from the latch edge on both sides, the most room for the jitter
  of a frame's cost and the host's wake-up). The schedule then advances by
  n measured refreshes rather than the nominal period, so the host and
  display clocks do not drift apart. The correction is at most a 32nd of a
  refresh per frame (0.52 ms at 60 Hz, 0.26 ms at 120 Hz: no frame visibly
  longer or shorter), so half a refresh off takes 16 frames. It snaps at
  once where the schedule restarts anyway: the first frame or first grid, a
  rate change, a frame late by a whole period, and the resume after a pause
  (the schedule restarts). A later grid (a panel switching rate) is sought
  slowly.
- **What it leaves alone.** A frame period that is not a whole number of
  refreshes (within 2 %) is not aligned: 60 fps on a 90 Hz panel is 1.5
  refreshes, and no phase makes it even (11.1 / 22.2 ms alternate, sd 5.6
  ms). 30 on 90 Hz (3 refreshes) is aligned. It also leaves the slots alone
  with no grid, or one older than 1 s (the app paused, callbacks stopped).
  It gives up, until the next grid, when its corrections keep pushing one
  way (two runs of 64 frames averaging over a 256th of a refresh), as a
  grid that follows the flips would drag the rate.
- **Variable refresh.** A VRR display shows each present when it comes,
  and the absolute schedule is already even there. The desktop source does
  not lock on it. On Android the Choreographer still reports the panel's
  current rate; aligning to it is harmless.
- **Frame generation** shows its own frames on its own clock. The aligner
  only moves the real flips, which frame generation then takes as before.

Logs: `[FBWIN] display clock: Choreographer (frame deadlines)` at start;
`[GPU] pacing: flips in phase with the display (120.00 Hz, 4 refreshes per
frame, present at 50% of a refresh)` or `[GPU] pacing: flips not aligned to
the display: <why>` on each change; in each `[GPU]` report `[GPU] pacing
display phase: in phase with the display, 4 refreshes of 8.333 ms per frame,
error 0.02 ms, slot->flip 18.3 ms, flip->present 1.2 ms, 1 snaps`.

Tests: tests/frame_pacing `frame_pacing_align` runs the executor's schedule
with the aligner against a fake display (a 1 ms flip -> present, the walk's
cost jittered, wake-ups up to 1 ms late, true rates 59.94 / 119.88 against a
nominal 60 / 120). For each of 32 starting phases of the display, at 30 and
60 fps on 60 and 120 Hz, the displayed frame times' sd is 0.00 ms aligned.
Unaligned, the same runs reach 3.1-11.4 ms, and 8 to 32 of the 32 phases
fail the 2 ms bound. The other cases: 90 Hz (30 aligned, 60 left alone),
VRR, 40 % of vsync callbacks lost, a 5 s pause and resume, a panel switching
120 -> 60 Hz, the desktop's noisy source, a grid that follows the flips (no
drag, no jump), and the full auto pacer (a 20 ms IMMEDIATE title on 120 Hz
goes to 40 = 3 refreshes, in phase). tests/nv2a_ffp_backend
`nv2a-pacing-align` / `-alignoff` drive the executor itself. With a grid
published, the presents land within 0.3 ms of half a refresh (0.00 in the
run). With `RECOMP_PACING_ALIGN=0` they keep the schedule's phase (5.4 ms
off).

Not proven without the device: where the latch edge really is on Android
11-12 (the vsync tick's distance to it is the device's). There
`RECOMP_PACING_ALIGN=0.25` / `0.75` are the knobs. Also untested: whether
the Thor's Choreographer keeps calling back while the app is paused. A
follow-up worth having: `ANativeWindow_setFrameRate` would let Android pick
a panel mode that is a multiple of the paced rate (60 rather than 90).

### Context loss and GL_OUT_OF_MEMORY

At every flip `gl_check_frame` drains `glGetError` and asks
`nv2a_gl_context_lost()` (EGL with `EGL_EXT_create_context_robustness`:
`glGetGraphicsResetStatus`; any host: the context is no longer current). On a
lost context, `GL_CONTEXT_LOST`, or `GL_OUT_OF_MEMORY`, `gl_reset_objects`
forgets every GL object (deleting them first when the context still lives):
render targets, depth buffers, textures, programs, queries, the VAO/VBO and
the vertex shader. A lost context is destroyed; the next call re-creates
context and objects lazily through `ensure_init`, and render targets reseed
from guest memory. On `GL_OUT_OF_MEMORY` (the context lives) every target
and the pending present read-back go to guest memory first; on a lost
context the targets not presented since their last draw lose what the GPU
held.
After four resets the back end unregisters and the CPU rasteriser draws.
A new cache of GL names (query ring, depth textures) belongs in
`gl_reset_objects`. `RECOMP_GPU_FAKE_RESET=<frame>[,oom]` exercises the path:
on the title screen both variants re-create everything and the next frames
dump the full title screen.

## What the back end does

**Vertex programs (7c-lite).** With `NV2A_BACKEND_CAP_PROGRAM` a batch drawn
with a vertex program reaches `draw_program` untransformed
(`Nv2aProgramBatch`): the executor gathers each unique vertex's attributes
once through its own `fetch_attr` (only the inputs the program reads, as
vec4s; the others as their current value), builds a 16-bit triangle index
list in the CPU path's order and winding, and passes the program words with a
hash and the 192 constants with per-constant change stamps. `nv2a_gl_vsh.c`
turns the program into a GLSL vertex shader (compiled once per hash), which
computes exactly what `nv2a_vsh_interp.c` does and then maps `oPos` as the
fixed vertex shader below maps a CPU-transformed vertex: x, y times the
anti-aliasing scale (the title's viewport is its own business: c[58]/c[59]
are not assumed), `oPos.w == +0` as 1, z measured from the near plane
`SET_CLIP_MIN` (0x0394). Desktop GL clips there with `gl_ClipDistance[0]`
and keeps depth clamp (nothing clips at the far plane, as on the CPU path);
GLES turns depth clamp off for these draws so GL's own near plane is there;
both use `glDepthRange(zmin/zmax, 1)` so window depth stays z/zmax.
`SET_ZMIN_MAX_CONTROL` (0x1D78) can ask for a depth clamp instead
(`Nv2aRenderState.depth_clamp`): nothing is cut at `SET_CLIP_MIN`, and the
shader brings each vertex in front of the eye into `SET_CLIP_MIN`..`MAX`, as
the CPU path does (per vertex: a triangle crossing the range gets a slightly
different slope). Forza Motorsport draws its sky, cars and full-screen copies
this way and lost them all without it. The fog
factor (`fog_factor`) and the colour clamp are computed in the shader. Each
linked program keeps its own copy of `uniform vec4 c[192]` and uploads only
the constants whose stamp is newer than its last sync. The executor skips
the interpreter, the near-plane clipper and the triangle expansion for these
batches; `RECOMP_GPU_VSH=0` keeps the CPU transform, and programs that write
c[] with `CXT_WRITE` on stay on the CPU (they change constants vertex by
vertex), as does any batch the back end declines (a shader that fails to
compile, a full cache).

**Guest vertex buffers (`RECOMP_GPU_VBO`, WP-3).** Gathering cost 21–25 % of
the executor in Oakvale (190 k vertices a frame through `fetch_attr`), yet
every indexed vertex range Fable draws is the same frame after frame. By
default (`RECOMP_GPU_VBO=0` gathers every batch, as before) the GL back end sets `NV2A_BACKEND_CAP_RAW_VERTEX` and a
vertex-program batch drawn from vertex arrays arrives with its arrays as the
title stored them (`Nv2aProgramBatch.raw`: offset, type, size, stride per
input; `raw_first` the smallest index; `indices` the triangle list counted
from it; `vertex_count` the index range). The executor only finds the index
range and checks it lies in guest memory; inline arrays, ranges over 65536
elements and types `fetch_attr` does not read are gathered as before, and a
back end that declines a raw batch gets it again gathered.

The back end keeps one GL buffer per (first byte, length, stride) of a
batch's index range, streams that interleave (same stride, less than a stride
apart) sharing one. A buffer is hashed again the first time it is used in a
frame and re-uploaded when its bytes changed; a buffer created or changed in
this frame is hashed at every use, so a ring of dynamic vertices rewritten
within a frame is caught (a static range rewritten mid-frame is caught at the
next frame). Index lists are cached by content (element buffer per distinct
list), and each layout (buffers, offsets, formats, strides) has its vertex
array object, with the element buffer it last bound. Bounds: 4096 vertex
buffers / 64 MB, 8192 index lists / 32 MB and 4096 vertex arrays, each used
up to three quarters. A full cache retires what the last 60 frames did not
use, then what the last two did not (`geom_make_room`); it is dropped whole
only when those two frames alone nearly fill it. Up to 0.19.11 a full cache
was always dropped, and 768 vertex arrays were the limit: a scene of 1000
objects made all of them again every frame (`tools/bench/nv2a`: 1000 arrays
and 3000 attribute pointers a frame, now none).
`RECOMP_GPU_GEOM_CACHE=0` is the old behaviour, for comparison (as the Benchmark's Compare turns it off, `geom`). Attributes keep their guest formats
(`nv2a_gl_vsh_attr`): floats as floats, unsigned bytes normalised by GL,
D3DCOLOR as four normalised bytes swizzled `.zyxw` in the shader, normalised
shorts as integers divided by 32767 in the shader (GL's own normalisation
differs between GL 4.1 and 4.2+/ES 3), plain shorts as is, 11:11:10 as an
integer attribute unpacked in the shader. The input formats are part of the
vertex shader's cache key. `tests/nv2a_gl_vsh` runs every format and size
through the gathered and the raw path against the interpreter. The frame line
gains a `vertex buffers:` line (raw batches, KB uploaded and hashed per
frame, buffers, vertex arrays, index lists).

Oakvale at the tutorial prompt, M1 Max (shared), same build back to back,
steady 30 s averages: `RECOMP_GPU_VBO=0` render 13.0 ms/frame, 40 fps;
vertex buffers only 7.5 ms/frame, 48–50 fps; with the index list cache
6.85 ms/frame, 52.6 fps. `fetch_attr` and the dedup (24.9 % of the executor)
gone, batch build 2.6 %; 1046 raw batches/frame, 0 KB/frame vertex and index
upload in steady state, 3.1 MB/frame hashed (1.5 vertex, 1.6 index), 1357
vertex buffers (4.6 MB), 979 index lists (2.3 MB), 730 vertex arrays. No GL
errors; the frame dump differs from the gathered run only where the scene
animates (sky, grass, the character, the pulsing button).

**Fixed function on the GPU (`RECOMP_GPU_FFP`, XBA-134, on by default
since XBA-306; `RECOMP_GPU_FFP=0` turns it off).** A fixed-function batch
reaches `draw_program` like a
vertex-program batch, with `Nv2aProgramBatch.ffp` set instead of program
words: the state `ffp_batch_begin` resolves once a batch (commit 511f2c1)
as a key (which inputs are streamed, lighting, the light kinds, colour
material, normal flipping) and as constants (composite and model-view rows,
viewport offset, scene ambient and material alpha, four per light; layout
in `nv2a_backend.h`, change stamps so a program uploads only what moved).
`nv2a_gl_vsh_ffp_body` writes `ffp_vertex` / `lit_color` expression for
expression as a body for the program translator's own wrapper (same inputs
-- gathered or `RECOMP_GPU_VBO` raw --, same `oPos` mapping, near plane and
fog), one shader per key. So the batch is no longer transformed, lit and
uploaded on the CPU each time (the `KB transformed on the CPU` of the frame
line). `tests/nv2a_gl_coverage` compares it with the CPU transform output by
output over 41 random states (worst difference 1.2e-7 on llvmpipe) and
draws the same picture both ways. Differences left: a vertex with clip w
within 1e-6 of 0 drops the whole batch on the CPU and is drawn on the GPU.

XBA-306 filled the unit's gaps on both paths (`ffp_batch_vertex` on the CPU,
still the reference, and the generated shader), after xemu's
`vsh-ff.c`, and made the GPU path the default:
- vertex blending (`SET_SKIN_MODE`, weights in v1): the position and normal
  through `SET_MODEL_VIEW_MATRIX0..3` weighted (the `_2G/_3G/_4G` modes make
  the last weight 1 minus the others), then the composite matrix, which is
  the projection alone once a title skins;
- texgen per stage and channel (`SET_TEXGEN_S..Q`): eye linear (plane . eye
  position), object linear (plane . position), sphere map (S, T), reflection
  and normal maps (S, T, R), the eye direction 0,0,1 with
  `SET_TEXGEN_VIEW_MODEL`'s infinite viewer; then the texture matrix
  (`SET_TEXTURE_MATRIX_ENABLE`);
- specular (`SET_SPECULAR_ENABLE`): N.H through `SET_SPECULAR_PARAMS`'
  (x + L) / (M x + N), H the light's half vector (infinite lights) or the
  unit sum of the light direction and the eye direction (towards
  `SET_EYE_POSITION` with `SET_LIGHT_CONTROL`'s local eye, else 0,0,1:
  OpenGL's non-local viewer, where xemu adds a zero vector); into d1 with
  separate specular, else added to d0 with d1 the vertex specular colour;
  unlit, d1 is v4. The specular material may come from v3 or v4
  (`SET_COLOR_MATERIAL` bits 6-7);
- spot lights: s = D.xyz . L + D.w, 0 at or below 0, 1 from 1, between them
  `SPOT_FALLOFF`'s (s + L) / (M s + N);
- two-sided lighting (`SET_TWO_SIDE_LIGHT_EN`): a vertex whose normal points
  away from the eye is lit with the normal reversed and the back colours
  (scene ambient 0x17A0, material alpha 0x17AC, light colours 0x0C00 +
  0x40 i, specular parameters 0x1E28). ponytail: the hardware picks the side
  per face at rasterisation; this picks it per vertex, as
  `RECOMP_FFP_FLIP_NORMALS` does (counted as `two-sided lighting (side per
  vertex)`).
Key and constants grew with them (`Nv2aFfpKey`, c[41..145]). A batch with a
texgen value the channel does not have or a skin mode above 4 matrices stays
on the CPU (said once per reason; both paths read them as off); so does a
batch whose program is still compiling. `RECOMP_FFP_BATCH=0`'s per-vertex
`ffp_vertex` / `lit_color` are left as they were (the old gap names are still
counted under it). `tests/nv2a_ffp_backend` checks each part by hand on the
CPU path and where batches go; `tests/nv2a_gl_coverage` compares the shader
with the CPU transform over random states of each part alone and all
together (d1 and the four coordinate sets included).

**Vertices.** Otherwise the executor transforms: vertex programs run in
`nv2a_vsh_interp.c`, fixed-function vertices in `ffp_vertex`, and triangles
are clipped at the near plane. The back end gets surface-pixel x/y, window z,
clip-space w, both colours, the fog factor and four texture-coordinate sets
per vertex, already as a triangle list. The vertex shader maps them back to
clip space (`(x·2/W − 1)·w`, …, `w`), so the GPU interpolates with 1/w as
the CPU rasteriser interpolates texture coordinates, and `Nv2aVertexFull` is
uploaded as it is (one `glBufferData` per batch).

**Points and lines (XBA-120).** With `NV2A_BACKEND_CAP_POINTS_LINES` the
executor hands points and lines over as such (`Nv2aBatch.prim`) from every
path: screen-space batches gathered like their triangles, fixed-function and
CPU-transformed batches clipped at the same two planes as triangles (a point
is dropped behind them, a segment cut), vertex-program batches as an index
list for the GLSL program. Strips and loops arrive as segment pairs (a
loop's closing segment last). The back end draws `GL_POINTS` / `GL_LINES`.
Point size is `SET_POINT_SIZE` (0x043C) read as xemu reads it, 6.3 fixed
point in logical pixels (1 while never sent), times the anti-aliasing factor
and the internal scale, written to `gl_PointSize` by both vertex shaders and
clamped to `GL_ALIASED_POINT_SIZE_RANGE` (desktop core enables
`GL_PROGRAM_POINT_SIZE`). Point sprites: `SET_POINT_SMOOTH_ENABLE` (0x031C)
is the NV2A's sprite switch (xemu); every stage then samples at
`gl_PointCoord`, its t turned over since guest rows are GL rows, (0,0) at
the point's top left. Not modelled, counted as unsupported: distance
attenuation (`SET_POINT_PARAMS_ENABLE`, the point keeps `SET_POINT_SIZE`)
and a vertex program's `oPts`. Lines are one pixel wide times the internal
scale on GLES, clamped to `GL_ALIASED_LINE_WIDTH_RANGE` (Adreno offers
wide lines), and one pixel on desktop GL, where a forward-compatible core
context refuses wider ones; the NV2A's own line width is not modelled
(xemu's register list does not name it). The CPU rasteriser still draws
neither. The statistics line gains `[GPUGL] N point batches, M line
batches` when there were any.

**A target read as a smaller texture.** The image can be larger than the
texture (as wide as the pitch, as tall as the clip it was drawn with), and the
sampler only knows the image's edge: `u_tscale[i].zw` is the last texel's
coordinate where the texture clamps (`nv2a_gl_tex_edge`, both back ends).
Oddworld reads 128x128 shadow maps out of a 128x2048 surface.

**Clear values.** `SET_COLOR_CLEAR_VALUE` is a pixel in the surface's own
format: 5:6:5 in its low half for a 16-bit surface (`clear_argb` in the
executor turns it into the A8R8G8B8 the back ends take).

**Render targets.** One RGBA8 texture + FBO per colour surface address and
bytes per pixel, up to 16, least recently drawn evicted. Created from the
guest bytes (a title may draw over a picture the CPU put there). The GL
texture holds pixels by (x, y) whatever the guest layout, so a target is
kept when the title switches the same memory between swizzled and linear or
between sizes (Fable's bloom chain draws 0x80D38080 swizzled in one pass and
linear in the next, and 0x80CF9080 as 256x256 and 128x128 surfaces in
turn): only the layout that read-back and seeding convert changes, and a
shape that no longer fits grows the texture by a GPU copy. Each switch used
to cost a read-back and an upload (16 a frame in Oakvale). Only a change of
bytes per pixel recreates the target. Rows map one to one, guest row y = GL row y, so nothing is
flipped. Depth/stencil is a D24S8 texture per zeta address (up to 8),
attached to whichever colour target draws with it, as the CPU rasteriser
keeps one buffer per zeta address; a texture rather than a renderbuffer so
that a shadow map drawn into it can be sampled (below). A 16-bit surface keeps alpha at 1 (colour
mask). 16-bit surfaces go to and from guest memory in their own format:
R5G6B5 (colour format 3) or X1R5G5B5 (1 and 2; the X bit 0 or 1). Fable's
back buffer is X1R5G5B5 (`SET_SURFACE_FORMAT` 0x121) and its bloom samples
it as `LU_X1R5G5B5` (0x1C); the executor tells the presenter
(`xbox_FramebufferWindowSetFormat`, SDL texture `RGB555`) and the frame
dump the format when a back end with a present hook drew the frame. The
CPU rasteriser still writes R5G6B5 into every 16-bit surface, and its
window keeps reading R5G6B5. Pixels go back to
guest memory (in the surface's own format and swizzle) by the rules under
"Present" above.
A target is dirty only after a batch or clear that writes colour (colour
mask non-zero).

**Guest CPU writes (XBA-119).** A title may write a GPU target's memory
with the CPU: a movie decoded into the back buffer, a loading bar or text
drawn into the frame, a surface filled with memset. Before, the target kept
the GPU's pixels, its next read-back overwrote the CPU's bytes, and a host
frame never showed them. Each target now keeps a copy of its guest bytes as
they were when guest memory and the target last agreed (`snap`: the seed
upload, a read-back -- which refreshes the copy of every target it overlaps
-- or a merge). `rt_cpu_check` compares guest memory with it when the target
is first bound or sampled directly in a frame, before every read-back, and
for the presented target at every flip; the pixels that differ go into the
GL texture run by run along each row (a scaled target through its resolve,
the box around them blitted up nearest), every other pixel stays as the GPU
drew it -- a bar drawn over a GPU frame keeps the frame around it. Past 4096
runs the bounding box goes up whole. A memcmp per check when nothing
changed (Fable's back buffer: 600 KB). The statistics line `[GPUGL] guest
CPU writes into targets: N merged (K kpx)` appears when any were;
`RECOMP_GPU_VERBOSE=1` logs each merge. `RECOMP_GPU_CPU_WRITES=0` turns it
off. Not covered: a CPU write into a target that is then sampled through
the texture cache (another format) while the target is clean.

**Clear on bind (tilers).** A new target is not seeded from the guest
bytes at creation but at its first draw or sample (`rt_seed`); a clear of
every channel over the whole guest surface before that skips the upload.
Where the API has it (GLES 3.0, desktop GL 4.3 or
`GL_ARB_invalidate_subdata`; not macOS's 4.1) every clear of all colour
channels, or of depth and stencil together, first calls
`glInvalidateSubFramebuffer` on the cleared rectangle, so a tiler neither
loads nor keeps the old contents (`[GPUGL] ... invalidate on|off` at
start-up; `RECOMP_GPU_INVALIDATE=0` turns it off). The depth of a zeta
surface is not invalidated at the end of a pass: it may be sampled later as
a shadow map, and nothing says the title is done with it. A target drawn
without a zeta surface (`zeta_va` 0: Fable's bloom and noise chains, 16x16
to 256x256, about 15 passes a frame) still has a depth attached, the
scratch one of address 0; its contents mean nothing after the pass, so it
is invalidated (`glInvalidateFramebuffer`, depth/stencil attachment) when
the next draw or clear switches away (`leave_target`), and the tiler does
not store it. In Oakvale the
bloom targets are drawn without a clear, so the seed skip seldom applies
(2 of 14 creations in a run); the clears it invalidates are the frame's 3
(back buffer colour, main depth/stencil, shadow map depth).

**Shadow maps.** A combiner stage in PROJECT2D/PROJECT3D mode reading a
depth format (0x2A-0x31; Fable binds its 768x768 Z16 map as 0x30,
`LU_IMAGE_DEPTH_Y16_FIXED`, on stage 1 of about 150 batches a frame) at the
address of a zeta surface the GPU holds samples that depth texture as a
`sampler2DShadow` with `GL_TEXTURE_COMPARE_MODE`. The NV2A computes
"stored depth <func> r/q" with r/q clamped to the depth format's range
(0xFFFF for Y16, 0xFFFFFF for Y24) and `SET_SHADOW_DEPTH_FUNC` (0x1E6C) as
func (xemu `psh.c`, `psh_append_shadowmap`); PROJECT2D compares with 0.
GL compares "r <func> stored", so the back end sets the swapped function
(Fable's GREATER becomes `GL_LESS`: lit where r/q is nearer than the map)
and the shader passes r/q / range, matching the depth buffer's z/zmax. The
title's filter applies (bilinear gives GL's 2x2 percentage-closer
filtering, as the hardware does). Polygon offset (`SET_POLY_OFFSET_FILL_ENABLE`,
`SET_POLYGON_OFFSET_SCALE_FACTOR`/`_BIAS`, 0x0338/0x0384/0x0388; Fable's
shadow pass uses 3, 1) goes to `glPolygonOffset`, the units scaled by 256
on Z16 surfaces since the buffer is D24. A depth texture the GPU did not
draw (CPU-only zeta) reads white, as on the CPU path, which has no shadow
maps. `tests/nv2a_gl_shader` checks the compare functions and PROJECT2D on
a 2x1 depth texture.

**Render to texture.** A texture stage whose address is a colour target's
samples the target's GL texture directly (`rt_for_texture`): no read-back,
no hash, no upload. The format must read the target's pixels as they are --
A8R8G8B8 / X8R8G8B8 (swizzled or linear) on a 32-bit target, R5G6B5 on a
565 target, X1R5G5B5 / A1R5G5B5 on a 1555 one; the X variants read alpha 1
through `GL_TEXTURE_SWIZZLE_A`. A swizzled texture must cover the target
(the target is stored linear, so a normalised coordinate means the same
texel), a linear one must have the target's pitch; coordinates scale to the
GL texture's size. A batch that samples the target it draws into reads a
copy taken just before it (`break_feedback`; GL leaves the loop undefined).
Anything else -- another format (a 32-bit target read as 16-bit texels,
BGRA orders, P8), a texture at an offset inside a target, a cube map --
still reads the target back and uploads it as below. `RECOMP_GPU_RT_DIRECT=0`
turns direct sampling off. In Oakvale that removed every texture upload in
steady state (16 a frame, 3 MB, all bloom-chain targets) and 7 of the 16
read-backs a frame. A surface without colour (`Nv2aSurface.color_valid` 0:
colour offset 0, as in Fable's 768x768 shadow pass, or a surface that would
land on the image) draws into a depth-only framebuffer per zeta address
(`glDrawBuffers(GL_NONE)`); no colour target is created and nothing is read
back. Its depth clears reach the back end. A batch with a colour surface but
a colour mask of 0 (`Nv2aSurface.color_masked`: depth pre-passes, visibility
proxies) stays on that surface's colour target with `glColorMask(0,0,0,0)`
and does not make it dirty; only when no target exists for that memory yet
does it go to the depth-only framebuffer. Sent as "no colour" before,
Fable's masked batches on the back buffer switched to the depth-only
framebuffer of the same zeta and back 65-90 times a frame in Oakvale. The
statistics line ends with `target switches/frame` (framebuffer changes
between draws and clears, averaged over the line's period). A texture whose
upload failed (`GlTex.failed`, e.g. the Z16 shadow map bound as format
0x30) is drawn as "no texture" until its bytes change, instead of sampling
an incomplete GL texture as black.

**Textures.** Cached by address, format, size, pitch, palette and cube-ness
(512 entries; the cache is flushed whole when three quarters full). A 64-bit
hash of the guest bytes (all mip levels and faces, plus the palette for P8)
decides re-upload. It is computed once per frame per texture, and again
within the frame when a texture unit switches back to it only for a
volatile texture (one whose bytes changed in the last 60 frames, such as a
glyph cache written between two text batches), and again when the title sets
the same volatile texture again (`Nv2aTexture.sent`; Crimson Skies writes each
menu label into one texture, and every label read as the first). A texture overlapping a
zeta surface bound in the last two frames is never hashed (the GPU's depth
is not in guest memory; Fable's 1.2 MB shadow map was hashed every frame for
nothing); one overlapping a colour target drawn in the last two frames is not
hashed either but read back and re-uploaded when a target it overlaps was
written since its upload (render to texture). In-world on Fable that took
hashing from 14.9 % of the executor's samples to 0.5 %.
A texture of 32 KB or more that has not changed for 120 frames is looked at an
eighth a frame (`nv2a_tex_watch.h`), so a change of a few texels in one may
show up to seven frames late: Forza Motorsport hashed 15 MB a frame of bytes
that never change. `RECOMP_GPU_TEX_RECHECK=full` turns that off.
`RECOMP_GPU_TEX_RECHECK=frame` hashes once per frame only, `=switch` keeps
the old policy (every frame and every unit switch, no target rule). DXT
goes up compressed when S3TC exists (`RECOMP_GPU_S3TC=0` turns it off);
every other format is decoded once by the executor's own sampler through
`nv2a_backend_decode_texture`, so the CPU and GPU paths cannot disagree on a
format. Filtering follows the CPU
rasteriser's choice: combiner batches honour the title's TENT filters,
the two simpler colour rules take the nearest texel unless
`RECOMP_TEX_BILINEAR`/`RECOMP_TEX_ANISO`.

**Mip chains (XBA-120).** Every level a swizzled or DXT texture declares
(`MIPMAP_LEVELS`) goes up, down to 1x1: NV2A levels follow one another,
each in the base level's own layout (`nv2a_backend_texture_level` gives a
level's offset and size; the cache key includes the level count), cube
faces each with their chain. The minifying filter takes the title's level
mode from `SET_TEXTURE_FILTER` MIN (xemu: 3 BOX_NEARESTLOD, 4
TENT_NEARESTLOD, 5 BOX_TENT_LOD, 6 TENT_TENT_LOD -- trilinear), the texel
filter staying the one the rule above chose; the LOD0 modes sample level 0.
`SET_TEXTURE_CONTROL0`'s LOD clamps (MIN bits 18-29, MAX bits 6-17, 4.8
fixed point as xemu reads them) go to `GL_TEXTURE_MIN_LOD`/`MAX_LOD`; the
LOD bias (`SET_TEXTURE_FILTER` bits 0-12, signed 5.8) is a shader uniform
(`u_lodb`, the `texture()` bias argument: GLES has no
`GL_TEXTURE_LOD_BIAS`). Linear (LU_IMAGE) textures have no levels.
`RECOMP_GPU_MIPS=0` keeps level 0 only. The CPU rasteriser still samples
level 0 (minified textures shimmer there); that is not counted as a gap.

**Formats (XBA-120).** The decoder both paths share (`sample_tex` /
`decode_texel`) now reads 51 of the 59 NV2A formats (53 since XBA-311; the table in
`nv2a_coverage.c`): added the swizzled twins SZ_A8Y8, SZ_R6G5B5, SZ_G8B8,
SZ_R8B8, SZ_Y16, SZ_YB16YA16, SZ_R5G5B5A1, SZ_R4G4B4A4, SZ_A8B8G8R8,
SZ_B8G8R8A8, SZ_R8G8B8A8 and the linear LU_IMAGE_SY8, X7SY9, R8B8, G8B8,
SG8SB8, A8Y8, R6G5B5, Y16, YB16YA16, R5G5B5A1, R4G4B4A4, and the fixed depth
formats LU_IMAGE_DEPTH_X8_Y24_FIXED (depth in the top 24 bits, as a Z24S8
surface stores it) and _Y16_FIXED read as grey. Bump-map formats (D3D's
V8U8 = G8B8, L6V5U5 = R6G5B5, V16U16 = YB16YA16) hand their bytes over as
they are; a channel a format lacks reads 1, as alpha does (an assumption
xemu's own table should confirm); 16-bit values keep their top byte. The
two remaining YUV formats are decoded since XBA-311, BT.601 video range as
0x24/0x25: LU_IMAGE_A8CR8CB8Y8 (0x26) one AYUV texel a word, A Cr Cb Y from
the top byte down; LC_IMAGE_A4V6YB6A4U6YA6 (0x34) two texels a word, the
even one A4 U6 Y6 in bits 15-0, the odd one A4 V6 Y6 in 31-16, U and V
shared by the pair. Both layouts are read from the names the way 0x24's
is (CR8 YB8 CB8 YA8 being YUY2's Y0 U Y1 V bytes); xemu decodes neither,
so a device picture should confirm them. Still counted as unsupported: the
swizzled depth formats (0x2A-0x2D, which `d3d8_format_is_swizzled` calls
linear) and the float depth formats. A depth format on a projective combiner stage is
still a shadow map: compared on the GPU, white on the CPU path (which no
longer reaches the decoder for it). `SET_TEXTURE_FILTER`'s signed channels
(bits 28-31: A, R, G, B) are honoured on both paths: the texel's byte read
as two's complement over 127 after the fetch (`rc_signed`, `nv_s8`), except
on a stage a bump-env stage reads, which signs dU/dV itself.

**Stage modes 8 and up (XBA-311).** The dot-product and dependent-read
texture stage modes are drawn on both paths (`rc_stage_fetch` on the CPU,
`emit_fetch` in `nv2a_gl_shader.c`), after xemu's `psh.c` and
NV_texture_shader, the rule written out once in `nv2a_backend.h`
(`Nv2aPixelState.dot_mapping`). A dot stage computes its s, t, r dotted
with its input stage's texel (`SET_SHADER_OTHER_STAGE_INPUT`, as bump-env)
mapped by `SET_DOT_RGBMAPPING` (stage 1 bits 0-3, 2 bits 4-7, 3 bits 8-11):
0 the texel as it is (after the filter's signed channels), 1
(b - 128) / 127, 2 two's complement GL-style, 3 two's complement over 127,
4 HILO (g, b, 1), 5-7 signed HILO with sqrt(1 - hi² - lo²) as the third
component. Mappings 1-7 read the bytes as fetched. HILO is approximate:
the decoder keeps the top byte of each 16-bit half (in g and b), and xemu
stubs these mappings. Then DOTPRODUCT reads zero; DOT_ST samples 2D at
(dot i-1, dot i); DOT_STR_3D / DOT_STR_CUBE a volume / cube at (dot 1,
dot 2, dot 3); DOT_RFLCT_DIFF (stage 2) the cube at (dot 1, dot 2, stage
3's dot); DOT_RFLCT_SPEC (stage 3) the cube at R = 2N(N.E)/(N.N) - E, E the
q of stages 1-3, and DOT_RFLCT_SPEC_CONST the same with E from
`SET_EYE_VECTOR` (`u_eye`); DPNDNT_AR / _GB sample 2D at the input texel's
(a, r) / (g, b). Results are coordinates as a PROJECT2D stage's are (times
`u_tscale` on the GPU, texels for a linear texture). DOT_ZW reads zero and
replaces the fragment's depth with dot i-1 / dot i, dropping the fragment
outside 0..1 (`gl_FragDepth`), on the GPU only: the CPU rasteriser tests
depth before shading and counts it. Bump-env (6, 7) is now drawn by the
CPU rasteriser too, dU/dV signed texel by texel before the bilinear blend
as the shader's `nv_dsdtl` does. The back end binds a texture for every
stage mode that samples (`bind_stage_textures`), a cube for the reflection
and STR_CUBE modes, a volume for DOT_STR_3D. Left: BRDF (8), which xemu
does not model either, reads zero and is counted; a mode on a stage it is
not valid on (xemu `psh_regs.h`) is drawn as far as it can be and counted
under its name. Open questions a device picture should settle: DOT_ZW
drops outside 0..1 where the spec says outside the depth range; mode 7
scales alpha too and does not clamp the scale, as xemu (NV_texture_shader
clamps it to 0..1 and leaves alpha). `tests/nv2a_gl_shader` checks the generated stages against
hand-worked pictures (every dot mapping, each lookup, DOT_ZW's depth) and
compiles random stage programs; `tests/nv2a_gl_coverage` (14) draws them
through the executor on both paths and compares every pixel.

**Cube and volume textures (XBA-120).** Cube maps (FORMAT bit 2, a
CUBEMAP stage) were already sampled as `samplerCube` from six faces, each
face's levels padded to 128 bytes; they now carry their mip chains too.
Volumes (FORMAT `DIMENSIONALITY` 3, `BASE_SIZE_P` slices; ADDRESS bits
16-19 the third axis' wrap) reach a back end with
`NV2A_BACKEND_CAP_VOLUME` as `Nv2aTexture.depth`: the executor decodes each
level whole through its own texel decoder (`decode_texel`, the format
switch of `sample_tex` split out), one 3D Morton order per level (xemu
`swizzle.c`: a bit of x, y and z in turn; `xbox_swizzle_offset_3d`), each
level halving all three sizes, and the back end uploads it with
`glTexImage3D` and samples it as `sampler3D` at (s/q, t/q, r/q) on a
PROJECT2D/3D stage or through the colour rule without combiners. A DXT
volume is 4x4x4 cells, each the blocks of its slices one after the other
(`NV_texture_compression_vtc`), and is decoded too: Forza Motorsport's cars
and tracksides sample them. The CPU rasteriser samples neither its slices nor its levels and
counts every volume (`volume texture`).

**Pixels.** `nv2a_gl_shader.c` writes a fragment shader per pipeline key: the
combiner words, stage count and flags, stage-program modes, which stages hold
a texture of which kind, the alpha-test function. Combiner factors, the final
combiner's constants, fog colour, alpha reference and texture-coordinate
scales are uniforms, so a title animating a factor does not compile shaders.
The generator transcribes `nv2a_rc_eval` (input mappings, dot products, mux,
output scale/bias, the final combiner) and `rc_stage_fetch` (2D/3D projective,
cube, pass-through, clip plane, bump-env, the dot-product and dependent-read
modes; BRDF reads zero, as on the CPU). The CPU rasteriser's two other colour rules are kept: stage 0 ×
diffuse before a title programs the combiners, and the screen-space path's
texel-or-flat-colour without depth or alpha test (`Nv2aPixelState.shade`).
Blend factors, equations, depth and stencil functions arrive in GL's own
enum values and are passed through after a range check.

**State shadowing.** The GL state set per batch -- framebuffer, viewport,
scissor, program, vertex array and array buffer, blend/depth/stencil/cull/
polygon-offset state, write masks, the active unit and units 0-3's texture
bindings -- is kept as last set (`s_sh` in `nv2a_gl.c`), and a call that
would set what is already there is skipped. The vertex-program VAO keeps
its attribute layout while the streams mask is unchanged and sets the
generic values of stream-less attributes only when they change. Every
change of that state goes through the `sh_*` helpers; deleting a texture or
framebuffer forgets its bindings, and context creation and
`gl_reset_objects` forget everything.

**Program binary cache.** A linked program is written with
`glGetProgramBinary` to `<save dir>/shadercache/<title id>/<hash>.bin`
(the save dir is `$XDG_DATA_HOME/xboxrecomp` on desktop POSIX and the app's
internal `save/` on Android) and loaded with `glProgramBinary` at the next
start instead of compiled; Fable links about 70 programs by Oakvale, each
the first time a batch needs it, on the executor thread. The file name is a
64-bit hash of the program's whole GLSL (header, vertex and fragment
shader), so a change of a generator, a pipeline key or a vertex program
gives another file; vertex programs are compiled only when a program that
uses them has to be linked. The header holds a generator version,
`GL_RENDERER` and `GL_VERSION`: a file from another driver (or one the
driver refuses) is deleted and the program compiled. Files found at context
creation are loaded 4 a flip (the warm-up, during the intro movies and the
title screen); a program needed before its turn is loaded from its file
there and then. The statistics line reads `N programs (C compiled, L from
cache; run C/L)`, the last pair counted since start-up; a second launch
reaches Oakvale with 0 compiled. Off when the driver offers no binary
format (`[GPUGL] program binary cache off`) or with
`RECOMP_GPU_SHADER_CACHE=0`.

**Programs compiled off the draw path (XBA-310).** A program missing from
the cache is no longer compiled inside the draw. The draw starts a compile
job, the way GX does (`consoles/gc/runtime/gx/gx_gl.c`), and the log says
which way at context creation (`[GPUGL] shaders: ...`):

- *worker*: a thread with an EGL context in the back end's share group
  (`nv2a_gl_shared_context_*`, same config, version and reset strategy,
  default priority, its own 1x1 pbuffer) compiles, links, stores the binary
  and hands the program back through the job table. This is the default
  where the context can be had.
- *KHR*: `GL_KHR_parallel_shader_compile` (or ARB). The compile and link
  are issued on the executor and polled with `GL_COMPLETION_STATUS_KHR`.
- *sync*: at the draw, as before (macOS 4.1 core, or
  `RECOMP_GPU_ASYNC_SHADERS=0`; `=khr` forces the KHR path).

What is drawn meanwhile: a short bounded wait, then a skip. The draw waits
up to `RECOMP_GPU_SHADER_WAIT_MS` (4 ms) for its program, and at most twice
that over a frame. Past that the batch is drawn with a stand-in program
that produces no fragment (every vertex at one point outside the clip
volume, a fragment shader that discards). The executor's work and the GL
state stay as they are and nothing reaches the target, so the functions
that draw are untouched. The cost: an object can be missing from the first
frame or two it appears in, instead of that frame stalling for the whole
compile (tens of ms on a mobile driver). A target drawn once and kept (a
cached render target, a loading screen) keeps the hole until it is drawn
again, and an occlusion query around a skipped batch counts no sample.
Every 600 frames the log sums it up: `[GPUGL] shaders: N compiled off the
draw path, S batches skipped while compiling, W ms waited`. A program a
draw waits for goes before the list's in the worker's queue.

**Program list.** The binaries only help from the second run on the same
driver. `programs.list`, next to them, keeps the GLSL of every program
linked: the fragment body and a reference to the vertex body, each vertex
body once, appended at the flip after the program first appears. A run
whose binaries are missing or refused (a driver update, an emptied cache)
compiles the list's programs ahead during its first flips, a few in flight
at a time (4 on the worker, 2 with KHR). They go to the warm table the
draws take them from, so a fresh run starts with a known total. The ones
without a binary go first; the ones with a binary are compiled only if the
binary warm-up did not link them. Format: `NV2AGLPL`, a version and a GLES
flag, then records `V <hash> <length> <body>` and `P <vertex hash, 0 for
the fixed shader> <length> <fragment body>`. A file of another version or
GL flavour is replaced, and at most 1024 programs are kept (the warm
table's size).

**Shader badge (XBA-314).** The binary warm-up's binaries plus the list's
programs without one are the badge's total (`host_shader_progress_expect`;
each one loaded, linked or refused counts as done, so the badge always
closes). A compile a draw starts counts as live (« Shaders: compiling...
(n) », gone 1 s after the last one). See `src/platform/host_shader_progress.h`.

**Visibility tests.** Batches drawn while `SET_ZPASS_PIXEL_COUNT_ENABLE` is
on are wrapped in occlusion queries (a ring of recycled query objects).
Reading them at every `GET_REPORT` made the executor wait for the GPU 341
times a frame in Fable's world (a third of its time; on a tiler each wait
also ends the render pass), so reports are deferred: `GET_REPORT` calls
`zpass_end`, which closes the count and returns a ticket, and the executor
queues the report slot, which keeps the 0xFFFFFFFF D3D wrote at +0xC (not
done) until `zpass_resolve` has the count. Reports are resolved in order,
only as far as the GPU has got and without waiting, when the poll loop finds
nothing new to walk (`nv2a_pb_exec_idle`), at `FLIP_STALL` and again after
the present (its read-back has waited for the GPU anyway); past 512 pending
the oldest are waited for. The idle hook used to wait for the GPU every
time (9-14 times a frame, 17-22 % of the executor in Oakvale) although
Fable reads frame N-1's results lazily and keeps the cached one while a test
is pending. A title can still spin on one result (Fable's `sub_0012F7F0`)
and submit nothing meanwhile, so a report that stays at the head of the
queue across idle calls is pushed: after 300 us the back end's optional
`zpass_flush` is called once (GL: `glFlush`, so the driver submits the
query), after 2 ms the executor waits for it. `CLEAR_REPORT_VALUE` goes
through the same queue, so counts stay cumulative from the clear, as before.
`RECOMP_GPU_ZPASS=sync` reads synchronously, `=always` runs no queries and
reports 1, `=lazy` never flushes or waits from the idle hook: where it would
wait, the reports pending then read 1 (visible) at once and their GPU counts
are dropped when they come in. `=deferred` is the flush-then-wait path above.
**Default (XBA-313): lazy on GLES (Android), deferred on desktop GL.** The
back end says which with `NV2A_BACKEND_CAP_ZPASS_ANY`: GLES 3.0 queries only
say whether any sample passed, so a report there is already 0 or "some", and
answering 1 can only turn a hidden object into a drawn one (over-draw for a
frame), never cull a visible one; and on a tiler the mid-frame flush or wait
lazy avoids ends the render pass. Desktop GL counts pixels exactly, where 1
would be a wrong count (a lens flare's visible ratio), so it keeps waiting
for the real one. `RECOMP_GPU_ZPASS=deferred` brings back the old path on
Android; a value that is no mode is the default. The 512-pending cap still
waits in both modes. The `[GPU] visibility reports` line
counts reports written when idle and at the flip, waits, flushes and lazy
answers, and the idle hook's time per frame (not part of `render`); its mode
reads `lazy (default)` when nothing was asked. `nv2a_gl_coverage` case 15
checks the counts on real queries (behind an occluder 0, visible 256 on
desktop GL and 1 on GLES) and the spun-on report in each default.
GLES 3.0 only says whether any sample passed, which reports 1.

## Verification (2026-11-11, M1 Max, Fable title screen)

Back to back, 45 s each on the title screen, `[GPU] render … ms/frame` is the
executor's wall time per frame spent drawing (batches including the CPU
vertex-program run, clears, present read-back):

| Path | render ms/frame (avg) | fps (uncapped, no flip pacing) |
|---|---|---|
| CPU rasteriser | 71–93 | 10.5–13.8 |
| GL back end | 2.1–2.6 | 225–278 |

(Three other builds shared the machine; the CPU numbers are pessimistic.)
Frames dumped with `RECOMP_FB_DUMP_FLIPS` and compared pixel by pixel: the
"Press START" title screen at the same animation phase differs by 0.34/255
mean per channel (no pixel off by more than 24); the "Saving game
(AutoSave)" screen after Start by 0.33/255 mean, 0.01 % of pixels above 24,
which is the progress bar's moving end. The rest is ±1–2 rounding (bilinear
weights, S3TC decode). `tests/nv2a_gl_shader`: 400 random combiner programs,
0 pixels off by more than 2/255.

Past the AutoSave screen both paths stop flipping: that is the pushbuffer
stall the jump-following and software-method work (WP2/WP3) removes, not the
back end. In-world rendering is untested.

**7c-lite, Fable in-world (2026-11-11, M1 Max, shared).** 130 s runs back
to back, Start pressed through the menus, Oakvale at t = 100–130 s;
`[GPU] render` per 10 s window:

| Path | render ms/frame, last three windows |
|---|---|
| GL, `RECOMP_GPU_VSH=0` (CPU transform) | 284, 260, 204 |
| GL, vertex programs in GLSL | 123, 97, 76 |

Rebased on deferred reports, the hash policy, depth-only targets, culling
and the raster pool (WP-A/B/C/F, WP5), same runs: `RECOMP_GPU_VSH=0`
169/152/114 ms/frame at 4.7–6.8 fps, GLSL vertex programs 65/66/40 at
9.5–13.9 fps (35–46 ms at 13–16 fps earlier in Oakvale); flip dumps of the
same view 1.2/255 mean apart; title screen 2.4 ms/frame at the 60 fps cap.

`sample` at t = 95 s: `vsh_run_decoded`/`run_mac` absent from the executor
(were the largest CPU item with `RECOMP_GPU_VSH=0`); what is left there is
the synchronous visibility queries (`gl_zpass_read`, about 60 % of the
executor), texture hashing and render-target readbacks inside
`bind_stage_textures`, which deferred reports, the hash policy and direct
render-target sampling (7d) address. Vertex upload went from about 115 MB to
about 7 MB a frame. Flip dumps of the same Oakvale view on both paths: 2.9/255
mean, and the difference image is black on every static surface (houses,
ground); what differs is what animates between the two runs (clouds,
villagers, grass).

## Fable's bloom (root cause of the green glare, 2026-11-11)

Once the near-plane fix let Fable's post-process run, the GL frame showed
a green glare in the bottom right and cyan on faces. The chain: the 640x480
back buffer (`SET_SURFACE_FORMAT` 0x121, X1R5G5B5, 16-bit) is sampled as
`LU_X1R5G5B5` (0x1C) into a 256x256 target at 0x80D38080 (drawn linear and
swizzled in turn), downsampled through swizzled A8R8G8B8 targets
(`SET_SURFACE_FORMAT` 0x08080228, 0x06060228, 0x04040228: 256², 64², 16²;
0x80CF9080 alternates 256² and 128², 0x80D39080 128² and 64², with 64²,
32² and 16² targets after them), and added back over the frame.

Before 7d every link went through guest memory: each target was read back
and uploaded again where the next pass sampled it, and the back buffer was
read back as **R5G6B5** and decoded by the texture path as **X1R5G5B5**.
Read that way a 565 pixel RRRRRGGGGGGBBBBB gives R' = (R<<1 | G>>5) & 31
and G' = G & 31: red doubles and wraps, green loses its top bit, blue is
right. Bright greens (G >= 32 of 63) wrap to dark and push red, which the
threshold and blur passes turned into the glare. Not the threshold
constants, the blur taps' clamping or the targets' initial contents: with
the targets sampled directly (no guest-memory round trip, the back buffer
read as it was drawn) and 1555 read-back, the glare is gone with the same
combiner constants and the same address modes.

Measured on flip dumps of the same Oakvale view, excess green
G - (R+B)/2 averaged over the bottom-right 160x160 pixels (four 80x80
cells): pre-7d GL 54/63/66/68, CPU rasteriser 37/41/46/48, 7d GL 29/36/39/40;
the sky is 144/167/185 (RGB) pre-7d, 174/201/218 now and 174/197/217 on the
CPU path.

The CPU rasteriser has the same mismatch and keeps it: it writes R5G6B5
into the X1R5G5B5 back buffer and samples it as 1555, which is its yellow
and purple tint; it also adds a brighter white edge glow than the GL path
(left house wall 165 vs 113-132 mean). It is therefore not the reference
for the bloom; a fix there (writing 1555 for colour formats 1 and 2 in
`put_pixel` and the CPU presenter) is left out of this change, which keeps
the CPU path as it was.

## Batch signatures

A tool for a wrong spot in the picture: which batches draw it, and what is
left without them. Each batch gets a 32-bit signature of what decides how it
looks -- target address and size, combiner program and words, each stage's
format, kind and size, blend, alpha test, depth, stencil and colour mask --
and of no texture or vertex address, so a kind of batch keeps its signature
while the title streams. Off by default.

- `RECOMP_GPU_SIGDUMP=<file>`: at the first flip where `<file>` exists the
  frame's table goes to stderr and the file is deleted (`touch` it again for
  another frame). One line per signature, `[GPUSIG] <sig> n <batches> tris
  <triangles> : rt <address> <w>x<h> [masked] sp <stage program> | t<stage>[m<mode>
  f<format> k<kind> <w>x<h> @<address> a<wrap u>/<v> flt<min filter>] ... |
  bl <blend> at <alpha test> z <test>/<func> w<write> cm <colour mask> st
  <stencil> | rc n<stages> fin <final words> fog <colour> shf <shadow func>
  zeta <address>`, where the texture addresses are the first batch's; then
  one `[GPUSEQ]` line with the frame's target runs, `<address>(<w>x<h>)x<batches>`
  (a depth-only target shows its zeta address | 1).
- `RECOMP_GPU_SIGSKIP=<file>`: batches whose signature is listed in
  `<file>` (hex words, re-read every 16 flips) are not drawn.

With `RECOMP_FB_DUMP_FLIPS=<flag file>` a frame dump and a table can be
taken at the same flip: `touch sig flag; sleep 0.4; rm flag`. With
`RECOMP_GPU_SIGDUMP_KEEP=1` the file is kept and every frame is printed while
it exists.

## Checking for one-frame glitches

A surface that shows the wrong texture or state for one or two frames and is
right again (the Fable texture glitch of 2026-11-13: deferred `RunPushBuffer`
fixups dropped by the D3D service, the main pass drawing with the shadow
pass's placeholder texture) is hard to see by eye and easy to count.
`tools/frame_outliers` counts it, from three sources:

- **Frame dumps** (`RECOMP_FB_DUMP` + `RECOMP_FB_DUMP_FLIPS=<flag file>`):
  `flash` reports frames (runs of up to `--max-run` 2) that differ from the
  frame before and the frame after `--ratio` (3) times more than those two
  differ from each other, so camera motion and cuts do not count; `black`
  reports frames whose near-black pixel count jumps above the medians of the
  six frames before and the six after by more than 1 % of the area, those two
  medians agreeing (a spike, not a fade or a cut), and the frames just before
  and after it differing by less than 10 % of the area (`--steady`: not in a
  transition where every frame is another picture). `--crop` limits both to
  the 3D viewport.
- **Batch records** (`RECOMP_GPU_BATCHLOG=<file>`,
  `RECOMP_GPU_BATCHLOG_FLIPS=<flag file>`): one record per batch. A batch is
  identified within a frame by what it draws (targets, vertex buffer, index
  count and bytes, first element, vertex program); its look is its stage
  textures (address, format, size) and its state signature without the target
  address. Batches drawing the same thing (one quad for many billboards) are
  compared as a multiset of looks, so a new drawing order is no change; colour
  target addresses, as targets and as textures, are replaced by their rank in
  the frame, so double buffering is no change either. Reported: frames where
  some batch looks different from both neighbours while they agree (or two
  frames that agree with each other against both neighbours), with the
  substitutions aggregated (`t0 80CE6080(32x32 f0C) instead of
  801C2380(256x256 f0C)`) and the batches involved; and frames whose batch set
  differs from both neighbours (culling flicker). A change of one batch that
  recurs at a fixed interval of 3 frames or more (Fable re-renders something
  every 6 frames) is the title's own rhythm: listed, not counted. Vertex bytes
  and constants do not count (skinning and camera change them every frame;
  `--with-constants` to include them).
- **Signature tables** (`RECOMP_GPU_SIGDUMP=<flag file>`
  `RECOMP_GPU_SIGDUMP_KEEP=1`): frames whose table differs from both
  neighbours while those agree, signatures grouped by their description with
  the target address replaced by its rank (a coarser view than the records:
  one class can hide a substitution between two textures of one size).

`run` does a whole check: it starts the executable headless (`RECOMP_GPU=1`,
`RECOMP_FB_WINDOW=0`, dummy audio, discovery file and a copy of the save
directory inside `--out`), with the pad script, creates the flag file for the
window, kills the run by PID after `--total` seconds, analyses, keeps only the
outlier frames and their neighbours, and exits 1 above `--max-outliers` (0):

```
python3 -m tools.frame_outliers run --exe <build>/fable --pad-script fable.pad \
    --start 94 --length 20 --total 118 --out /tmp/check --save-from <save dir> \
    --env RECOMP_PACING=off --batchlog --crop 0,62,640,412
```

`frames <dir>`, `batches <file>` and `sigs <log>` analyse what a run left.
numpy is used when present (the launcher's venv has it); without it the same
numbers come out of pure Python, slowly. Frame numbers are each source's own:
dump sequence numbers for frames, GL back end frames for records and tables.

Measured on Fable, 2026-11-13 (M1 Max, Oakvale intro after the AutoSave,
94-114 s, the launcher's objects linked against this toolkit): main 98bb6bb,
which has the bug, `RECOMP_PACING=off`: 24 and 54 outlier frames of about
1150 in two runs; the same with the prototype fixup guard of the report's
WP-A: 0 and 0; at the 30 fps lock 0 either way (the bug is rare there). With
`--batchlog` (60 fps, about 1000 frames recorded): 379 flicker frames with
the bug, the top substitutions `t0 80CE6080(32x32 f0C) instead of
801C2380(256x256 f0C)` and the like on the well's vertex buffers, against 9
with the guard (single changes involving the shadow map; the records' noise
floor). Signature tables: 42 against 4.

## What is not drawn (XBA-120)

What a batch needs and the path drawing it (the GL back end or the CPU
rasteriser) leaves out is counted under a fixed name, once per batch, by
`note_batch_gaps` in `nv2a_pb_exec.c` (registry: `src/kernel/nv2a_coverage.c`).
A back end says what it draws through its caps; what neither path models is
counted for both. The names:

| Name | Counted when |
|---|---|
| `texture format 0xNN <xemu name>` | a stage in use samples a format the decoder (`sample_tex`, shared by both paths) cannot read: the stage reads white. The table in `nv2a_coverage.c` lists every NV2A format with its texel size, swizzle and whether it is decoded; `tests/nv2a_coverage` checks it against the decoder code by code. |
| `shadow map (CPU rasteriser)` | a depth format in a projective stage on the CPU path (the GPU compares with its zeta surface instead). |
| `points`, `lines`, `line strip`, `line loop` | the primitive, on a path that does not draw it (the CPU rasteriser, a back end without `NV2A_BACKEND_CAP_POINTS_LINES`). |
| `point size attenuation` | points with `SET_POINT_PARAMS_ENABLE` on (drawn at `SET_POINT_SIZE`). |
| `volume texture` | a stage in use has `DIMENSIONALITY` 3, on a path without `NV2A_BACKEND_CAP_VOLUME` (the CPU rasteriser). |
| `volume texture, DXT` | a DXT volume on the GPU (not decoded: white). |
| `texture stage mode 0xNN <name>` | BRDF (8, reads zero), a code that is not a mode, or a mode on a stage it is not valid on (xemu `psh_regs.h`: bump-env on stage 0, DOT_ST on stage 1, ...), on both paths. |
| `dot-product depth replace (CPU rasteriser)` | a DOT_ZW stage on the CPU path: its colour is drawn, its depth is not replaced. |
| `logic op`, `polygon mode point`, `polygon mode line` | the state is set for the batch; nothing models it. |
| `stencil test (CPU rasteriser)` | stencil on, CPU path. |
| `fixed-function texgen mode`, `fixed-function skin mode` | a fixed-function batch with a texgen value the channel does not have (sphere map on R or Q, a map on Q, an unknown value) or a skin mode above `_4`: read as off. |
| `two-sided lighting (side per vertex)` | lit with two-sided lighting on: the side is picked per vertex (XBA-306). |
| `fixed-function texgen`, `fixed-function texture matrix`, `fixed-function vertex blending (skinning)`, `fixed-function specular`, `two-sided lighting`, `spot lights` | `RECOMP_FFP_BATCH=0` only: a fixed-function batch with that state on (`ffp_vertex` / `lit_color` model the composite matrix and lights without specular or cones). |
| `batch with no vertex program, matrix or screen-space positions` | the batch is skipped. |

The report prints them every period, most used first (`[GPU] unsupported
(batches): points x12, texture format 0x2F LU_IMAGE_DEPTH_X8_Y24_FLOAT x40, ...`), and
the status file carries them as `"unsupported":{name: batches}`
(`recomp_status.h`), which the compat runner and Check my library append to a
run's blocker ([compat-runner.md](compat-runner.md)). Methods the executor
does not model at all are named too: each line of the report's unhandled
table carries xemu's name (`nv2a_regs.h`), "(read from the register file)"
for those modelled through `s_reg` (lights, culling, stencil, polygon
offset); the 16 most frequent unmodelled ones go to the status file as
`"unmodelled":{name: count}` (not a blocker: D3D sends many it never
relies on).

## Known differences from the CPU rasteriser (7b)

- Colours and fog are interpolated with perspective (GL's default); the CPU
  rasteriser interpolates them linearly in screen space. GLES 3.0 has no
  `noperspective`; only large perspective triangles with colour gradients
  differ.
- Stencil is honoured on the GPU and ignored by the CPU rasteriser.
- Window z is clamped to the zeta format's range (depth clamp); the CPU keeps
  unbounded floats. `SET_CLIP_MIN` is the near plane both paths clip at;
  `SET_CLIP_MAX` is ignored by both. Float zeta
  formats are treated as integer. On GLES, GLSL vertex programs are also
  clipped at the far plane (depth clamp off for those draws, so GL's own
  near plane sits at `SET_CLIP_MIN`); on desktop they keep depth clamp and
  clip the near plane with `gl_ClipDistance`.
- Address mode 4 with a border colour clamps to the edge on GLES 3.0/3.1
  without `GL_EXT_texture_border_clamp` / `GL_OES_texture_border_clamp`.
- Without depth clamp (GLES lacking `GL_EXT_depth_clamp`) z is clamped per
  vertex in the vertex shader, which changes the depth slope of a triangle
  crossing the zeta range.
- Culling (`SET_CULL_FACE_ENABLE`, `SET_CULL_FACE`, `SET_FRONT_FACE`) on the
  GPU only; the CPU rasteriser draws both faces. The back end sets
  `NV2A_BACKEND_CAP_CULL`, so strips arrive with one winding; GL's front
  face is the opposite of the title's, because guest rows map to GL rows
  unflipped. `RECOMP_GPU_CULL=0` turns it off.
- Points and lines are drawn on the GPU only ("Points and lines" above);
  the CPU rasteriser draws neither and counts them as unsupported.
- Guest CPU writes into a GPU target are seen when the target is next bound
  or sampled (once a frame), read back or presented ("Guest CPU writes"
  below); a write between two batches of the same frame on the same target
  is merged at the next of those points, not at once.

## What is left

### 7c: vertex programs on the GPU

Done as 7c-lite (above): items 1–3 and 5, with attributes gathered on the CPU
(the first option of item 4); item 4 proper as `RECOMP_GPU_VBO` (guest vertex
buffers, above). Left: item 6, inline arrays (still gathered), and programs
that write c[] (`CXT_WRITE`), which stay on the CPU.

The original list (the interpreter was 41 % of the in-world executor):

1. Interface: a batch carrying raw attribute streams instead of transformed
   vertices: the 16 `VertexAttr` (offset, type, size, stride, or the
   immediate value for size 0), the index list (or inline/immediate data),
   the program (136 slots × 4 words, start slot) with a dirty flag, and the
   192 constants with dirty ranges. Capability bit, e.g.
   `NV2A_BACKEND_CAP_PROGRAM`; the executor keeps transforming for back ends
   without it and for fixed-function batches until those move too.
2. Translator `nv2a_vsh_interp.c` encoding → GLSL per program hash (MAC/ILU
   pairs, swizzles, masks, `a0.x` relative addressing, `c[-96..95]` D3D
   offset, `oPos`/`oD0`/`oD1`/`oFog`/`oPts`/`oB0`/`oB1`/`oT0..3`). xemu's
   `vsh.c` is the reference, as `psh.c` was for the combiners.
3. The program's `oPos` is already screen space (D3D appends the viewport and
   the divide by w). The vertex shader already maps screen space back to clip
   space (`(x·2/W − 1)·w`); applied to `oPos` it lets GL clip at w > 0 and
   0 ≤ z ≤ zmax, which is the executor's near-plane clip. `oPos.w == +0`
   becomes 1 as in `transform_vertex`; the anti-aliasing scale multiplies x/y.
4. Attribute fetch on the GPU: vertex arrays uploaded from guest memory by
   range, cached with the same hash scheme as textures (or first, gathered
   per batch on the CPU into one VBO, which already removes the interpreter).
   Formats: float, D3DCOLOR (BGRA swizzle), normalised and plain shorts,
   11:11:10 normals, unsigned bytes.
5. Fog: the CPU computes the fog factor per vertex (`fog_factor`); move it
   into the vertex shader from `oFog.x` and the fog mode/parameters.
6. Done, on by default since XBA-306 (`RECOMP_GPU_FFP`, XBA-134, "Fixed
   function on the GPU" above); the original note: fixed-function T&L (`ffp_vertex`, `lit_color`) either as a second
   generated vertex shader or kept on the CPU (menus only use it lightly).

### 7d: surfaces, readback, reports

1. Done: render to texture without readback (above, "Render to texture").
2. Done (XBA-119): guest CPU writes into surfaces ("Guest CPU writes"
   below).
3. Done: the presented surface only, asynchronously (above, "Present");
   none once 7e presents from the GPU.
4. Done on the GPU: depth surfaces read as shadow maps (above). Left: a
   depth surface read as plain texels, or by the guest CPU (Z16/Z24
   read-back into guest memory), and shadow maps on the CPU path.
5. Done (XBA-119): anti-aliased surfaces (2×1, 2×2) render at the real
   size; a presented one is resolved on the GPU into a host frame ("Present
   of an anti-aliased surface" below).
6. Done: asynchronous visibility queries (deferred reports, "Visibility
   tests" above).
7. Done (XBA-119): `SET_CLEAR_RECT` (the executor hands a back end the clear
   rectangle as the clip, as the CPU path clears it): whole on a swizzled
   surface, its part inside the clip on a linear one.
8. Done on the GPU (XBA-120): mip chains ("Mip chains" above). The CPU
   path still samples level 0.

### 7e: presenting from the GPU

0. Done: host present (Present, above) -- the presented target goes to the
   window at its real size through a pack buffer, bypassing guest memory
   (an internal resolution needs it).
1. Done (XBA-308): zero-copy present ("Zero-copy present" above) -- the
   back end's context shares SDL's, the window draws a texture the frame was
   blitted into. Left: macOS, whose SDL renderer is Metal (it would need the
   SDL GL renderer or an IOSurface-backed texture).
2. Done: `RECOMP_FB_DUMP`, screenshots, frame generation and the overlays
   keep working (read-back where pixels are needed).
3. Flip pacing: done for the uncapped case (`RECOMP_GPU_FPS_CAP`, above); a
   title that paces on vblank still wants `RECOMP_FLIP_PACING`.
4. Device: profile on the AYN Thor (Adreno), check S3TC availability (if
   absent, DXT is decoded on the CPU once per upload), driver shader
   compile times.

## Vulkan (experimental)

`RECOMP_GPU=vulkan` draws with `src/gpu/nv2a_vk.c` instead of OpenGL. OpenGL
stays the default. The app offers it as **Vulkan (experimental)** in Settings ›
Graphics › Renderer, and Compare (the menu's Benchmark) plays the same scene
with the other renderer: `nv2a_gpu.c` changes back ends at the end of a frame,
and the one that rests writes its surfaces to guest memory and keeps its
context or device.

It is built where C++ is (`XBR_NV2A_VULKAN`, on for Android), because its
shaders go through glslang, `third_party/glslang`. A build without it says so
and draws with OpenGL.

**Why.** On a phone the OpenGL driver does on the drawing thread what Vulkan
lets the back end do once or elsewhere: state validation at every draw, shader
compiles at a first draw. And a tiled GPU pays for each target it has to load
into its tiles and store back, which Vulkan states per pass and OpenGL guesses.

**Falling back.** Vulkan 1.1 is the only requirement, no extension is. Before
the game starts, `nv_vk_open` opens the player's driver when one is chosen (the
way the N64's Vulkan renderer does, `n64_vk_driver.h`), else the system's, makes
a device, clears a small picture on it and reads it back. If anything of that
fails, the reason is logged (`[GPUVK] Vulkan cannot be used: ...`) and OpenGL is
installed. A device lost later is noticed at the flip: OpenGL takes the next
frame, and what only the lost device held is gone. When GPU memory runs out, the
surfaces go to guest memory at the flip, everything is freed and the next frames
make again what they need; the fourth time within 1800 frames of the one before,
OpenGL goes on from guest memory (`nv2a-vk-short`).

**What is kept in GPU memory, and when it moves.** As in `nv2a_gl.c`: one image
per colour surface address, seeded from guest memory, read back on demand, with
the guest CPU's writes merged into it, at the internal resolution. `nv2a_rt.h`
has the conversions, so both back ends write the same bytes. Images hold guest
row y in row y. Swizzled memory is read and written in 4x4 squares
(`xbox_unswizzle_rows4`, also used for textures); `tests/nv2a_swizzle` compares
all of it with the definition, a pixel at a time, and `nv2a_swizzle_test time`
prints both speeds.

**Passes.** A render pass opens at the first command that draws and closes when
something needs its result: a copy, another target, the flip. A clear of a whole
image outside its pass is kept back and becomes the next pass's load operation
(`Rt.cleared`, `Depth.cleared`), so the tiles start from a colour instead of a
load. A clear of part of it is `vkCmdClearAttachments`; one that leaves some
channels alone needs a pipeline with a write mask.

**Shaders.** The generator is OpenGL's (`nv2a_gl_shader.c`), so a combiner rule
is written once: `nv2a_vk_fragment_text` puts the same body behind Vulkan's
inputs, four textures (set 0) and one block of constants (set 1), and
`src/vk/host_vk_glsl.cpp` turns it into SPIR-V. The vertex shader is one of ours,
compiled ahead (`vk_shaders/tri.vert`, `tools/gen_vk_shaders.sh`). A pipeline is
made per shader and render state (`nv2a_vk_pipe.c`); what titles change all the
time (viewport, scissor, blend colour, depth bias, stencil masks and reference)
is dynamic.

**When they compile, and what is kept.** On a thread of their own, by OpenGL's
rules and variables: a batch waits up to 4 ms for its pipeline
(`RECOMP_GPU_SHADER_WAIT_MS`), 8 ms a frame, and is then left out until it is
there. `RECOMP_GPU_ASYNC_SHADERS=0` makes them at the draw. Two files in
`<save dir>/shadercache/<title id>/` (`src/vk/host_vk_store.c`): `vulkan.list`, the
SPIR-V of every shader and the state of every pipeline, written as they appear;
`vulkan.cache`, the driver's own pipeline cache, for this very driver only. The
next run makes the list's pipelines ahead, from its first frame; a batch that
needs one goes before the others. A new glslang needs a new `STORE_VERSION`. A
file cut short or damaged costs what was after the damage.

**Vertex programs and the fixed-function unit** run on the GPU, from OpenGL's
generator too (`nv2a_gl_vsh.c`, `NV2A_GL_VSH_VULKAN`). Differences that matter:
- Of the constants only the range a program can read is sent, and only when one
  of them changed (`bind_constants`); it goes into a uniform buffer (set 2).
- Vertices are read as the title stored them. `nv2a_vk_geom.c` hashes a range
  once a frame, as OpenGL's cache does; a range that is the same a frame later
  gets a place of its own in GPU memory, one that changes only ever goes through
  the frame's upload memory. Shorts are read as integers and three small
  components as four, formats every device has. A program whose floats are not
  on 4 bytes is declined, and the executor gathers its vertices.
- Clipping at the near plane (`SET_CLIP_MIN`) and the far one is the device's:
  depth clamp is off for these pipelines and the viewport's depths start at it.

**Visibility counts.** One query covers the counted batches in a row within a
pass. Exact where the device has `occlusionQueryPrecise`; elsewhere a report
says 1 for "something was seen", as OpenGL ES 3.0 does
(`NV2A_BACKEND_CAP_ZPASS_ANY`).

**Textures.** `nv2a_vk_tex.c` keeps the rules of OpenGL's cache for when guest
bytes are hashed again. An upload goes into a second command buffer the GPU runs
before the one being recorded, so it never ends a pass; an image that one
already samples is left to it and the texture gets a new image. Small images
share 16 MB blocks of memory. A target sampled as a texture is read in place,
through a copy when the batch draws into it too. Without
`VK_EXT_custom_border_color` a border colour becomes the nearest of transparent
black, black and white.

**Side passes.** Titles leave the frame half drawn for a small target and come back
to it, dozens of times a frame in some. On a GPU that draws in tiles every return
loads the frame and its depth and every leave stores them. So a target at most a
quarter of the open pass's size, without depth, is drawn in the command buffer that
runs before the open one, whose pass stays open. In order as long as the open one
has neither drawn that target nor what its batches sample (`side_ok`,
`HostVkImg.put_in`); one it has only sampled keeps its image, and the target goes
on in another with the same pixels (`side_fresh`). Everything else ends the pass as
before. In one title a frame went from about 40 passes on the frame's own size to 8.

**Where the picture differs from OpenGL's.** Culling, blending, depth, stencil,
filters and shaders are the same. A corner can round to the next 1/256 of a
pixel, because OpenGL maps depth and rows to -1..1 and back: the odd edge pixel
moves. Lines are one pixel a step only with `VK_EXT_line_rasterization`. On a
device whose only depth format is 32-bit float, polygon offset units are smaller
than the title asked for.

**Commands.** Four command buffers in turn, each with its own upload memory and
the objects freed while it was open; both are reused or destroyed when its fence
is signalled. Vertices, constants and descriptor sets live there too. Nothing waits for the GPU
but a read-back or a visibility count somebody needs now, and a CPU four submits
ahead.

**Present.** As OpenGL's zero-copy present, without a shared context: the frame is
blitted into an image both APIs see (`src/vk/host_vk_share.c`), and the window
draws it with its own OpenGL context. On Android the image is an
`AHardwareBuffer`; on Linux a file descriptor, when both drivers say they are the
same one. The window waits for a Vulkan fence of the slot, the renderer for an EGL
fence of the window's last draw. `[GPUVK] frames reach the window as images` or
`through the CPU: <why>` says which way is used: when the drivers cannot, when the
window needs pixels, or with `RECOMP_GPU_ZERO_COPY=0`, it gets the pixels of the
previous flip's frame. Without a window they go to guest memory.

**Checking it.** `RECOMP_GPU_VK_VALIDATE=1` turns on the Khronos validation layer
where it is installed, synchronisation checks included, and logs what it says.
`tests/nv2a_vk_backend` runs with it on Mesa's CPU driver, in CI too: scenes and
random batches drawn by both back ends, OpenGL on its Android path. Clears must
match byte for byte, and a picture of batches may have 24 pixels of 19200 off.

**Still to come**: speed, measured against OpenGL on a phone.

## Android

What already works without change: a second EGL context on the executor
thread on `eglGetDisplay(EGL_DEFAULT_DISPLAY)`, the display SDL uses (Android's
`eglInitialize` is reference-counted, and the back end never calls
`eglTerminate`); a 1×1 pbuffer (Adreno offers RGBA8888 pbuffer configs with
`EGL_OPENGL_ES3_BIT`); pause and resume (SDL re-creates only its own surface,
and `recomp_lifecycle` holds the flip while paused); the companion panel
(Java `Presentation` views, no GL of ours); GLESv3 and EGL from the NDK.

The context (`nv2a_gl_context.c`):

- `eglCreatePbufferSurface` is checked. Without a pbuffer (or a pbuffer
  config) the context is made current with no surface where
  `EGL_KHR_surfaceless_context` exists; otherwise creation fails cleanly,
  every EGL object is released and the CPU rasteriser draws.
- `EGL_IMG_context_priority`: a high-priority context when offered
  (`RECOMP_GPU_PRIORITY=0` keeps the driver default); the level the driver
  granted is logged. `EGL_EXT_create_context_robustness`: lose-context-on-
  reset, so a GPU reset is seen at the next flip. Either attribute is dropped
  again if the driver refuses the context with it.
- `[GPUGL] EGL context: 1x1 pbuffer|surfaceless, priority high|medium|default,
  reset notification on|off` is logged at creation; `RECOMP_GPU_VERBOSE=1`
  adds the EGL version, vendor and extension list.

The shaders: the GLSL ES header declares `precision highp` for `sampler2D`,
`samplerCube` and `sampler2DShadow` (ES 3.00 defaults samplers to lowp); depth
clamp and border clamp fall back as listed above. Occlusion counts on GLES
are "any sample passed" (1), enough for Fable's visibility tests.

Settings: the launcher's Graphics section offers **Renderer** (Auto /
Software / GPU, `RECOMP_GPU`) and **Frame cap (GPU renderer)** (Auto / 30 /
60 / Off, `RECOMP_GPU_FPS_CAP`), written to `recomp.cfg`
([app-shell.md](../android/app-shell.md#settings)). Auto writes nothing:
the runtime's default applies, `RECOMP_PACING=auto`
([above](#pacing-from-the-title-recomp_pacingauto-xba-107-xba-135)). Fable's
profile set `RECOMP_GPU_FPS_CAP=30` on Android until WP4, since an Oakvale
frame does not fit 16.7 ms on the Thor and a 60 cap let the rate wander;
auto's adaptive divisor derives that 30 at run time for a title judged free
(Thor check: WP4's device list).

**Default on Android (XBA-119).** With `RECOMP_GPU` unset the GL back end
draws on Android (`gpu_selected`, `NV2A_GL_DEFAULT_ON`); the runtime then
sets `RECOMP_GPU=1` so code that reads it later sees the choice. The CPU
rasteriser draws instead when the launcher says Software (`RECOMP_GPU=0`,
the A/B switch), when a title's pack forces `RECOMP_GPU=0` (`env_force`:
a title profile's default comes too late for this choice, which is made
before the guest thread runs `xba_title_configure`), or by itself when the
context cannot be made (no EGL display, no GLES 3.0 config, a context the
driver refuses, the base shader failing), logged. Desktop keeps the CPU
rasteriser by default: the GL path there is a development tool, macOS
presents through Metal, and the CPU path is what the compat runner's
reference screenshots were taken with.

The blockers the earlier note listed, checked against the code then:

| Blocker | State |
|---|---|
| Synchronous visibility queries ending the render pass | Gone with deferred reports (G2, "Visibility tests"): no wait at `GET_REPORT`, a flush after 300 us and a wait after 2 ms only for a report the title spins on. `RECOMP_GPU_ZPASS=lazy` (never flush or wait from the idle hook) is the default on GLES since XBA-313 (`=deferred` to go back); the device measurement is the XBA-313 check list. |
| Per-frame vertex uploads (115 MB/frame) | Vertex-program batches come from cached guest vertex buffers (G3, `RECOMP_GPU_VBO`, on by default; 0 KB a frame in Oakvale's steady state). Fixed-function batches go to a generated vertex shader over cached vertex buffers by default (`RECOMP_GPU_FFP`, XBA-134, default since XBA-306); screen-space batches, and fixed-function ones while their program compiles, are still transformed on the CPU and uploaded per batch; the frame line gives that figure (`KB transformed on the CPU`). |
| CPU writes into a surface the GPU does not see | Done: "Guest CPU writes". |
| Clear rectangles | Done: the executor hands a back end `SET_CLEAR_RECT`, inside the clip on a linear surface. |
| Anti-aliased surfaces without a resolve | Done: "Present of an anti-aliased surface"; drawing and sampling them already worked at their real size. |

Found on the way: a depth re-creation (the scratch depth growing for a
target bigger than 640x480) left another target's framebuffer bound, so the
clear or batch that caused it went into that target (`depth_free`, fixed);
and a back end that unregistered inside `draw_program` was called again
through NULL by the raw-batch retry (fixed in the executor).

### Device check, GPU by default (XBA-119), for Alex

On the Thor with a fresh install of the APK built from this branch, Settings
› Graphics › Renderer left on Auto (`recomp.cfg` without `RECOMP_GPU`).
`[FBWIN] frame times` and `[GPU] ... fps` come from logcat (tag
`xboxrecomp`); screenshots from the companion panel › Screenshot.

1. Start Fable. logcat: `[GPUGL] GPU back end by default on this platform`,
   the EGL context line, `Adreno (TM) 740 | OpenGL ES 3.2`, no `no GL
   context`, `shader compile failed`, `link failed` or `GL error` line.
2. Fable, CPU vs GPU, same spots: logos, intro movie, title screen, main
   menu, the AutoSave screen, Oakvale after the first cutscene, the pause
   menu. Take a screenshot at each with Renderer: Auto, then again with
   Renderer: Software (the game restarts when the setting changes). Note
   any spot where the GPU picture misses something the software one has.
3. The same for Burnout 3 (logos, attract movie, menus, the loading screen
   before a race, a race), Black (intro movie, menus, the first mission's
   loading screen, in-game) and KOTOR (logos, the movie, character
   creation, the Endar Spire): movies and loading screens/bars must show on
   the GPU (they are the CPU writes XBA-119 merges); logcat `[GPUGL] guest
   CPU writes into targets: N merged` tells whether a title does that.
4. For each title, in-game, 60 s on GPU then 60 s on Software: the
   `[FBWIN] frame times` lines (median and p95) and `[GPU] ... fps`; copy
   the `[GPUGL] frame ...` line (draws, `KB transformed on the CPU`, uploads,
   readbacks) and the `[GPU] visibility reports` line.
5. Fable in Oakvale on GPU: repeat 4 with `RECOMP_GPU_ZPASS=deferred` added to
   `recomp.cfg` by hand (adb): frame times against the default (lazy on the
   device since XBA-313).
6. Thermal: 10 minutes in-game in Fable on GPU, then 10 minutes on
   Software, from the same starting temperature; `adb shell dumpsys
   thermalservice | grep -i temperature` (or the Thor's overlay) and the
   battery percentage before and after each.
7. A title that presents an anti-aliased back buffer (if any of the four
   does: logcat `[GPUGL] host present: ... N resolved from an anti-aliased
   surface` with N > 0): the picture is whole and 4:3, not a quarter or
   garbage.
8. Renderer: Software: no `[GPUGL]` line at all, the game draws as before;
   Settings shows Frame cap and Resolution dimmed. Back to Auto: not
   dimmed.

### Device check (AYN Thor, Adreno 740), for Alex

1. Settings › Graphics › Renderer: GPU. `adb shell cat
   /sdcard/Android/data/<app id>/files/recomp.cfg` shows `RECOMP_GPU=1`;
   add `RECOMP_GPU_VERBOSE=1` by hand.
2. Start the game. logcat (tag `xboxrecomp`): `[GPUGL] EGL ... extensions:`
   (note whether `EGL_KHR_surfaceless_context`, `EGL_IMG_context_priority`,
   `EGL_EXT_create_context_robustness` are listed), `[GPUGL] EGL context:
   1x1 pbuffer, priority high, reset notification on` (or what it says),
   the renderer line (`Adreno (TM) 740 | OpenGL ES 3.2 ...`),
   `[GPUGL] S3TC on|off, depth clamp on|off, border clamp on|off`. No
   `shader compile failed`, `link failed` or `GL error` lines.
3. Title screen: the picture is complete; `[GPU] ... fps` reads about 60 and
   `[GPU] frame cap 60: waits ...` appears every report.
4. Settings › Frame cap: Off. Title screen fps still about 60 (the title's own
   rate); back to 60. Then 30: about 30 fps.
5. Start, AutoSave, Oakvale: picture and fps (in-world GL is slow before
   G2/G3: expect a few fps); repeat once with `RECOMP_GPU_ZPASS=always` in
   recomp.cfg once deferred reports land.
6. Home for 30 s, then back: the game resumes, picture intact, no
   `context lost` line (or, if there is one, the picture comes back within
   a frame).
7. Screen off, 10 s, on: same.
8. The companion panel (bottom screen) still updates.
9. Pause menu for 10 minutes at the 60 cap: device temperature and battery
   drop, compared with Renderer: Software and with Frame cap: Off.
10. `adb shell top -H -p $(pidof <app id>)` on the pause menu: the executor
    thread's share at cap 60 vs Off; and in-world.
11. Settings › Renderer: Auto. `RECOMP_GPU` is gone from recomp.cfg and the
    software renderer draws (no `[GPUGL]` lines).
12. Renderer GPU, Settings › Internal resolution: 2×. logcat: `[GPUGL]
    internal scale 2.00`, `[GPUGL] scaled targets at 2.00: frame 640x480 ->
    1280x960`, `[GPUGL] host present on (window WxH)`, `[FBWIN]
    texture 1280x960 (SDL_PIXELFORMAT_XBGR8888)`, every 600 frames
    `[GPUGL] internal scale 2.00: ... 0 target rescales, 0 depth
    re-creations`,
    then every 600 frames `[GPUGL] host present: ... ms/frame` and `[FBWIN]
    host frames ...: copy ... ms/frame`. Picture, letterbox and perf overlay
    in place; no `GL error`.
13. Fit the screen: `internal scale` = screen height / 480 (2.25 at 1080).
    Auto: `RECOMP_GPU_SCALE` gone from recomp.cfg, no `internal scale` line.
14. Companion panel › Screenshot at 2×: the BMP is the scaled size.
