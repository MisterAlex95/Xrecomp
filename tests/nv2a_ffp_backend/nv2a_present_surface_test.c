/* The surface a flip presents (note_drawn / frame_rank in nv2a_pb_exec.c):
 * the frame, not the biggest texture the title drew on the way.
 *
 *   - a 640x480 frame, then a 1024x512 texture, swizzled or linear: the frame;
 *   - a small target after the frame, on the frame's pitch or not: the frame;
 *   - an anti-aliased 1280x960 frame, then a small target: the frame;
 *   - a frame and an anti-aliased scene of its size, in either order: the frame;
 *   - a frame at the address the display was pointed at, then a surface of its
 *     pitch and size, or taller: the frame; a part of one there: the other;
 *   - a flip between a scene the display cannot scan and its copy into the
 *     display's buffer: nothing, the window keeps its picture;
 *   - before a display mode is set: linear before swizzled, then the biggest;
 *   - only a swizzled surface drawn: that one, there is nothing else. */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "nv2a_backend.h"

#define MEM_BYTES 0x10000u
static uint8_t s_mem[MEM_BYTES];
static int s_fail;

ptrdiff_t xbox_GetMemoryOffset(void) { return (ptrdiff_t)s_mem; }
uint32_t g_xbox_image_lo, g_xbox_image_hi;
uint32_t g_xbox_stack_base, g_xbox_stack_size;
uint32_t xbox_ContiguousAllocatedBytes(void) { return 0; }
void xbox_FramebufferWindowSet(uint32_t va, uint32_t pitch) { (void)va; (void)pitch; }
void xbox_FramebufferWindowSetAA(uint32_t sy) { (void)sy; }
void xbox_FramebufferWindowSetFormat(uint32_t f) { (void)f; }
uint32_t xbox_Nv2aFenceWordVa(void) { return 0; }
int nv2a_pb_dma_walk(void) { return 1; }
void xbox_FramebufferWindowStart(void) {}
void xbox_FramebufferWindowFrameStats(uint32_t draws) { (void)draws; }
void xbox_FramebufferWindowFrameTris(uint32_t tris) { (void)tris; }
void xbox_FramebufferWindowPresent(uint32_t va, uint32_t pitch) { (void)va; (void)pitch; }
int xbox_FramebufferWindowPresentHost(const void *px, uint32_t w, uint32_t h, uint32_t pitch,
                                      uint32_t format)
{ (void)px; (void)w; (void)h; (void)pitch; (void)format; return 0; }
void xbox_Nv2aFrameCounterFlip(void) {}
int nv2a_pb_scan_in_call(void) { return 0; }
uint32_t xbox_VblankCount(void) { return 0; }
uint64_t xbox_HostNowNs(void) { return 0; }
void xbox_HostSleepNs(uint64_t ns) { (void)ns; }
uint32_t xbox_Nv2aFrameCountersOwned(void) { return 0; }
volatile uint32_t *xbox_Nv2aRegPtr(uint32_t offset) { (void)offset; return NULL; }

extern void nv2a_pb_exec_method(uint32_t subch, uint32_t method, uint32_t param);
static void method(uint32_t number, uint32_t value) { nv2a_pb_exec_method(0, number, value); }

static unsigned s_draws;
static Nv2aPresentSurface s_shown;
static void fake_draw(const Nv2aSurface *s, const Nv2aBatch *b) { (void)s; (void)b; s_draws++; }
static void fake_flip(void) {}
static int fake_present(const Nv2aPresentSurface *now, int sync, Nv2aPresentSurface *ready)
{
    (void)sync;
    s_shown = *now;
    *ready = *now;
    return 0;                              /* nothing for the window */
}
static const Nv2aBackend s_backend = {NULL, fake_draw, fake_flip};

#define FRAME   0x10000u
#define TARGET  0x20000u
#define LINEAR  0x0128u                    /* A8R8G8B8, Z24S8, pitch */
#define AA_2X2  0x2128u
#define AA_2X1  0x1128u
#define SWZ(lw, lh) (0x0228u | (uint32_t)(lw) << 16 | (uint32_t)(lh) << 24)

/* One screen-space triangle into a surface of this shape (logical size). */
static void draw(uint32_t va, uint32_t format, uint32_t pitch, uint32_t w, uint32_t h)
{
    static const float pos[3][3] = {{0, 0, 0}, {16, 0, 0}, {0, 16, 0}};
    unsigned before = s_draws;

    memcpy(s_mem + 0x2000, pos, sizeof pos);
    method(0x0208, format);
    method(0x0200, w << 16);
    method(0x0204, h << 16);
    method(0x020C, pitch);
    method(0x0210, va);
    method(0x1720, 0x2000);
    method(0x1760, 2 | (3 << 4) | (12 << 8));
    method(0x17FC, 5);
    method(0x1810, 2u << 24);
    method(0x17FC, 0);
    if (s_draws != before + 1) {
        fprintf(stderr, "FAIL: the batch into 0x%X was not drawn\n", va);
        s_fail = 1;
    }
}

