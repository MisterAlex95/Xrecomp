/*
 * The Xbox presenter's picture shaders (XBA-203): src/video/fb_present_sdl.c draws its frames through
 * present_shaders.c's presets inside SDL's renderer.
 *
 * Each case runs in a child process (xbox_HostWindowMain opens SDL once per process): it sets the RECOMP_* keys,
 * opens the window (RECOMP_FB_WINDOW=1, 1280x960 at RECOMP_WINDOW_SCALE=2), and its guest thread presents a frame
 * (xbox_FramebufferWindowPresentHost), captures the window as drawn (xbox_FramebufferWindowCapture) and checks the
 * pixels; the child's exit status is the verdict. Every case runs with SDL's opengl renderer (GLSL 1.20) and, when
 * the display offers GLES, its opengles2 one (GLSL ES 1.00, where SDL keeps XRGB textures as swapped RGBA):
 *   none        a grey frame stays grey, the red block red
 *   scanlines   240 scanlines over 960 rows (a 480-line frame shows line pairs): rows 0-1 of every 4 brighter, 2-3
 *               darker, columns alike; the BMP screenshot stays the raw grey
 *   rgbx        the same through an R, G, B, X frame (no swap)
 *   crt         columns 0 / 1 / 2 of every 3 red / green / blue
 *   curve       CRT with curvature 100: the corners black
 *   sharp       a black / white edge in a 300x225 frame (4.27x) blends over fewer columns than the linear plain copy
 *   linear      that plain copy
 *   lcd         no LCD grid for an Xbox: drawn as none, none active
 *   film, neon, pocket   the colour presets: the grey and the red as their matrices make them
 *   fxaa, cas   the edge smoothing and sharpening presets: active, the flat grey as it is, the red block red (the
 *               swap of SDL's opengles2 textures through their neighbour taps)
 *   override    RECOMP_XBOX_SHADER=scanlines wins over RECOMP_SHADER=crt
 *   fail        RECOMP_SHADER_TEST_FAIL=crt: the shader does not build, none is drawn, none active
 *   live        none at the start, scanlines set live (xbox_FramebufferWindowSetShader, the in-game menu) drawn
 *               from the window's next turn, then lcd set live: none
 *   gpu         XBA-308, zero-copy frames (Linux): the grey frame as a texture of a context in the window's share
 *               group (RECOMP_GPU=1; the test stands in for the back end) draws the same picture as through pixels;
 *               a screenshot from the guest thread reads the texture back; the shader badge is drawn over it.
 *               Under opengles2 the desktop GL back end cannot share: the frame comes as pixels, the same picture
 *   gpuoverlay  the perf overlay (RECOMP_OVERLAY=1) drawn over a zero-copy frame
 *   gpuscan     scanlines drawn from a zero-copy frame
 *   gpuvkneon   the neon preset over that image
 *   gpuvk       the grey frame as an image of Vulkan's (src/vk/host_vk_share.h), when C++ and a device are there
 *   gpubig      a zero-copy frame of 2560x1920: the picture of a save state, halved on the GPU, is the small frame's
 *               and the window draws on as before; gpuvkbig the same from Vulkan
 *   In none, scanlines, rgbx, gpu and gpuvk too: a save state's picture (recomp_states_picture) is the raw frame, and
 *   the one kept as the app leaves the screen is given until it is back
 *   gpuoff      RECOMP_GPU_ZERO_COPY=0: no sharing, the frame comes as pixels, the same picture
 *   keys        XBA-278, the window's own keys: F12 writes the frame shown (grey) to RECOMP_SCREENSHOT_DIR, F11 and
 *               Alt+Enter toggle fullscreen
 * Skipped (77) with no display or under XBR_BUILD_ONLY. `fb_present_sdl_test <case>` runs one case.
 * Before that, with or without a display (XBA-243): the performance line of headless flips
 * (xbox_FramebufferWindowFrameStats, xbox_FramebufferWindowPresentHost with no window), "xbox: perf over the run: ..."
 * as every console logs it (host_perf_line.h).
 */
#include "video_player.h"
#include "present_shaders.h"
#include "host_perf_line.h"
#include "fb_gpu_frame.h"
#include "platform/host_shader_progress.h"
#include "platform/recomp_lifecycle.h"
#include "platform/recomp_states.h"

#include <SDL.h>
#include <math.h>
#if defined(__linux__)
#include <epoxy/gl.h>    /* gpu, gpuoverlay: a stand-in for the GL back end (Linux, libepoxy as src/gpu) */
#define ZC_CASES 1
#else
#define ZC_CASES 0
#endif

#if ZC_VULKAN
#include "vk/host_vk_share.h"
#endif

#include <dirent.h>
#include <errno.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

void *recomp_lookup(unsigned long address) { (void)address; abort(); }
void *recomp_lookup_manual(unsigned long address) { (void)address; abort(); }

enum { FW = 640, FH = 480, SW = 300, SH = 225, WW = 1280, WH = 960 };

static const char *s_case;
static char s_dir[512];
static int s_fail;

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "  FAIL %s: %s (line %d)\n", s_case, #c, __LINE__); s_fail = 1; } } while (0)

static void sleep_ms(int ms)
{
    struct timespec ts = { ms / 1000, (long)(ms % 1000) * 1000000L };
    nanosleep(&ts, NULL);
}

typedef struct {
    int w, h;
    unsigned char *rgb;
} Ppm;

