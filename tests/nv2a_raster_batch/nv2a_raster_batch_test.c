/* The software rasteriser drawing a batch of triangles on the worker pool.
 *
 * A batch's triangles are queued and rasterised together, worker k taking
 * rows y % n == k of every triangle in submission order. Two ways that can go
 * wrong, both silent in a game frame:
 *
 *   - a row nobody owns (a wrong first row for some worker): a stripe of
 *     pixels never drawn;
 *   - triangles out of order within a row: where they overlap, an earlier
 *     triangle shows through a later one.
 *
 * So: many overlapping, pixel-aligned solid quads in one batch, with four
 * raster threads. Pixel centres sit at .5, never on a quad edge, so which quad
 * covers a pixel is exact, and the expected colour of every pixel is that of
 * the last quad drawn over it.
 *
 * Harness as tests/nv2a_ffp_backend, but no back end is registered, so the
 * software path draws. */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nv2a_backend.h"
#include "nv2a_vsh_interp.h"

#if defined(_WIN32)
#include <windows.h>
#else
#include <pthread.h>
#include <unistd.h>
#endif

#define W 256
#define H 256
#define COLOR_AT 0x10000u
#define POS_AT   0x60000u
#define DIFF_AT  0x70000u
#define MEM_BYTES 0x80000u
static uint8_t s_mem[MEM_BYTES];

/* ---- what the executor expects the runtime to provide ------------------ */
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
/* The flip hold (#192, nv2a_flip_hold.c, linked in): no vblank moves here,
 * so the executor never holds a flip. */
int nv2a_pb_scan_in_call(void) { return 0; }
uint32_t xbox_VblankCount(void) { return 0; }
uint64_t xbox_HostNowNs(void) { return 0; }
void xbox_HostSleepNs(uint64_t ns) { (void)ns; }
uint32_t xbox_Nv2aFrameCountersOwned(void) { return 0; }
volatile uint32_t *xbox_Nv2aRegPtr(uint32_t offset) { (void)offset; return NULL; }

