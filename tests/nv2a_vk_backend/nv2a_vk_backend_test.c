/* The Vulkan render back end (src/gpu/nv2a_vk.c) against the OpenGL one, through the interface the executor calls: each
 * scene runs on both from the same guest memory, and what a title or the window would see (guest memory after a
 * synchronous present, the frames an asynchronous one hands over) must be the same bytes. The validation layer must
 * have nothing to say.
 *
 * TEST_CASE=none: no Vulkan driver: RECOMP_GPU=vulkan installs OpenGL. TEST_CASE=lost: the device is lost between two
 * frames: OpenGL is registered in its place and draws. TEST_PICTURES=dir writes every picture as <dir>/<gl|vk>-<n>.bmp.
 *
 * nv2a_vk_dev.c is included, not linked, to lose the device. */
#include "../../src/gpu/nv2a_vk_dev.c"
#include "nv2a_backend.h"
#include "nv2a_gpu.h"
#include "nv2a_vk.h"
#include "d3d/d3d8_swizzle.h"

#include <stdint.h>

#define MEM_BYTES (16u << 20)
static uint8_t *s_mem;
static int s_fail;

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); s_fail = 1; } } while (0)

/* What the back ends call. */
ptrdiff_t xbox_GetMemoryOffset(void) { return (ptrdiff_t)s_mem; }
const char *xbox_path_save_dir_utf8(void) { return NULL; }
void xbox_HostThreadFloat(const char *role) { (void)role; }
void recomp_host_cpus_untrack(void) {}
int nv2a_backend_decode_texture(const Nv2aTexture *tex, uint32_t *out) { (void)tex; (void)out; return 0; }
uint32_t nv2a_backend_texture_bytes(const Nv2aTexture *tex) { (void)tex; return 0; }
int nv2a_backend_texture_level(const Nv2aTexture *t, uint32_t l, Nv2aTexture *o) { (void)t; (void)l; (void)o; return 0; }

typedef int (*PresentFn)(const Nv2aPresentSurface *, int, Nv2aPresentSurface *);
static const Nv2aBackend *s_be;
static PresentFn s_present;
void nv2a_backend_register(const Nv2aBackend *b) { s_be = b; s_present = NULL; }
void nv2a_backend_register_with_present(const Nv2aBackend *b, PresentFn p) { s_be = b; s_present = p; }

/* ---- pictures -------------------------------------------------------------- */

typedef struct {
    const char *name;
    uint32_t w, h;
    uint32_t *px;                       /* 0xAARRGGBB */
} Picture;
#define MAX_PICTURES 256
static Picture s_pic[2][MAX_PICTURES];
static uint32_t s_npic[2];
static int s_side;                      /* 0 OpenGL, 1 Vulkan */

static uint32_t *picture(const char *name, uint32_t w, uint32_t h)
{
    Picture *p = &s_pic[s_side][s_npic[s_side]];

    if (s_npic[s_side] == MAX_PICTURES) {
        fprintf(stderr, "too many pictures\n");
        exit(1);
    }
    s_npic[s_side]++;
    p->name = name;
    p->w = w;
    p->h = h;
    return p->px = (uint32_t *)calloc((size_t)w * h + 1, 4);
}

static void bmp(const Picture *p, const char *path)
{
    uint32_t row = (p->w * 3 + 3) & ~3u, size = 54 + row * p->h, x, y, v;
    uint8_t hdr[54] = { 'B', 'M' }, *line = (uint8_t *)calloc(1, row);
    FILE *f = fopen(path, "wb");

    if (f && line) {
        memcpy(hdr + 2, &size, 4);
        hdr[10] = 54; hdr[14] = 40; hdr[26] = 1; hdr[28] = 24;
        memcpy(hdr + 18, &p->w, 4);
        memcpy(hdr + 22, &p->h, 4);
        fwrite(hdr, 1, 54, f);
        for (y = p->h; y-- > 0; ) {
            for (x = 0; x < p->w; x++) {
                v = p->px[(size_t)y * p->w + x];
                memcpy(line + x * 3, &v, 3);
            }
            fwrite(line, 1, row, f);
        }
    }
    if (f) fclose(f);
    free(line);
}

