/* The pushbuffer's data taken by runs (nv2a_pb_exec_run, HOST_OPT_WORDS) and word by word must leave the executor in
 * exactly the same state: random streams of index lists, inline vertices, vertex program constants and registers, cut
 * at random places as a title's kicks do, through both walkers (the segment scan and the DMA walk), each stream walked
 * twice and the whole of the executor's state, register file and constants compared after every piece. The buffers'
 * limits are met: more indices and inline words than fit. Then a count of what the runs save, printed, not checked. */
#include "../../src/kernel/nv2a_pb_exec.c"
#include "host_measure.h"

#include <time.h>

#define MEM_BYTES (64u << 20)
static uint8_t s_mem[MEM_BYTES];
/* ---- what the executor expects the runtime to provide ------------------ */
ptrdiff_t xbox_GetMemoryOffset(void) { return (ptrdiff_t)s_mem - (ptrdiff_t)0x80000000u; }
uint32_t g_xbox_image_lo, g_xbox_image_hi;
uint32_t g_xbox_stack_base, g_xbox_stack_size;   /* #189 made the stack placement runtime state */
uint32_t xbox_ContiguousAllocatedBytes(void) { return 0; }
void xbox_FramebufferWindowSet(uint32_t va, uint32_t pitch) { (void)va; (void)pitch; }
void xbox_FramebufferWindowSetAA(uint32_t sy) { (void)sy; }
void xbox_FramebufferWindowSetFormat(uint32_t f) { (void)f; }
static uint32_t s_fence_va;                           /* the mirrored fence word, if any */
uint32_t xbox_Nv2aFenceWordVa(void) { return s_fence_va; }
void xbox_FramebufferWindowStart(void) {}
void xbox_FramebufferWindowFrameStats(uint32_t draws) { (void)draws; }
void xbox_FramebufferWindowFrameTris(uint32_t tris) { (void)tris; }
void xbox_FramebufferWindowPresent(uint32_t va, uint32_t pitch) { (void)va; (void)pitch; }
int xbox_FramebufferWindowPresentHost(const void *px, uint32_t w, uint32_t h, uint32_t pitch,
                                      uint32_t format)
{ (void)px; (void)w; (void)h; (void)pitch; (void)format; return 0; }
void xbox_Nv2aFrameCounterFlip(void) {}
uint32_t xbox_VblankCount(void) { return 0; }
uint64_t xbox_HostNowNs(void) { return 0; }
void xbox_HostSleepNs(uint64_t ns) { (void)ns; }
uint32_t xbox_Nv2aFrameCountersOwned(void) { return 0; }

static volatile uint32_t s_pgraph_400b10;
volatile uint32_t *xbox_Nv2aRegPtr(uint32_t offset)
{
    return offset == 0x400B10u ? &s_pgraph_400b10 : NULL;
}


void xbox_Nv2aAckBusyBits(void) {}
void nv2a_pb_resync(uint32_t get_phys);
void nv2a_pb_scan(uint32_t put_phys);
void nv2a_pb_scan_segment(uint32_t start_va, uint32_t end_va);

static int s_fail;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); s_fail++; } } while (0)

static uint32_t s_rng = 1;
static uint32_t rnd(uint32_t n) { s_rng = s_rng * 1103515245u + 12345u; return (s_rng >> 8) % n; }

#define BASE 0x00100000u
static uint32_t s_at;
static void w(uint32_t v) { memcpy(s_mem + s_at, &v, 4); s_at += 4; }
static void head(uint32_t subch, uint32_t method, uint32_t n, int noninc)
{
    w((noninc ? 0x40000000u : 0u) | n << 18 | subch << 13 | method);
}

/* One stream: batches begun and left open or ended, their data in runs of any length. */
static void stream(uint32_t pieces, int big)
{
    uint32_t i, k, n;

    s_at = BASE;
    head(0, 0x0100, 1, 0), w(0);                      /* the executor's setup */
    for (i = 0; i < pieces; i++) {
        switch (rnd(9)) {
        case 0: head(0, 0x17FC, 1, 0), w(5); break;    /* BEGIN triangles */
        case 1: if (!big) head(0, 0x17FC, 1, 0), w(0); break;   /* END: no array is set, nothing drawn */
        case 2: case 3:
            n = big ? 2047 : rnd(70);
            head(0, 0x1800, n, 1);
            for (k = 0; k < n; k++) w(rnd(1u << 24) * 257u);
            break;
        case 4:
            n = rnd(40);
            head(0, 0x1808, n, 1);
            for (k = 0; k < n; k++) w(rnd(1u << 24));
            break;
        case 5:
            n = big ? 2047 : rnd(90);
            head(0, 0x1818, n, 1);
            for (k = 0; k < n; k++) w(rnd(1u << 24) << 8);
            break;
        case 6:                                         /* constants, past the last register now and then */
            n = 1 + rnd(40);
            head(0, 0x1EA4, 1, 0), w(rnd(200));
            head(0, 0x0B80 + 4 * rnd(8), n, 0);
            for (k = 0; k < n; k++) w(rnd(1u << 24));
            break;
        case 7:                                         /* a register, and data on another subchannel */
            head(0, 0x0340, 2, 0), w(rnd(256)), w(rnd(8));
            head(3, 0x1800, 3, 1), w(1), w(2), w(3);
            break;
        default:                                        /* an incrementing header over the same methods */
            head(0, 0x1800, 3, 0), w(rnd(1000)), w(rnd(1000)), w(rnd(1000));
            break;
        }
    }
}

