/* The executor's fixed-function path, seen through a render back end.
 *
 * Methods go in as a title's pushbuffer would deliver them, a fake back end
 * records what the executor hands it, and the numbers are checked by hand:
 *
 *   - a composite matrix and viewport offset put a triangle where the
 *     transform says, scaled by the surface's anti-aliasing factor;
 *   - fixed-function lighting replaces the vertex colour with the light sum;
 *   - XBA-306, on the CPU path: vertex blending, texgen (object and eye
 *     linear, normal and sphere maps), a texture matrix, a spot light's
 *     three zones, specular (separate, added, from v4, unlit, off) and
 *     two-sided lighting; then fixed-function batches reach a CAP_PROGRAM
 *     back end's draw_program by default with that state in the key, and
 *     draw() with RECOMP_GPU_FFP=0 or a texgen mode the channel lacks;
 *   - the render state carries the stencil registers, with the hardware's
 *     reset values until the title writes them;
 *   - the semaphore release lands where the title said, method 0x0310 on
 *     subchannel 5 is latched into PGRAPH 0x400B10, and clears and flips reach
 *     the back end.
 *
 * Guest memory is a buffer, addressed by the offsets the title would use
 * (the executor treats a DMA offset below the image as a plain address when
 * the image bounds are 0). */
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nv2a_backend.h"

#define MEM_BYTES 0x10000u
static uint8_t s_mem[MEM_BYTES];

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
int nv2a_pb_dma_walk(void) { return 1; }             /* RECOMP_PB_WALK=dma: 0x0310 is latched */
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

static volatile uint32_t s_pgraph_400b10;
volatile uint32_t *xbox_Nv2aRegPtr(uint32_t offset)
{
    return offset == 0x400B10u ? &s_pgraph_400b10 : NULL;
}

/* ---- the fake back end ------------------------------------------------- */
static struct {
    int draws, clears, flips;
    Nv2aSurface surf;
    Nv2aRenderState rs;
    uint32_t count;
    Nv2aVertex v[8];
    int textured;
    uint32_t clear_flags, clear_argb;
    int has_full;
    Nv2aVertexFull full[3];
    Nv2aPixelState ps;
} s_be;

static void be_clear(const Nv2aSurface *s, const Nv2aRenderState *rs,
                     uint32_t flags, uint32_t argb, uint32_t zstencil)
{
    (void)s; (void)rs; (void)zstencil;
    s_be.clears++;
    s_be.clear_flags = flags;
    s_be.clear_argb = argb;
}

static void be_draw(const Nv2aSurface *s, const Nv2aBatch *b)
{
    uint32_t i;

    s_be.draws++;
    s_be.surf = *s;
    s_be.rs = *b->state;
    s_be.count = b->count;
    s_be.textured = b->texture != NULL;
    for (i = 0; i < b->count && i < 8; i++)
        s_be.v[i] = b->vertices[i];
    s_be.has_full = b->full != NULL && b->pixel != NULL;
    if (s_be.has_full) {
        for (i = 0; i < b->count && i < 3; i++)
            s_be.full[i] = b->full[i];
        s_be.ps = *b->pixel;
    }
}

static void be_flip(void) { s_be.flips++; }

/* A back end that runs vertex programs itself (NV2A_BACKEND_CAP_PROGRAM). */
static struct {
    int calls, decline;
    uint32_t ins_count, vertex_count, streams, index_count;
    uint64_t hash, serial;
    float attrs[8][8];
    uint16_t idx[12];
    float imm2[4], c5[4];
    int has_pixel, has_texture_ptr;
    /* NV2A_BACKEND_CAP_RAW_VERTEX: the last batch's arrays as stored. */
    int raw, decline_raw;
    int unregister;                 /* give up in the call, as GL without a context */
    uint32_t raw_first;
    Nv2aRawAttr raw0, raw3;
    int got_ffp;                    /* the last batch was fixed function (key below) */
    Nv2aFfpKey key;
} s_pg;

static int be_draw_program(const Nv2aSurface *s, const Nv2aBatch *b)
{
    const Nv2aProgramBatch *p = b->program;
    uint32_t i;

    (void)s;
    s_pg.calls++;
    if (s_pg.unregister) {
        nv2a_backend_register(NULL);
        return 0;
    }
    if (s_pg.decline || (p->raw && s_pg.decline_raw))
        return 0;
    s_pg.raw = p->raw != NULL;
    if (p->raw) {
        s_pg.raw_first = p->raw_first;
        s_pg.raw0 = p->raw[0];
        s_pg.raw3 = p->raw[3];
    }
    s_pg.got_ffp = p->ffp != NULL;
    if (p->ffp)
        s_pg.key = *p->ffp;
    s_pg.ins_count = p->ins_count;
    s_pg.hash = p->hash;
    s_pg.serial = p->const_serial;
    s_pg.vertex_count = p->vertex_count;
    s_pg.streams = p->streams;
    s_pg.index_count = p->index_count;
    for (i = 0; p->attrs && i < p->vertex_count && i < 8; i++)
        memcpy(s_pg.attrs[i], p->attrs + i * 8, 8 * sizeof(float));
    for (i = 0; i < p->index_count && i < 12; i++)
        s_pg.idx[i] = p->indices[i];
    memcpy(s_pg.imm2, p->imm[2], sizeof s_pg.imm2);
    memcpy(s_pg.c5, p->constants[5], sizeof s_pg.c5);
    s_pg.has_pixel = b->pixel != NULL && b->vertices == NULL && b->full == NULL;
    return 1;
}

static const Nv2aBackend s_backend = { be_clear, be_draw, be_flip };
/* The same back end asking for the full vertex and the pixel state. */
static const Nv2aBackend s_backend_px = { be_clear, be_draw, be_flip,
                                          NV2A_BACKEND_CAP_PIXEL };
static const Nv2aBackend s_backend_pg = { be_clear, be_draw, be_flip,
                                          NV2A_BACKEND_CAP_PIXEL | NV2A_BACKEND_CAP_PROGRAM,
                                          NULL, NULL, NULL, be_draw_program };
