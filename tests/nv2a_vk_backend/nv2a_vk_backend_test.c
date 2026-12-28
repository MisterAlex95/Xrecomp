/* The Vulkan render back end (src/gpu/nv2a_vk.c) against the OpenGL one, through the interface the executor calls: each
 * scene runs on both from the same guest memory, and what a title or the window would see (guest memory after a
 * synchronous present, the frames an asynchronous one hands over) must be the same bytes. The validation layer must
 * have nothing to say.
 *
 * TEST_CASE=none: no Vulkan driver: RECOMP_GPU=vulkan installs OpenGL. TEST_CASE=lost: the device is lost between two
 * frames: OpenGL is registered in its place and draws. TEST_CASE=kept: shaders and pipelines from one run to the next. TEST_WINDOW=1: frames for a window, as pixels;
 * TEST_WINDOW=images: as images the window's OpenGL context draws. TEST_PICTURES=dir writes every picture as <dir>/<gl|vk>-<n>.bmp.
 *
 * Most scenes are batches drawn at random from a fixed seed, a picture every few: textures of every format, combiners,
 * stage modes, blending, depth, stencil, culling, points, lines, targets sampled. There a few pixels of a picture may
 * differ (FAR_PIXELS): OpenGL maps depth and rows to -1..1 and back where Vulkan maps to 0..1, so a corner can round to
 * the next 1/256 of a pixel, which moves the odd edge pixel or nearest texel. Anything wrong with a state or a shader
 * changes hundreds. TEST_EACH=1 keeps a picture a batch and says what each batch is, to find the one that differs;
 * TEST_BLANK=1 or 2 makes Vulkan's pictures, or both sides', white before they are compared: every scene must then fail.
 * TEST_SCENE=9-12,17 runs those scenes; TEST_TIMES=n draws n times the batches.
 *
 * vk/host_vk_dev.c is included, not linked, to lose the device. The executor is linked for its texture decoder; the back
 * ends register here, not there (CMakeLists.txt). */
#include "../../src/vk/host_vk_dev.c"
#include "nv2a_backend.h"
#include "nv2a_gpu.h"
#include "nv2a_vk.h"
#include "platform/host_hash.h"
#include "nv2a_vk_pipe.h"
#include "platform/host_measure.h"
#include "d3d/d3d8_swizzle.h"
#include "video/fb_gpu_frame.h"
#if defined(__linux__) && !defined(__ANDROID__)
#include <epoxy/egl.h>
#include <epoxy/gl.h>
#define IMAGES 1
#endif

#include <stdint.h>
#include <time.h>
#include <unistd.h>

#define MEM_BYTES (16u << 20)
static uint8_t *s_mem;
static int s_fail;

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); s_fail = 1; } } while (0)

/* What the back ends call. */
ptrdiff_t xbox_GetMemoryOffset(void) { return (ptrdiff_t)s_mem; }
const char *xbox_path_save_dir_utf8(void) { return getenv("TEST_SAVE_DIR"); }
void xbox_HostThreadFloat(const char *role) { (void)role; }
/* What the executor would call. */
uint32_t g_xbox_image_lo, g_xbox_image_hi, g_xbox_stack_base, g_xbox_stack_size;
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
int xbox_FramebufferWindowPresentHost(const void *px, uint32_t w, uint32_t h, uint32_t pitch, uint32_t format)
{ (void)px; (void)w; (void)h; (void)pitch; (void)format; return 0; }
void xbox_Nv2aFrameCounterFlip(void) {}
int nv2a_pb_scan_in_call(void) { return 0; }
uint32_t xbox_VblankCount(void) { return 0; }
uint64_t xbox_HostNowNs(void) { return 0; }
void xbox_HostSleepNs(uint64_t ns) { (void)ns; }
uint32_t xbox_Nv2aFrameCountersOwned(void) { return 0; }
volatile uint32_t *xbox_Nv2aRegPtr(uint32_t offset) { (void)offset; return NULL; }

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
#define MAX_PICTURES 4096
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

#ifdef IMAGES
/* The window's side of a zero-copy frame (fb_present_sdl.c), on this thread: its context is another one than the back
 * end's, in whose share group OpenGL's is. */
static EGLDisplay s_dpy;
static EGLContext s_win;
static uint32_t s_images;
static int wanted(void) { return 1; }

static int window_make(void)
{
    static const EGLint at[] = { EGL_CONTEXT_MAJOR_VERSION, 3, EGL_NONE };
    static const EGLint want[] = { EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_NONE };
    EGLConfig c;
    EGLint n = 0;

    s_dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    return eglInitialize(s_dpy, NULL, NULL) && eglBindAPI(EGL_OPENGL_ES_API)
        && eglChooseConfig(s_dpy, want, &c, 1, &n) && n
        && (s_win = eglCreateContext(s_dpy, c, EGL_NO_CONTEXT, at)) != EGL_NO_CONTEXT
        && eglMakeCurrent(s_dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, s_win) && nv2a_gpu_present_share(wanted, NULL);
}

static void image_show(const char *name, const XboxFbGpuFrame *f)
{
    static void *drawn[XBOX_FB_GPU_SLOTS];      /* OpenGL's: as the window hands them back */
    uint32_t *o = picture(name, f->w, f->h), pitch, format, x, y;
    int slot = (int)(s_images++ % XBOX_FB_GPU_SLOTS);
    EGLContext own = eglGetCurrentContext();
    GLuint tex = 0, fbo = 0;
    void *made = NULL;
    const uint8_t *px;
    size_t i, off = 0, n = (size_t)f->w * f->h;

    if (f->put)
        CHECK(f->put(f, slot) == 1);
    else
        tex = f->render(f, slot, drawn[slot], &made);
    eglMakeCurrent(s_dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, s_win);
    if (f->put)
        tex = f->texture(slot);
    CHECK(tex != 0);
    if (made) {
        glClientWaitSync((GLsync)made, 0, 1000000000ull);
        glDeleteSync((GLsync)made);
    }
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    glReadPixels(0, 0, (GLsizei)f->w, (GLsizei)f->h, GL_RGBA, GL_UNSIGNED_BYTE, o);
    glDeleteFramebuffers(1, &fbo);
    CHECK(glGetError() == GL_NO_ERROR);
    if (f->put)
        f->drawn(slot);
    else {
        drawn[slot] = (void *)glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
        glFlush();
    }
    eglMakeCurrent(s_dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, own);
    for (i = 0; i < n; i++) {
        const uint8_t *p = (const uint8_t *)&o[i];
        o[i] = (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2];
    }
    /* A window that needs the pixels after all gets the same picture. */
    px = (const uint8_t *)f->pixels(f, &pitch, &format);
    CHECK(px != NULL);
    for (y = 0; px && y < f->h; y++)
        for (x = 0; x < f->w; x++) {
            const uint8_t *p = px + (size_t)y * pitch + x * 4u;
            int r = format == NV2A_HOST_FORMAT_RGBX8888 ? 0 : 2;
            off += ((uint32_t)p[r] << 16 | (uint32_t)p[1] << 8 | p[2 - r]) != o[(size_t)y * f->w + x];
        }
    CHECK(off == 0);
}
#endif