static int ppm_read(const char *path, Ppm *out)
{
    FILE *f = fopen(path, "rb");
    int max = 0;

    out->rgb = NULL;
    if (!f)
        return 0;
    if (fscanf(f, "P6 %d %d %d", &out->w, &out->h, &max) != 3 || out->w <= 0 || out->h <= 0 || max != 255
            || fgetc(f) == EOF) {
        fclose(f);
        return 0;
    }
    out->rgb = malloc((size_t)out->w * out->h * 3);
    if (!out->rgb || fread(out->rgb, 3, (size_t)out->w * out->h, f) != (size_t)out->w * out->h) {
        free(out->rgb);
        out->rgb = NULL;
        fclose(f);
        return 0;
    }
    fclose(f);
    return 1;
}

static int at(const Ppm *p, int x, int y, int c)
{
    return p->rgb[((size_t)y * p->w + x) * 3 + c];
}

/* The mean of channel c over the rectangle x0..x1 x y0..y1 (exclusive ends). */
static double mean(const Ppm *p, int x0, int y0, int x1, int y1, int c)
{
    double s = 0;
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++)
            s += at(p, x, y, c);
    return s / ((double)(x1 - x0) * (y1 - y0));
}

/* A 640x480 frame: grey 128, a red block over 0..63 x 0..63; rgbx: bytes R, G, B, X, else 0xXXRRGGBB words. */
static uint32_t *grey_frame(int rgbx)
{
    uint32_t *px = malloc(FW * FH * 4);
    for (int y = 0; y < FH; y++)
        for (int x = 0; x < FW; x++) {
            int red = x < 64 && y < 64;
            uint8_t *b = (uint8_t *)&px[y * FW + x];
            uint8_t r = red ? 255 : 128, g = red ? 0 : 128, bl = red ? 0 : 128;
            if (rgbx) {
                b[0] = r; b[1] = g; b[2] = bl; b[3] = 0;
            } else {
                b[0] = bl; b[1] = g; b[2] = r; b[3] = 0;
            }
        }
    return px;
}

/* Presents the frame until the window has drawn it and written the capture. */
static int shot(const uint32_t *px, int w, int h, uint32_t format, Ppm *out)
{
    char path[600];

    snprintf(path, sizeof path, "%s/shot_%s.ppm", s_dir, s_case);
    unlink(path);
    xbox_FramebufferWindowCapture(path);
    for (int i = 0; i < 200; i++) {
        xbox_FramebufferWindowPresentHost(px, (uint32_t)w, (uint32_t)h, (uint32_t)w * 4u, format);
        sleep_ms(25);
        if (access(path, R_OK) == 0)
            break;
    }
    if (!ppm_read(path, out)) {
        fprintf(stderr, "  FAIL %s: no capture\n", s_case);
        return 0;
    }
    unlink(path);
    if (out->w != WW || out->h != WH) {
        fprintf(stderr, "  FAIL %s: capture %dx%d, not %dx%d\n", s_case, out->w, out->h, WW, WH);
        return 0;
    }
    return 1;
}

/* The colour presets: their matrices in linear light, worked out beside the shader: what the grey and the red become. */
static void check_colours(const Ppm *p, int preset)
{
    static const int want[3][2][3] = { { { 128, 128, 128 }, { 127, 127, 127 } },
                                       { { 179, 144, 194 }, { 255, 0, 188 } },
                                       { { 124, 170, 107 }, { 137, 173, 105 } } };
    int k = preset - HOST_SHADER_FILM, bad = 0;

    CHECK(xbox_FramebufferWindowShaderActive() == preset);
    for (int c = 0; c < 3; c++) {
        for (int y = 200; y < WH; y += 3)
            for (int x = 200; x < WW; x += 3)
                bad += abs(at(p, x, y, c) - want[k][0][c]) > 2;
        CHECK(fabs(mean(p, 16, 16, 112, 112, c) - want[k][1][c]) <= 2);
    }
    CHECK(bad == 0);
}

/* Grey everywhere outside the red block (none, lcd, fail), and the block red. */
static void check_plain(const Ppm *p)
{
    int bad = 0;
    for (int y = 0; y < WH; y += 3)
        for (int x = (y < 128 ? 128 : 0); x < WW; x += 3)
            for (int c = 0; c < 3; c++)
                bad += abs(at(p, x, y, c) - 128) > 2;
    CHECK(bad == 0);
    CHECK(mean(p, 16, 16, 112, 112, 0) > 240 && mean(p, 16, 16, 112, 112, 2) < 15);
}

/* Scanlines: 4 output rows per scanline (240 over 960), rows 0-1 bright, 2-3 dark; columns alike. */
static void check_scanlines(const Ppm *p)
{
    double r0 = mean(p, 200, 400, 1200, 401, 1), r1 = mean(p, 200, 401, 1200, 402, 1);
    double r2 = mean(p, 200, 402, 1200, 403, 1), r3 = mean(p, 200, 403, 1200, 404, 1);
    printf("  %s: rows %.0f %.0f %.0f %.0f (plain 128)\n", s_case, r0, r1, r2, r3);
    CHECK(r0 > 134 && r1 > 134 && r2 < 100 && r3 < 100);
    CHECK(mean(p, 200, 404, 1200, 405, 1) > 134 && mean(p, 200, 406, 1200, 407, 1) < 100);   /* the next line */
    CHECK(abs((int)mean(p, 400, 200, 401, 800, 1) - (int)mean(p, 401, 200, 402, 800, 1)) <= 2);
    /* The red block keeps its colour (a swapped texture would show blue). */
    CHECK(mean(p, 16, 16, 112, 112, 0) > 150 && mean(p, 16, 16, 112, 112, 2) < 30);
}