/* ---- the executor's side --------------------------------------------------- */

static Nv2aRenderState s_rs;

static Nv2aSurface surf(uint32_t va, uint32_t w, uint32_t h, uint32_t pitch, uint32_t bpp, uint32_t format)
{
    Nv2aSurface s;

    memset(&s, 0, sizeof s);
    s.color_va = va;
    s.width = w;
    s.height = h;
    s.pitch = pitch;
    s.bytes_per_pixel = bpp;
    s.aa_sx = s.aa_sy = 1;
    s.format = format;
    s.color_valid = 1;
    return s;
}

static Nv2aSurface clip(Nv2aSurface s, uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    s.clip_x = x;
    s.clip_y = y;
    s.width = w;
    s.height = h;
    return s;
}

static void clear(Nv2aSurface s, uint32_t flags, uint32_t argb, uint32_t zs)
{
    s_be->clear(&s, &s_rs, flags, argb, zs);
}

static void box(Nv2aSurface s, uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t argb)
{
    clear(clip(s, x, y, w, h), 0xF0, argb, 0);
}

static Nv2aPresentSurface shown(const Nv2aSurface *s)
{
    Nv2aPresentSurface p;

    memset(&p, 0, sizeof p);
    p.va = s->color_va;
    p.pitch = s->pitch;
    p.bpp = s->bytes_per_pixel;
    p.format = s->format;
    p.x = s->clip_x;
    p.y = s->clip_y;
    p.w = s->width;
    p.h = s->height;
    return p;
}

/* Guest bytes as a picture: 32-bit words as they are, 16-bit ones as such. */
static void keep_guest(const char *name, uint32_t va, uint32_t w, uint32_t h, uint32_t pitch, uint32_t bpp)
{
    uint32_t *o = picture(name, w, h), x, y;

    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++)
            memcpy(&o[(size_t)y * w + x], s_mem + va + (size_t)y * pitch + x * bpp, bpp);
}

/* The surface back in guest memory, now. */
static void keep(const char *name, const Nv2aSurface *s)
{
    Nv2aPresentSurface now = shown(s), ready;

    CHECK(s_present(&now, 1, &ready) == 1 && ready.va == s->color_va && !ready.host_px);
    keep_guest(name, s->color_va, s->clip_x + s->width, s->clip_y + s->height, s->pitch, s->bytes_per_pixel);
    s_be->flip();
}

/* A flip as a game's: whatever comes out, a frame behind or not. */
static void show(const char *name, const Nv2aSurface *s)
{
    Nv2aPresentSurface now = shown(s), ready;
    uint32_t x, y;

    memset(&ready, 0, sizeof ready);
    if (!s_present(&now, 0, &ready)) {
        (void)picture("(nothing new)", 0, 0);
    } else if (ready.host_px) {
        uint32_t *o = picture(name, ready.host_w, ready.host_h);
        for (y = 0; y < ready.host_h; y++)
            for (x = 0; x < ready.host_w; x++) {
                const uint8_t *p = (const uint8_t *)ready.host_px + (size_t)y * ready.host_pitch + x * 4u;
                int rgba = ready.host_format == NV2A_HOST_FORMAT_RGBX8888;
                o[(size_t)y * ready.host_w + x] = (uint32_t)p[rgba ? 0 : 2] << 16 | (uint32_t)p[1] << 8
                                                | p[rgba ? 2 : 0];
            }
    } else {
        keep_guest(name, ready.va, ready.w, ready.h, ready.pitch, ready.bpp);
    }
    s_be->flip();
}

/* ---- scenes ---------------------------------------------------------------- */

/* Something in memory before the GPU draws. */
static void pattern(uint32_t va, uint32_t bytes)
{
    uint32_t i, v = 0x12345678u;

    for (i = 0; i < bytes; i += 4) {
        v = v * 1664525u + 1013904223u;
        memcpy(s_mem + va + i, &v, 4);
    }
}