typedef struct { uint8_t gpu[sizeof s_gpu], reg[sizeof s_reg]; float c[192][4]; } Shot;

static void shot(Shot *s)
{
    uint32_t i;
    memcpy(s->gpu, &s_gpu, sizeof s_gpu);
    memcpy(s->reg, s_reg, sizeof s_reg);
    for (i = 0; i < 192; i++)
        memcpy(s->c[i], nv2a_vsh_constant(i), 16);
}

static void reset(void)
{
    static const float zero[4];
    uint32_t i;
    memset(&s_gpu, 0, sizeof s_gpu);
    memset(s_reg, 0, sizeof s_reg);
    s_exec_inited = 0;
    for (i = 0; i < 192; i++)
        nv2a_vsh_set_constant(i, zero);
    nv2a_pb_exec_method(0, 0x1EA4, 0);
}

static void compare(int dma, uint32_t pieces, int big)
{
    static Shot a[8], b;
    uint32_t cut[8], i, seed, on;

    stream(pieces, big);
    for (i = 0; i < 7; i++)
        cut[i] = BASE + 4 * rnd((s_at - BASE) / 4);
    cut[7] = s_at;
    for (i = 0; i < 7; i++)                             /* in order */
        for (seed = i + 1; seed < 8; seed++)
            if (cut[seed] < cut[i]) { uint32_t t = cut[i]; cut[i] = cut[seed]; cut[seed] = t; }
    for (on = 0; on < 2; on++) {
        uint32_t from = BASE;
        reset();
        if (dma)
            nv2a_pb_resync(BASE);
        host_opt_set(HOST_OPT_WORDS, (int)on);
        for (i = 0; i < 8; i++) {
            if (dma)
                nv2a_pb_scan(cut[i]);
            else                                        /* a segment is whole commands: one walk */
                nv2a_pb_scan_segment(0x80000000u + from, 0x80000000u + s_at), from = s_at;
            if (!on) {
                shot(&a[i]);
                continue;
            }
            shot(&b);
            CHECK(!memcmp(b.gpu, a[i].gpu, sizeof b.gpu));
            CHECK(!memcmp(b.reg, a[i].reg, sizeof b.reg));
            CHECK(!memcmp(b.c, a[i].c, sizeof b.c));
        }
    }
}

int main(void)
{
    uint32_t i, k;

#if defined(_WIN32)
    _putenv_s("RECOMP_PB_EXEC", "1");
#else
    setenv("RECOMP_PB_EXEC", "1", 1);
#endif
    nv2a_pb_scan_segment(0x80000000u, 0x80000004u);     /* the switches are read */
    CHECK(host_opt_name(0) && !strcmp(host_opt_name(0), "words"));
    for (i = 0; i < 300 && !s_fail; i++)
        compare(i & 1, 40, 0);
    for (i = 0; i < 6 && !s_fail; i++)                  /* the index and inline buffers fill up */
        compare(i & 1, 150, 1);

    s_at = BASE;
    head(0, 0x17FC, 1, 0), w(5);
    for (i = 0; i < 20; i++) {
        head(0, 0x1800, 1500, 1);
        for (k = 0; k < 1500; k++) w(k);
    }
    for (i = 0; i < 2; i++) {
        struct timespec x, y;
        host_opt_set(HOST_OPT_WORDS, (int)i);
        timespec_get(&x, TIME_UTC);
        for (k = 0; k < 200; k++)
            nv2a_pb_scan_segment(0x80000000u + BASE, 0x80000000u + s_at);
        timespec_get(&y, TIME_UTC);
        printf("%s: %.2f ns an index word\n", i ? "by runs" : "word by word",
               ((double)(y.tv_sec - x.tv_sec) * 1e9 + (double)(y.tv_nsec - x.tv_nsec)) / (200.0 * 30000.0));
    }
    puts(s_fail ? "FAIL" : "ok");
    return s_fail != 0;
}