/* Over one grey output row of a bright half-line (row 400), column x's channel against the others. */
static int column_lead(const Ppm *p, int phase, int c)
{
    int lead = 0, n = 0;
    for (int x = 600 + phase; x < 900; x += 3, n++) {
        int v = at(p, x, 400, c), o1 = at(p, x, 400, (c + 1) % 3), o2 = at(p, x, 400, (c + 2) % 3);
        lead += v > o1 + 10 && v > o2 + 10;
    }
    return lead == n;
}

static int read_bmp_centre(const char *path, int rgb[3])
{
    FILE *f = fopen(path, "rb");
    uint8_t hdr[54], px[3];
    int32_t w, h;
    uint32_t off, row;

    if (!f)
        return 0;
    if (fread(hdr, 1, 54, f) != 54 || hdr[0] != 'B' || hdr[1] != 'M') {
        fclose(f);
        return 0;
    }
    memcpy(&off, hdr + 10, 4);
    memcpy(&w, hdr + 18, 4);
    memcpy(&h, hdr + 22, 4);
    row = ((uint32_t)w * 3u + 3u) & ~3u;
    if (fseek(f, (long)(off + row * (uint32_t)(h / 2) + (uint32_t)(w / 2) * 3u), SEEK_SET) != 0
            || fread(px, 1, 3, f) != 3) {
        fclose(f);
        return 0;
    }
    fclose(f);
    rgb[0] = px[2];
    rgb[1] = px[1];
    rgb[2] = px[0];
    return w == FW && h == FH;
}

/* A save state's picture of the grey frame: 160x120, grey, its red block (the first tenth) red, no shader. */
static int state_picture_ok(void)
{
    static uint16_t px[RECOMP_STATE_THUMB_W * RECOMP_STATE_THUMB_H];
    int w = 0, h = 0, bad = 0, got = recomp_states_picture(px, &w, &h);

    if (!got || w != 160 || h != 120) {
        fprintf(stderr, "  %s: state picture: %s, %dx%d\n", s_case, got ? "given" : "none", w, h);
        return 0;
    }
    for (int y = 0; y < h; y++)
        for (int x = (y < 20 ? 20 : 0); x < w; x++) {
            unsigned v = px[y * w + x];
            bad += abs((int)(v >> 11) - 16) > 1 || abs((int)(v >> 5 & 63) - 32) > 1 || abs((int)(v & 31) - 16) > 1;
        }
    if (bad || px[5 * w + 5] >> 11 < 29 || (px[5 * w + 5] & 31) > 2) {
        fprintf(stderr, "  %s: state picture: %d pixels not grey, the block %04x\n", s_case, bad, px[5 * w + 5]);
        return 0;
    }
    return 1;
}

/* The picture now, then through the app leaving the screen (as Android's SDL says it) and coming back. */
static void check_state_picture(void)
{
    SDL_Event e;

    CHECK(state_picture_ok());
    memset(&e, 0, sizeof e);
    e.type = SDL_APP_WILLENTERBACKGROUND;
    SDL_PushEvent(&e);
    sleep_ms(200);
    CHECK(state_picture_ok());
    e.type = SDL_APP_DIDENTERFOREGROUND;
    SDL_PushEvent(&e);
    sleep_ms(200);
    CHECK(!recomp_lifecycle_paused());
    CHECK(state_picture_ok());
}

/* Columns of a middle row that are neither black nor white. */
static int edge_columns(const Ppm *p)
{
    int n = 0;
    for (int x = 0; x < WW; x++) {
        int v = at(p, x, WH / 2, 1);
        n += v > 12 && v < 243;
    }
    return n;
}

#if ZC_CASES
/* ── Zero-copy frames (XBA-308, fb_gpu_frame.h) ──────────────────────────────────────────────────────────────────
 * The guest thread stands in for the GL back end: its context from nv2a_gl_context_create (in the window's share
 * group when the window shared it: RECOMP_GPU=1, SDL's opengl renderer on EGL), the grey frame in a texture of its
 * own, blitted into the window's slot textures by render(). */
int nv2a_gl_context_create(void);
int nv2a_gl_context_shared(void);
static GLuint s_zc_src_fbo, s_zc_slot_tex[XBOX_FB_GPU_SLOTS], s_zc_slot_fbo[XBOX_FB_GPU_SLOTS];
static int s_zc_renders, s_zc_pixels;
static uint32_t *s_zc_rgbx;

static unsigned zc_render(const XboxFbGpuFrame *f, int slot, void *release, void **acquire)
{
    if (release) {
        glClientWaitSync((GLsync)release, 0, 100000000ull);
        glDeleteSync((GLsync)release);
    }
    if (!s_zc_slot_tex[slot]) {
        glGenTextures(1, &s_zc_slot_tex[slot]);
        glBindTexture(GL_TEXTURE_2D, s_zc_slot_tex[slot]);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, (GLsizei)f->w, (GLsizei)f->h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
        glGenFramebuffers(1, &s_zc_slot_fbo[slot]);
        glBindFramebuffer(GL_FRAMEBUFFER, s_zc_slot_fbo[slot]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s_zc_slot_tex[slot], 0);
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, s_zc_src_fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, s_zc_slot_fbo[slot]);
    glBlitFramebuffer(0, 0, FW, FH, 0, 0, (GLint)f->w, (GLint)f->h, GL_COLOR_BUFFER_BIT,
                      GL_NEAREST);
    *acquire = (void *)glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    glFlush();
    s_zc_renders++;
    return s_zc_slot_tex[slot];
}

static const void *zc_pixels(const XboxFbGpuFrame *f, uint32_t *pitch, uint32_t *format)
{
    *pitch = f->w * 4u;
    *format = XBOX_FB_HOST_RGBX8888;
    s_zc_pixels++;
    return s_zc_rgbx;
}

static void zc_drop(void *fence) { glDeleteSync((GLsync)fence); }