static void put32(uint32_t va, uint32_t v) { memcpy(s_mem + va, &v, 4); }

static void scene_picture(void)
{
    static const uint32_t bars[8] = { 0xFFFFFFFF, 0xFFFFFF00, 0xFF00FFFF, 0xFF00FF00,
                                      0xFFFF00FF, 0xFFFF0000, 0xFF0000FF, 0xFF101010 };
    Nv2aSurface s = surf(0x100000, 640, 480, 2560, 4, 0x0128);
    uint32_t i, f;

    s_rs.zeta_va = 0x300000;
    for (f = 0; f < 4; f++) {
        clear(s, 0xF3, 0xFF203040u, 0xFFFFFF00u);
        for (i = 0; i < 8; i++)
            box(s, i * 80, 0, 80, 240, bars[i]);
        for (i = 0; i < 15; i++)        /* a few channels only, over the bars */
            clear(clip(s, 20 + i * 40, 200, 30, 60), (i + 1) << 4, 0x80808080u, 0);
        for (i = 0; i < 64; i++)
            box(s, i * 10, 280, 10, 60, 0xFF000000u | i * 4 << 16 | i * 4 << 8 | i * 4);
        box(s, 100 + f * 40, 360, 80, 80, 0xFFFF8000u);
        show("picture, as shown", &s);
    }
    keep("picture", &s);
    s_rs.zeta_va = 0;
}

static void scene_formats(void)
{
    static const uint32_t formats[4] = { 0x0121, 0x0122, 0x0123, 0x0124 };   /* Z1R5G5B5, O1R5G5B5, R5G6B5, X8R8G8B8 */
    uint32_t i, k;

    for (i = 0; i < 4; i++) {
        uint32_t bpp = i < 3 ? 2 : 4;
        Nv2aSurface s = surf(0x100000 + i * 0x40000, 61, 47, 64 * bpp + (i == 2 ? 16 : 0), bpp, formats[i]);
        uint32_t corner = 0, was = 0, at = s.color_va + 44 * s.pitch + 2 * bpp;
        pattern(s.color_va, s.pitch * 48);
        memcpy(&was, s_mem + at, bpp);
        box(s, 5, 6, 20, 9, 0xFFFF8040u);          /* the rest is what memory held */
        for (k = 1; k < 16; k++)
            clear(clip(s, k * 3, 20, 3, 20), k << 4, 0x30C060A0u, 0);
        keep("a format, over a CPU picture", &s);
        /* Below everything drawn: still the title's (the X bit is the format's, not kept). */
        memcpy(&corner, s_mem + at, bpp);
        CHECK(i < 2 ? !((corner ^ was) & 0x7FFF) : corner == was);
        clear(s, 0xF0, 0x7F123456u, 0);
        keep("a format, cleared", &s);
    }
}

static void scene_swizzled(void)
{
    static const uint32_t size[4][2] = { { 5, 5 }, { 6, 4 }, { 3, 6 }, { 8, 8 } };
    uint32_t i, bpp;

    for (i = 0; i < 4; i++)
        for (bpp = 2; bpp <= 4; bpp += 2) {
            uint32_t w = 1u << size[i][0], h = 1u << size[i][1];
            Nv2aSurface s = surf(0x100000, w, h, w * bpp, bpp,
                                 (bpp == 2 ? 0x0203u : 0x0208u) | size[i][0] << 16 | size[i][1] << 24);
            pattern(s.color_va, w * h * bpp);
            box(s, 1, 2, w / 2, h / 2, 0xFF3070F0u);
            keep("swizzled", &s);
            s_be->state(NV2A_BACKEND_STATE_DROP);
        }
}

