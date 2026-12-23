/* Where BACK_END_WRITE_SEMAPHORE_RELEASE (0x1D70) lands when no target was
 * handed over (XBA-349): the executor follows SET_CONTEXT_DMA_SEMAPHORE through
 * RAMHT and RAMIN as the GPU does. The state planted is what D3D8 5849 leaves
 * there (SpikeOut, Yu-Gi-Oh! The Dawn of Destiny: handle 8, page 0x1000,
 * limit 0x20). Checked too: what is refused, that a refused release is kept for
 * a hand-over, and that a target handed over wins. Harness as
 * tests/nv2a_pb_constants; the guest's 4 GB are a reserved mapping. */
#define _GNU_SOURCE
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
int main(void) { puts("skipped: POSIX mapping"); return 77; }
#else
#include <sys/mman.h>
#include "nv2a_backend.h"

static uint8_t *s_mem;
static uint32_t s_nv[0x800000u / 4];              /* the register aperture, RAMIN included */

/* ---- what the executor expects the runtime to provide ------------------ */
ptrdiff_t xbox_GetMemoryOffset(void) { return (ptrdiff_t)s_mem; }
uint32_t g_xbox_image_lo, g_xbox_image_hi;
uint32_t g_xbox_stack_base, g_xbox_stack_size;   /* #189 made the stack placement runtime state */
uint32_t xbox_ContiguousAllocatedBytes(void) { return 0; }
void xbox_FramebufferWindowSet(uint32_t va, uint32_t pitch) { (void)va; (void)pitch; }
void xbox_FramebufferWindowSetAA(uint32_t sy) { (void)sy; }
void xbox_FramebufferWindowSetFormat(uint32_t f) { (void)f; }
static uint32_t s_fence_va;                           /* the mirrored fence word, if any */
uint32_t xbox_Nv2aFenceWordVa(void) { return s_fence_va; }
static int s_walk = 1;                                /* RECOMP_PB_WALK=dma */
int nv2a_pb_dma_walk(void) { return s_walk; }
void xbox_FramebufferWindowStart(void) {}
void xbox_FramebufferWindowFrameStats(uint32_t draws) { (void)draws; }
void xbox_FramebufferWindowFrameTris(uint32_t tris) { (void)tris; }
void xbox_FramebufferWindowPresent(uint32_t va, uint32_t pitch) { (void)va; (void)pitch; }
int xbox_FramebufferWindowPresentHost(const void *px, uint32_t w, uint32_t h, uint32_t pitch,
                                      uint32_t format)
{ (void)px; (void)w; (void)h; (void)pitch; (void)format; return 0; }
void xbox_Nv2aFrameCounterFlip(void) {}
/* The flip hold (nv2a_flip_hold.c, linked in). No vblank moves here, so the
 * executor never holds a flip; the walk is never inside a pushbuffer CALL. */
int nv2a_pb_scan_in_call(void) { return 0; }
uint32_t xbox_VblankCount(void) { return 0; }
uint64_t xbox_HostNowNs(void) { return 0; }
void xbox_HostSleepNs(uint64_t ns) { (void)ns; }
uint32_t xbox_Nv2aFrameCountersOwned(void) { return 0; }

volatile uint32_t *xbox_Nv2aRegPtr(uint32_t offset)
{
    return offset + 4u <= sizeof s_nv ? &s_nv[offset / 4] : NULL;
}

extern void nv2a_pb_exec_method(uint32_t subch, uint32_t method, uint32_t param);

static int s_fail;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); s_fail = 1; } } while (0)

#define G(va)   (*(volatile uint32_t *)(s_mem + (uint32_t)(va)))
#define RAMIN(o) s_nv[(0x700000u + (o)) / 4]
#define SEM     0x80001000u

static void entry(uint32_t at, uint32_t handle, uint32_t inst)
{
    RAMIN(at) = handle;
    RAMIN(at + 4) = 0x80000000u | inst >> 4;
}

static void object(uint32_t inst, uint32_t flags, uint32_t limit, uint32_t frame)
{
    RAMIN(inst) = flags;
    RAMIN(inst + 4) = limit;
    RAMIN(inst + 8) = RAMIN(inst + 12) = frame;
}