static const XboxFbGpuFrame k_zc_frame = { .w = FW, .h = FH, .render = zc_render, .pixels = zc_pixels,
                                           .drop = zc_drop };
static const XboxFbGpuFrame *s_zc_frame = &k_zc_frame;
static const XboxFbGpuFrame k_zc_big = { .w = 4 * FW, .h = 4 * FH, .render = zc_render, .drop = zc_drop };

#if ZC_VULKAN
/* gpuvk: the producer is Vulkan's (src/vk), the grey frame in an image of its own. */
static HostVkImg s_vk_src;
static int vk_put(const XboxFbGpuFrame *f, int slot)
{
    int ok = host_vk_share_put(slot, &s_vk_src, FW, FH, f->w, f->h);
    s_zc_renders += ok;
    return ok;
}
static const XboxFbGpuFrame k_vk_frame = { .w = FW, .h = FH, .pixels = zc_pixels, .put = vk_put,
                                           .texture = host_vk_share_texture, .drawn = host_vk_share_drawn };
static const XboxFbGpuFrame k_vk_big = { .w = 4 * FW, .h = 4 * FH, .put = vk_put,
                                         .texture = host_vk_share_texture, .drawn = host_vk_share_drawn };

/* 1, or 0 without a Vulkan device. */
static int vk_producer(void)
{
    VkBufferImageCopy at = { 0, 0, 0, { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, { 0, 0, 0 }, { FW, FH, 1 } };
    char why[256] = "";
    VkBuffer buf;
    void *p;

    if (!host_vk_open("test", why, sizeof why)) {
        printf("  %s: no Vulkan: %s\n", s_case, why);
        return 0;
    }
    CHECK(host_vk_img_make(&s_vk_src, FW, FH, VK_FORMAT_R8G8B8A8_UNORM,
                           VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT));
    p = host_vk_staging((size_t)FW * FH * 4, &buf, &at.bufferOffset);
    CHECK(p != NULL);
    memcpy(p, s_zc_rgbx, (size_t)FW * FH * 4);
    host_vk_img_to(&s_vk_src, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    vk.CmdCopyBufferToImage(host_vk_cmd(), buf, s_vk_src.img, s_vk_src.layout, 1, &at);
    s_zc_frame = &k_vk_frame;
    return 1;
}
#endif

/* Presents the zero-copy frame until the window has drawn it and written the capture. */
static int zc_shot(Ppm *out)
{
    char path[600];

    snprintf(path, sizeof path, "%s/zc_%s.ppm", s_dir, s_case);
    unlink(path);
    xbox_FramebufferWindowCapture(path);
    for (int i = 0; i < 200; i++) {
        xbox_FramebufferWindowPresentHost(s_zc_frame, FW, FH, 0, XBOX_FB_HOST_GPU);
        sleep_ms(25);
        if (access(path, R_OK) == 0)
            break;
    }
    if (!ppm_read(path, out) || out->w != WW || out->h != WH) {
        fprintf(stderr, "  FAIL %s: no zero-copy capture\n", s_case);
        return 0;
    }
    unlink(path);
    return 1;
}

static int pixels_off(const Ppm *a, const Ppm *b, int x0, int y0, int x1, int y1)
{
    int n = 0;
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++)
            for (int c = 0; c < 3; c++)
                if (at(a, x, y, c) != at(b, x, y, c)) {
                    n++;
                    break;
                }
    return n;
}

/* gpu: the same grey frame through the read-back path (pixels) and as a zero-copy frame: the window's two pictures
 * are identical; a screenshot asked from this (non-main) thread reads the texture back; the shader badge is drawn
 * over the zero-copy picture. gpuoverlay: RECOMP_OVERLAY=1, the perf overlay over it. Under SDL's opengles2 renderer
 * the desktop GL back end cannot share (another client API): the frame comes as pixels, the picture the same. */
static int gpu_case(void)
{
    Ppm a = { 0 }, b = { 0 }, c = { 0 };
    uint32_t *bgrx = grey_frame(0);
    int shared, want_shared = !strcmp(getenv("SDL_RENDER_DRIVER") ? getenv("SDL_RENDER_DRIVER") : "", "opengl")
                              && strcmp(s_case, "gpuoff");   /* RECOMP_GPU_ZERO_COPY=0: no sharing, pixels */
    GLuint src;

    s_zc_rgbx = grey_frame(1);
#if ZC_VULKAN
    if (!strncmp(s_case, "gpuvk", 5)) {
        const char *why = NULL;
        if (!vk_producer())
            return 0;
        want_shared = host_vk_share_ok(&why);
        printf("  %s: %s\n", s_case, want_shared ? "the window draws Vulkan's images" : why);
        /* The one device here is Mesa's, for both. */
        CHECK(want_shared || strncmp(vk.props.deviceName, "llvmpipe", 8));
    } else
#endif
    if (!nv2a_gl_context_create()) {
        fprintf(stderr, "  FAIL %s: no GL context for the producer\n", s_case);
        return 1;
    }
    if (s_zc_frame == &k_zc_frame) {
    shared = nv2a_gl_context_shared();
    glGenTextures(1, &src);
    glBindTexture(GL_TEXTURE_2D, src);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, FW, FH, 0, GL_RGBA, GL_UNSIGNED_BYTE, s_zc_rgbx);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
    glGenFramebuffers(1, &s_zc_src_fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, s_zc_src_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, src, 0);
    printf("  %s: producer context %s the window's\n", s_case, shared ? "shares" : "does not share");
    CHECK(shared == want_shared);
    }

    if (strstr(s_case, "big")) {
        if (want_shared) {   /* else the frame is pixels: nothing on the GPU to make small */
#if ZC_VULKAN
            s_zc_frame = s_zc_frame == &k_vk_frame ? &k_vk_big : &k_zc_big;
#else
            s_zc_frame = &k_zc_big;
#endif
            if (zc_shot(&b)) {
                struct timespec t0, t1;
                check_state_picture();
                clock_gettime(CLOCK_MONOTONIC, &t0);
                CHECK(state_picture_ok());
                clock_gettime(CLOCK_MONOTONIC, &t1);
                printf("  %s: a 2560x1920 frame's picture in %.1f ms\n", s_case,
                       (double)(t1.tv_sec - t0.tv_sec) * 1e3 + (double)(t1.tv_nsec - t0.tv_nsec) / 1e6);
                if (zc_shot(&c))   /* the window draws as before */
                    CHECK(pixels_off(&b, &c, 0, 0, WW, WH) == 0);
                else
                    s_fail = 1;
            } else
                s_fail = 1;
            CHECK(s_zc_renders > 0);
        }
        free(b.rgb);
        free(c.rgb);
        free(bgrx);
        free(s_zc_rgbx);
        return s_fail;
    }
    if (!strcmp(s_case, "gpuvkneon")) {
        if (zc_shot(&b))
            check_colours(&b, HOST_SHADER_NEON);
        else
            s_fail = 1;
        CHECK(want_shared ? s_zc_renders > 0 : s_zc_pixels > 0);
        free(b.rgb);
        free(bgrx);
        free(s_zc_rgbx);
        return s_fail;
    }
    if (!strcmp(s_case, "gpuscan")) {
        /* The picture shader's pass over a zero-copy frame. */
        if (zc_shot(&b))
            check_scanlines(&b);
        else
            s_fail = 1;
        CHECK(want_shared ? s_zc_renders > 0 : s_zc_pixels > 0);
        free(b.rgb);
        free(bgrx);
        free(s_zc_rgbx);
        return s_fail;
    }
    if (!strcmp(s_case, "gpuoverlay")) {
        if (zc_shot(&b)) {
            int lit = 0;
            for (int y = 0; y < WH; y++)
                for (int x = 0; x < WW; x++)
                    lit += (x >= 128 || y >= 128) && abs(at(&b, x, y, 1) - 128) > 8;
            printf("  %s: %d pixels of overlay over the frame (%d zero-copy renders)\n", s_case, lit, s_zc_renders);
            CHECK(lit > 500);
        } else
            s_fail = 1;
        CHECK(want_shared ? s_zc_renders > 0 : s_zc_pixels > 0);
        free(b.rgb);
        free(bgrx);
        free(s_zc_rgbx);
        return s_fail;
    }

    if (shot(bgrx, FW, FH, XBOX_FB_HOST_BGRX8888, &a) && zc_shot(&b)) {
        int off = pixels_off(&a, &b, 0, 0, WW, WH);
        printf("  %s: zero-copy picture %d pixels off the read-back one (%d renders, %d pixel fallbacks)\n",
               s_case, off, s_zc_renders, s_zc_pixels);
        CHECK(off == 0);
        check_plain(&b);
        CHECK(want_shared ? s_zc_renders > 0 && s_zc_pixels == 0 : s_zc_renders == 0 && s_zc_pixels > 0);
        {
            /* A screenshot from this thread: the main thread reads the texture back. */
            char bmp[600];
            int col[3] = { 0, 0, 0 };
            snprintf(bmp, sizeof bmp, "%s/zc.bmp", s_dir);
            CHECK(xbox_FramebufferDumpBmp(bmp) == 0);
            CHECK(read_bmp_centre(bmp, col));
            printf("  %s: screenshot centre %d %d %d\n", s_case, col[0], col[1], col[2]);
            CHECK(col[0] == 128 && col[1] == 128 && col[2] == 128);
            unlink(bmp);
        }
        check_state_picture();
        /* The shader badge over the zero-copy picture. */
        host_shader_progress_set(1, 2);
        sleep_ms(300);
        if (zc_shot(&c)) {
            int badge = pixels_off(&b, &c, 0, 0, WW / 2, WH / 4);
            int rest = pixels_off(&b, &c, 0, WH / 2, WW, WH);
            printf("  %s: badge %d pixels, %d elsewhere\n", s_case, badge, rest);
            CHECK(badge > 100 && rest == 0);
        } else
            s_fail = 1;
        host_shader_progress_set(0, 0);
    } else
        s_fail = 1;
    free(a.rgb);
    free(b.rgb);
    free(c.rgb);
    free(bgrx);
    free(s_zc_rgbx);
    return s_fail;
}