static void scene_cpu_writes(void)
{
    Nv2aSurface s = surf(0x100000, 160, 120, 704, 4, 0x0128);
    uint32_t x, y;

    clear(s, 0xF0, 0xFFFF0000u, 0);
    keep("cleared", &s);
    for (y = 10; y < 20; y++)           /* a rectangle, on a surface read back */
        for (x = 5; x < 50; x++)
            put32(s.color_va + y * s.pitch + x * 4, 0xFF0000FFu);
    box(s, 100, 0, 10, 120, 0xFF00FF00u);
    keep("a CPU rectangle, then a clear", &s);
    box(s, 0, 60, 160, 10, 0xFFFFFF00u);
    for (y = 0; y < 120; y += 7)        /* scattered pixels, on one the GPU holds */
        for (x = y % 5; x < 160; x += 11)
            put32(s.color_va + y * s.pitch + x * 4, 0xFF00FFFFu ^ x);
    keep("CPU pixels over the GPU's", &s);
    box(s, 0, 80, 160, 10, 0xFFFFFFFFu);
    for (y = 0; y < 120; y++)           /* more runs than go up one by one */
        for (x = y & 1; x < 160; x += 2)
            put32(s.color_va + y * s.pitch + x * 4, 0xFF808000u + y);
    keep("a CPU chequerboard", &s);
    for (y = 0; y < 120; y++)
        for (x = 0; x < 160; x++)
            put32(s.color_va + y * s.pitch + x * 4, 0xFF000000u | x << 8 | y);
    show("a whole CPU frame", &s);
    show("a whole CPU frame", &s);
    show("a whole CPU frame", &s);
    put32(s.color_va + 162 * 4, 0x11111111u);      /* between the rows: nobody's pixel */
    keep("a CPU write between the rows", &s);
}

static void scene_layouts(void)
{
    Nv2aSurface z = surf(0x100000, 64, 64, 256, 4, 0x0208 | 6u << 16 | 6u << 24);
    Nv2aSurface l = surf(0x100000, 64, 64, 256, 4, 0x0128);
    Nv2aSurface big = surf(0x100000, 128, 100, 512, 4, 0x0128);
    Nv2aSurface half = surf(0x100000, 64, 64, 128, 2, 0x0123);
    Nv2aSurface tall = surf(0x100000, 64, 200, 256, 4, 0x0128);

    pattern(z.color_va, 0x20000);
    clear(z, 0xF0, 0xFF4060A0u, 0);
    box(z, 8, 8, 16, 16, 0xFFFFFFFFu);
    keep("swizzled", &z);
    box(l, 30, 30, 8, 30, 0xFF00FF00u);
    keep("then linear", &l);
    box(big, 100, 50, 28, 50, 0xFFFF00FFu);
    keep("then bigger", &big);
    box(half, 0, 0, 32, 32, 0xFFFF0000u);
    keep("then 16-bit", &half);
    box(tall, 0, 150, 64, 50, 0xFF0000FFu);
    keep("then taller", &tall);
}

static void scene_many(void)
{
    uint32_t i;

    for (i = 0; i < 40; i++) {          /* more surfaces than are held */
        Nv2aSurface s = surf(0x100000 + i * 0x4000, 32, 32, 128, 4, 0x0128);
        box(s, i % 16, i % 8, 16, 16, 0xFF000000u | i * 6 << 16 | (255 - i));
        s_be->flip();
    }
    s_be->state(NV2A_BACKEND_STATE_FLUSH);
    keep_guest("forty surfaces", 0x100000, 32, 40 * 128, 128, 4);
}

static void scene_antialiased(void)
{
    static const uint32_t mode[3][3] = { { 0x1128, 2, 1 }, { 0x2128, 2, 2 }, { 0x0128, 1, 1 } };
    uint32_t i, k;

    for (i = 0; i < 3; i++) {
        uint32_t sx = mode[i][1], sy = mode[i][2];
        Nv2aSurface s = surf(0x100000, 640 * sx, 480 * sy, 2560 * sx, 4, mode[i][0]);
        s.aa_sx = sx;
        s.aa_sy = sy;
        clear(s, 0xF0, 0xFF402010u, 0);
        for (k = 0; k < 40; k++)
            box(s, k * 31 % 600, k * 17 % 440, 1 + k, 1 + k / 2, 0xFF000000u | k * 0x061206u);
        for (k = 0; k < 3; k++)
            show("an anti-aliased frame", &s);
        s_be->state(NV2A_BACKEND_STATE_DROP);
    }
}