extern void nv2a_pb_exec_method(uint32_t subch, uint32_t method, uint32_t param);
extern void nv2a_vsh_pool_enable(int on);
extern int nv2a_vsh_last_workers(void);
extern void nv2a_vsh_set_instruction(uint32_t slot, const uint32_t words[4]);
extern void nv2a_vsh_set_start_slot(uint32_t slot);
extern void nv2a_vsh_set_constant(uint32_t index, const float v[4]);
extern int nv2a_raster_pool_size(void);
extern int nv2a_raster_last_workers(void);
static void m(uint32_t method, uint32_t param) { nv2a_pb_exec_method(0, method, param); }
static uint32_t f2u(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static void mf(uint32_t method, float f) { m(method, f2u(f)); }

#define QUADS 96
static int qx0[QUADS], qy0[QUADS], qx1[QUADS], qy1[QUADS];
static uint32_t qc[QUADS];

static uint32_t lcg(void)
{
    static uint32_t s = 12345u;
    s = s * 1103515245u + 12345u;
    return s >> 8;
}

/* Channel values 32 apart, so a rounding difference cannot make one quad's
 * colour read as another's. */
static uint32_t colour(int i)
{
    uint32_t r = 32u * (uint32_t)(i % 8) + 16u;
    uint32_t g = 32u * (uint32_t)((i / 8) % 8) + 16u;
    uint32_t b = 32u * (uint32_t)((i / 64) % 8) + 16u;
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

static int close_rgb(uint32_t a, uint32_t b)
{
    int k;
    for (k = 0; k < 24; k += 8) {
        int d = (int)((a >> k) & 0xFF) - (int)((b >> k) & 0xFF);
        if (d < -4 || d > 4)
            return 0;
    }
    return 1;
}

static void put_vertex(uint32_t n, float x, float y, uint32_t c)
{
    float p[3] = { x, y, 0.0f };
    memcpy(s_mem + POS_AT + 12u * n, p, 12);
    memcpy(s_mem + DIFF_AT + 4u * n, &c, 4);
}

/* A deadline, so a pool that never finishes a batch says so.
 *
 * The failure this guards is a deadlock, not a wrong answer: a worker that
 * waits without re-checking the generation counter misses the broadcast, the
 * pending count never reaches zero, and the dispatching thread waits on the
 * join forever. Left to itself the test would hang and report nothing, and the
 * run would only fail by whatever timeout ctest applies. Name the stage it
 * died in instead.
 *
 * Generous on purpose -- the whole test is milliseconds, so seconds of slack
 * cost nothing and a loaded machine will not trip it. */
#define WATCHDOG_SECS 30
static const char *volatile s_stage = "starting up";
static volatile int s_finished;

static void watchdog_fail(void)
{
    fprintf(stderr, "\nFAIL -- timed out after %d s during: %s\n",
            WATCHDOG_SECS, s_stage);
    fprintf(stderr, "        the raster pool never finished a batch; a worker "
                    "that misses the\n        broadcast leaves pending above "
                    "zero and the join never returns\n");
    fflush(stderr);
    _exit(1);
}

#if defined(_WIN32)
static DWORD WINAPI watchdog(LPVOID arg)
{
    int i;
    (void)arg;
    for (i = 0; i < WATCHDOG_SECS * 10 && !s_finished; i++)
        Sleep(100);
    if (!s_finished) watchdog_fail();
    return 0;
}
#else
static void *watchdog(void *arg)
{
    int i;
    (void)arg;
    for (i = 0; i < WATCHDOG_SECS * 10 && !s_finished; i++)
        usleep(100000);
    if (!s_finished) watchdog_fail();
    return NULL;
}
#endif

static void watchdog_start(void)
{
#if defined(_WIN32)
    CloseHandle(CreateThread(NULL, 0, watchdog, NULL, 0, NULL));
#else
    pthread_t t;
    if (pthread_create(&t, NULL, watchdog, NULL) == 0)
        pthread_detach(t);
#endif
}

/* The surface, back to "nothing drawn". */
static void clear_surface(void)
{
    memset(s_mem + COLOR_AT, 0, (size_t)W * H * 4);
}

/* Vertices for quads [from, to), two same-wound triangles each, starting at
 * vertex `from * 6` so a batch can draw any run of them. */
static void emit_quads(int from, int to)
{
    uint32_t v = (uint32_t)from * 6u;
    int i;
    for (i = from; i < to; i++) {
        put_vertex(v++, (float)qx0[i], (float)qy0[i], qc[i]);
        put_vertex(v++, (float)qx1[i], (float)qy0[i], qc[i]);
        put_vertex(v++, (float)qx1[i], (float)qy1[i], qc[i]);
        put_vertex(v++, (float)qx0[i], (float)qy0[i], qc[i]);
        put_vertex(v++, (float)qx1[i], (float)qy1[i], qc[i]);
        put_vertex(v++, (float)qx0[i], (float)qy1[i], qc[i]);
    }
}

/* One batch: BEGIN, DRAW_ARRAYS of at most 240 vertices, END. */
static void draw_quads(int from, int to)
{
    uint32_t v0 = (uint32_t)from * 6u, nv = (uint32_t)(to - from) * 6u, start;
    m(0x17FC, 5);                            /* BEGIN_END: triangles */
    for (start = 0; start < nv; start += 240)
        m(0x1810, ((nv - start > 240 ? 240 : nv - start) - 1) << 24
                  | (v0 + start));
    m(0x17FC, 0);
}

/* Every pixel is the colour of the last quad of [0, nq) drawn over it, and
 * nothing is written outside them. Returns wrong pixels; *drawn is coverage. */
static int verify(int nq, int *drawn)
{
    int x, y, i, bad = 0;
    *drawn = 0;
    for (y = 0; y < H; y++) {
        for (x = 0; x < W; x++) {
            uint32_t want = 0, got;
            memcpy(&got, s_mem + COLOR_AT + 4u * (uint32_t)(y * W + x), 4);
            for (i = 0; i < nq; i++)
                if (x >= qx0[i] && x < qx1[i] && y >= qy0[i] && y < qy1[i])
                    want = qc[i];
            if (want)
                (*drawn)++;
            if (want ? !close_rgb(got, want) : (got & 0xFFFFFFu) != 0) {
                if (bad++ < 8)
                    printf("  pixel %d,%d: got %08X want %08X\n", x, y, got, want);
            }
        }
    }
    return bad;
}

/* ---- vertex programs shaded on the pool --------------------------------
 *
 * A batch big enough to shade on the pool must come out exactly as the serial
 * loop shades it: same vertices in the same slots, so the same picture. The
 * program moves every vertex by a fraction of a pixel and scales its colour,
 * so a vertex shaded wrong, twice, or into the wrong slot changes coverage or
 * colour somewhere. Instruction fields as nv2a_vsh_interp.c decodes them;
 * every swizzle .xyzw. */
static void vsh_ins(uint32_t slot, uint32_t mac, uint32_t cidx, uint32_t vin,
                    uint32_t amux, uint32_t areg, uint32_t bmux, uint32_t breg,
                    uint32_t cmux, uint32_t creg, uint32_t mac_mask,
                    uint32_t tdst, uint32_t omask, uint32_t oaddr, uint32_t final)
{
    uint32_t w[4];
    w[0] = 0;
    w[1] = mac << 21 | cidx << 13 | vin << 9 | 0x1Bu;
    w[2] = amux << 26 | areg << 28 | 0x1Bu << 17 | bmux << 11 | breg << 13
         | 0x1Bu << 2 | ((creg >> 2) & 3u);
    w[3] = cmux << 28 | (creg & 3u) << 30 | mac_mask << 24 | tdst << 20
         | omask << 12 | (omask ? 1u : 0u) << 11 | oaddr << 3 | final;
    nv2a_vsh_set_instruction(slot, w);
}

enum { MUX_TEMP = 1, MUX_IN = 2, MUX_CONST = 3 };

static void load_vsh_program(void)
{
    static const float c0[4] = { 0.9f, 0.8f, 0.7f, 1.0f };      /* colour scale */
    static const float c2[4] = { 1.003f, 0.997f, 1.0f, 1.0f };  /* position scale */
    static const float c3[4] = { 0.25f, -0.25f, 0.0f, 0.0f };   /* position offset */
    static const float zero[4] = { 0, 0, 0, 0 };

    nv2a_vsh_set_constant(0, c0);
    nv2a_vsh_set_constant(2, c2);
    nv2a_vsh_set_constant(3, c3);
    nv2a_vsh_set_constant(58, zero);
    nv2a_vsh_set_constant(59, zero);
    /* mul r0, v0, c[2] */
    vsh_ins(0, 2, 2, 0, MUX_IN, 0, MUX_CONST, 0, MUX_CONST, 0, 0xF, 0, 0, 0, 0);
    /* add oPos, r0, c[3] */
    vsh_ins(1, 3, 3, 0, MUX_TEMP, 0, MUX_CONST, 0, MUX_CONST, 0, 0, 0, 0xF, 0, 0);
    /* mul oD0, v3, c[0] (final) */
    vsh_ins(2, 2, 0, 3, MUX_IN, 0, MUX_CONST, 0, MUX_CONST, 0, 0, 0, 0xF, 3, 1);
    nv2a_vsh_set_start_slot(0);
}

/* Many small triangles in one batch: QUADS quads of 6 vertices, far above the
 * pool's vertex threshold, each too small to wake the raster pool, so only
 * the shading is split. */
static void emit_small_quads(void)
{
    uint32_t v = 0;
    int i;
    for (i = 0; i < QUADS * 3; i++) {
        float x = (float)(4 + (lcg() % (W - 24))) + (float)(lcg() % 7) / 7.0f;
        float y = (float)(4 + (lcg() % (H - 24))) + (float)(lcg() % 5) / 5.0f;
        float w = 6.0f + (float)(lcg() % 12), h = 6.0f + (float)(lcg() % 12);
        uint32_t c = colour(i);
        put_vertex(v++, x, y, c);
        put_vertex(v++, x + w, y, c);
        put_vertex(v++, x + w, y + h, c);
        put_vertex(v++, x, y, c);
        put_vertex(v++, x + w, y + h, c);
        put_vertex(v++, x, y + h, c);
    }
}

static int vsh_pool_case(void)
{
    static uint8_t serial[(size_t)W * H * 4];
    uint32_t nv = QUADS * 3 * 6, start;
    int diff = 0, workers_serial, workers_pool;
    size_t i;

    load_vsh_program();
    emit_small_quads();
    m(0x1E94, 2);                            /* TRANSFORM_EXECUTION_MODE: program */

    s_stage = "a vertex-program batch, shaded serially";
    nv2a_vsh_pool_enable(0);
    clear_surface();
    m(0x17FC, 5);
    for (start = 0; start < nv; start += 240)
        m(0x1810, ((nv - start > 240 ? 240 : nv - start) - 1) << 24 | start);
    m(0x17FC, 0);
    workers_serial = nv2a_vsh_last_workers();
    memcpy(serial, s_mem + COLOR_AT, sizeof serial);

    /* The executor keeps its shaded vertices between batches, so a pool
     * that skipped some would draw the serial run's leftovers and pass.
     * Overwrite them first: the same batch with every vertex moved. */
    s_stage = "the batch moved, to overwrite the shaded vertices";
    memcpy(s_mem + POS_AT + 12u * nv, s_mem + POS_AT, 12u * nv);   /* keep */
    for (start = 0; start < nv; start++) {
        float p[3];
        memcpy(p, s_mem + POS_AT + 12u * start, 12);
        p[0] += 3.0f; p[1] += 5.0f;
        memcpy(s_mem + POS_AT + 12u * start, p, 12);
    }
    m(0x17FC, 5);
    for (start = 0; start < nv; start += 240)
        m(0x1810, ((nv - start > 240 ? 240 : nv - start) - 1) << 24 | start);
    m(0x17FC, 0);
    memcpy(s_mem + POS_AT, s_mem + POS_AT + 12u * nv, 12u * nv);   /* restore */

    s_stage = "the same batch, shaded on the pool";
    nv2a_vsh_pool_enable(1);
    clear_surface();
    m(0x17FC, 5);
    for (start = 0; start < nv; start += 240)
        m(0x1810, ((nv - start > 240 ? 240 : nv - start) - 1) << 24 | start);
    m(0x17FC, 0);
    workers_pool = nv2a_vsh_last_workers();

    for (i = 0; i < sizeof serial; i += 4)
        if (memcmp(serial + i, s_mem + COLOR_AT + i, 4) != 0 && diff++ < 8) {
            uint32_t a, b;
            memcpy(&a, serial + i, 4);
            memcpy(&b, s_mem + COLOR_AT + i, 4);
            printf("  pixel %d,%d: serial %08X pool %08X\n",
                   (int)(i / 4 % W), (int)(i / 4 / W), a, b);
        }
    {
        int lit = 0;
        for (i = 0; i < sizeof serial; i += 4)
            if (serial[i] | serial[i + 1] | serial[i + 2])
                lit++;
        printf("vertex program: %u vertices, %d pixels drawn, serial %d / pool"
               " %d shading thread(s), %d pixel(s) differ\n",
               nv, lit, workers_serial, workers_pool, diff);
        if (lit < 4096) {
            printf("FAIL -- the program batch drew almost nothing\n");
            return 1;
        }
    }
    if (workers_serial != 1 || workers_pool < 2) {
        printf("FAIL -- expected 1 shading thread serially and several on "
               "the pool\n");
        return 1;
    }
    if (diff) {
        printf("FAIL -- shading on the pool changed the picture\n");
        return 1;
    }
    m(0x1E94, 0);
    return 0;
}

/* A flat plane has one depth. Drawn as one quad, then again cut into others
 * with DEPTH_FUNC EQUAL, every pixel passes. Interpolated as a sum of three
 * weights the depth moved by a rounding from pixel to pixel, and a tenth of
 * Burnout 3's video lost to the plane under it. */
static int flat_depth_case(void)
{
    static const float depth[3] = { 0.3f, 0.77f, 12345.7f };
    int k, i, bad, drawn;

    for (k = 0; k < 3; k++) {
        int n = 6;
        uint32_t v;
        qx0[0] = 0; qy0[0] = 0; qx1[0] = W; qy1[0] = H; qc[0] = colour(5);
        for (i = 1; i < n; i++) {                 /* five uneven columns */
            qx0[i] = (i - 1) * 53; qx1[i] = i == n - 1 ? W : i * 53;
            qy0[i] = 0; qy1[i] = H; qc[i] = colour(5 + i);
        }
        emit_quads(0, n);
        for (v = 0; v < (uint32_t)n * 6u; v++)
            memcpy(s_mem + POS_AT + 12u * v + 8, &depth[k], 4);
        clear_surface();
        m(0x0214, 0x7C000u);                      /* SURFACE_ZETA_OFFSET */
        m(0x030C, 1);                             /* DEPTH_TEST_ENABLE */
        m(0x035C, 1);                             /* DEPTH_MASK */
        m(0x0354, 0x207);                         /* DEPTH_FUNC: ALWAYS */
        draw_quads(0, 1);
        m(0x0354, 0x202);                         /* EQUAL */
        draw_quads(1, n);
        m(0x030C, 0);
        bad = verify(n, &drawn);
        printf("flat plane at z = %g drawn twice: %d of %d pixels lost\n",
               depth[k], bad, drawn);
        if (bad) {
            printf("FAIL -- the depth of a flat plane is not flat\n");
            return 1;
        }
    }
    return 0;
}

int main(void)
{
    static const float I[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    uint32_t n = 0, start;
    int i, x, y, bad = 0, drawn = 0, pool = 0, workers = 0;

#ifdef _WIN32
    _putenv("RECOMP_RASTER_THREADS=4");
#else
    setenv("RECOMP_RASTER_THREADS", "4", 1);
#endif

    watchdog_start();

    m(0x0208, 0x0008);                       /* SET_SURFACE_FORMAT: A8R8G8B8, no AA */
    m(0x0200, (uint32_t)W << 16);            /* CLIP_HORIZONTAL */
    m(0x0204, (uint32_t)H << 16);            /* CLIP_VERTICAL */
    m(0x020C, W * 4);                        /* SET_SURFACE_PITCH */
    m(0x0210, COLOR_AT);                     /* SET_SURFACE_COLOR_OFFSET */
    for (i = 0; i < 16; i++)
        mf(0x0680 + 4 * i, I[i]);            /* composite: positions are pixels */
    m(0x1E94, 0);                            /* TRANSFORM_EXECUTION_MODE: fixed */

    /* Quads with integer corners, overlapping heavily, two triangles each,
     * both wound the same way. */
    for (i = 0; i < QUADS; i++) {
        int w = 16 + (int)(lcg() % 80), h = 16 + (int)(lcg() % 80);
        qx0[i] = (int)(lcg() % (W - w)); qy0[i] = (int)(lcg() % (H - h));
        qx1[i] = qx0[i] + w; qy1[i] = qy0[i] + h;
        qc[i] = colour(i);
    }
    emit_quads(0, QUADS);
    m(0x1720, POS_AT);  m(0x1760, 2 | (3 << 4) | (12 << 8));       /* attr 0: float3 */
    m(0x172C, DIFF_AT); m(0x176C, 0 | (4 << 4) | (4 << 8));        /* attr 3: D3DCOLOR */

    /* ── one batch ──────────────────────────────────────────────────── */
    s_stage = "the first batch";
    clear_surface();
    draw_quads(0, QUADS);
    pool = nv2a_raster_pool_size();
    workers = nv2a_raster_last_workers();
    bad = verify(QUADS, &drawn);

    printf("%d of %d covered pixels checked, %d wrong\n", drawn, W * H, bad);

    printf("pool of %d, %d worker(s) drew this batch\n", pool, workers);

    if (pool != 4) {
        printf("FAIL -- asked for 4 raster threads, got a pool of %d\n", pool);
        return 1;
    }
    if (pool > 1 && workers < 2) {
        printf("FAIL -- a pool of %d but the batch drew on one worker: the "
               "row ordering was never at risk\n", pool);
        return 1;
    }

    if (bad || drawn < 8192) {
        printf("FAIL\n");
        return 1;
    }

    /* ── the pool, used again ───────────────────────────────────────────
     *
     * Workers wait on a generation counter rather than a plain signal,
     * because a batch that starts and finishes before a worker reaches its
     * wait would lose one and hang the join. That only ever matters on a
     * later batch, so one batch proves none of it. The same quads in the same
     * order over three batches must draw the same picture, and the pool must
     * still be splitting rows by the last of them. */
    s_stage = "three batches over the same pool";
    clear_surface();
    draw_quads(0, QUADS / 3);
    draw_quads(QUADS / 3, 2 * QUADS / 3);
    draw_quads(2 * QUADS / 3, QUADS);
    workers = nv2a_raster_last_workers();
    bad = verify(QUADS, &drawn);
    printf("three batches: %d covered pixels, %d wrong, %d worker(s) on the "
           "last\n", drawn, bad, workers);
    if (bad) {
        printf("FAIL -- the pool draws a different picture when reused\n");
        return 1;
    }
    if (pool > 1 && workers < 2) {
        printf("FAIL -- the pool stopped splitting rows after the first "
               "batch\n");
        return 1;
    }

    /* ── below the threshold ────────────────────────────────────────────
     *
     * Waking workers costs more than it saves for a small batch, so under
     * NV_RASTER_MT_MIN_PIXELS the caller draws every row itself. A real frame
     * is mostly these -- thousands of small triangles -- and that path had no
     * cover at all: it has to be both serial and right. */
    qx0[0] =  8; qy0[0] =  8; qx1[0] =  48; qy1[0] =  48; qc[0] = colour(3);
    qx0[1] = 32; qy0[1] = 32; qx1[1] =  72; qy1[1] =  72; qc[1] = colour(9);
    s_stage = "a batch below the multithreading threshold";
    emit_quads(0, 2);
    clear_surface();
    draw_quads(0, 2);                        /* 2 x 40x40 = 3200 px < 8192 */
    workers = nv2a_raster_last_workers();
    bad = verify(2, &drawn);
    printf("small batch: %d covered pixels, %d wrong, %d worker(s)\n",
           drawn, bad, workers);
    if (bad) {
        printf("FAIL -- a batch below the threshold draws wrong\n");
        return 1;
    }
    if (workers != 1) {
        printf("FAIL -- a batch of %d pixels woke %d workers; under "
               "NV_RASTER_MT_MIN_PIXELS the caller draws it\n", drawn, workers);
        return 1;
    }

    s_stage = "a flat plane drawn twice";
    if (flat_depth_case())
        return 1;
    if (vsh_pool_case())
        return 1;
    /* ── the near plane is SET_CLIP_MIN, not c[59].z ────────────────────
     *
     * A vertex-program batch is clipped at window z = SET_CLIP_MIN (0x0394).
     * It used to clip at c[59].z, D3D's viewport z offset -- but a title is
     * free to keep anything in c[59]: Fable's text and post-process quads
     * sit at z = 0 with c[59] = (0, 0, 1, 0), and every one was clipped
     * away. Program: mov oPos, v0 / mov oD0, v3; the quad at z = 0, w = 1. */
    {
        enum { T = 1, V = 2, C = 3 };
        uint32_t i0[4] = {0}, i1[4] = {0};
        const float c59[4] = {0.0f, 0.0f, 1.0f, 0.0f};

        i0[1] = (1u << 21);                         /* MAC mov, v0 */
        i0[2] = (uint32_t)V << 26;                  /* a = v0 */
        i0[1] |= 0x1B;                              /* .xyzw */
        i0[3] = (0xFu << 12) | (1u << 11);          /* o[0] (oPos) .xyzw */
        i1[1] = (1u << 21) | (3u << 9);             /* MAC mov, v3 */
        i1[2] = ((uint32_t)V << 26) | 0;            /* a = v3 (input field) */
        i1[1] |= 0x1B;
        i1[3] = (0xFu << 12) | (1u << 11) | (3u << 3) | 1u;   /* oD0, final */
        nv2a_vsh_set_instruction(0, i0);
        nv2a_vsh_set_instruction(1, i1);
        nv2a_vsh_set_constant(59, c59);
        m(0x1E94, 2);                               /* TRANSFORM_EXECUTION_MODE: program */

        qx0[0] = 40; qy0[0] = 40; qx1[0] = 120; qy1[0] = 100; qc[0] = colour(21);
        emit_quads(0, 1);
        s_stage = "a vertex-program batch at z = 0";
        clear_surface();
        draw_quads(0, 1);
        bad = verify(1, &drawn);
        printf("program quad at z = 0, c[59].z = 1, CLIP_MIN 0: %d covered,"
               " %d wrong\n", drawn, bad);
        if (bad) {
            printf("FAIL -- the near plane clipped a z = 0 quad (c[59].z read"
                   " as the near plane?)\n");
            return 1;
        }
        /* And with SET_CLIP_MIN above it, the same quad is behind the near
         * plane: nothing drawn. */
        mf(0x0394, 0.5f);
        clear_surface();
        draw_quads(0, 1);
        bad = verify(0, &drawn);
        printf("same quad with CLIP_MIN 0.5: %d pixels written\n", bad);
        if (bad) {
            printf("FAIL -- a quad below SET_CLIP_MIN was drawn\n");
            return 1;
        }
        /* Unless SET_ZMIN_MAX_CONTROL clamps the depth: then it is drawn. */
        m(0x1D78, 0x10);
        clear_surface();
        draw_quads(0, 1);
        bad = verify(1, &drawn);
        printf("and with the depth clamp: %d covered, %d wrong\n", drawn, bad);
        m(0x1D78, 1);
        mf(0x0394, 0.0f);
        m(0x1E94, 0);
        if (bad) {
            printf("FAIL -- a clamped quad was cut at SET_CLIP_MIN\n");
            return 1;
        }
    }

    s_finished = 1;
    printf("PASS\n");
    return 0;
}