#endif

static int guest_main(void)
{
    Ppm p = { 0 };
    int rgbx = !strcmp(s_case, "rgbx");
    uint32_t *px;

#if ZC_CASES
    if (!strncmp(s_case, "gpu", 3))
        return gpu_case();
#endif

    if (!strcmp(s_case, "sharp") || !strcmp(s_case, "linear")) {
        /* Not 640x480: the presenter filters it linearly (the plain copy), the sharp preset blends itself. */
        px = malloc(SW * SH * 4);
        for (int y = 0; y < SH; y++)
            for (int x = 0; x < SW; x++)
                px[y * SW + x] = x < SW / 2 ? 0x00000000u : 0x00FFFFFFu;
        if (shot(px, SW, SH, XBOX_FB_HOST_BGRX8888, &p)) {
            int n = edge_columns(&p);
            printf("  %s: %d blended columns at the edge\n", s_case, n);
            CHECK(mean(&p, 0, 400, 400, 560, 1) < 3 && mean(&p, 880, 400, WW, 560, 1) > 252);   /* the frame drawn */
            if (!strcmp(s_case, "sharp")) {
                CHECK(xbox_FramebufferWindowShaderActive() == HOST_SHADER_SHARP);
                CHECK(n <= 2);   /* 4.27x: the blend over 1/4 texel, at most a column or two */
            } else
                CHECK(n >= 3);
        } else
            s_fail = 1;
        free(px);
        free(p.rgb);
        return s_fail;
    }
    px = grey_frame(rgbx);
    if (!shot(px, FW, FH, rgbx ? XBOX_FB_HOST_RGBX8888 : XBOX_FB_HOST_BGRX8888, &p)) {
        free(px);
        return 1;
    }
    if (!strcmp(s_case, "none") || !strcmp(s_case, "rgbx") || !strcmp(s_case, "scanlines"))
        check_state_picture();
    if (!strcmp(s_case, "live")) {
        /* The in-game menu's live change (xbox_FramebufferWindowSetShader): started without one, scanlines from the
         * window's next turn, then lcd, which an Xbox frame draws as none. */
        CHECK(xbox_FramebufferWindowShaderActive() == HOST_SHADER_NONE);
        check_plain(&p);
        free(p.rgb);
        p.rgb = NULL;
        xbox_FramebufferWindowSetShader(HOST_SHADER_SCANLINES, -1, 0, 0);
        for (int i = 0; i < 200 && xbox_FramebufferWindowShaderActive() != HOST_SHADER_SCANLINES; i++)
            sleep_ms(10);
        CHECK(xbox_FramebufferWindowShaderActive() == HOST_SHADER_SCANLINES);
        if (shot(px, FW, FH, XBOX_FB_HOST_BGRX8888, &p))
            check_scanlines(&p);
        else
            s_fail = 1;
        xbox_FramebufferWindowSetShader(HOST_SHADER_LCD, -1, 0, 50);
        for (int i = 0; i < 200 && xbox_FramebufferWindowShaderActive() != HOST_SHADER_NONE; i++)
            sleep_ms(10);
        CHECK(xbox_FramebufferWindowShaderActive() == HOST_SHADER_NONE);
    } else if (!strcmp(s_case, "none") || !strcmp(s_case, "lcd") || !strcmp(s_case, "fail")) {
        CHECK(xbox_FramebufferWindowShaderActive() == HOST_SHADER_NONE);
        check_plain(&p);
    } else if (!strcmp(s_case, "scanlines") || !strcmp(s_case, "rgbx") || !strcmp(s_case, "override")) {
        CHECK(xbox_FramebufferWindowShaderActive() == HOST_SHADER_SCANLINES);
        check_scanlines(&p);
        if (!strcmp(s_case, "scanlines")) {
            /* The screenshot stays the raw frame. */
            char bmp[600];
            int c[3] = { 0, 0, 0 };
            snprintf(bmp, sizeof bmp, "%s/shot.bmp", s_dir);
            for (int i = 0; i < 3; i++) {   /* the screenshot reads the slot behind the one on screen: fill it */
                xbox_FramebufferWindowPresentHost(px, FW, FH, FW * 4u, XBOX_FB_HOST_BGRX8888);
                sleep_ms(30);
            }
            CHECK(xbox_FramebufferDumpBmp(bmp) == 0);
            CHECK(read_bmp_centre(bmp, c));
            CHECK(c[0] == 128 && c[1] == 128 && c[2] == 128);
            unlink(bmp);
        }
    } else if (!strcmp(s_case, "keys")) {
        /* F12 from the event queue (the window's turn writes the frame shown), then F11 and Alt+Enter. */
        char dir[600], bmp[900] = "";
        int c[3] = { 0, 0, 0 };
        snprintf(dir, sizeof dir, "%s/keys", s_dir);
        for (int i = 0; i < 3; i++) {   /* the screenshot reads the slot behind the one on screen: fill it */
            xbox_FramebufferWindowPresentHost(px, FW, FH, FW * 4u, XBOX_FB_HOST_BGRX8888);
            sleep_ms(30);
        }
        SDL_Event e;
        memset(&e, 0, sizeof e);
        e.type = SDL_KEYDOWN;
        e.key.state = SDL_PRESSED;
        e.key.keysym.scancode = SDL_SCANCODE_F12;
        SDL_PushEvent(&e);
        for (int i = 0; i < 200 && !bmp[0]; i++) {
            DIR *d = opendir(dir);
            for (struct dirent *de; d && (de = readdir(d));)
                if (strstr(de->d_name, ".bmp"))
                    snprintf(bmp, sizeof bmp, "%s/%s", dir, de->d_name);
            if (d)
                closedir(d);
            if (!bmp[0])
                sleep_ms(10);
        }
        printf("  keys: F12 wrote %s\n", bmp[0] ? bmp : "nothing");
        CHECK(bmp[0] && strstr(bmp, "/Xbox_Recomp-") != NULL);
        CHECK(bmp[0] && read_bmp_centre(bmp, c));
        CHECK(c[0] == 128 && c[1] == 128 && c[2] == 128);
        if (bmp[0])
            unlink(bmp);
        rmdir(dir);
        SDL_Window *win = SDL_GetWindowFromID(1);
        CHECK(win != NULL);
        e.key.keysym.scancode = SDL_SCANCODE_F11;
        SDL_PushEvent(&e);
        int full = 0;
        for (int i = 0; i < 200 && win && !(full = (SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN) != 0); i++)
            sleep_ms(10);
        CHECK(full);
        e.key.keysym.scancode = SDL_SCANCODE_RETURN;
        e.key.keysym.mod = KMOD_LALT;
        SDL_PushEvent(&e);
        for (int i = 0; i < 200 && win && (full = (SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN) != 0); i++)
            sleep_ms(10);
        CHECK(!full);
        printf("  keys: F11 / Alt+Enter toggled fullscreen\n");
    } else if (!strcmp(s_case, "fxaa") || !strcmp(s_case, "cas")) {
        int bad = 0;
        CHECK(xbox_FramebufferWindowShaderActive() == (s_case[0] == 'f' ? HOST_SHADER_FXAA : HOST_SHADER_CAS));
        for (int y = 200; y < WH; y += 3)   /* away from the red block's edges, which both may touch */
            for (int x = 200; x < WW; x += 3)
                for (int c = 0; c < 3; c++)
                    bad += abs(at(&p, x, y, c) - 128) > 2;
        CHECK(bad == 0);
        CHECK(mean(&p, 16, 16, 112, 112, 0) > 240 && mean(&p, 16, 16, 112, 112, 2) < 15);
    } else if (!strcmp(s_case, "film") || !strcmp(s_case, "neon") || !strcmp(s_case, "pocket")) {
        check_colours(&p, s_case[0] == 'f' ? HOST_SHADER_FILM : s_case[0] == 'n' ? HOST_SHADER_NEON : HOST_SHADER_POCKET);
    } else if (!strcmp(s_case, "crt")) {
        CHECK(xbox_FramebufferWindowShaderActive() == HOST_SHADER_CRT);
        /* gl_FragCoord.x 0, 1, 2 of every 3: red, green, blue. */
        CHECK(column_lead(&p, 0, 0) && column_lead(&p, 1, 1) && column_lead(&p, 2, 2));
        CHECK(mean(&p, 200, 402, 1200, 403, 1) < mean(&p, 200, 400, 1200, 401, 1) - 20);   /* its scanlines */
    } else if (!strcmp(s_case, "curve")) {
        CHECK(mean(&p, 0, 0, 8, 8, 0) < 2 && mean(&p, WW - 8, WH - 8, WW, WH, 1) < 2);
        CHECK(mean(&p, 600, 400, 680, 404, 1) > 60);   /* the middle still drawn */
    }
    free(px);
    free(p.rgb);
    return s_fail;
}