static void scene_depth(void)
{
    Nv2aSurface s = surf(0x100000, 320, 240, 1280, 4, 0x0128), z = s, big = surf(0x200000, 800, 600, 3200, 4, 0x0128);

    /* Every way a depth surface is cleared; what it holds shows once triangles are drawn. */
    s_rs.zeta_va = 0x300000;
    clear(s, 0xF3, 0xFF000040u, 0xFFFFFF01u);
    clear(clip(s, 10, 10, 50, 50), 0x01, 0, 0x80000000u);
    clear(clip(s, 20, 20, 50, 50), 0x02, 0, 0x00000055u);
    clear(clip(s, 30, 30, 50, 50), 0xF3, 0xFF00FF00u, 0x12345678u);
    z.color_valid = 0;
    clear(z, 0x03, 0, 0xFFFFFF00u);
    clear(clip(z, 0, 0, 100, 10), 0x01, 0, 0);
    z.format = 0x0118;                  /* Z16 */
    clear(z, 0x01, 0, 0xFFFF);
    clear(big, 0xF3, 0xFF0000FFu, 0xFFFFFF00u);    /* a bigger one at the same address */
    box(s, 0, 0, 5, 5, 0xFFFFFFFFu);
    keep("over a depth surface", &s);
    keep("a bigger one", &big);
    s_rs.zeta_va = 0;
}

static void scene_state(void)
{
    Nv2aSurface s = surf(0x100000, 64, 32, 256, 4, 0x0128);
    static uint8_t saved[256 * 32];

    clear(s, 0xF0, 0xFF112233u, 0);
    box(s, 0, 0, 10, 10, 0xFFFF0000u);
    s_be->state(NV2A_BACKEND_STATE_FLUSH);
    memcpy(saved, s_mem + s.color_va, sizeof saved);
    box(s, 0, 0, 64, 20, 0xFF00FF00u);
    s_be->flip();
    memcpy(s_mem + s.color_va, saved, sizeof saved);
    s_be->state(NV2A_BACKEND_STATE_DROP);
    box(s, 30, 10, 10, 10, 0xFF0000FFu);
    keep("after a load", &s);
}

static const struct { const char *name; void (*run)(void); } scenes[] = {
    { "a picture made of clears", scene_picture }, { "surface formats", scene_formats },
    { "swizzled surfaces", scene_swizzled }, { "guest CPU writes", scene_cpu_writes },
    { "one address, several layouts", scene_layouts }, { "forty surfaces", scene_many },
    { "anti-aliased frames", scene_antialiased }, { "depth surfaces", scene_depth },
    { "save states", scene_state } };
#define SCENES (sizeof scenes / sizeof scenes[0])

static void run_scene(uint32_t i)
{
    memset(s_mem, 0, MEM_BYTES);
    memset(&s_rs, 0, sizeof s_rs);
    s_rs.color_mask = 0x01010101u;
    s_be->state(NV2A_BACKEND_STATE_DROP);
    scenes[i].run();
}

static int skip(const char *why)
{
    const char *need = getenv("XBR_NEED_VULKAN");

    printf("%s\n", why);
    return need && strcmp(need, "1") == 0 ? 1 : 77;
}