static void bind(uint32_t va, uint32_t format, uint32_t pitch, uint32_t w, uint32_t h)
{
    method(0x0208, format);
    method(0x0200, w << 16);
    method(0x0204, h << 16);
    method(0x020C, pitch);
    method(0x0210, va);
}

static void flip(const char *what, uint32_t va, uint32_t w, uint32_t h)
{
    memset(&s_shown, 0, sizeof s_shown);
    method(0x0130, 0);
    if (s_shown.va != va || s_shown.w != w || s_shown.h != h) {
        fprintf(stderr, "FAIL %s: shows 0x%X %ux%u, not 0x%X %ux%u\n", what,
                s_shown.va, s_shown.w, s_shown.h, va, w, h);
        s_fail = 1;
    }
}

int main(void)
{
    nv2a_backend_register_with_present(&s_backend, fake_present);

    /* No display mode yet. */
    draw(FRAME, LINEAR, 2560, 640, 480);
    draw(TARGET, SWZ(10, 9), 2560, 1024, 512);
    flip("no mode, swizzled texture", FRAME, 640, 480);
    draw(FRAME, LINEAR, 2560, 640, 480);
    draw(TARGET, LINEAR, 512, 128, 128);
    flip("no mode, small target", FRAME, 640, 480);

    nv2a_pb_set_display_pitch(2560);
    draw(FRAME, LINEAR, 2560, 640, 480);
    draw(TARGET, SWZ(10, 9), 2560, 1024, 512);
    flip("swizzled texture after", FRAME, 640, 480);
    draw(TARGET, SWZ(10, 9), 2560, 1024, 512);
    draw(FRAME, LINEAR, 2560, 640, 480);
    flip("swizzled texture before", FRAME, 640, 480);
    draw(FRAME, LINEAR, 2560, 640, 480);
    draw(TARGET, LINEAR, 4096, 1024, 512);
    flip("linear texture after", FRAME, 640, 480);
    draw(FRAME, LINEAR, 2560, 640, 480);
    draw(TARGET, LINEAR, 2560, 256, 256);
    flip("small target on the frame's pitch", FRAME, 640, 480);
    draw(FRAME, AA_2X2, 5120, 640, 480);
    draw(TARGET, LINEAR, 2560, 256, 256);
    flip("anti-aliased frame", FRAME, 1280, 960);
    draw(FRAME, LINEAR, 2560, 640, 480);
    draw(TARGET, AA_2X1, 5120, 640, 480);
    flip("the next anti-aliased scene after the frame", FRAME, 640, 480);
    draw(TARGET, AA_2X1, 5120, 640, 340);
    draw(FRAME, LINEAR, 2560, 640, 480);
    flip("the frame an anti-aliased scene went into", FRAME, 640, 480);
    draw(TARGET, SWZ(10, 9), 2560, 1024, 512);
    flip("only a swizzled surface", TARGET, 1024, 512);

    nv2a_pb_set_display_address(FRAME);
    draw(FRAME, LINEAR, 2560, 640, 480);
    draw(TARGET, LINEAR, 2560, 640, 480);
    draw(TARGET, LINEAR, 2560, 640, 640);
    flip("work surfaces of the frame's shape after it", FRAME, 640, 480);
    draw(TARGET, LINEAR, 2560, 640, 480);
    draw(FRAME, LINEAR, 2560, 640, 480);
    flip("the same before it", FRAME, 640, 480);
    draw(TARGET, LINEAR, 2560, 640, 480);
    flip("the title's other buffer", TARGET, 640, 480);
    draw(FRAME, LINEAR, 2560, 320, 100);
    draw(TARGET, LINEAR, 2560, 640, 480);
    flip("the other buffer after a part of the first", TARGET, 640, 480);

    /* A flip between the scene and its copy into the display's buffer (bound, not drawn yet). */
    draw(TARGET, LINEAR, 2560, 640, 825);
    draw(FRAME, LINEAR, 2560, 640, 480);
    flip("a taller scene and its copy", FRAME, 640, 480);
    draw(TARGET, LINEAR, 2560, 640, 825);
    bind(FRAME, LINEAR, 2560, 640, 480);
    flip("before the copy: nothing new", 0, 0, 0);
    draw(FRAME, LINEAR, 2560, 640, 480);
    flip("the copy, in the next flip", FRAME, 640, 480);
    draw(TARGET, AA_2X1, 5120, 640, 480);
    bind(FRAME, LINEAR, 2560, 640, 480);
    flip("before an anti-aliased scene's copy: nothing new", 0, 0, 0);
    draw(FRAME, LINEAR, 2560, 640, 480);
    flip("that copy", FRAME, 640, 480);
    draw(TARGET, LINEAR, 2560, 640, 480);
    bind(FRAME, LINEAR, 2560, 640, 480);
    flip("a swap chain's other buffer, the first one bound again", TARGET, 640, 480);

    if (!s_fail)
        puts("NV2A presented surface: ok");
    return s_fail;
}