/* A flip as a game's: whatever comes out, a frame behind or not. */
static void show(const char *name, const Nv2aSurface *s)
{
    Nv2aPresentSurface now = shown(s), ready;
    uint32_t x, y;

    memset(&ready, 0, sizeof ready);
    if (!s_present(&now, 0, &ready)) {
        (void)picture("(nothing new)", 0, 0);
#ifdef IMAGES
    } else if (ready.host_format == NV2A_HOST_FORMAT_GPU && ready.host_px) {
        image_show(name, (const XboxFbGpuFrame *)ready.host_px);
#endif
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

/* ---- batches at random ------------------------------------------------------ */

static uint32_t s_seed;
static int s_each, s_batches, s_declined[2], s_times = 1;

static uint32_t rnd(uint32_t n)
{
    s_seed = s_seed * 1664525u + 1013904223u;
    return (uint32_t)(((uint64_t)(s_seed >> 8) * n) >> 24);
}

static float rndf(float lo, float hi) { return lo + (hi - lo) * (float)rnd(4097) / 4096.0f; }
/* C leaves the order of an expression's operands, and of a call's arguments, to the compiler (clang and gcc differ), so
 * two numbers drawn in one make another scene of the same seed: one statement each. Where a call's arguments were drawn
 * the last goes first, as gcc did: the scenes are those the counts of one-colour pictures were made for. */
static uint32_t rnd32(void)
{
    uint32_t high = rnd(0x10000);

    return high << 16 | rnd(0x10000);
}
/* n numbers below `below`, `step` bits apart, the first one lowest. */
static uint32_t rnd_fields(uint32_t n, uint32_t below, uint32_t step)
{
    uint32_t i, v = 0;

    for (i = 0; i < n; i++)
        v |= rnd(below) << i * step;
    return v;
}
#define PICK(a) ((a)[rnd(sizeof(a) / sizeof(a)[0])])

/* What a batch may have. */
enum { R_BLEND = 1, R_DEPTH = 2, R_STENCIL = 4, R_TEX = 8, R_RC = 16, R_MODES = 32, R_CULL = 64, R_POINTS = 128,
       R_ALPHA = 256, R_CLIP = 512, R_OFFSET = 1024, R_MASK = 2048, R_LINES = 4096, R_MIPS = 8192, R_NEAREST = 16384 };

#define TEXS 24
#define TEX_VA 0x800000u
#define TEX_STEP 0x18000u
static Nv2aTexture s_texs[TEXS];

/* A texture of any format the decoder reads, over random bytes. */
static Nv2aTexture rnd_texture(uint32_t va, uint32_t flags)
{
    static const uint32_t swz[] = { 0x00, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x0B, 0x0C, 0x0E, 0x0F, 0x19, 0x1A,
                                    0x3A, 0x3B, 0x3C };
    static const uint32_t lin[] = { 0x10, 0x11, 0x12, 0x1E, 0x1C, 0x1D, 0x24, 0x3F };
    static const uint32_t wraps[] = { 1, 2, 3, 4 };
    Nv2aTexture t;
    uint32_t i, v;

    memset(&t, 0, sizeof t);
    t.offset = va;
    t.addr_u = PICK(wraps);
    t.addr_v = PICK(wraps);
    t.addr_p = PICK(wraps);
    t.levels = 1;
    if (rnd(3)) {
        t.color = PICK(swz);
        t.width = 1u << (2 + rnd(5));
        t.height = 1u << (2 + rnd(5));
        t.pitch = t.width * 4;
        if (rnd(6) == 0) {
            t.cube = 1;
            t.height = t.width;
        } else if (rnd(6) == 0 && (t.color < 0x0B || t.color > 0x0F)) {
            t.width = t.height = 16;
            t.depth = 8;
        }
        if (flags & R_MIPS)
            for (t.levels = 1; (t.width | t.height | t.depth) >> t.levels; )
                t.levels++;
        t.palette = t.color == 0x0B ? TEX_VA - 0x1000 : 0;
    } else {
        t.color = PICK(lin);
        t.width = 5 + rnd(60);
        t.height = 5 + rnd(60);
        t.pitch = 256 + 64 * rnd(3);
    }
    t.filter = (1 + rnd(2)) << 24;
    t.filter |= (1 + rnd(flags & R_MIPS ? 6 : 2)) << 16;
    if (flags & R_NEAREST)
        t.filter = 1u << 24 | 1u << 16;
    if (flags & R_MIPS) {
        t.filter |= (rnd(0x400) - 0x200u) & 0x1FFF;
        t.control0 = rnd(3) << 26;
        t.control0 |= (3 + rnd(5)) << 14;
    }
    if (rnd(4) == 0)
        t.filter |= rnd(16) << 28;                  /* signed channels */
    t.border_color = rnd(2);
    t.border = rnd(2) ? rnd32() : rnd(2) ? 0xFF000000u : 0;
    v = rnd32();
    for (i = 0; i < TEX_STEP; i += 4) {             /* texels near one another, bar one bit in a while */
        v += 0x00010203u;
        if (rnd(8) == 0)
            v ^= 1u << rnd(32);
        put32(va + i, v);
    }
    return t;
}

static void rnd_textures(uint32_t flags)
{
    uint32_t i;

    pattern(TEX_VA - 0x1000, 0x1000);               /* the palette */
    for (i = 0; i < TEXS; i++)
        s_texs[i] = rnd_texture(TEX_VA + i * TEX_STEP, flags);
}

static uint32_t rc_in(void)                         /* a combiner input: a register and a mapping */
{
    static const uint8_t reg[] = { 0, 1, 2, 3, 4, 5, 8, 9, 10, 11, 12, 13 };
    uint32_t v = PICK(reg);

    v |= rnd(2) << 4;
    return v | rnd(8) << 5;
}
static uint32_t rc_ins(void)
{
    uint32_t i, v = 0;

    for (i = 0; i < 4; i++)
        v = v << 8 | rc_in();
    return v;
}
static uint32_t rc_out(int rgb)
{
    static const uint8_t reg[] = { 0, 4, 5, 8, 9, 10, 11, 12, 13 };
    static const uint8_t map[] = { 0, 8, 0x10, 0x18, 0x20, 0x30 };
    uint32_t a = PICK(reg), b = PICK(reg), c = PICK(reg), op = PICK(map);
    if (b == a) b = 0;                              /* two writes to one register: the last wins, not tested */
    if (c == a || c == b) c = 0;
    op |= rnd(2) << 2;
    if (rgb) {
        op |= rnd_fields(2, 2, 1);
        op |= rnd_fields(2, 2, 1) << 6;
    }
    return a << 4 | b | c << 8 | op << 12;
}

static void rnd_combiners(Nv2aCombiner *rc, int any)
{
    uint32_t i, n = any ? 1 + rnd(8) : 1;

    memset(rc, 0, sizeof *rc);
    rc->control = n | rnd_fields(3, 2, 4) << 8;
    if (!any) {                                     /* diffuse times the textures that are on */
        rc->color_icw[0] = 0x08040000u | 0x00000000u;
        rc->alpha_icw[0] = 0x18140000u;
        rc->color_ocw[0] = rc->alpha_ocw[0] = 0x000000C0u;
        return;
    }
    for (i = 0; i < n; i++) {
        rc->color_icw[i] = rc_ins();
        rc->alpha_icw[i] = rc_ins();
        rc->color_ocw[i] = rc_out(1);
        rc->alpha_ocw[i] = rc_out(0);
    }
    /* r0 has something at the end */
    rc->color_ocw[n - 1] = (rc->color_ocw[n - 1] & ~0xFFFu) | 0xC00;
    rc->alpha_ocw[n - 1] = (rc->alpha_ocw[n - 1] & ~0xFFFu) | 0xC00;
    for (i = 0; i < 8; i++) {
        rc->factor0[i] = rnd32();
        rc->factor1[i] = rnd32();
    }
    if (rnd(2)) {
        rc->final0 = rc_ins();
        rc->final1 = rc_ins();
    }
    rc->final_c0 = rnd32();
    rc->final_c1 = rnd32();
}

static const uint32_t funcs[] = { 0x200, 0x201, 0x202, 0x203, 0x204, 0x205, 0x206, 0x207 };

static void rnd_state(Nv2aRenderState *r, uint32_t flags)
{
    static const uint32_t factors[] = { 0, 1, 0x300, 0x301, 0x302, 0x303, 0x304, 0x305, 0x306, 0x307, 0x308,
                                        0x8001, 0x8002, 0x8003, 0x8004 };
    static const uint32_t eqs[] = { 0x8006, 0x8006, 0x8007, 0x8008, 0x800A, 0x800B };
    static const uint32_t ops[] = { 0x1E00, 0, 0x1E01, 0x1E02, 0x1E03, 0x150A, 0x8507, 0x8508 };
    static const uint32_t faces[] = { 0x404, 0x405, 0x408 };
    uint32_t zeta = r->zeta_va;

    memset(r, 0, sizeof *r);
    r->zeta_va = zeta;
    r->color_mask = 0x01010101u;
    if ((flags & R_MASK) && rnd(3) == 0)
        r->color_mask = rnd_fields(4, 2, 8);
    if (flags & R_BLEND && rnd(4)) {
        r->blend_enable = 1;
        r->blend_src = PICK(factors);
        r->blend_dst = PICK(factors);
        r->blend_eq = PICK(eqs);
        r->blend_color = rnd32();
    }
    if (flags & R_ALPHA && rnd(2)) {
        r->alpha_test_enable = 1;
        r->alpha_func = PICK(funcs);
        r->alpha_ref = rnd(256);
    }
    if (flags & R_DEPTH) {
        r->depth_test_enable = rnd(4) != 0;
        r->depth_write = rnd(3) != 0;
        r->depth_func = rnd(2) ? 0x203 : PICK(funcs);
    }
    if (flags & R_STENCIL && rnd(3)) {
        r->stencil_enable = 1;
        r->stencil_func = rnd(2) ? 0x207 : PICK(funcs);
        r->stencil_ref = rnd(256);
        r->stencil_func_mask = rnd(2) ? 0xFF : rnd(256);
        r->stencil_write_mask = rnd(2) ? 0xFF : rnd(256);
        r->stencil_fail = PICK(ops);
        r->stencil_zfail = PICK(ops);
        r->stencil_zpass = PICK(ops);
    }
    if (flags & R_CULL && rnd(3)) {
        r->cull_enable = 1;
        r->cull_face = PICK(faces);
        r->front_face = 0x900 + rnd(2);
    }
    if (flags & R_OFFSET && rnd(2)) {
        r->poly_offset_fill = 1;
        r->poly_offset_factor = rndf(-4, 4);
        r->poly_offset_units = rndf(-2000, 2000);
    }
}

static void rnd_pixel(Nv2aPixelState *p, uint32_t flags)
{
    static const uint32_t modes[] = { 0, 1, 2, 3, 4, 5, 6, 7, 9, 0xA, 0xB, 0xC, 0xD, 0xE, 0xF, 0x10, 0x11, 0x12 };
    int i, k;

    memset(p, 0, sizeof *p);
    p->shade = flags & R_RC ? NV2A_SHADE_COMBINERS : flags & (R_TEX | R_ALPHA) ? NV2A_SHADE_MODULATE + rnd(2)
                                                                               : NV2A_SHADE_MODULATE;
    if (flags & (R_DEPTH | R_STENCIL) && p->shade == NV2A_SHADE_REPLACE)
        p->shade = NV2A_SHADE_MODULATE;
    rnd_combiners(&p->rc, flags & R_RC);
    if (flags & R_TEX)
        p->rc.control |= 0x100;     /* mux on r0's high bit: its low one is a coin toss for a filtered texel */
    p->fog_color = rnd32();
    for (i = 0; i < 4 && (flags & R_TEX); i++) {
        Nv2aTexStage *t = &p->stage[i];
        t->tex = s_texs[rnd(TEXS)];
        t->valid = 1;
        t->mode = t->tex.cube ? 3 : t->tex.depth ? 2 : 1 + rnd(2);
        if (rnd(6) == 0)
            t->mode = 0;
        if ((flags & R_MODES) && rnd(3))
            t->mode = PICK(modes);
        for (k = 0; k < 4; k++)
            t->bump_mat[k] = rndf(-0.2f, 0.2f);
        t->bump_scale = rndf(0, 1);
        t->bump_offset = rndf(0, 1);
        p->rc.stage_program |= t->mode << i * 5;
    }
    p->clip_plane_mode = rnd32();
    p->shadow_func = rnd(8);
    p->other_stage_input = rnd(2) << 16;
    p->other_stage_input |= rnd(3) << 20;
    p->dot_mapping = rnd_fields(3, 8, 4);
    for (i = 0; i < 3; i++)
        p->eye[i] = rndf(-1, 1);
}

static Nv2aVertexFull rnd_vertex(const Nv2aSurface *s, const Nv2aPixelState *p, float zmax, int flat_w)
{
    Nv2aVertexFull v;
    int i, k;

    memset(&v, 0, sizeof v);
    v.pos[0] = rndf(-20, (float)s->width + 20);
    v.pos[1] = rndf(-20, (float)s->height + 20);
    v.pos[2] = rndf(-0.1f, 1.1f) * zmax;
    v.pos[3] = flat_w ? 1.0f : rndf(0.5f, 8.0f);
    for (i = 0; i < 4; i++) {
        v.d0[i] = rndf(0, 1);
        v.d1[i] = rndf(0, 1);
    }
    v.fog = rndf(0, 1);
    for (i = 0; i < 4; i++) {
        const Nv2aTexture *t = &p->stage[i].tex;
        int texels = p->shade == NV2A_SHADE_REPLACE
                  || !(d3d8_format_is_swizzled(t->color) || d3d8_format_dxt_block_bytes(t->color));
        for (k = 0; k < 3; k++)
            v.tex[i][k] = rndf(-1, 2) * (texels ? k ? (float)t->height : (float)t->width : 1.0f);
        v.tex[i][3] = rnd(4) ? 1.0f : rndf(0.5f, 2.0f);
    }
    return v;
}

static void send(const Nv2aSurface *s, const Nv2aPixelState *p, const Nv2aVertexFull *v, uint32_t n, uint32_t prim,
                 float size, uint32_t sprite)
{
    Nv2aBatch b;

    memset(&b, 0, sizeof b);
    b.count = n;
    b.state = &s_rs;
    b.full = v;
    b.pixel = p;
    b.prim = prim;
    b.point_size = size;
    b.point_sprite = sprite;
    s_be->draw(s, &b);
}

static void say(const Nv2aPixelState *p, uint32_t prim)
{
    int i;

    if (!s_each || !s_side)
        return;
    fprintf(stderr, "  picture %u: prim %u shade %u program %05X control %X final %08X %08X; blend %X %X %X %X,"
                    " alpha %X, depth %X %X, stencil %X, cull %X %X\n", s_npic[1], prim, p->shade,
            p->rc.stage_program, p->rc.control, p->rc.final0, p->rc.final1, s_rs.blend_enable, s_rs.blend_src,
            s_rs.blend_dst, s_rs.blend_eq, s_rs.alpha_test_enable ? s_rs.alpha_func : 0,
            s_rs.depth_test_enable ? s_rs.depth_func : 0, s_rs.depth_write,
            s_rs.stencil_enable ? s_rs.stencil_func : 0, s_rs.cull_enable ? s_rs.cull_face : 0, s_rs.front_face);
    for (i = 0; i < 4; i++)
        if (p->stage[i].valid) {
            const Nv2aTexture *t = &p->stage[i].tex;
            fprintf(stderr, "    stage %d mode %X: format %02X %ux%ux%u%s, %u levels, filter %08X, lod %08X,"
                            " wrap %u %u %u border %u %08X\n", i, p->stage[i].mode, t->color, t->width, t->height,
                    t->depth, t->cube ? " cube" : "", t->levels, t->filter, t->control0, t->addr_u, t->addr_v,
                    t->addr_p, t->border_color, t->border);
        }
}

static void ground(Nv2aSurface s)
{
    clear(s, 0xF3, 0xFF305070u, (s.format >> 4 & 0xF) == 1 ? 0xC000 : 0xC0000010u);
}

/* A part of s. */
static Nv2aSurface rnd_clip(Nv2aSurface s)
{
    uint32_t h = 1 + rnd(s.height / 2), w = 1 + rnd(s.width / 2), y = rnd(s.height / 2), x = rnd(s.width / 2);

    return clip(s, x, y, w, h);
}

/* n batches of `flags` on surface s, a picture every `every`. */
static void batches(const char *name, Nv2aSurface s, uint32_t flags, uint32_t n, uint32_t every)
{
    Nv2aSurface whole = s;
    float zmax = (s.format >> 4 & 0xF) == 1 ? 65535.0f : 16777215.0f;
    uint32_t i, k;

    for (i = 0; i < n * (uint32_t)s_times; i++) {
        Nv2aVertexFull v[24];
        Nv2aPixelState p;
        uint32_t prim = NV2A_PRIM_TRIANGLES, count = 3 * (1 + rnd(4)), sprite = 0;
        float size = 1;
        rnd_state(&s_rs, flags);
        rnd_pixel(&p, flags);
        if (flags & R_POINTS && rnd(4)) {
            prim = NV2A_PRIM_POINTS;
            size = 1.0f + (float)rnd(12);
            sprite = rnd(2);
        } else if (flags & R_LINES && rnd(4)) {
            prim = NV2A_PRIM_LINES;
            count = 2 * (1 + rnd(6));
        }
        for (k = 0; k < count; k++)
            v[k] = rnd_vertex(&s, &p, zmax, p.shade == NV2A_SHADE_REPLACE || prim != NV2A_PRIM_TRIANGLES);
        s = whole;
        if (flags & R_CLIP && rnd(2))
            s = rnd_clip(whole);
        say(&p, prim);
        send(&s, &p, v, count, prim, size, sprite);
        s_batches++;
        if (s_each || i % every == every - 1)
            keep(name, &whole);
        if (s_each || i % every == every - 1)
            ground(whole);              /* a wrong pixel is counted once */
    }
}

static void scene_triangles(void)
{
    Nv2aSurface s = surf(0x100000, 160, 120, 640, 4, 0x0128), h = surf(0x180000, 160, 120, 320, 2, 0x0123);

    ground(s);
    batches("triangles", s, R_CLIP | R_CULL, 40, 5);
    ground(h);
    batches("triangles, 16-bit", h, R_CLIP | R_CULL, 40, 5);
}

static void scene_blend(void)
{
    static const uint32_t formats[3] = { 0x0128, 0x0123, 0x0121 };
    uint32_t i;

    for (i = 0; i < 3; i++) {
        Nv2aSurface s = surf(0x100000 + i * 0x40000, 160, 120, i ? 320 : 640, i ? 2 : 4, formats[i]);
        ground(s);
        batches("blending", s, R_BLEND | R_MASK | R_ALPHA, 36, 6);
    }
}

static void scene_zeta(void)
{
    static const uint32_t formats[2] = { 0x0128, 0x0118 };
    uint32_t i;

    for (i = 0; i < 2; i++) {
        Nv2aSurface s = surf(0x100000 + i * 0x40000, 160, 120, 640, 4, formats[i]);
        s_rs.zeta_va = 0x300000 + i * 0x80000;
        ground(s);
        batches("depth", s, R_DEPTH | R_CLIP, 40, 5);
        ground(s);
        batches("depth and stencil", s, R_DEPTH | R_STENCIL | R_ALPHA | R_CULL, 36, 6);
        ground(s);
        batches("polygon offset", s, R_DEPTH | R_OFFSET, 40, 5);
    }
    s_rs.zeta_va = 0;
}

static void scene_textures(void)
{
    Nv2aSurface s = surf(0x100000, 160, 120, 640, 4, 0x0128);
    uint32_t i;

    for (i = 0; i < 3; i++) {
        rnd_textures(i ? 0 : R_NEAREST);
        ground(s);
        batches("one texture", s, R_TEX | R_ALPHA, 30, 6);
    }
    for (i = 0; i < 3; i++) {
        rnd_textures(0);
        ground(s);
        batches("textures and combiners", s, R_TEX | R_RC, 24, 6);
    }
}

static void scene_mips(void)
{
    Nv2aSurface s = surf(0x100000, 160, 120, 640, 4, 0x0128);
    uint32_t i;

    for (i = 0; i < 3; i++) {
        rnd_textures(R_MIPS);
        ground(s);
        batches("mip levels", s, R_TEX | R_RC, 24, 6);
    }
}

static void scene_combiners(void)
{
    Nv2aSurface s = surf(0x100000, 160, 120, 640, 4, 0x0128);

    ground(s);
    batches("combiners", s, R_RC, 60, 6);
    ground(s);
    batches("combiners, alpha test, blending", s, R_RC | R_ALPHA | R_BLEND, 30, 6);
}

static void scene_modes(void)
{
    Nv2aSurface s = surf(0x100000, 160, 120, 640, 4, 0x0128);
    uint32_t i;

    s_rs.zeta_va = 0x300000;
    for (i = 0; i < 3; i++) {
        rnd_textures(0);
        ground(s);
        batches("stage modes", s, R_TEX | R_RC | R_MODES | R_DEPTH, 40, 5);
    }
    s_rs.zeta_va = 0;
}

static void scene_points(void)
{
    Nv2aSurface s = surf(0x100000, 160, 120, 640, 4, 0x0128);

    rnd_textures(R_NEAREST);
    ground(s);
    batches("points", s, R_POINTS | R_CLIP, 30, 5);
    batches("point sprites", s, R_POINTS | R_TEX | R_RC, 25, 5);
    ground(s);
    batches("lines", s, R_LINES, 30, 5);
}

static void rect(Nv2aVertexFull v[6], float x0, float y0, float x1, float y1, float z, float u, float t)
{
    static const uint8_t at[6] = { 0, 1, 2, 2, 1, 3 };
    int i;

    memset(v, 0, 6 * sizeof *v);
    for (i = 0; i < 6; i++) {
        int r = at[i] & 1, b = at[i] >> 1, k;
        v[i].pos[0] = r ? x1 : x0;
        v[i].pos[1] = b ? y1 : y0;
        v[i].pos[2] = z;
        v[i].pos[3] = 1;
        for (k = 0; k < 4; k++)
            v[i].d0[k] = 1;
        for (k = 0; k < 4; k++) {
            v[i].tex[k][0] = r ? u : 0;
            v[i].tex[k][1] = b ? t : 0;
            v[i].tex[k][3] = 1;
        }
    }
}

/* Stage 0 is this texture, drawn as it is. */
static Nv2aPixelState plain(const Nv2aSurface *of, uint32_t color, uint32_t linear)
{
    Nv2aPixelState p;

    memset(&p, 0, sizeof p);
    rnd_combiners(&p.rc, 0);
    p.rc.stage_program = p.stage[0].mode = 1;
    p.stage[0].valid = 1;
    p.stage[0].tex.offset = of->color_va;
    p.stage[0].tex.width = of->width;
    p.stage[0].tex.height = of->height;
    p.stage[0].tex.pitch = of->pitch;
    p.stage[0].tex.color = color;
    p.stage[0].tex.levels = 1;
    p.stage[0].tex.addr_u = p.stage[0].tex.addr_v = 3;
    p.stage[0].tex.filter = (1 + linear) << 24 | (1 + linear) << 16;
    return p;
}

/* Cube map p, a square of the picture for each of its faces. */
static void cube_faces(const char *name, const Nv2aSurface *s, const Nv2aPixelState *p)
{
    static const float at[6][3][3] = {      /* towards the middle of a face, then along its two sides */
        { { 1, 0, 0 }, { 0, 0, -1 }, { 0, -1, 0 } }, { { -1, 0, 0 }, { 0, 0, 1 }, { 0, -1, 0 } },
        { { 0, 1, 0 }, { 1, 0, 0 }, { 0, 0, 1 } }, { { 0, -1, 0 }, { 1, 0, 0 }, { 0, 0, -1 } },
        { { 0, 0, 1 }, { 1, 0, 0 }, { 0, -1, 0 } }, { { 0, 0, -1 }, { -1, 0, 0 }, { 0, -1, 0 } } };
    Nv2aVertexFull v[6];
    uint32_t f, i, k;

    clear(*s, 0xF0, 0xFF000000u, 0);
    for (f = 0; f < 6; f++) {
        float x = 2.3f + 52 * (float)(f % 3), y = 3.7f + 58 * (float)(f / 3);
        rect(v, x, y, x + 49.1f, y + 51.2f, 0, 1, 1);
        for (i = 0; i < 6; i++) {
            float a = v[i].tex[0][0] * 1.8f - 0.9f, b = v[i].tex[0][1] * 1.8f - 0.9f;
            for (k = 0; k < 3; k++)
                v[i].tex[0][k] = at[f][0][k] + a * at[f][1][k] + b * at[f][2][k];
        }
        send(s, p, v, 6, 0, 1, 0);
    }
    keep(name, s);
}

/* Faces of a cube map drawn as targets and sampled at once: they stay on the GPU, and what is seen is what the same
 * bytes give once they are in memory. */
static void scene_cube(void)
{
    static const struct { uint32_t bpp, format, color; } use[] = {
        { 2, 0x0203 | 6u << 16 | 6u << 24, 0x05 }, { 4, 0x0208 | 6u << 16 | 6u << 24, 0x06 } };
    static const uint32_t drawn_in[3] = { 0x12, 0x01, 0x3F };       /* the faces, a bit each */
    static uint8_t was[64 * 64 * 4];
    Nv2aSurface s = surf(0x100000, 160, 120, 640, 4, 0x0128);
    uint32_t i, k, f, n;

    for (i = 0; i < sizeof use / sizeof use[0]; i++) {
        uint32_t va = 0x200000 + i * 0x40000, face = 64 * 64 * use[i].bpp;
        Nv2aSurface t = surf(va, 64, 64, 64 * use[i].bpp, use[i].bpp, use[i].format);
        Nv2aPixelState p = plain(&t, use[i].color, 0);
        p.stage[0].tex.cube = 1;
        p.stage[0].mode = p.rc.stage_program = 3;
        for (k = 0; k < 6 * face; k += 4)
            put32(va + k, 0xFF000000u | k * 0x0101u);
        memset(&s_rs, 0, sizeof s_rs);
        s_rs.color_mask = 0x01010101u;
        cube_faces("a cube map", &s, &p);
        for (k = 0; k < 3; k++) {
            const Picture *a;
            uint32_t *px, far_off = 0, first = 0;
            for (f = 0; f < 6; f++)
                if (drawn_in[k] >> f & 1) {
                    t.color_va = va + f * face;
                    clear(t, 0xF0, 0xFF000000u | rnd32(), 0);
                    batches("into a face", t, R_BLEND, 3, 1000000);
                    first = f;
                }
            memset(&s_rs, 0, sizeof s_rs);
            s_rs.color_mask = 0x01010101u;
            memcpy(was, s_mem + va + first * face, face);
            cube_faces("faces the GPU drew", &s, &p);
            CHECK(memcmp(was, s_mem + va + first * face, face) == 0);       /* never read back */
            n = s_npic[s_side] - 1;
            s_be->state(NV2A_BACKEND_STATE_FLUSH);
            CHECK(memcmp(was, s_mem + va + first * face, face) != 0);
            s_be->state(NV2A_BACKEND_STATE_DROP);
            cube_faces("faces out of memory", &s, &p);
            a = &s_pic[s_side][n];
            px = s_pic[s_side][n + 1].px;
            for (f = 0; f < 160 * 120 * 4; f++)     /* 5:6:5 once in memory */
                far_off += abs((int)((const uint8_t *)a->px)[f] - (int)((const uint8_t *)px)[f]) >
                    (use[i].bpp == 2 ? 8 : 2);
            printf("    cube %u.%u: %u bytes differ from the faces read back\n", i, k, far_off);
            CHECK(far_off == 0);
        }
    }
}

static void scene_targets(void)
{
    /* A target drawn, then read as a texture of each format that can, and of some that cannot. */
    static const struct { uint32_t bpp, format, color; } use[] = {
        { 4, 0x0128, 0x12 }, { 4, 0x0128, 0x1E }, { 4, 0x0124, 0x12 }, { 4, 0x0128, 0x11 }, { 2, 0x0123, 0x11 },
        { 2, 0x0121, 0x1C }, { 2, 0x0121, 0x10 }, { 2, 0x0122, 0x10 }, { 2, 0x0123, 0x10 },
        { 4, 0x0208 | 6u << 16 | 6u << 24, 0x06 }, { 4, 0x0208 | 6u << 16 | 6u << 24, 0x07 },
        { 2, 0x0203 | 6u << 16 | 6u << 24, 0x05 }, { 4, 0x0208 | 6u << 16 | 6u << 24, 0x3A } };
    Nv2aSurface s = surf(0x100000, 160, 120, 640, 4, 0x0128);
    Nv2aVertexFull v[6];
    Nv2aPixelState p;
    uint32_t i, k;

    for (i = 0; i < sizeof use / sizeof use[0]; i++)
        for (k = 0; k < 2; k++) {
            int swz = use[i].color < 0x10 || use[i].color == 0x3A;
            Nv2aSurface t = surf(0x200000 + i * 0x20000, 64, 64, 64 * use[i].bpp, use[i].bpp, use[i].format);
            clear(t, 0xF0, 0x40206080u, 0);
            batches("into a texture", t, R_BLEND, 5, 1000000);
            memset(&s_rs, 0, sizeof s_rs);
            s_rs.color_mask = 0x01010101u;
            clear(s, 0xF0, 0xFF000000u, 0);
            p = plain(&t, use[i].color, k);
            /* off the grid: no pixel falls right between two texels */
            rect(v, 10.3f, 9.7f, 10.3f + 71 * (1 + (float)k), 101.1f, 0, swz ? 1 : 64, swz ? 1 : 64);
            send(&s, &p, v, 6, 0, 1, 0);
            keep("a target sampled", &s);
        }
    /* A batch that samples the target it draws into, three times over. */
    ground(s);
    batches("feedback", s, 0, 5, 1000000);
    memset(&s_rs, 0, sizeof s_rs);
    s_rs.color_mask = 0x01010101u;
    p = plain(&s, 0x12, 0);
    for (i = 0; i < 3; i++) {
        rect(v, 20.3f, 15.2f, 149.9f, 110.6f, 0, 160, 120);
        send(&s, &p, v, 6, 0, 1, 0);
    }
    keep("a target that samples itself", &s);
}

/* Small targets drawn while the frame is half done, cleared, sampled by it and by each other, and drawn again, in any
 * order: Vulkan draws them ahead of the frame when it can (nv2a_vk.c, side passes), and the pictures are the same. */
static uint32_t s_ahead;                /* passes begun in the command buffer that runs first */
static PFN_vkCmdBeginRenderPass s_begin_pass;
static VKAPI_ATTR void VKAPI_CALL begin_pass(VkCommandBuffer c, const VkRenderPassBeginInfo *i, VkSubpassContents how)
{
    s_ahead += c == host_vk_pre_pass();
    s_begin_pass(c, i, how);
}

static void scene_aside(void)
{
    Nv2aSurface s = surf(0x100000, 160, 120, 640, 4, 0x0128), t[3], *into;
    Nv2aVertexFull v[6];
    Nv2aPixelState p;
    uint32_t round, i, k, from, all, whole, at, flags;

    for (i = 0; i < 3; i++)
        t[i] = surf(0x200000 + i * 0x20000, 64, 64, 256, 4, 0x0128);
    s_ahead = 0;
    if (s_side) {
        s_begin_pass = vk.CmdBeginRenderPass;
        vk.CmdBeginRenderPass = begin_pass;
    }
    for (round = 0; round < 12; round++) {
        ground(s);
        batches(NULL, s, 0, 1, 1000000);
        all = round % 3 == 2;           /* a small one reads the frame, or itself: it is then drawn in its place */
        for (i = 0; i < 40; i++) {
            k = rnd(3);
            memset(&s_rs, 0, sizeof s_rs);
            s_rs.color_mask = 0x01010101u;
            switch (rnd(8)) {
            case 0:                     /* a small one is cleared, whole or in part */
                whole = !all || rnd(3);
                clear(whole ? t[k] : clip(t[k], 8, 8, 20, 30), 0xF0, 0xFF000000u | rnd32(), 0);
                break;
            case 1: case 2:             /* into a small one: a texture of the title's */
                flags = rnd(2) ? R_BLEND : 0;
                batches(NULL, t[k], flags, 1 + rnd(3), 1000000);
                break;
            case 3:                     /* the guest CPU writes in one, seen a frame later */
                if (all) {
                    at = t[k].color_va + 4 * rnd(64 * 64);
                    put32(at, rnd32());
                }
                break;
            default:                    /* one target, the frame included, into another or into itself */
                from = rnd(9);
                into = rnd(3) ? &s : &t[k];
                if (!all)
                    from = into == &s ? from % 3 : (k + 1 + from % 2) % 3;
                p = plain(from < 8 ? &t[from % 3] : &s, 0x12, 0);
                if (rnd(4) == 0) {
                    s_rs.blend_enable = 1;
                    s_rs.blend_src = 1;
                    s_rs.blend_dst = 1;
                    s_rs.blend_eq = 0x8006;
                }
                {
                    float x = (float)rnd(into->width / 2) + 0.3f, y = (float)rnd(into->height / 2) + 0.2f;
                    rect(v, x, y, x + 40.0f, y + 40.0f, 0, 40, 40);
                }
                send(into, &p, v, 6, 0, 1, 0);
            }
        }
        keep("small targets and the frame", &s);
        keep("a small target", &t[round % 3]);
    }
    if (s_side) {
        vk.CmdBeginRenderPass = s_begin_pass;
        printf("    %u passes ahead of the frame\n", s_ahead);
        CHECK((s_ahead > 50) == !(getenv("RECOMP_GPU_VK_SIDE") && !atoi(getenv("RECOMP_GPU_VK_SIDE"))));
    }
}

static void scene_shadow(void)
{
    Nv2aSurface s = surf(0x100000, 160, 120, 640, 4, 0x0128), z = surf(0, 128, 128, 512, 4, 0x0128);
    Nv2aVertexFull v[6];
    Nv2aPixelState p;
    uint32_t f, z16, i;

    for (z16 = 0; z16 < 2; z16++)
        for (f = 0; f < 8; f++) {
            float zmax = z16 ? 65535.0f : 16777215.0f, half = z16 ? 32768.0f : 8388608.0f;
            memset(&s_rs, 0, sizeof s_rs);
            z.color_valid = 0;
            z.format = z16 ? 0x0118 : 0x0128;
            s_rs.zeta_va = 0x400000;
            clear(z, 3, 0, z16 ? 0xFFFF : 0xFFFFFF00u);
            s_rs.depth_test_enable = s_rs.depth_write = 1;
            s_rs.depth_func = 0x201;
            memset(&p, 0, sizeof p);
            p.shade = NV2A_SHADE_MODULATE;
            for (i = 0; i < 4; i++) {       /* nearer, nearer, the depth compared with, farther */
                rect(v, 10 + 25 * (float)i, 20, 30 + 25 * (float)i, 100, i == 2 ? half : zmax * (0.2f + 0.2f * (float)i),
                     0, 0);
                send(&z, &p, v, 6, 0, 1, 0);
            }
            memset(&s_rs, 0, sizeof s_rs);
            s_rs.color_mask = 0x01010101u;
            clear(s, 0xF0, 0xFF404040u, 0);
            p = plain(&z, z16 ? 0x30 : 0x2E, 0);
            p.stage[0].tex.offset = 0x400000;
            p.stage[0].tex.pitch = 512;
            p.stage[0].mode = p.rc.stage_program = 2;
            p.shadow_func = f;
            rect(v, 0, 0, 160, 120, 0, 128, 128);
            for (i = 0; i < 6; i++)
                v[i].tex[0][2] = half;
            send(&s, &p, v, 6, 0, 1, 0);
            keep("a shadow map", &s);
        }
}

static void scene_changing(void)
{
    /* Textures the title rewrites between batches, some used just before, many frames long. */
    Nv2aSurface s = surf(0x100000, 160, 120, 640, 4, 0x0128);
    uint32_t i, k, va;

    /* A glyph cache: the same texture rewritten and drawn again within a frame, each batch with the bytes of its time. */
    ground(s);
    for (i = 0; i < 12; i++) {
        Nv2aSurface a = surf(0x600000, 16, 16, 64, 4, 0), b = surf(0x601000, 16, 16, 64, 4, 0);
        Nv2aVertexFull v[6];
        Nv2aPixelState p = plain(&a, 0x12, 0), q = plain(&b, 0x12, 0);
        memset(&s_rs, 0, sizeof s_rs);
        s_rs.color_mask = 0x01010101u;
        for (k = 0; k < 256; k++)
            put32(a.color_va + k * 4, 0xFF000000u | (i + 1) * 0x140A05u | k);
        rect(v, 2.3f + 12 * (float)i, 9.7f, 12.3f + 12 * (float)i, 60.1f, 0, 16, 16);
        send(&s, &p, v, 6, 0, 1, 0);
        rect(v, 2.3f + 12 * (float)i, 69.7f, 12.3f + 12 * (float)i, 90.1f, 0, 16, 16);
        send(&s, &q, v, 6, 0, 1, 0);
    }
    keep("a texture rewritten within a frame", &s);
    CHECK(s_pic[s_side][s_npic[s_side] - 1].px[20 * 160 + 5] >> 16 == 0xFF14
          && s_pic[s_side][s_npic[s_side] - 1].px[20 * 160 + 137] >> 16 == 0xFFF0);

    rnd_textures(0);
    ground(s);
    for (i = 0; i < 30 * (uint32_t)s_times; i++) {
        batches("rewritten textures", s, R_TEX | R_RC, 2, 1000000);
        va = TEX_VA + rnd(TEXS) * TEX_STEP;
        k = rnd(TEXS);
        s_texs[k] = rnd_texture(va, 0);
        pattern(TEX_VA + rnd(TEXS) * TEX_STEP, 256);
        if (i % 5 == 4)
            keep("rewritten textures", &s);
        else if (i % 5 == 2)
            show("rewritten textures", &s);
    }
}

/* ---- vertex programs --------------------------------------------------------- */

#define MESHES 12
#define MESH_VA 0x700000u
#define MESH_STEP 0x4000u
/* Vertices in guest memory, in formats of their own. */
typedef struct {
    Nv2aRawAttr at[16];
    uint32_t streams, vertices, w;      /* w: positions have one */
    float scale[4], add[4];             /* what makes v0 a position in pixels */
} Mesh;
static Mesh s_mesh[MESHES];
static float s_con[192][4];
static uint64_t s_stamp[192], s_con_serial;

static void set_con(uint32_t i, float x, float y, float z, float w)
{
    float v[4] = { x, y, z, w };

    if (memcmp(s_con[i], v, sizeof v) == 0)
        return;
    memcpy(s_con[i], v, sizeof v);
    s_stamp[i] = ++s_con_serial;
}

/* One vertex of a mesh, at random. */
static void mesh_vertex(const Mesh *m, uint32_t i)
{
    uint32_t a, k;

    for (a = 0; a < 16; a++) {
        const Nv2aRawAttr *r = &m->at[a];
        uint8_t *p = s_mem + r->offset + i * r->stride;
        if (!(m->streams & 1u << a))
            continue;
        for (k = 0; k < r->size; k++) {
            float f = a ? rndf(-2, 2) : k == 3 ? rndf(0.5f, 4) : k == 2 ? rndf(-0.1f, 1.1f) : rndf(-0.1f, 1.1f);
            int16_t h = (int16_t)(r->type == 5 ? a ? (int)rnd(7) - 3 : (int)rnd(200) - 20 : (int)rnd(65536) - 32768);
            if (r->type == 2)
                memcpy(p + 4 * k, &f, 4);
            else if (r->type == 1 || r->type == 5)
                memcpy(p + 2 * k, &h, 2);
            else if (r->type == 4)
                p[k] = (uint8_t)rnd(256);
        }
        if (r->type == 0 || r->type == 6)
            for (k = 0; k < 4; k++)
                p[k] = (uint8_t)rnd(256);
    }
}

static Mesh rnd_mesh(uint32_t va)
{
    static const uint32_t types[] = { 0, 1, 2, 2, 4, 5, 6 };
    Mesh m;
    uint32_t a, at = 0, split = rnd(3) == 0, i;

    memset(&m, 0, sizeof m);
    m.streams = 1 | rnd(0x10000);
    if (rnd(2))
        m.streams &= rnd(0x10000) | 1;
    m.vertices = 3 + rnd(40);
    va += 2 * rnd(8);                   /* aligned for shorts, not always for floats */
    for (a = 0; a < 16; a++) {
        Nv2aRawAttr *r = &m.at[a];
        uint32_t bytes;
        if (!(m.streams & 1u << a))
            continue;
        r->type = a ? PICK(types) : rnd(3) ? 2 : rnd(2) ? 5 : 1;
        r->size = a ? 1 + rnd(4) : r->type == 2 && rnd(2) ? 4 : 3;
        if (r->type == 0 || r->type == 6)
            r->size = r->type ? 1 : 4;
        bytes = r->type == 2 ? 4 * r->size : r->type == 1 || r->type == 5 ? 2 * r->size
              : r->type == 4 ? r->size : 4;
        if (r->type == 2 && rnd(8))
            at = ((va + at + 3) & ~3u) - va;
        else if (r->type != 4)
            at = (at + 1) & ~1u;
        r->offset = va + at;
        at += bytes;
        if (split) {
            r->stride = (bytes + 3) & ~3u;
            at += r->stride * m.vertices;
        }
    }
    for (a = 0; a < 16 && !split; a++)
        m.at[a].stride = (at + 3) & ~3u;
    /* v0 to pixels: floats are 0..1, shorts pixels, normalised shorts -1..1. */
    m.w = m.at[0].size == 4;
    for (i = 0; i < 3; i++) {
        static const float full[3] = { 160, 120, 16777215.0f };
        m.scale[i] = m.at[0].type == 5 ? i == 2 ? full[2] / 200 : 1 : m.at[0].type == 1 ? full[i] / 2 : full[i];
        m.add[i] = m.at[0].type == 1 ? full[i] / 2 : 0;
    }
    m.scale[3] = 1;
    for (i = 0; i < m.vertices; i++)
        mesh_vertex(&m, i);
    return m;
}

/* What the executor's fetch_attr makes of element i of r. */
static void fetch(const Nv2aRawAttr *r, uint32_t i, float o[4])
{
    const uint8_t *p = s_mem + r->offset + i * r->stride;
    uint32_t k, v;
    int16_t h;

    o[0] = o[1] = o[2] = 0;
    o[3] = 1;
    memcpy(&v, p, 4);
    if (r->type == 0) {
        for (k = 0; k < 4; k++)
            o[k] = (float)(v >> (k == 3 ? 24 : 16 - 8 * k) & 0xFF) / 255.0f;
    } else if (r->type == 6) {
        o[0] = (float)((int32_t)(v << 21) >> 21) / 1023.0f;
        o[1] = (float)((int32_t)(v << 10) >> 21) / 1023.0f;
        o[2] = (float)((int32_t)v >> 22) / 511.0f;
    } else {
        for (k = 0; k < r->size; k++)
            if (r->type == 2) {
                memcpy(&o[k], p + 4 * k, 4);
            } else if (r->type == 4) {
                o[k] = (float)p[k] / 255.0f;
            } else {
                memcpy(&h, p + 2 * k, 2);
                o[k] = r->type == 1 ? (float)h / 32767.0f : (float)h;
            }
    }
}

#define PROG_MAX 16
/* A program at random (fields: nv2a_vsh_interp.c), then oPos = v0 * c[0] + c[1]. Returns its length. */
static uint32_t rnd_program(uint32_t ins[PROG_MAX][4], int relative)
{
    static const uint32_t macs[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13 };
    static const uint32_t ilus[] = { 0, 0, 0, 1, 2, 4, 7 };
    static const uint32_t outs[] = { 3, 3, 4, 5, 9, 10, 11, 12 };
    uint32_t n = rnd(PROG_MAX - 5), i;

    for (i = 0; i < n; i++) {
        uint32_t *w = ins[i];
        uint32_t mac = PICK(macs);
        w[0] = 0;
        w[1] = PICK(ilus) << 25 | mac << 21;
        w[1] |= (2 + rnd(30)) << 13;
        w[1] |= rnd(16) << 9;
        w[1] |= rnd(0x200);
        w[2] = rnd(8) << 28;
        w[2] |= (1 + rnd(3)) << 26;
        w[2] |= rnd(2) << 25;
        w[2] |= rnd(256) << 17;
        w[2] |= rnd(8) << 13;
        w[2] |= (1 + rnd(3)) << 11;
        w[2] |= rnd(2) << 10;
        w[2] |= rnd(256) << 2;
        w[2] |= rnd(2);
        w[3] = 1u << 11 | rnd(4) << 30;
        w[3] |= (1 + rnd(3)) << 28;
        w[3] |= rnd(16) << 24;
        w[3] |= rnd(8) << 20;
        w[3] |= rnd(16) << 16;
        w[3] |= rnd(16) << 12;
        w[3] |= PICK(outs) << 3;
        w[3] |= rnd(2) << 2;
        w[3] |= relative && rnd(3) == 0 ? 2u : 0u;
    }
    /* A colour that shows what was read: R5 = an input * a constant + a register, oD0 = R5 * c[48] + c[49]. */
    ins[n][0] = ins[n + 1][0] = ins[n + 2][0] = ins[n + 3][0] = 0;
    ins[n][1] = 4u << 21 | (2 + rnd(46)) << 13 | 0x1Bu;
    ins[n][1] |= (1 + rnd(15)) << 9;
    ins[n][2] = 2u << 26 | 0x1Bu << 17 | 3u << 11 | 0x1Bu << 2;
    ins[n][3] = rnd(4) << 30 | 1u << 28 | 0xFu << 24 | 5u << 20;
    ins[n + 1][1] = 2u << 21 | 48u << 13 | 0x1Bu;
    ins[n + 1][2] = 5u << 28 | 1u << 26 | 0x1Bu << 17 | 3u << 11;
    ins[n + 1][3] = 0xFu << 24 | 5u << 20;
    ins[n + 2][1] = 3u << 21 | 49u << 13 | 0x1Bu;
    ins[n + 2][2] = 5u << 28 | 1u << 26 | 0x1Bu << 2;
    ins[n + 2][3] = 3u << 28 | (rnd(4) ? 0xFu : rnd(16)) << 12 | 1u << 11 | 3u << 3;
    n += 3;
    ins[n][1] = 2u << 21 | 0x1Bu;                                                   /* R7 = v0 * c[0] */
    ins[n][2] = 2u << 26 | 0x1Bu << 17 | 3u << 11;
    ins[n][3] = 0xFu << 24 | 7u << 20;
    n++;
    ins[n][0] = 0;
    ins[n][1] = 3u << 21 | 1u << 13 | 0x1Bu;                                        /* oPos = R7 + c[1] */
    ins[n][2] = 7u << 28 | 1u << 26 | 0x1Bu << 2;
    ins[n][3] = 3u << 28 | 0xFu << 12 | 1u << 11 | 1u;
    n++;
    return n;
}

static void rnd_ffp(Nv2aFfpKey *k, uint32_t streams)
{
    uint32_t i, j;

    memset(k, 0, sizeof *k);
    k->streams = streams;
    k->wgt = 1;
    k->nrm = 2;
    k->col = 3;
    k->spc = 4;
    for (i = 0; i < 4; i++)
        k->tex[i] = 9 + i;
    k->lit = rnd(2) && (streams & 4);
    k->flip = rnd(2);
    k->amb_vc = rnd(2);
    k->dif_vc = rnd(2);
    k->nlights = rnd(4);
    for (i = 0; i < k->nlights; i++)
        k->light_kind[i] = 1 + rnd(3);
    k->skin = rnd(4) ? 0 : 2 + rnd(3);
    k->skin_mix = rnd(2);
    k->specular = rnd(2);
    k->separate = rnd(2);
    k->local_eye = rnd(2);
    k->spc_src = rnd(3);
    k->two_side = rnd(2);
    for (i = 0; i < 4; i++) {
        for (j = 0; j < 4; j++)
            k->texgen[i][j] = rnd(3) ? 0 : rnd(6);
        k->texmat[i] = rnd(3) == 0;
    }
    k->texgen_inf = rnd(2);
}

/* One of n constants from `first` on. */
static void rnd_con(uint32_t first, uint32_t n)
{
    float w = rndf(-1, 1), z = rndf(-1, 1), y = rndf(-1, 1), x = rndf(-1, 1);

    set_con(first + (n > 1 ? rnd(n) : 0), x, y, z, w);
}

/* flat: triangles coloured by one vertex, the first index here; OpenGL takes the last (NV2A_BACKEND_CAP_FLAT_*), so
 * its triangles are turned, as the executor turns them. */
static void program_batches(const char *name, Nv2aSurface s, uint32_t flags, uint32_t n, int ffp, int flat)
{
    float zmax = (s.format >> 4 & 0xF) == 1 ? 65535.0f : 16777215.0f;
    static float attrs[64][16][4], packed[64 * 64], imm[16][4];
    static uint32_t ins[MESHES][PROG_MAX][4], len[MESHES];
    static Nv2aFfpKey key[MESHES];
    Nv2aSurface whole = s;
    uint32_t i, j, k, a;

    for (i = 0; i < MESHES; i++) {
        s_mesh[i] = rnd_mesh(MESH_VA + i * MESH_STEP);
        len[i] = rnd_program(ins[i], i % 3 == 0);
        rnd_ffp(&key[i], s_mesh[i].streams);
    }
    for (i = 0; i < 192; i++)
        rnd_con(i, 1);
    for (i = 0; i < 16; i++)
        for (k = 0; k < 4; k++)
            imm[i][k] = rndf(-1, 1);
    for (i = 0; i < n * (uint32_t)s_times; i++) {
        uint32_t at = rnd(MESHES), pr = rnd(3) ? at : rnd(MESHES), rows = 0;
        float deep;
        Mesh *m = &s_mesh[at];
        Nv2aProgramBatch pb;
        uint16_t index[36];
        Nv2aPixelState p;
        Nv2aBatch b;

        if (rnd(4) == 0)                /* the title moves a vertex */
            mesh_vertex(m, rnd(m->vertices));
        rnd_state(&s_rs, flags);
        rnd_pixel(&p, flags);
        if (rnd(3) == 0)
            s_rs.depth_min = rndf(0, 0.5f) * zmax;
        s_rs.depth_clamp = i % 5 == 2;  /* no draw of the generator: the other batches stay as they were */
        s_rs.depth_max = zmax;
        deep = zmax < 65536.0f && i % 5 == 3 ? 8.0f : 1.0f;     /* 24-bit depths on a 16-bit surface: not cut */
        if (deep > 1.0f) {              /* many end on the far plane, where the two round their own way */
            s_rs.depth_max = 16777215.0f;
            s_rs.depth_test_enable = 0;
        }
        memset(&pb, 0, sizeof pb);
        memset(&b, 0, sizeof b);
        if (ffp) {
            key[at].skin = pr == at ? key[at].skin : 0;
            pb.ffp = &key[at];
            pb.hash = host_hash4((const uint8_t *)&key[at], sizeof key[at]) | 2;
            /* clip = the position in pixels times w; the matrices blended leave it near the surface. */
            for (k = 0; k < 4; k++)
                set_con(k, k == 0 ? m->scale[0] : 0, k == 1 ? m->scale[1] : 0, k == 2 ? m->scale[2] * zmax / 16777215.0f
                                                                                      : 0,
                        k < 3 ? m->add[k] : 1);
            set_con(4, 0, 0, 0, 0);
            for (k = 0; k < 4; k++) {
                static const uint32_t r0[4] = { 5, 42, 46, 50 };
                for (j = 0; j < 4; j++) {
                    float c[4];
                    for (a = 4; a-- > 0; )
                        c[a] = a == 3 && j == 3 ? 1 : (a == j) + rndf(-0.1f, 0.1f);
                    set_con(k || j < 3 ? r0[k] + j : 41, c[0], c[1], c[2], c[3]);
                }
            }
        } else {
            pb.ins = (const uint32_t (*)[4])ins[pr];
            pb.ins_count = len[pr];
            pb.hash = host_hash4((const uint8_t *)ins[pr], len[pr] * 16) | 2;
            set_con(0, m->scale[0], m->scale[1], deep * m->scale[2] * zmax / 16777215.0f, m->scale[3]);
            set_con(1, m->add[0], m->add[1], deep * m->add[2] * zmax / 16777215.0f, 0);
            set_con(48, 0.2f, 0.25f, 0.3f, 0.25f);
            set_con(49, 0.5f, 0.4f, 0.5f, 0.6f);
        }
        for (k = rnd(4); k; k--)
            rnd_con(60, 100);
        if (rnd(4) == 0)
            rnd_con(2, 30);
        if (rnd(4) == 0) {
            a = rnd(16);
            k = rnd(4);
            imm[a][k] = rndf(-1, 1);
        }
        pb.constants = (const float (*)[4])s_con;
        pb.const_stamp = s_stamp;
        pb.const_serial = s_con_serial;
        pb.imm = (const float (*)[4])imm;
        pb.streams = m->streams;
        pb.vertex_count = m->vertices;
        pb.aa_sx = pb.aa_sy = 1;
        pb.fog_enable = rnd(2);
        pb.fog_mode = PICK(((const uint32_t[]) { 0x2601, 0x800, 0x801, 0x802, 0x803, 0x804 }));
        pb.fog_param[0] = rndf(0.5f, 2);
        pb.fog_param[1] = rndf(-1, 1);
        b.prim = rnd(6) || (flags & R_CULL) ? NV2A_PRIM_TRIANGLES : rnd(2) ? NV2A_PRIM_POINTS : NV2A_PRIM_LINES;
        b.point_size = 1.0f + (float)rnd(5);
        pb.index_count = b.prim == NV2A_PRIM_TRIANGLES ? 3 * (1 + rnd(6)) : 2 * (1 + rnd(8));
        if (rnd(3)) {                   /* as the title stored them */
            pb.raw = m->at;
            pb.raw_first = rnd(3) ? 0 : rnd(m->vertices - 2);
            pb.vertex_count -= pb.raw_first;
        }
        for (k = 0; k < pb.index_count; k++)
            index[k] = (uint16_t)rnd(pb.vertex_count);
        if (flat && b.prim == NV2A_PRIM_TRIANGLES) {
            pb.flat = 1;
            pb.hash ^= 0x5BD1E995ull << 8;  /* another shader than the smooth one */
            for (k = 0; (s_be->caps & NV2A_BACKEND_CAP_FLAT_LAST) && k < pb.index_count; k += 3) {
                uint16_t first = index[k];
                index[k] = index[k + 1];
                index[k + 1] = index[k + 2];
                index[k + 2] = first;
            }
        }
        pb.indices = index;
        b.state = &s_rs;
        b.pixel = &p;
        b.program = &pb;
        for (j = 0; j < m->vertices; j++)
            for (a = 0; a < 16; a++)
                if (m->streams & 1u << a)
                    fetch(&m->at[a], j, attrs[j][a]);
        for (j = 0; j < m->vertices; j++)
            for (a = 0; a < 16; a++)
                if (m->streams & 1u << a)
                    memcpy(&packed[4 * rows++], attrs[j][a], 16);
        if (!pb.raw)
            pb.attrs = packed;
        s = whole;
        if (flags & R_CLIP && rnd(2))
            s = rnd_clip(whole);
        say(&p, b.prim);
        if (!s_be->draw_program(&s, &b)) {      /* as the executor: gathered instead */
            CHECK(pb.raw != NULL);
            s_declined[s_side]++;
            pb.attrs = packed + 4 * (rows / m->vertices) * pb.raw_first;
            pb.raw = NULL;
            CHECK(s_be->draw_program(&s, &b));
        }
        s_batches++;
        if (s_each || i % 6 == 5) {
            if (i % 12 == 5)
                show(name, &whole);     /* a flip: ranges that stay the same are kept from here */
            keep(name, &whole);
            ground(whole);
        }
    }
}

static void scene_programs(void)
{
    Nv2aSurface s = surf(0x100000, 160, 120, 640, 4, 0x0128), h = surf(0x180000, 160, 120, 320, 2, 0x0113);

    s_rs.zeta_va = 0x300000;
    ground(s);
    program_batches("vertex programs", s, R_CLIP | R_DEPTH, 120, 0, 0);
    rnd_textures(R_NEAREST);
    program_batches("vertex programs, combiners", s, R_CULL | R_RC | R_DEPTH, 60, 0, 0);
    program_batches("vertex programs, flat", s, R_CLIP | R_DEPTH, 60, 0, 1);
    s_rs.zeta_va = 0x380000;
    ground(h);
    program_batches("vertex programs, 16-bit", h, R_CLIP | R_DEPTH, 60, 0, 0);
    s_rs.zeta_va = 0;
}

static void scene_ffp(void)
{
    Nv2aSurface s = surf(0x100000, 160, 120, 640, 4, 0x0128);
    uint32_t i;

    s_rs.zeta_va = 0x300000;
    ground(s);
    for (i = 0; i < 3; i++)
        program_batches("fixed function", s, R_CLIP | R_DEPTH, 48, 1, 0);
    program_batches("fixed function, flat", s, R_CLIP | R_DEPTH, 48, 1, 1);
    s_rs.zeta_va = 0;
}

/* The counts of the batches drawn since the last one, given late, in order, or at once. */
static void scene_visible(void)
{
    static const float back = 8000000.0f;
    Nv2aSurface s = surf(0x100000, 160, 120, 640, 4, 0x0128);
    uint32_t i, k, ticket[8], want[8], n = 0, got, precise = s_side && vk.on.occlusionQueryPrecise;
    Nv2aPixelState p;

    memset(&p, 0, sizeof p);
    p.shade = NV2A_SHADE_MODULATE;
    s_rs.zeta_va = 0x300000;
    ground(s);
    for (i = 0; i < 48 * (uint32_t)s_times; i++) {
        Nv2aVertexFull v[6];
        uint32_t parts = rnd(4), sum = 0;
        for (k = 0; k < parts; k++) {
            uint32_t x = rnd(100), y = rnd(80), w = 1 + rnd(50), h = 1 + rnd(30), hidden = rnd(3) == 0;
            uint32_t counts = rnd(4) != 0;
            memset(&s_rs, 0, sizeof s_rs);
            s_rs.zeta_va = 0x300000;
            s_rs.color_mask = 0x01010101u;
            s_rs.depth_test_enable = 1;
            s_rs.depth_func = 0x201;
            s_rs.zpass_enable = counts;
            rect(v, (float)x, (float)y, (float)(x + w), (float)(y + h), hidden ? 16000000.0f : back, 1, 1);
            send(&s, &p, v, 6, 0, 1, 0);
            sum += counts && !hidden ? w * h : 0;
            if (rnd(5) == 0) {          /* a clear in between is not seen, of some channels neither */
                clear(clip(s, 0, 0, 40, 40), rnd(2) ? 0xF0 : 0x50, 0xFF000000u | i, 0);
            }
        }
        if (i % 7 == 6) {
            /* At once: what was asked for before goes first. */
            for (k = 0; k < n; k++)
                CHECK(s_be->zpass_resolve(ticket[k], 1, &got) && (precise ? got == want[k] : !got == !want[k]));
            n = 0;
            got = s_be->zpass_read();
            CHECK(precise ? got == sum : !got == !sum);
            continue;
        }
        want[n] = sum;
        ticket[n++] = s_be->zpass_end();
        if (i % 11 == 10)
            s_be->zpass_flush();
        if (i % 9 == 8)
            show("visibility", &s);
        k = rnd(3) == 0;                /* wait for all of them, or take what is in */
        while (n && s_be->zpass_resolve(ticket[0], n == 8 || k, &got)) {
            CHECK(precise ? got == want[0] : !got == !want[0]);
            n--;
            memmove(ticket, ticket + 1, sizeof ticket - sizeof *ticket);
            memmove(want, want + 1, sizeof want - sizeof *want);
        }
    }
    for (k = 0; k < n; k++)
        CHECK(s_be->zpass_resolve(ticket[k], 1, &got) && (precise ? got == want[k] : !got == !want[k]));
    s_rs.color_mask = 0x01010101u;
    keep("visibility", &s);
    s_rs.zeta_va = 0;
}

/* plain: how many of its pictures are of one colour, because that is what they show (a clear, a comparison that never or
 * always passes). Any other number is a picture that was not drawn. */
static const struct { const char *name; void (*run)(void); uint32_t plain; } scenes[] = {
    { "a picture made of clears", scene_picture, 0 }, { "surface formats", scene_formats, 4 },
    { "swizzled surfaces", scene_swizzled, 0 }, { "guest CPU writes", scene_cpu_writes, 1 },
    { "one address, several layouts", scene_layouts, 0 }, { "forty surfaces", scene_many, 0 },
    { "anti-aliased frames", scene_antialiased, 0 }, { "depth surfaces", scene_depth, 1 },
    { "save states", scene_state, 0 }, { "triangles", scene_triangles, 0 }, { "blending", scene_blend, 0 },
    { "depth and stencil", scene_zeta, 0 }, { "textures", scene_textures, 0 }, { "mip levels", scene_mips, 0 },
    { "combiners", scene_combiners, 0 }, { "stage modes", scene_modes, 0 }, { "points and lines", scene_points, 0 },
    { "targets as textures", scene_targets, 0 }, { "shadow maps", scene_shadow, 4 },
    { "textures rewritten", scene_changing, 0 }, { "vertex programs", scene_programs, 0 },
    { "fixed function", scene_ffp, 0 }, { "visibility counts", scene_visible, 0 },
    { "cube faces as targets", scene_cube, 0 },
    { "small targets mid-frame", scene_aside, 1 } };
#define SCENES (sizeof scenes / sizeof scenes[0])

static void run_scene(uint32_t i)
{
    memset(s_mem, 0, MEM_BYTES);
    memset(&s_rs, 0, sizeof s_rs);
    s_rs.color_mask = 0x01010101u;
    s_be->state(NV2A_BACKEND_STATE_DROP);
    s_seed = 1234 + i;
    scenes[i].run();
}

/* Is scene i in a list like "9-12,17" (NULL: all)? */
static int listed(const char *list, uint32_t i)
{
    while (list && *list) {
        char *end;
        unsigned long a = strtoul(list, &end, 10), b = *end == '-' ? strtoul(end + 1, &end, 10) : a;
        if (i >= a && i <= b)
            return 1;
        list = *end ? end + 1 : end;
    }
    return !list;
}

/* Pixels of a picture of random batches that may be off by more than 2. */
#define FAR_PIXELS 24
#define FIRST_RANDOM 9                  /* scenes before it: every byte the same */

/* Of the pixels of p, how many are not its commonest colour: 0 is a picture with nothing in it. */
static size_t drawn(const Picture *p)
{
    size_t n = (size_t)p->w * p->h, i, votes = 0, same = 0;
    uint32_t most = 0;

    for (i = 0; i < n; i++) {
        if (!votes)
            most = p->px[i];
        votes += p->px[i] == most ? 1 : (size_t)-1;
    }
    for (i = 0; i < n; i++)
        same += p->px[i] == most;
    return n - same;
}

static int skip(const char *why)
{
    const char *need = getenv("XBR_NEED_VULKAN");

    printf("%s\n", why);
    return need && strcmp(need, "1") == 0 ? 1 : 77;
}

/* ---- what is kept from one run to the next ----------------------------------- */

static void cut(const char *dir, const char *name, long by, int flip)
{
    char p[600];
    FILE *f;
    long n;

    snprintf(p, sizeof p, "%s/shadercache/00000000/%s", dir, name);
    f = fopen(p, "r+b");
    CHECK(f != NULL);
    if (!f)
        return;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    CHECK(n > by + 40);
    if (flip) {
        fseek(f, n / 2, SEEK_SET);
        fputs("not what was here", f);
    }
    fclose(f);
    CHECK(truncate(p, n - by) == 0);
}

/* Scenes 9 and 21 on Vulkan alone, `runs` times without a break; the last one's pictures are to be the first call's. */
static HostVkMakerStats kept_run(const char *what, int runs)
{
    HostVkMakerStats s;
    uint32_t i, bad = 0, n;

    memset(&s, 0, sizeof s);
    s_side = s_npic[0] ? 1 : 0;
    if (!nv2a_vk_install(NULL))
        return s;
    while (runs--) {
        for (i = 0; i < s_npic[s_side]; i++)
            free(s_pic[s_side][i].px);
        s_npic[s_side] = 0;
        run_scene(9);
        run_scene(21);
        for (i = 0; runs && i < 100; i++) {     /* let the worker finish */
            struct timespec t = { 0, 100000000 };
            uint32_t made = host_vk_maker_stats().made;
            nanosleep(&t, NULL);
            if (host_vk_maker_stats().made == made && i > 3)
                break;
        }
    }
    s = host_vk_maker_stats();
    CHECK(host_vk_errors() <= 0);
    nv2a_vk_uninstall();
    for (i = 0; s_side && i < s_npic[0]; i++) {
        n = s_pic[0][i].w * s_pic[0][i].h;
        bad += i >= s_npic[1] || s_pic[1][i].w * s_pic[1][i].h != n || memcmp(s_pic[0][i].px, s_pic[1][i].px, n * 4) != 0;
    }
    printf("%-34s %4u shaders compiled, %4u from disk; %4u pipelines made, %4u ahead; %u ms waited; %u of %u pictures"
           " differ\n", what, s.compiled, s.loaded, s.made, s.ahead, s.waited_us / 1000, bad, s_npic[0]);
    CHECK(bad == 0);
    return s;
}

/* The renderer changed between two frames, as Compare does, and what was drawn before is still there. */
static int switched(void)
{
    Nv2aSurface s = surf(0x100000, 160, 120, 640, 4, 0x0128);
    static const char *const off[2][6] = { { "none", "none", "none", "none", "none", "none" },
                                           { "none", "vulkan", "vulkan", "none", "vulkan", "none" } };
    uint32_t i, k, n = 0;

    setenv("RECOMP_GPU", "1", 1);
    if (!nv2a_gpu_install_from_env())
        return skip("no GL context");
    clear(s, 0xF0, 0, 0);
    if (!s_be)
        return skip("no GL context");
    CHECK(strcmp(nv2a_gpu_name(), "opengl") == 0 && host_opt_name(1) && strcmp(host_opt_name(1), "vulkan") == 0);
    for (s_side = 0; s_side < 2; s_side++) {
        s_seed = 77;
        memset(s_mem, 0, MEM_BYTES);
        s_be->state(NV2A_BACKEND_STATE_DROP);
        s_rs.zeta_va = 0;
        rnd_textures(R_NEAREST);
        ground(s);
        for (i = 0; i < 6; i++) {
            CHECK(host_opt_only_off(off[s_side][i]) == 0);
            s_be->flip();
            CHECK(strcmp(nv2a_gpu_name(), strcmp(off[s_side][i], "none") == 0 ? "opengl" : "vulkan") == 0);
            if (s_side && i == 1 && !vk.device)
                return skip("no Vulkan device");
            for (k = 0; k < 4; k++) {   /* no ground between: each frame on the last one's */
                Nv2aPixelState p;
                Nv2aVertexFull v[6];
                uint32_t x0, y0, x1, y1;
                rnd_state(&s_rs, R_BLEND);
                rnd_pixel(&p, R_TEX | R_NEAREST);
                y1 = 85 + rnd(35);
                x1 = 110 + rnd(50);
                y0 = rnd(80);
                x0 = rnd(100);
                rect(v, (float)x0, (float)y0, (float)x1, (float)y1, 0, 1.01f, 1.01f);
                send(&s, &p, v, 6, 0, 1, 0);
            }
        }
        keep("the last frame", &s);
        for (i = 0; s_side && i < 160 * 120; i++)
            for (k = 0; k < 32; k += 8)
                if (abs((int)(s_pic[0][0].px[i] >> k & 0xFF) - (int)(s_pic[1][0].px[i] >> k & 0xFF)) > 8) {
                    n++;
                    break;
                }
    }
    printf("switched between OpenGL and Vulkan: %u of 19200 pixels differ by more than 8\n", n);
    CHECK(n <= 200);
    CHECK(host_vk_errors() <= 0);
    /* The device goes while it draws for Compare: OpenGL again, and nothing more to compare with. */
    CHECK(host_opt_only_off("vulkan") == 0);
    s_be->flip();
    CHECK(strcmp(nv2a_gpu_name(), "vulkan") == 0);
    s_dead = 1;
    s_be->flip();
    CHECK(strcmp(nv2a_gpu_name(), "opengl") == 0 && !vk.device && strcmp(host_opt_off_name(), "none") == 0
          && host_opt_only_off("vulkan") != 0);
    clear(s, 0xF0, 0xFF778899u, 0);
    s_side = 1;
    s_npic[1] = 0;
    keep("drawn by OpenGL", &s);
    CHECK(s_pic[1][0].px[5] == 0xFF778899u);
    printf("%s\n", s_fail ? "FAILED" : "ok");
    return s_fail;
}

static int kept(void)
{
    char dir[] = "/tmp/nv2a-vk-XXXXXX", rm[64];
    HostVkMakerStats a, b;

    if (!mkdtemp(dir))
        return 1;
    setenv("TEST_SAVE_DIR", dir, 1);
    setenv("RECOMP_GPU_ASYNC_SHADERS", "1", 1);
    setenv("RECOMP_GPU_SHADER_WAIT_MS", "600000", 1);
    a = kept_run("nothing on disk", 1);
    if (!a.made)
        return skip("no Vulkan device");
    CHECK(a.compiled > 20 && !a.loaded && !a.ahead);
    b = kept_run("the same again", 1);
    CHECK(!b.compiled && b.loaded == a.compiled && b.made + b.ahead == a.made && b.ahead);
    cut(dir, "vulkan.list", 100, 0);
    cut(dir, "vulkan.cache", 10, 0);
    b = kept_run("a list and a cache cut short", 1);
    CHECK(b.compiled <= 1 && b.made + b.ahead == a.made);
    cut(dir, "vulkan.list", 0, 1);
    cut(dir, "vulkan.cache", 0, 1);
    b = kept_run("bytes changed in both", 1);
    CHECK(b.compiled && b.compiled < a.compiled && b.made + b.ahead == a.made);
    setenv("RECOMP_GPU_ASYNC_SHADERS", "0", 1);
    b = kept_run("without the worker", 1);
    CHECK(!b.compiled && b.made == a.made && !b.ahead);
    setenv("RECOMP_GPU_ASYNC_SHADERS", "1", 1);
    setenv("RECOMP_GPU_SHADER_CACHE", "0", 1);
    setenv("RECOMP_GPU_SHADER_WAIT_MS", "0", 1);
    b = kept_run("never waiting, the second time", 2);
    CHECK(!b.loaded && !b.waited_us && b.made == a.made);
    snprintf(rm, sizeof rm, "rm -r %s", dir);
    CHECK(system(rm) == 0);
    printf("%s\n", s_fail ? "FAILED" : "ok");
    return s_fail;
}

/* What host_vk_open left for the app about the driver the player chose, in dir: <dir>.status, and no mark of a start
 * that did not end. */
static void driver_status(const char *dir, const char *want)
{
    char path[1024], got[32] = "";
    FILE *f;

    snprintf(path, sizeof path, "%s.status", dir);
    f = fopen(path, "r");
    if (f && fgets(got, sizeof got, f))
        got[strcspn(got, "\n")] = 0;
    if (f)
        fclose(f);
    printf("the player's driver: %s\n", got);
    CHECK(strcmp(got, want) == 0);
    snprintf(path, sizeof path, "%s/../trying", dir);
    CHECK((f = fopen(path, "r")) == NULL);
    remove(path);
    snprintf(path, sizeof path, "%s.status", dir);
    remove(path);
}

/* TEST_CASE=short: GPU memory runs out. What was drawn stays, the next frame draws again; over and over, OpenGL goes on. */
static int out_of_memory(void)
{
    Nv2aSurface a = surf(0x100000, 64, 32, 256, 4, 0x0128), b = surf(0x140000, 64, 32, 256, 4, 0x0128);
    int i;

    setenv("RECOMP_GPU", "vulkan", 1);
    if (!nv2a_gpu_install_from_env() || !vk.device)
        return skip("no Vulkan device");
    clear(a, 0xF0, 0xFF112233u, 0);
    s_be->flip();
    host_vk_fail_memory(1);
    clear(b, 0xF0, 0xFF445566u, 0);                 /* its image is refused */
    s_be->flip();
    CHECK(vk.device && !host_vk_dead());
    keep("kept", &a);
    CHECK(s_pic[0][0].px[5] == 0xFF112233u);
    clear(b, 0xF0, 0xFF445566u, 0);
    keep("made again", &b);
    CHECK(s_pic[0][1].px[5] == 0xFF445566u);
    for (i = 0; i < 8 && vk.device; i++) {
        clear(a, 0xF0, 0xFF000000u | (uint32_t)i, 0);
        s_be->flip();
        host_vk_fail_memory(1);
        clear(surf(0x180000 + (uint32_t)i * 0x40000, 64, 32, 256, 4, 0x0128), 0xF0, 0xFF778899u, 0);
        s_be->flip();
    }
    CHECK(!vk.device && i == 3 && s_be != NULL);    /* the fourth time */
    CHECK(strcmp(getenv("RECOMP_GPU"), "1") == 0);
    keep("kept by OpenGL", &a);
    CHECK(s_pic[0][2].px[5] == (0xFF000000u | (uint32_t)(i - 1)));
    clear(b, 0xF0, 0xFF0A0B0Cu, 0);
    keep("drawn by OpenGL", &b);
    CHECK(s_pic[0][3].px[5] == 0xFF0A0B0Cu);
    printf("short: %d validation errors%s\n", host_vk_errors(), s_fail ? ": FAILED" : "");
    return s_fail;
}

int main(void)
{
    const char *which = getenv("TEST_CASE"), *dir = getenv("TEST_PICTURES"), *only = getenv("TEST_SCENE");
    uint32_t first[SCENES + 1], i, k, blank = getenv("TEST_BLANK") ? (uint32_t)atoi(getenv("TEST_BLANK")) : 0;
    Nv2aSurface s = surf(0x100000, 64, 32, 256, 4, 0x0128);

    s_mem = (uint8_t *)calloc(1, MEM_BYTES);
    s_rs.color_mask = 0x01010101u;
    s_each = getenv("TEST_EACH") != NULL;
    s_times = getenv("TEST_TIMES") ? atoi(getenv("TEST_TIMES")) : 1;
    if (getenv("TEST_WINDOW"))
        nv2a_gpu_set_display_size(1280, 960);
#ifdef IMAGES
    if (getenv("TEST_WINDOW") && !strcmp(getenv("TEST_WINDOW"), "images") && !window_make())
        return skip("no context for the window, or it cannot share");
#endif

    if (which && strcmp(which, "kept") == 0)
        return kept();
    if (which && strcmp(which, "switch") == 0)
        return switched();
    if (which && strcmp(which, "short") == 0)
        return out_of_memory();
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
            if (listed(only, i))
                run_scene(i);
        }
        first[SCENES] = s_npic[s_side];
    }
    CHECK(s_npic[0] == s_npic[1]);
    if (getenv("TEST_DRIVER_STATUS"))
        driver_status(getenv("RECOMP_VK_DRIVER_DIR"), getenv("TEST_DRIVER_STATUS"));
#ifdef IMAGES
    if (s_win) {
        printf("%u frames went to the window as images\n", s_images);
        CHECK(s_images && s_images % 2 == 0);
    }
#endif
    for (i = 0; i < SCENES; i++) {
        uint32_t bad = 0, worst = 0, total = 0, off = 0, plain = 0;
        for (k = first[i]; k < first[i + 1]; k++) {
            const Picture *a = &s_pic[0][k], *b = &s_pic[1][k];
            size_t n = (size_t)a->w * a->h, p;
            uint32_t wrong = 0, far = 0;
            size_t at = 0;
            if (a->w != b->w || a->h != b->h) {
                fprintf(stderr, "FAIL %s, picture %u \"%s\": %ux%u with OpenGL, \"%s\" %ux%u with Vulkan\n",
                        scenes[i].name, k - first[i], a->name, a->w, a->h, b->name, b->w, b->h);
                s_fail = 1;
                continue;
            }
            if (blank)
                for (p = 0; p < n; p++) {
                    b->px[p] = 0xFFFFFFFFu;
                    if (blank == 2)
                        a->px[p] = 0xFFFFFFFFu;
                }
            plain += n && (!drawn(a) || !drawn(b));
            for (p = 0; p < n; p++)
                if (a->px[p] != b->px[p]) {
                    int c, most = 0;
                    for (c = 0; c < 32; c += 8) {
                        int d = abs((int)(a->px[p] >> c & 0xFF) - (int)(b->px[p] >> c & 0xFF));
                        most = d > most ? d : most;
                    }
                    if ((uint32_t)most > worst)
                        worst = (uint32_t)most;
                    if (most > 2 && !far++)
                        at = p;
                    if (!wrong++)
                        at = p;
                }
            if (wrong)
                fprintf(stderr, "  %s, picture %u \"%s\": %u of %zu differ, %u by more than 2; at %zu,%zu 0x%08X with"
                                " OpenGL, 0x%08X with Vulkan\n", scenes[i].name, k - first[i], a->name, wrong, n, far,
                        at % a->w, at / a->w, a->px[at], b->px[at]);
            if (i < FIRST_RANDOM ? wrong != 0 : far > FAR_PIXELS || wrong > n / 25)
                off++;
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
        if (first[i + 1] == first[i])
            continue;
        printf("%-30s %2u pictures, %8u pixels: %u differ (by %u at most)\n", scenes[i].name,
               first[i + 1] - first[i], total, bad, worst);
        if (plain != scenes[i].plain && !s_each && s_times == 1) {
            printf("  %u pictures of one colour, %u expected\n", plain, scenes[i].plain);
            off++;
        }
        if (blank)                      /* white pictures: every scene must be refused */
            off = !off;
        CHECK(off == 0);
    }
    printf("%d batches; validation: %d errors%s\n", s_batches / 2, host_vk_errors(), host_vk_errors() < 0 ? " (layer not installed)" : "");
    CHECK(host_vk_errors() <= 0);
    if (getenv("XBR_NEED_VULKAN"))
        CHECK(host_vk_errors() == 0);
    nv2a_vk_uninstall();
    printf("%s\n", s_fail ? "FAILED" : "ok");
    return s_fail;
}