int main(void)
{
    const char *which = getenv("TEST_CASE"), *dir = getenv("TEST_PICTURES");
    uint32_t first[SCENES + 1], i, k;
    Nv2aSurface s = surf(0x100000, 64, 32, 256, 4, 0x0128);

    s_mem = (uint8_t *)calloc(1, MEM_BYTES);
    s_rs.color_mask = 0x01010101u;
    if (getenv("TEST_WINDOW"))
        nv2a_gpu_set_display_size(1280, 960);

    if (which) {
        int lost = strcmp(which, "lost") == 0;
        setenv("RECOMP_GPU", "vulkan", 1);
        CHECK(nv2a_gpu_install_from_env() == 1);
        if (lost && !vk.device)
            return skip("no Vulkan device");
        CHECK(!vk.device == !lost);
        clear(s, 0xF0, 0xFF010203u, 0);
        if (!s_be)
            return skip("no GL context");
        if (lost) {
            s_dead = 1;
            clear(s, 0xF0, 0xFF040506u, 0);        /* harmless on a lost device */
            s_be->flip();
            CHECK(s_be != NULL && !vk.device);
        }
        CHECK(strcmp(getenv("RECOMP_GPU"), "1") == 0);
        clear(s, 0xF0, 0xFF778899u, 0);
        keep("drawn by OpenGL", &s);
        CHECK(s_pic[0][0].px[5] == 0xFF778899u);
        printf("%s: OpenGL took over%s\n", which, s_fail ? ": FAILED" : "");
        return s_fail;
    }

    for (s_side = 0; s_side < 2; s_side++) {
        setenv("RECOMP_GPU", s_side ? "vulkan" : "1", 1);
        if (!nv2a_gpu_install_from_env() || (s_side && !vk.device))
            return skip("no Vulkan device");
        clear(s, 0xF0, 0, 0);
        if (!s_be)
            return skip("no GL context");
        for (i = 0; i < SCENES; i++) {
            first[i] = s_npic[s_side];
            run_scene(i);
        }
        first[SCENES] = s_npic[s_side];
    }
    CHECK(s_npic[0] == s_npic[1]);
    for (i = 0; i < SCENES; i++) {
        uint32_t bad = 0, worst = 0, total = 0;
        for (k = first[i]; k < first[i + 1]; k++) {
            const Picture *a = &s_pic[0][k], *b = &s_pic[1][k];
            size_t n = (size_t)a->w * a->h, p;
            uint32_t wrong = 0;
            if (a->w != b->w || a->h != b->h) {
                fprintf(stderr, "FAIL %s, picture %u \"%s\": %ux%u with OpenGL, \"%s\" %ux%u with Vulkan\n",
                        scenes[i].name, k - first[i], a->name, a->w, a->h, b->name, b->w, b->h);
                s_fail = 1;
                continue;
            }
            for (p = 0; p < n; p++)
                if (a->px[p] != b->px[p]) {
                    int c;
                    if (!wrong++)
                        fprintf(stderr, "  %s, picture %u \"%s\": first at %zu,%zu: 0x%08X with OpenGL,"
                                        " 0x%08X with Vulkan\n", scenes[i].name, k - first[i], a->name,
                                p % a->w, p / a->w, a->px[p], b->px[p]);
                    for (c = 0; c < 32; c += 8) {
                        int d = abs((int)(a->px[p] >> c & 0xFF) - (int)(b->px[p] >> c & 0xFF));
                        if ((uint32_t)d > worst)
                            worst = (uint32_t)d;
                    }
                }
            bad += wrong;
            total += (uint32_t)n;
            if (dir) {
                char path[512];
                snprintf(path, sizeof path, "%s/gl-%03u.bmp", dir, k);
                bmp(a, path);
                snprintf(path, sizeof path, "%s/vk-%03u.bmp", dir, k);
                bmp(b, path);
            }
        }
        printf("%-30s %2u pictures, %8u pixels: %u differ (by %u at most)\n", scenes[i].name,
               first[i + 1] - first[i], total, bad, worst);
        CHECK(bad == 0);
    }
    printf("validation: %d errors%s\n", nv_vk_errors(), nv_vk_errors() < 0 ? " (layer not installed)" : "");
    CHECK(nv_vk_errors() <= 0);
    if (getenv("XBR_NEED_VULKAN"))
        CHECK(nv_vk_errors() == 0);
    nv2a_vk_uninstall();
    printf("%s\n", s_fail ? "FAILED" : "ok");
    return s_fail;
}