static const Nv2aBackend s_backend_raw = { be_clear, be_draw, be_flip,
                                           NV2A_BACKEND_CAP_PIXEL | NV2A_BACKEND_CAP_PROGRAM
                                           | NV2A_BACKEND_CAP_RAW_VERTEX,
                                           NULL, NULL, NULL, be_draw_program };

/* ---- driving the executor ---------------------------------------------- */
extern void nv2a_pb_exec_method(uint32_t subch, uint32_t method, uint32_t param);
static void m(uint32_t method, uint32_t param) { nv2a_pb_exec_method(0, method, param); }
static uint32_t f2u(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static void mf(uint32_t method, float f) { m(method, f2u(f)); }
static void put32(uint32_t at, uint32_t v) { memcpy(s_mem + at, &v, 4); }
static void putf(uint32_t at, float f) { memcpy(s_mem + at, &f, 4); }

static int s_fail;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); s_fail = 1; } } while (0)
static int near_(float a, float b) { return fabsf(a - b) < 1e-3f; }

int main(void)
{
    uint32_t i;

    nv2a_backend_register(&s_backend);

    /* The flip hold is opt-in: unset, RECOMP_FLIP_PACING leaves every flip
     * completing at once and method 0x100 an unhandled no-op, as before. */
    if (!getenv("RECOMP_FLIP_PACING")) {
        extern int nv2a_pb_exec_flip_pacing(void);
        CHECK(nv2a_pb_exec_flip_pacing() == 0);
    }

    /* A 640x480 surface at 2x2 anti-aliasing: SET_SURFACE_CLIP is in logical
     * pixels, the real surface is 1280x960 with a 5120-byte pitch. */
    m(0x0208, 0x2008);                       /* SET_SURFACE_FORMAT: A8R8G8B8, AA 2x2 */
    m(0x0200, 640u << 16);                   /* CLIP_HORIZONTAL: x 0, width 640 */
    m(0x0204, 480u << 16);                   /* CLIP_VERTICAL */
    m(0x020C, 5120);                         /* SET_SURFACE_PITCH */
    m(0x0210, 0x8000);                       /* SET_SURFACE_COLOR_OFFSET */

    /* Composite matrix: viewport scale for a 640x480 logical surface, y down.
     * clip = (320 x + 320, -240 y + 240, z, 1). */
    {
        const float M[16] = { 320, 0, 0, 320,
                              0, -240, 0, 240,
                              0, 0, 1, 0,
                              0, 0, 0, 1 };
        for (i = 0; i < 16; i++)
            mf(0x0680 + 4 * i, M[i]);
    }
    m(0x1E94, 0);                            /* TRANSFORM_EXECUTION_MODE: fixed */

    /* One triangle: float3 positions, D3DCOLOR diffuse, float3 normal. */
    putf(0x2000, -1); putf(0x2004, -1); putf(0x2008, 0);
    putf(0x200C,  1); putf(0x2010, -1); putf(0x2014, 0);
    putf(0x2018,  0); putf(0x201C,  1); putf(0x2020, 0);
    for (i = 0; i < 3; i++) {
        put32(0x3000 + 4 * i, 0xFF804020u);
        putf(0x4000 + 12 * i, 0); putf(0x4004 + 12 * i, 0); putf(0x4008 + 12 * i, 1);
    }
    m(0x1720, 0x2000); m(0x1760, 2 | (3 << 4) | (12 << 8));        /* attr 0: float3 */
    m(0x172C, 0x3000); m(0x176C, 0 | (4 << 4) | (4 << 8));         /* attr 3: D3DCOLOR */
    m(0x1728, 0x4000); m(0x1768, 2 | (3 << 4) | (12 << 8));        /* attr 2: float3 */

    /* Stencil: untouched, the hardware's reset values reach the back end. */
    m(0x17FC, 5);                            /* BEGIN_END: triangles */
    m(0x1810, 2u << 24);                     /* DRAW_ARRAYS: start 0, 3 vertices */
    m(0x17FC, 0);

    CHECK(s_be.draws == 1);
    CHECK(s_be.count == 3);
    CHECK(s_be.surf.aa_sx == 2 && s_be.surf.aa_sy == 2);
    CHECK(s_be.surf.width == 1280 && s_be.surf.height == 960);
    CHECK(s_be.surf.pitch == 5120 && s_be.surf.bytes_per_pixel == 4);
    CHECK(!s_be.textured);
    /* (-1,-1) -> (0, 480) -> x2 = (0, 960); (1,-1) -> (640, 480) -> (1280, 960);
     * (0, 1) -> (320, 0) -> (640, 0). */
    CHECK(near_(s_be.v[0].x, 0)    && near_(s_be.v[0].y, 960));
    CHECK(near_(s_be.v[1].x, 1280) && near_(s_be.v[1].y, 960));
    CHECK(near_(s_be.v[2].x, 640)  && near_(s_be.v[2].y, 0));
    CHECK(near_(s_be.v[0].rhw, 1.0f));
    CHECK(s_be.v[0].diffuse == 0xFF804020u);          /* the vertex colour, unlit */
    CHECK(s_be.rs.stencil_func == 0x207 && s_be.rs.stencil_func_mask == 0xFF);
    CHECK(s_be.rs.stencil_write_mask == 0xFF);
    CHECK(s_be.rs.stencil_fail == 0x1E00 && s_be.rs.stencil_zfail == 0x1E00
       && s_be.rs.stencil_zpass == 0x1E00);
    CHECK(s_be.rs.stencil_enable == 0);

    /* The viewport offset (c[59]) is added after the divide, then scaled. */
    mf(0x0A20, 10.0f);
    m(0x17FC, 5); m(0x1810, 2u << 24); m(0x17FC, 0);
    CHECK(s_be.draws == 2);
    CHECK(near_(s_be.v[0].x, 20.0f));                 /* (0 + 10) * 2 */
    mf(0x0A20, 0.0f);

    /* Stencil state written by the title arrives as written. */
    m(0x032C, 1);                                     /* SET_STENCIL_TEST_ENABLE */
    m(0x0364, 0x206);                                 /* FUNC: GL_GEQUAL */
    m(0x0368, 5);                                     /* FUNC_REF */
    m(0x0378, 0x1E02);                                /* OP_ZPASS: GL_INCR */
    m(0x17FC, 5); m(0x1810, 2u << 24); m(0x17FC, 0);
    CHECK(s_be.rs.stencil_enable == 1 && s_be.rs.stencil_func == 0x206);
    CHECK(s_be.rs.stencil_ref == 5 && s_be.rs.stencil_zpass == 0x1E02);

    /* Lighting. The triangle's normal is +z and the model-view matrix is the
     * identity, so vertex 0, at (-1, -1, 0), sees both lights head on (N.L = 1).
     * Every term stays below 1, so none of them hides in the clamp:
     *   light 0, infinite, diffuse r 0.5, with scene ambient r 0.1: r = 0.6;
     *   light 1, local at (-1, -1, 2), distance 2, diffuse g 0.8, attenuation
     *   1 / (1 + 0.25 d^2) = 1/2: g = 0.4;
     * alpha comes from the material. */
    {
        const float I[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
        for (i = 0; i < 16; i++)
            mf(0x0480 + 4 * i, I[i]);                 /* model-view */
    }
    m(0x0314, 1);                                     /* SET_LIGHTING_ENABLE */
    m(0x03BC, 1 | (2u << 2));                         /* light 0 infinite, light 1 local */
    mf(0x1000 + 0x0C, 0.5f);                          /* light 0 diffuse r */
    mf(0x1000 + 0x34 + 8, 1.0f);                      /* light 0 direction z */
    mf(0x1080 + 0x0C + 4, 0.8f);                      /* light 1 diffuse g */
    mf(0x1080 + 0x24, 10.0f);                         /* light 1 range */
    mf(0x1080 + 0x5C, -1.0f); mf(0x1080 + 0x60, -1.0f); mf(0x1080 + 0x64, 2.0f);
    mf(0x1080 + 0x68, 1.0f);                          /* constant attenuation */
    mf(0x1080 + 0x6C, 0.0f);                          /* linear */
    mf(0x1080 + 0x70, 0.25f);                         /* quadratic */
    mf(0x0A10, 0.1f);                                 /* scene ambient r */
    mf(0x03B4, 1.0f);                                 /* material alpha */
    m(0x17FC, 5); m(0x1810, 2u << 24); m(0x17FC, 0);
    CHECK(s_be.v[0].diffuse == 0xFF996600u);          /* (153, 102, 0) = (0.6, 0.4, 0) */
    mf(0x0A10, 0.0f);                                 /* without the ambient ... */
    m(0x17FC, 5); m(0x1810, 2u << 24); m(0x17FC, 0);
    CHECK(s_be.v[0].diffuse != 0xFF996600u);         /* ... the colour moves */
    mf(0x1080 + 0x24, 1.0f);                          /* light 1 out of range: only light 0 */
    m(0x17FC, 5); m(0x1810, 2u << 24); m(0x17FC, 0);
    CHECK((s_be.v[0].diffuse & 0x0000FF00u) == 0);
    m(0x0314, 0);

    /* Anti-aliasing off: the same transform lands unscaled. */
    m(0x0208, 0x0008);
    m(0x17FC, 5); m(0x1810, 2u << 24); m(0x17FC, 0);
    CHECK(s_be.surf.aa_sx == 1 && s_be.surf.width == 640);
    CHECK(near_(s_be.v[1].x, 640.0f) && near_(s_be.v[1].y, 480.0f));

    /* A triangle strip of four vertices is two triangles. With
     * RECOMP_STRIP_ALT_WINDING the second one (odd) is emitted with its first two
     * vertices swapped so it winds like the first; without it the strip's order
     * is kept (the test runs once each way). Vertex 3 is at (1, 1). */
    {
        const int alt = getenv("RECOMP_STRIP_ALT_WINDING") != NULL;

        putf(0x2024, 1); putf(0x2028, 1); putf(0x202C, 0);
        put32(0x300C, 0xFF804020u);
        putf(0x4024, 0); putf(0x4028, 0); putf(0x402C, 1);
        m(0x17FC, 6); m(0x1810, 3u << 24); m(0x17FC, 0);       /* TRIANGLE_STRIP, 4 vertices */
        CHECK(s_be.count == 6);
        /* triangle 0 is vertices 0 1 2 either way */
        CHECK(near_(s_be.v[0].x, 0.0f)   && near_(s_be.v[1].x, 640.0f) && near_(s_be.v[2].x, 320.0f));
        if (alt) {                                   /* triangle 1: 2 1 3 */
            CHECK(near_(s_be.v[3].x, 320.0f) && near_(s_be.v[4].x, 640.0f) && near_(s_be.v[5].x, 640.0f));
            CHECK(near_(s_be.v[3].y, 0.0f)   && near_(s_be.v[4].y, 480.0f) && near_(s_be.v[5].y, 0.0f));
        } else {                                     /* triangle 1: 1 2 3 */
            CHECK(near_(s_be.v[3].x, 640.0f) && near_(s_be.v[4].x, 320.0f) && near_(s_be.v[5].x, 640.0f));
            CHECK(near_(s_be.v[3].y, 480.0f) && near_(s_be.v[4].y, 0.0f)   && near_(s_be.v[5].y, 0.0f));
        }
    }

    /* A garbage index (the walk is 32 bits wide now) must not reach outside
     * guest memory: start 0xFFFFFF at a 12-byte stride is 200 MB past the
     * array, and the batch is dropped instead of read. The test buffer is
     * 64 KB, so reading it would fault. */
    {
        int draws = s_be.draws;

        m(0x17FC, 5); m(0x1810, 0xFFFFFFu | (2u << 24)); m(0x17FC, 0);
        CHECK(s_be.draws == draws);
    }

    /* A release before the title names the semaphore is not lost: the
     * hand-over writes it (D3D init waited on it for ever otherwise). */
    m(0x1D70, 0x0FFF);
    put32(0x5000, 0);
    nv2a_pb_set_semaphore_target(0x5000);
    {
        uint32_t got;
        memcpy(&got, s_mem + 0x5000, 4);
        CHECK(got == 0x0FFF);
    }

    /* The semaphore release lands where the title said. */
    m(0x1D70, 0x1234);
    {
        uint32_t got;
        memcpy(&got, s_mem + 0x5000, 4);
        CHECK(got == 0x1234);
    }

    /* Method 0x0310 on subchannel 5 is latched into PGRAPH 0x400B10; on the
     * 3D subchannel it is SET_DITHER_ENABLE and is not. */
    nv2a_pb_exec_method(5, 0x0310, 0xABCD1234u);
    CHECK(s_pgraph_400b10 == 0xABCD1234u);
    nv2a_pb_exec_method(0, 0x0310, 7);
    CHECK(s_pgraph_400b10 == 0xABCD1234u);

    /* A project that mirrors the fence (no back end names the semaphore): the
     * latch keeps the marker's address and wrap bits but reports the fence bits
     * (2..6) of the mirrored word, so D3D's compare of the two comes out equal. */
    nv2a_pb_set_semaphore_target(0);
    s_fence_va = 0x6000;
    putf(0x6000, 0);
    put32(0x6000, 0x0002D42Fu);                       /* the mirrored word: low 5 bits 0x0F */
    nv2a_pb_exec_method(5, 0x0310, 0xABCD1234u | 0x7Cu);
    CHECK(((s_pgraph_400b10 >> 2) & 0x1Fu) == 0x0Fu);
    CHECK((s_pgraph_400b10 & ~0x7Cu) == (0xABCD1234u & ~0x7Cu));
    s_fence_va = 0;                                   /* no mirror: the marker as it is */
    nv2a_pb_exec_method(5, 0x0310, 0x11111111u);
    CHECK(s_pgraph_400b10 == 0x11111111u);
    nv2a_pb_set_semaphore_target(0x5000);

    /* Clears and flips reach the back end. */
    m(0x1D90, 0xFF102030u);                           /* SET_COLOR_CLEAR_VALUE */
    m(0x1D94, 0xF3);                                  /* CLEAR_SURFACE */
    CHECK(s_be.clears == 1 && s_be.clear_flags == 0xF3 && s_be.clear_argb == 0xFF102030u);
    CHECK(s_be.flips == 0);
    m(0x0130, 0);                                     /* FLIP_STALL */
    CHECK(s_be.flips == 1);
    CHECK(!s_be.has_full);                            /* caps 0: no full vertices */

    /* NV2A_BACKEND_CAP_PIXEL: the full vertex and the pixel state arrive
     * with the batch. No combiner program yet: stage 0 texel * diffuse. */
    nv2a_backend_register(&s_backend_px);
    m(0x17FC, 5); m(0x1810, 2u << 24); m(0x17FC, 0);
    CHECK(s_be.has_full);
    CHECK(s_be.ps.shade == NV2A_SHADE_MODULATE);
    CHECK(near_(s_be.full[1].pos[0], 640.0f) && near_(s_be.full[1].pos[1], 480.0f));
    CHECK(near_(s_be.full[1].pos[3], 1.0f));
    CHECK(near_(s_be.full[0].d0[0], 128.0f / 255.0f));   /* 0xFF804020: r 0x80 */
    CHECK(near_(s_be.full[0].fog, 1.0f));               /* fog off */
    CHECK(s_be.surf.format == 0x0008);
    /* A combiner program switches the batch to the combiners and carries
     * the program and the stage modes. */
    m(0x1E60, 0x00001001u);                           /* SET_COMBINER_CONTROL: 1 stage */
    m(0x1E70, 0x1u);                                  /* SHADER_STAGE_PROGRAM: stage 0 2D */
    m(0x0288, 0x0000000Cu);                           /* SPECULAR_FOG_CW0: D = r0 */
    m(0x17FC, 5); m(0x1810, 2u << 24); m(0x17FC, 0);
    CHECK(s_be.ps.shade == NV2A_SHADE_COMBINERS);
    CHECK(s_be.ps.rc.control == 0x1001u && s_be.ps.rc.final0 == 0x0Cu);
    CHECK(s_be.ps.stage[0].mode == 1 && s_be.ps.stage[1].mode == 0);
    nv2a_backend_register(&s_backend);

    /* NV2A_BACKEND_CAP_PROGRAM: a vertex-program batch reaches draw_program
     * untransformed -- each unique vertex once, only the inputs the program
     * reads, an index list in the CPU path's triangle order, the program and
     * the constants -- unless the back end declines it, when the executor
     * transforms on the CPU and calls draw() with triangles. Program:
     *   mov o[0] (oPos), v0;  mov o[3] (oD0), v3  FINAL */
    {
        static const uint32_t prog[2][4] = {
            { 0, (1u << 21) | (0u << 9) | 0x1Bu, 2u << 26, (0xFu << 12) | (1u << 11) | (0u << 3) },
            { 0, (1u << 21) | (3u << 9) | 0x1Bu, 2u << 26, (0xFu << 12) | (1u << 11) | (3u << 3) | 1u },
        };
        const float c5[4] = { 5, 6, 7, 8 };
        uint64_t serial0;
        int k, w;

        nv2a_backend_register(&s_backend_pg);
        m(0x1E9C, 0);                                 /* _PROGRAM_LOAD slot 0 */
        for (k = 0; k < 2; k++)
            for (w = 0; w < 4; w++)
                m(0x0B00 + 4 * (uint32_t)w, prog[k][w]);
        m(0x1EA0, 0);                                 /* _PROGRAM_START */
        m(0x1EA4, 5);                                 /* _CONSTANT_LOAD c[5] */
        for (w = 0; w < 4; w++)
            mf(0x0B80 + 4 * (uint32_t)w, c5[w]);
        m(0x1E94, 2);                                 /* TRANSFORM_EXECUTION_MODE: program */
        m(0x0208, 0x0008);
        mf(0x1A00 + 2 * 16, 0.25f);                   /* SET_VERTEX_DATA4F(2): not read */
        /* Triangles 0 1 2, 2 1 3 by index (ARRAY_ELEMENT16, two per word). */
        m(0x17FC, 5);
        m(0x1800, 0u | (1u << 16));
        m(0x1800, 2u | (2u << 16));
        m(0x1800, 1u | (3u << 16));
        m(0x17FC, 0);
        CHECK(s_pg.calls == 1);
        CHECK(s_pg.ins_count == 2 && s_pg.hash != 0);
        CHECK(s_pg.streams == ((1u << 0) | (1u << 3)));   /* v0, v3; v2 is not read */
        CHECK(s_pg.vertex_count == 4 && s_pg.index_count == 6);
        CHECK(s_pg.idx[0] == 0 && s_pg.idx[1] == 1 && s_pg.idx[2] == 2);
        CHECK(s_pg.idx[3] == 2 && s_pg.idx[4] == 1 && s_pg.idx[5] == 3);
        /* Row 1: v0 = (1, -1, 0, 1) (float3, w 1), v3 = 0xFF804020 as r, g, b, a. */
        CHECK(near_(s_pg.attrs[1][0], 1) && near_(s_pg.attrs[1][1], -1)
              && near_(s_pg.attrs[1][2], 0) && near_(s_pg.attrs[1][3], 1));
        CHECK(near_(s_pg.attrs[1][4], 128.0f / 255.0f) && near_(s_pg.attrs[1][7], 1.0f));
        CHECK(near_(s_pg.attrs[3][0], 1) && near_(s_pg.attrs[3][1], 1));
        CHECK(near_(s_pg.c5[0], 5) && near_(s_pg.c5[3], 8));
        CHECK(s_pg.has_pixel);
        serial0 = s_pg.serial;
        mf(0x0B80, 9.0f);                             /* c[6].x: the serial moves */
        m(0x17FC, 5); m(0x1810, 2u << 24); m(0x17FC, 0);
        CHECK(s_pg.calls == 2 && s_pg.serial > serial0);
        CHECK(s_pg.vertex_count == 3 && s_pg.index_count == 3);
        /* Declined: the CPU transforms and draw() gets the triangles. */
        s_be.draws = 0;
        s_pg.decline = 1;
        m(0x17FC, 5); m(0x1810, 2u << 24); m(0x17FC, 0);
        CHECK(s_pg.calls == 3 && s_be.draws == 1 && s_be.count == 3);
        CHECK(s_be.has_full && near_(s_be.full[1].pos[0], 1.0f));  /* oPos = v0 */
        s_pg.decline = 0;
        CHECK(!s_pg.raw);
        /* NV2A_BACKEND_CAP_RAW_VERTEX: no gather -- the arrays as the title
         * set them, indices counted from the smallest (1 2 3, 3 2 1). */
        nv2a_backend_register(&s_backend_raw);
        m(0x17FC, 5);
        m(0x1800, 1u | (2u << 16));
        m(0x1800, 3u | (3u << 16));
        m(0x1800, 2u | (1u << 16));
        m(0x17FC, 0);
        CHECK(s_pg.calls == 4 && s_pg.raw && s_pg.raw_first == 1);
        CHECK(s_pg.vertex_count == 3 && s_pg.index_count == 6);
        CHECK(s_pg.idx[0] == 0 && s_pg.idx[1] == 1 && s_pg.idx[2] == 2);
        CHECK(s_pg.idx[3] == 2 && s_pg.idx[4] == 1 && s_pg.idx[5] == 0);
        CHECK(s_pg.raw0.offset == 0x2000 && s_pg.raw0.type == 2 && s_pg.raw0.size == 3
              && s_pg.raw0.stride == 12);
        CHECK(s_pg.raw3.offset == 0x3000 && s_pg.raw3.type == 0 && s_pg.raw3.stride == 4);
        /* Declined as stored: the same batch again, gathered. */
        s_pg.decline_raw = 1;
        m(0x17FC, 5);
        m(0x1800, 1u | (2u << 16));
        m(0x1800, 3u | (3u << 16));
        m(0x1800, 2u | (1u << 16));
        m(0x17FC, 0);
        CHECK(s_pg.calls == 6 && !s_pg.raw && s_pg.vertex_count == 3);
        CHECK(near_(s_pg.attrs[0][0], 1) && near_(s_pg.attrs[0][1], -1));   /* element 1 */
        s_pg.decline_raw = 0;
        /* A back end that unregisters itself in draw_program and declines
         * (the GL back end when its context cannot be made, XBA-119): the
         * batch goes to the CPU path, not back to a back end that is gone
         * (the retry used to call it through a NULL pointer). */
        s_pg.unregister = 1;
        m(0x17FC, 5);
        m(0x1800, 1u | (2u << 16));
        m(0x1800, 3u | (3u << 16));
        m(0x1800, 2u | (1u << 16));
        m(0x17FC, 0);
        CHECK(s_pg.calls == 7);
        s_pg.unregister = 0;
        nv2a_backend_register(&s_backend_raw);
        m(0x1E94, 0);
        nv2a_backend_register(&s_backend);
    }

    /* XBA-306: the parts of the fixed-function unit the CPU path used to
     * leave out, each by hand on one triangle through the CPU path (a
     * CAP_PIXEL back end: the full vertex), then where batches go. */
    {
        extern void nv2a_gpu_ffp_enable(int on);
        static const float I[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
        uint32_t k, a;

        nv2a_backend_register(&s_backend_px);
        m(0x0208, 0x0008);                            /* no anti-aliasing */
        m(0x1E94, 0);                                 /* fixed function */
        m(0x1EA4, 59);                                /* c[59] = 0: no viewport offset */
        for (k = 0; k < 4; k++)
            mf(0x0B80, 0.0f);
        for (k = 0; k < 16; k++) {
            mf(0x0680 + 4 * k, I[k]);                 /* composite: identity */
            for (a = 0; a < 4; a++)
                mf(0x0480 + 0x40 * a + 4 * k, I[k]);  /* model-view 0..3 */
        }
        for (a = 0; a < 16; a++)
            m(0x1760 + 4 * a, 2);                     /* every array off */
        /* v0 float3 at 0x5000, v2 normal float3 at 0x5100, v1 weights
         * float2 at 0x5200, v4 specular D3DCOLOR at 0x5300, v9 float2 at
         * 0x5400. */
        putf(0x5000, 0); putf(0x5004, 0); putf(0x5008, 0.5f);
        putf(0x500C, 1); putf(0x5010, 0); putf(0x5014, 0.5f);
        putf(0x5018, 0); putf(0x501C, 3); putf(0x5020, 0.5f);
        for (k = 0; k < 3; k++) {
            putf(0x5100 + 12 * k, 0); putf(0x5104 + 12 * k, 0); putf(0x5108 + 12 * k, 1);
            putf(0x5200 + 8 * k, 0.25f); putf(0x5204 + 8 * k, 0.5f);
            put32(0x5300 + 4 * k, 0x80336699u);
            putf(0x5400 + 8 * k, 0.1f); putf(0x5404 + 8 * k, 0.2f);
        }
        m(0x1720, 0x5000); m(0x1760, 2 | (3 << 4) | (12 << 8));
#define TRI() do { s_be.draws = 0; m(0x17FC, 5); m(0x1810, 2u << 24); m(0x17FC, 0); \
                   CHECK(s_be.draws == 1 && s_be.has_full); } while (0)

        /* Vertex blending, _2G: MV0 moves x by 1, MV1 y by 2, weight 0.25
         * on MV0 and 0.75 (1 - 0.25) on MV1: (0.25, 1.5); the composite
         * matrix after the blend. */
        m(0x1724, 0x5200); m(0x1764, 2 | (2 << 4) | (8 << 8));
        mf(0x0480 + 12, 1.0f);                        /* MV0 row 0 w */
        mf(0x04C0 + 28, 2.0f);                        /* MV1 row 1 w */
        m(0x0328, 1);                                 /* SET_SKIN_MODE _2G */
        TRI();
        CHECK(near_(s_be.full[0].pos[0], 0.25f) && near_(s_be.full[0].pos[1], 1.5f));
        CHECK(near_(s_be.full[1].pos[0], 1.25f) && near_(s_be.full[1].pos[1], 1.5f));
        m(0x0328, 2);                                 /* _2: both weights given (0.25, 0.5) */
        TRI();
        /* e = 0.25 (1, 0, 0.5, 1) + 0.5 (0, 2, 0.5, 1): w 0.75 divides. */
        CHECK(near_(s_be.full[0].pos[0], 1.0f / 3) && near_(s_be.full[0].pos[1], 4.0f / 3));
        m(0x0328, 0);
        m(0x1764, 2);
        mf(0x04C0 + 28, 0.0f);

        /* Texgen: S object linear (1,0,0,0) = x; T eye linear (0,1,0,0) = y;
         * R eye linear (1,0,0,0) with MV0 moving x by 1 = x + 1. No
         * coordinate array at all. */
        m(0x03C0, 0x2401); m(0x03C4, 0x2400); m(0x03C8, 0x2400);
        mf(0x0840, 1.0f); mf(0x0854, 1.0f); mf(0x0860, 1.0f);
        TRI();
        CHECK(near_(s_be.full[1].tex[0][0], 1.0f) && near_(s_be.full[2].tex[0][0], 0.0f));
        CHECK(near_(s_be.full[2].tex[0][1], 3.0f) && near_(s_be.full[1].tex[0][2], 2.0f));
        CHECK(near_(s_be.full[1].tex[0][3], 1.0f));   /* Q as fetched: absent, 1 */
        m(0x03C0, 0); m(0x03C4, 0); m(0x03C8, 0);
        mf(0x0480 + 12, 0.0f);

        /* Normal map (S, T, R) and sphere map (S, T, infinite viewer) from
         * the normal (0.6, 0, 0.8): r = (0,0,1) - 2 (n.u) n = (-0.96, 0,
         * -0.28), |r + (0,0,1)| = 1.2: s = -0.96 / 2.4 + 0.5 = 0.1, t = 0.5. */
        for (k = 0; k < 3; k++) {
            putf(0x5100 + 12 * k, 0.6f); putf(0x5108 + 12 * k, 0.8f);
        }
        m(0x1728, 0x5100); m(0x1768, 2 | (3 << 4) | (12 << 8));
        m(0x03D0, 0x8511); m(0x03D4, 0x8511); m(0x03D8, 0x8511);   /* stage 1 */
        m(0x03C0, 0x2402); m(0x03C4, 0x2402);                      /* stage 0 */
        m(0x09CC, 1);                                 /* SET_TEXGEN_VIEW_MODEL: infinite */
        TRI();
        CHECK(near_(s_be.full[0].tex[1][0], 0.6f) && near_(s_be.full[0].tex[1][2], 0.8f));
        CHECK(near_(s_be.full[0].tex[0][0], 0.1f) && near_(s_be.full[0].tex[0][1], 0.5f));
        m(0x03D0, 0); m(0x03D4, 0); m(0x03D8, 0); m(0x03C0, 0); m(0x03C4, 0);
        m(0x09CC, 0);
        for (k = 0; k < 3; k++) {
            putf(0x5100 + 12 * k, 0); putf(0x5108 + 12 * k, 1);
        }

        /* Texture matrix: stage 0 (0.1, 0.2, 0, 1) moved by s + 0.5 and
         * scaled t x 2: (0.6, 0.4). */
        m(0x1744, 0x5400); m(0x1784, 2 | (2 << 4) | (8 << 8));
        mf(0x06C0, 1.0f); mf(0x06C0 + 12, 0.5f); mf(0x06C0 + 20, 2.0f);
        mf(0x06C0 + 40, 1.0f); mf(0x06C0 + 60, 1.0f);
        m(0x0420, 1);                                 /* SET_TEXTURE_MATRIX_ENABLE(0) */
        TRI();
        CHECK(near_(s_be.full[0].tex[0][0], 0.6f) && near_(s_be.full[0].tex[0][1], 0.4f));
        m(0x0420, 0);
        TRI();
        CHECK(near_(s_be.full[0].tex[0][0], 0.1f) && near_(s_be.full[0].tex[0][1], 0.2f));
        m(0x1784, 2);

        /* A spot light at (0,0,2), diffuse 0.5, direction (0,0,2), w -0.9,
         * falloff (0,0,1): s = 2 L.z - 0.9 is 1.1 at vertex 0 (full), 0.764
         * at vertex 1 (factor s) and below 0 at vertex 2 (dark). */
        m(0x0314, 1);
        m(0x03BC, 3);                                 /* light 0: spot */
        for (k = 0; k < 3; k++) {
            mf(0x1000 + 4 * k, 0.0f);                 /* ambient */
            mf(0x100C + 4 * k, 0.5f);                 /* diffuse */
            mf(0x1068 + 4 * k, k == 0 ? 1.0f : 0.0f); /* attenuation 1 */
            mf(0x1040 + 4 * k, k == 2 ? 1.0f : 0.0f); /* falloff (0, 0, 1) */
            mf(0x105C + 4 * k, k == 2 ? 2.0f : 0.0f); /* position */
            mf(0x0A10 + 4 * k, 0.0f);
        }
        mf(0x1024, 0.0f);                             /* range: unlimited */
        mf(0x104C, 0); mf(0x1050, 0); mf(0x1054, 2.0f); mf(0x1058, -0.9f);
        mf(0x03B4, 1.0f);
        TRI();
        CHECK(near_(s_be.full[0].d0[0], 0.5f));
        CHECK(near_(s_be.full[1].d0[0], 0.317885f));  /* 0.764101 x 0.5 x 0.832050 */
        CHECK(near_(s_be.full[2].d0[0], 0.0f));
        CHECK(near_(s_be.full[0].d1[0], 0.0f) && near_(s_be.full[0].d1[3], 0.0f));

        /* Specular: an infinite light along +z, half vector +z, N.H = 1;
         * SET_SPECULAR_PARAMS (-0.5, 0, 1): (1 - 0.5) / 1 = 0.5 x specular
         * 0.8 = 0.4. Separate: d1; else added to d0 (scene ambient 0.1). */
        m(0x03BC, 1);
        mf(0x100C, 0.0f); mf(0x1010, 0.0f); mf(0x1014, 0.0f);
        mf(0x103C, 1.0f);                             /* direction z */
        mf(0x1030, 1.0f);                             /* half vector z */
        mf(0x1018, 0.8f);                             /* specular r */
        mf(0x09E0, -0.5f); mf(0x09E4, 0.0f); mf(0x09E8, 1.0f);
        mf(0x0A10, 0.1f);
        m(0x03B8, 1);                                 /* SET_SPECULAR_ENABLE */
        m(0x0294, 1);                                 /* LIGHT_CONTROL: separate specular */
        TRI();
        CHECK(near_(s_be.full[0].d1[0], 0.4f) && near_(s_be.full[0].d1[3], 1.0f));
        CHECK(near_(s_be.full[0].d0[0], 0.1f));
        m(0x0294, 0);
        TRI();
        CHECK(near_(s_be.full[0].d0[0], 0.5f) && near_(s_be.full[0].d1[0], 0.0f));
        m(0x0294, 1);
        m(0x0298, 2u << 6);                           /* COLOR_MATERIAL: specular from v4 */
        m(0x1730, 0x5300); m(0x1770, 0 | (4 << 4) | (4 << 8));
        TRI();
        CHECK(near_(s_be.full[0].d1[0], 0.4f * 0x33 / 255.0f));
        CHECK(near_(s_be.full[0].d1[3], 0x80 / 255.0f));
        m(0x0298, 0);
        m(0x0314, 0);                                 /* unlit: d1 is v4 */
        TRI();
        CHECK(near_(s_be.full[0].d1[0], 0x33 / 255.0f) && near_(s_be.full[0].d1[2], 0x99 / 255.0f));
        m(0x03B8, 0);                                 /* specular off: d1 0 */
        TRI();
        CHECK(near_(s_be.full[0].d1[0], 0.0f) && near_(s_be.full[0].d1[3], 0.0f));
        m(0x1770, 2);

        /* Two-sided lighting: the normal +z points away from the eye (the
         * vertex is at z 0.5), so the back colours light the reversed
         * normal: back scene ambient (0, 0.3, 0), back diffuse (0, 0, 0.5)
         * with the light along -z, back alpha 0.25. Off: the front side,
         * which the light misses (scene ambient 0.1 only). */
        m(0x0314, 1);
        mf(0x103C, -1.0f);
        mf(0x100C, 0.7f);                             /* front diffuse r: unlit side */
        mf(0x17A4, 0.3f);                             /* SET_BACK_SCENE_AMBIENT_COLOR g */
        mf(0x0C14, 0.5f);                             /* SET_BACK_LIGHT_DIFFUSE_COLOR(0) b */
        mf(0x17AC, 0.25f);                            /* SET_BACK_MATERIAL_ALPHA */
        TRI();
        CHECK(near_(s_be.full[0].d0[0], 0.1f) && near_(s_be.full[0].d0[2], 0.0f)
              && near_(s_be.full[0].d0[3], 1.0f));
        m(0x17C4, 1);                                 /* SET_TWO_SIDE_LIGHT_EN */
        TRI();
        CHECK(near_(s_be.full[0].d0[0], 0.0f) && near_(s_be.full[0].d0[1], 0.3f)
              && near_(s_be.full[0].d0[2], 0.5f) && near_(s_be.full[0].d0[3], 0.25f));

        /* Where batches go: a CAP_PROGRAM back end gets fixed-function
         * batches as generated shaders by default, with the state above in
         * the key; RECOMP_GPU_FFP=0 (enable(0)) sends them to draw(); so
         * does state the generator does not model (sphere map on R). */
        m(0x0328, 1);
        m(0x1724, 0x5200); m(0x1764, 2 | (2 << 4) | (8 << 8));
        m(0x03BC, 3);
        m(0x03B8, 1);
        m(0x03C0, 0x2401); m(0x03C4, 0x2402); m(0x09CC, 1);
        m(0x0424, 1);                                 /* stage 1 texture matrix */
        nv2a_backend_register(&s_backend_pg);
        s_pg.calls = 0;
        s_be.draws = 0;
        m(0x17FC, 5); m(0x1810, 2u << 24); m(0x17FC, 0);
        CHECK(s_pg.calls == 1 && s_pg.got_ffp && s_be.draws == 0);
        CHECK(s_pg.key.skin == 2 && s_pg.key.skin_mix == 1 && s_pg.key.lit == 1);
        CHECK(s_pg.key.light_kind[0] == 3 && s_pg.key.nlights == 1);
        CHECK(s_pg.key.specular == 1 && s_pg.key.separate == 1 && s_pg.key.two_side == 1);
        CHECK(s_pg.key.texgen[0][0] == 2 && s_pg.key.texgen[0][1] == 3
              && s_pg.key.texgen[0][2] == 0 && s_pg.key.texgen_inf == 1);
        CHECK(s_pg.key.texmat[1] == 1 && s_pg.key.texmat[0] == 0);
        CHECK((s_pg.streams & (1u << 1)) && (s_pg.streams & (1u << 2)));   /* weights, normal */
        nv2a_gpu_ffp_enable(0);
        m(0x17FC, 5); m(0x1810, 2u << 24); m(0x17FC, 0);
        CHECK(s_pg.calls == 1 && s_be.draws == 1);
        nv2a_gpu_ffp_enable(1);
        m(0x03C8, 0x2402);                            /* SET_TEXGEN_R: sphere map */
        m(0x17FC, 5); m(0x1810, 2u << 24); m(0x17FC, 0);
        CHECK(s_pg.calls == 1 && s_be.draws == 2);
        m(0x03C8, 0);
        m(0x17FC, 5); m(0x1810, 2u << 24); m(0x17FC, 0);
        CHECK(s_pg.calls == 2 && s_be.draws == 2);
#undef TRI
        m(0x0328, 0); m(0x0314, 0); m(0x03B8, 0); m(0x17C4, 0); m(0x0294, 0);
        m(0x03C0, 0); m(0x03C4, 0); m(0x09CC, 0); m(0x0424, 0);
        nv2a_backend_register(&s_backend);
    }

    /* Flat shading (XBA-120): every vertex of a primitive carries the colour
     * of its provoking vertex, last by default, first with
     * SET_PROVOKING_VERTEX 1; the batch is transformed on the CPU even for a
     * back end that runs the programs. The colours are told apart by blue. */
    {
        static const struct { uint32_t prim, n; uint8_t first[2], last[2]; } P[] = {
            { 5, 6, {0, 3}, {2, 5} },                 /* triangles */
            { 6, 4, {0, 1}, {2, 3} },                 /* strip */
            { 7, 4, {1, 2}, {2, 3} },                 /* fan */
            { 8, 4, {0, 0}, {3, 3} },                 /* quads: one colour per quad */
            { 9, 4, {0, 0}, {3, 3} },                 /* quad strip */
            { 10, 4, {0, 0}, {0, 0} },                /* polygon: always vertex 0 */
        };
        static const float M[16] = { 320, 0, 0, 320, 0, -240, 0, 240, 0, 0, 1, 0, 0, 0, 0, 1 };
        uint32_t p, k, pass;

        /* The tests above moved the arrays and the matrix. */
        for (i = 0; i < 16; i++)
            mf(0x0680 + 4 * i, M[i]);
        m(0x1E94, 0);
        for (i = 1; i < 16; i++)
            m(0x1760 + 4 * i, 0);
        m(0x1720, 0x2000); m(0x1760, 2 | (3 << 4) | (12 << 8));
        m(0x172C, 0x3000); m(0x176C, 0 | (4 << 4) | (4 << 8));
        for (i = 0; i < 6; i++) {
            putf(0x2000 + 12 * i, (i & 1) ? 0.5f : -0.5f);
            putf(0x2004 + 12 * i, (float)(i / 2) * 0.4f - 0.5f + ((i & 1) ? 0.1f : 0.0f));
            putf(0x2008 + 12 * i, 0);
            put32(0x3000 + 4 * i, 0xFF000010u + i);
        }
        nv2a_backend_register(&s_backend_pg);
        for (pass = 0; pass < 3; pass++) {
            m(0x037C, pass < 2 ? 0x1D00 : 0x1D01);    /* flat, flat, smooth */
            m(0x09FC, pass & 1);
            for (p = 0; p < sizeof P / sizeof P[0]; p++) {
                int calls = s_pg.calls, draws = s_be.draws;

                m(0x17FC, P[p].prim); m(0x1810, (P[p].n - 1) << 24); m(0x17FC, 0);
                if (pass == 2) {                      /* smooth: left to the GPU */
                    CHECK(s_pg.calls == calls + 1 && s_be.draws == draws);
                    continue;
                }
                CHECK(s_pg.calls == calls && s_be.draws == draws + 1 && s_be.count == 6);
                for (k = 0; k < 6; k++)
                    if (s_be.v[k].diffuse != 0xFF000010u + (pass ? P[p].first : P[p].last)[k / 3]) {
                        printf("FAIL flat prim %u provoking %s vertex %u: 0x%08X\n", P[p].prim,
                               pass ? "first" : "last", k, s_be.v[k].diffuse);
                        s_fail = 1;
                    }
            }
        }
        m(0x09FC, 0);
        nv2a_backend_register(&s_backend);
    }

    if (!s_fail)
        printf("nv2a fixed-function path through a back end: ok\n");
    return s_fail;
}