typedef struct {
    const char *name, *shader, *xbox_shader, *extra_k, *extra_v;
} Case;

static const Case k_cases[] = {
    { "none", NULL, NULL, NULL, NULL },
    { "scanlines", "scanlines", NULL, NULL, NULL },
    { "rgbx", "scanlines", NULL, NULL, NULL },
    { "crt", "crt", NULL, NULL, NULL },
    { "curve", "crt", NULL, "RECOMP_SHADER_CURVATURE", "100" },
    { "sharp", "sharp", NULL, NULL, NULL },
    { "linear", NULL, NULL, NULL, NULL },
    { "lcd", "lcd", NULL, NULL, NULL },
    { "fxaa", "fxaa", NULL, NULL, NULL },
    { "cas", "cas", NULL, NULL, NULL },
    { "film", "film", NULL, NULL, NULL },
    { "neon", "neon", NULL, NULL, NULL },
    { "pocket", "pocket", NULL, NULL, NULL },
    { "override", "crt", "scanlines", NULL, NULL },
    { "fail", "crt", NULL, "RECOMP_SHADER_TEST_FAIL", "crt" },
    { "live", NULL, NULL, NULL, NULL },
    { "keys", NULL, NULL, "RECOMP_SCREENSHOT_DIR", NULL },
#if ZC_CASES
    { "gpu", NULL, NULL, NULL, NULL },
    { "gpuoverlay", NULL, NULL, "RECOMP_OVERLAY", "1" },
    { "gpuscan", "scanlines", NULL, NULL, NULL },
    { "gpubig", NULL, NULL, NULL, NULL },
    { "gpuoff", NULL, NULL, "RECOMP_GPU_ZERO_COPY", "0" },
#if ZC_VULKAN
    { "gpuvk", NULL, NULL, NULL, NULL },
    { "gpuvkneon", "neon", NULL, NULL, NULL },
    { "gpuvkbig", NULL, NULL, NULL, NULL },
#endif
#endif
};