static void release(uint32_t v) { nv2a_pb_exec_method(0, 0x1D70, v); }

/* The release is refused: nothing at SEM, nothing resolved. */
#define REFUSED(v) do { G(SEM) = 0xDEADu; release(v); CHECK(G(SEM) == 0xDEADu); } while (0)
#define LANDS(va, v) do { release(v); CHECK(G(va) == (v)); } while (0)

int main(void)
{
    s_mem = mmap(NULL, 0x100000000ull, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (s_mem == MAP_FAILED) {
        puts("skipped: cannot reserve 4 GB");
        return 77;
    }
    unsetenv("RECOMP_SEMAPHORE_DMA");

    /* No context DMA set, then a handle RAMHT does not have. */
    REFUSED(1);
    nv2a_pb_exec_method(0, 0x01A4, 8);
    REFUSED(2);

    s_nv[0x2210 / 4] = 0x03000000u;                       /* RAMHT at RAMIN 0, 4 KB */
    entry(0x10, 2, 0x1180);
    entry(0x18, 3, 0x1120);
    entry(0x40, 8, 0x11B0);
    object(0x1120, 0x0000B03Du, 0x07FFAFFFu, 0x3u);       /* all of RAM: another handle */
    object(0x11B0, 0x0002B03Du, 0x20u, 0x1003u);
    CHECK(nv2a_pb_semaphore_resolved() == 0);
    LANDS(SEM, 5u);
    LANDS(SEM, 7u);
    CHECK(nv2a_pb_semaphore_resolved() == SEM);

    /* SET_SEMAPHORE_OFFSET is added, inside the object's limit only. */
    nv2a_pb_exec_method(0, 0x1D6C, 0x10);
    LANDS(SEM + 0x10u, 9u);
    CHECK(G(SEM) == 7u);
    nv2a_pb_exec_method(0, 0x1D6C, 0x20);
    REFUSED(10);
    CHECK(G(SEM + 0x20u) == 0);
    nv2a_pb_exec_method(0, 0x1D6C, 0xFF000000u);          /* X-Men Legends */
    REFUSED(11);
    nv2a_pb_exec_method(0, 0x1D6C, 0);
    /* The object's own byte offset (flags bits 31-20). */
    object(0x11B0, 0x0402B03Du, 0x1Fu, 0x1043u);
    LANDS(SEM + 0x40u, 12u);

    /* Not a DMA object; a page past the 64 MB; the segment scan; a mirrored fence. */
    object(0x11B0, 0x00000097u, 0x20u, 0x1003u);
    REFUSED(13);
    object(0x11B0, 0x0002B03Du, 0x20u, 0x04000003u);
    REFUSED(14);
    object(0x11B0, 0x0002B03Du, 0x20u, 0x1003u);
    s_walk = 0;
    REFUSED(15);
    s_walk = 1;
    s_fence_va = SEM;
    REFUSED(16);
    s_fence_va = 0;
    LANDS(SEM, 17u);

    /* The table moved and grew (16 KB at RAMIN 0x4000), the entry elsewhere in it. */
    s_nv[0x2210 / 4] = 2u << 16 | 0x4u << 4;
    REFUSED(18);
    entry(0x4000 + 0x3FF8, 8, 0x11B0);
    LANDS(SEM, 19u);
    RAMIN(0x4000 + 0x3FFC) &= 0x7FFFFFFFu;                /* an entry not valid */
    REFUSED(20);

    /* The refused release was kept: a hand-over writes it. Then the target wins. */
    nv2a_pb_set_semaphore_target(0x80005000u);
    CHECK(G(0x80005000u) == 20u);
    RAMIN(0x4000 + 0x3FFC) |= 0x80000000u;
    G(SEM) = 0;
    LANDS(0x80005000u, 21u);
    CHECK(G(SEM) == 0);

    if (!s_fail)
        printf("nv2a semaphore from the GPU's state: ok\n");
    return s_fail;
}
#endif