/* Runs fn in a child under a time limit; its exit status (-1: killed or crashed). */
static int run_child(int (*fn)(const void *), const void *arg, int timeout_s)
{
    pid_t pid = fork();
    int st = 0;

    if (pid < 0)
        return -1;
    if (pid == 0)
        _exit(fn(arg));
    for (int i = 0; i < timeout_s * 20; i++) {
        pid_t r = waitpid(pid, &st, WNOHANG);
        if (r == pid)
            return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
        sleep_ms(50);
    }
    kill(pid, SIGKILL);
    waitpid(pid, &st, 0);
    fprintf(stderr, "  child %d timed out\n", (int)pid);
    return -1;
}

static int case_child(const void *arg)
{
    const Case *c = arg;

    s_case = c->name;
    s_fail = 0;   /* the parent's verdict so far is not this case's */
    setenv("RECOMP_FB_WINDOW", "1", 1);
    setenv("RECOMP_WINDOW_SCALE", "2", 1);
    setenv("RECOMP_PRESENT_VSYNC", "0", 1);
    unsetenv("RECOMP_HEADLESS");
    unsetenv("RECOMP_LSFG");
    unsetenv("RECOMP_OVERLAY");
    if (!strncmp(c->name, "gpuvk", 5))
        setenv("RECOMP_GPU", "vulkan", 1);
    else if (!strncmp(c->name, "gpu", 3))
        setenv("RECOMP_GPU", "1", 1);   /* the window shares its context with the GL back end's */
    else
        setenv("RECOMP_GPU", "0", 1);
    unsetenv("RECOMP_ASPECT");
    unsetenv("RECOMP_SHADER_STRENGTH");
    if (c->shader)
        setenv("RECOMP_SHADER", c->shader, 1);
    else
        unsetenv("RECOMP_SHADER");
    if (c->xbox_shader)
        setenv("RECOMP_XBOX_SHADER", c->xbox_shader, 1);
    else
        unsetenv("RECOMP_XBOX_SHADER");
    if (c->extra_k && !strcmp(c->extra_k, "RECOMP_SCREENSHOT_DIR")) {
        char dir[600];
        snprintf(dir, sizeof dir, "%s/keys", s_dir);
        setenv("RECOMP_SCREENSHOT_DIR", dir, 1);
    } else if (c->extra_k)
        setenv(c->extra_k, c->extra_v, 1);
    return xbox_HostWindowMain(guest_main);
}

/* 0 when SDL can make a renderer of that name here. */
static int probe_child(const void *arg)
{
    const char *name = arg;
    SDL_Window *w;
    SDL_Renderer *r;
    SDL_RendererInfo ri;
    int ok = 0;

    setenv("SDL_RENDER_DRIVER", name, 1);   /* the environment wins over a hint: the parent may have set it */
    if (SDL_Init(SDL_INIT_VIDEO) != 0)
        return 1;
    w = SDL_CreateWindow("probe", 0, 0, 64, 64, SDL_WINDOW_HIDDEN);
    r = w ? SDL_CreateRenderer(w, -1, 0) : NULL;
    if (r && SDL_GetRendererInfo(r, &ri) == 0 && !strcmp(ri.name, name))
        ok = 1;
    else
        printf("fb_present_sdl: %s renderer: %s\n", name, r ? ri.name : SDL_GetError());
    if (r)
        SDL_DestroyRenderer(r);
    if (w)
        SDL_DestroyWindow(w);
    SDL_Quit();
    return ok ? 0 : 1;
}

/* 31 flips 10 ms apart with no window: 30 host frames, nothing shown, the line logged once over the run. */
static int perf_headless(void)
{
    uint32_t *px = grey_frame(0);
    char line[1024];
    int fail = 0;

    s_case = "perf";
    for (int i = 0; i < 31; i++) {
        xbox_FramebufferWindowFrameStats(10);
        CHECK(xbox_FramebufferWindowPresentHost(px, FW, FH, FW * 4u, XBOX_FB_HOST_BGRX8888) == 0);
        sleep_ms(10);
    }
    xbox_FramebufferWindowPerfLog();
    host_perf_last_line(1, line, sizeof line);
    printf("xbox perf over the run: %s\n", line);
    CHECK(strncmp(line, "speed ? (", 9) == 0 && strstr(line, " fps); render 0.0 present ") != NULL);
    CHECK(strstr(line, " idle 0.0 guest ") != NULL && strstr(line, " > 16.7 ms, ") != NULL);
    CHECK(strstr(line, " of 30 frames; shown 0.0 fps, busy ") != NULL);
    xbox_FramebufferWindowPerfLog();   /* once: the second does nothing */
    fail = s_fail;
    free(px);
    printf("fb_present_sdl perf (headless) %s\n", fail ? "FAIL" : "PASS");
    return fail;
}

int main(int argc, char **argv)
{
    static const char *const k_renderers[] = { "opengl", "opengles2" };
    const char *tmp = getenv("TMPDIR");
    int ran = 0;

    setvbuf(stdout, NULL, _IONBF, 0);   /* nothing buffered is copied into the children */

    if (argc <= 1 || !strcmp(argv[1], "perf")) {
        if (perf_headless() != 0)
            return 1;
        if (argc > 1)
            return 0;
    }
    if (getenv("XBR_BUILD_ONLY") && getenv("XBR_BUILD_ONLY")[0]) {
        printf("fb_present_sdl: XBR_BUILD_ONLY, skipped\n");
        return 77;
    }
#if defined(__linux__)
    if (!(getenv("DISPLAY") && getenv("DISPLAY")[0]) && !(getenv("WAYLAND_DISPLAY") && getenv("WAYLAND_DISPLAY")[0])) {
        printf("fb_present_sdl: no display, skipped\n");
        return 77;
    }
#endif
    snprintf(s_dir, sizeof s_dir, "%s/xbr_fbsdl_%d", tmp && tmp[0] ? tmp : "/tmp", (int)getpid());
    if (mkdir(s_dir, 0700) != 0 && errno != EEXIST) {
        perror(s_dir);
        return 1;
    }
    for (size_t r = 0; r < sizeof k_renderers / sizeof k_renderers[0]; r++) {
        if (run_child(probe_child, k_renderers[r], 30) != 0) {
            printf("fb_present_sdl: no %s renderer here, its cases skipped\n", k_renderers[r]);
            continue;
        }
        setenv("SDL_RENDER_DRIVER", k_renderers[r], 1);
        for (size_t i = 0; i < sizeof k_cases / sizeof k_cases[0]; i++) {
            if (argc > 1 && strcmp(argv[1], k_cases[i].name))   /* fb_present_sdl_test [case] */
                continue;
            int rc = run_child(case_child, &k_cases[i], 60);
            printf("fb_present_sdl %-9s %-10s %s\n", k_renderers[r], k_cases[i].name, rc == 0 ? "PASS" : "FAIL");
            if (rc != 0)
                s_fail = 1;
        }
        ran = 1;
    }
    rmdir(s_dir);
    if (!ran) {
        printf("fb_present_sdl: no GL renderer, skipped\n");
        return 77;
    }
    return s_fail;
}
