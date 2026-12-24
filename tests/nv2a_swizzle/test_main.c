/* The swizzled copies of d3d8_swizzle.h and the surface conversions of nv2a_rt.h against their definition, one pixel and
 * one offset at a time, for every size and format a surface or a texture can have: the same bytes, and none outside.
 * `time`: how long both take, for a build with optimisation. */
#include "nv2a_rt.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static int s_bad, s_checks;
#define CHECK(c, ...) do { s_checks++; if (!(c)) { s_bad++; printf("FAIL " __VA_ARGS__); puts(""); } } while (0)

/* ---- the definition ---- */

static size_t off_of(const Nv2aRtLayout *l, uint32_t x, uint32_t y)
{
    return l->swz ? (size_t)swizzle_offset(x, y, l->w, l->h) * l->bpp : (size_t)y * l->pitch + (size_t)x * l->bpp;
}

static void ref_rgba(const Nv2aRtLayout *l, const uint8_t *p, uint8_t *o)
{
    uint32_t t = p[0] | (uint32_t)p[1] << 8;

    o[3] = 0xFF;
    if (l->bpp == 4) {
        o[0] = p[2]; o[1] = p[1]; o[2] = p[0]; o[3] = p[3];
    } else if (l->cfmt == 1 || l->cfmt == 2) {
        o[0] = (uint8_t)(((t >> 10 & 31) * 255 + 15) / 31);
        o[1] = (uint8_t)(((t >> 5 & 31) * 255 + 15) / 31);
        o[2] = (uint8_t)(((t & 31) * 255 + 15) / 31);
    } else {
        o[0] = (uint8_t)((t >> 11) << 3); o[1] = (uint8_t)((t >> 5 & 63) << 2); o[2] = (uint8_t)((t & 31) << 3);
    }
}

static void ref_load(const Nv2aRtLayout *l, const uint8_t *mem, uint32_t w0, uint32_t h0, uint8_t *rgba)
{
    uint32_t x, y;

    for (y = 0; y < l->h; y++)
        for (x = y < h0 ? w0 : 0; x < l->w; x++)
            ref_rgba(l, mem + off_of(l, x, y), rgba + ((size_t)y * l->w + x) * 4);
}

static void ref_store(const Nv2aRtLayout *l, const uint8_t *buf, int argb, uint8_t *mem)
{
    uint32_t x, y;

    for (y = 0; y < l->h; y++)
        for (x = 0; x < l->w; x++, buf += 4) {
            uint8_t *p = mem + off_of(l, x, y), r = buf[argb ? 2 : 0], g = buf[1], b = buf[argb ? 0 : 2];
            uint32_t v;
            if (l->bpp == 4) {
                p[0] = b; p[1] = g; p[2] = r; p[3] = buf[3];
                continue;
            }
            v = l->cfmt == 1 || l->cfmt == 2 ? (l->cfmt == 2 ? 0x8000u : 0) | (uint32_t)(r >> 3) << 10 | (uint32_t)(g >> 3) << 5 | b >> 3
                                             : (uint32_t)(r >> 3) << 11 | (uint32_t)(g >> 2) << 5 | b >> 3;
            p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
        }
}

static void ref_unswizzle(uint8_t *lin, uint8_t *swz, uint32_t w, uint32_t h, uint32_t d, uint32_t bpp, int back)
{
    uint32_t x, y, z;

    for (z = 0; z < d; z++)
        for (y = 0; y < h; y++)
            for (x = 0; x < w; x++, lin += bpp) {
                uint8_t *s = swz + (size_t)(d > 1 ? xbox_swizzle_offset_3d(x, y, z, w, h, d) : swizzle_offset(x, y, w, h)) * bpp;
                memcpy(back ? s : lin, back ? lin : s, bpp);
            }
}

/* ---- */

#define PAD 256
static uint32_t s_seed = 1;
static uint32_t rnd(void) { return (s_seed = s_seed * 1103515245u + 12345u) >> 8; }
static void noise(uint8_t *p, size_t n) { size_t i; for (i = 0; i < n; i++) p[i] = (uint8_t)rnd(); }

/* n bytes between two guards, and 1 byte off any alignment; both copies start the same. */
static uint8_t *s_a, *s_b, *s_in, *s_snap, *s_mask;
#define A (s_a + PAD + 1)
#define B (s_b + PAD + 1)
static void start(size_t n) { memset(s_a, 0xA5, n + 2 * PAD); memcpy(s_b, s_a, n + 2 * PAD); }
static int same(size_t n) { return memcmp(s_a, s_b, n + 2 * PAD) == 0; }

static void rect(uint32_t w, uint32_t h, uint32_t d, uint32_t bpp)
{
    size_t n = (size_t)w * h * d * bpp;

    start(n);
    if (d > 1) xbox_unswizzle_box(A, s_in, w, h, d, bpp); else xbox_unswizzle_rect(A, s_in, w, h, bpp);
    ref_unswizzle(B, s_in, w, h, d, bpp, 0);
    CHECK(same(n), "unswizzle %ux%ux%u, %u bytes", w, h, d, bpp);
    start(n);
    if (d > 1) xbox_swizzle_box(A, s_in, w, h, d, bpp); else xbox_swizzle_rect(A, s_in, w, h, bpp);
    ref_unswizzle(s_in, B, w, h, d, bpp, 1);
    CHECK(same(n), "swizzle %ux%ux%u, %u bytes", w, h, d, bpp);
}

/* how: 0 a few pixels changed, 1 a box, 2 every pixel, 3 only bytes between the rows (or nothing) */
static void diff(const Nv2aRtLayout *l, int how)
{
    uint32_t len = nv2a_rt_len(l), x, y, i, px = 0, runs = 0, x0 = l->w, y0 = l->h, x1 = 0, y1 = 0, bad = 0;
    Nv2aRtDiff d;

    memcpy(s_snap, s_in, len);
    if (how == 0)
        for (i = 0; i < 9; i++)
            s_in[off_of(l, rnd() % l->w, rnd() % l->h) + rnd() % l->bpp] ^= 0x40;
    if (how == 1)
        for (y = l->h / 4; y <= l->h / 2 && y < l->h; y++)
            for (x = l->w / 3; x <= l->w / 2 && x < l->w; x++)
                s_in[off_of(l, x, y)] ^= 1;
    if (how == 2)
        for (i = 0; i < len; i++)
            s_in[i] ^= 0x81;
    if (how == 3 && !l->swz && l->h > 1 && l->pitch > l->w * l->bpp)
        s_in[l->w * l->bpp] ^= 1;
    start((size_t)l->w * l->h * 4);
    memset(s_mask, 0x77, (size_t)l->w * l->h + 1);
    nv2a_rt_diff(l, s_in, s_snap, A, s_mask, &d);
    for (y = 0; y < l->h; y++) {
        uint32_t prev = 0;
        for (x = 0; x < l->w; x++) {
            uint32_t ch = memcmp(s_in + off_of(l, x, y), s_snap + off_of(l, x, y), l->bpp) != 0;
            uint8_t want[4], *got = A + ((size_t)y * l->w + x) * 4;
            ref_rgba(l, s_in + off_of(l, x, y), want);
            bad += s_mask[(size_t)y * l->w + x] != ch;
            bad += memcmp(got, want, 4) != 0 && (ch || memcmp(got, "\xA5\xA5\xA5\xA5", 4) != 0);
            if (ch) {
                px++;
                runs += !prev;
                if (x < x0) x0 = x;
                if (x >= x1) x1 = x + 1;
                if (y < y0) y0 = y;
                y1 = y + 1;
            }
            prev = ch;
        }
    }
    CHECK(!bad && s_mask[(size_t)l->w * l->h] == 0x77 && d.px == px && d.runs == runs && d.x0 == x0 && d.y0 == y0 && d.x1 == x1 && d.y1 == y1,
          "diff %d, %ux%u, %u bytes, swizzled %u: %u wrong, %u/%u pixels, %u/%u runs", how, l->w, l->h, l->bpp, l->swz & 1, bad,
          d.px, px, d.runs, runs);
    nv2a_rt_fill_box(l, s_in, A, &d);
    for (bad = 0, y = d.y0; y < d.y1; y++)
        for (x = d.x0; x < d.x1; x++) {
            uint8_t want[4];
            ref_rgba(l, s_in + off_of(l, x, y), want);
            bad += memcmp(A + ((size_t)y * l->w + x) * 4, want, 4) != 0;
        }
    CHECK(!bad, "box %d, %ux%u, %u bytes, swizzled %u: %u wrong", how, l->w, l->h, l->bpp, l->swz & 1, bad);
}

static void surface(uint32_t w, uint32_t h, uint32_t bpp, uint32_t cfmt, uint32_t swz)
{
    Nv2aRtLayout l = { 0, 0, bpp, w, h, swz, cfmt };
    size_t rgba = (size_t)w * h * 4;
    uint32_t len, part[4][2] = { { 0, 0 }, { w / 2, h / 2 }, { w, h / 2 }, { w / 3, h } }, i;
    int argb;

    l.pitch = swz ? 0 : w * bpp + (w & 7) * 4;
    len = nv2a_rt_len(&l);
    for (i = 0; i < 4; i++) {
        start(rgba);
        nv2a_rt_load_outside(&l, s_in, part[i][0], part[i][1], A);
        ref_load(&l, s_in, part[i][0], part[i][1], B);
        CHECK(same(rgba), "load %ux%u but %ux%u, %u bytes, format %u, swizzled %u", w, h, part[i][0], part[i][1], bpp, cfmt, swz & 1);
    }
    for (argb = 0; argb < 2; argb++) {
        start(len);
        nv2a_rt_store(&l, s_in, argb, A);
        ref_store(&l, s_in, argb, B);
        CHECK(same(len), "store %ux%u, argb %d, %u bytes, format %u, swizzled %u", w, h, argb, bpp, cfmt, swz & 1);
    }
    for (i = 0; i < 4; i++)
        diff(&l, (int)i);
}

static double now_ms(void) { struct timespec t; timespec_get(&t, TIME_UTC); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
#define TIME(what, ref, own) do { double t_[2] = { 1e9, 1e9 }, t; int k; \
    for (k = 0; k < 15; k++) { t = now_ms(); ref; t = now_ms() - t; if (t < t_[0]) t_[0] = t; \
                               t = now_ms(); own; t = now_ms() - t; if (t < t_[1]) t_[1] = t; } \
    printf("%-34s definition %8.3f ms, ours %7.3f ms\n", what, t_[0], t_[1]); } while (0)

static void timing(void)
{
    Nv2aRtLayout s32 = { 0, 0, 4, 512, 512, 1, 8 }, l32 = { 0, 2560, 4, 640, 480, 0, 8 }, l16 = { 0, 1280, 2, 640, 480, 0, 3 };

    TIME("unswizzle 512x512x32", ref_unswizzle(B, s_in, 512, 512, 1, 4, 0), xbox_unswizzle_rect(A, s_in, 512, 512, 4));
    TIME("load swizzled 512x512x32", ref_load(&s32, s_in, 0, 0, B), nv2a_rt_load(&s32, s_in, A));
    TIME("store swizzled 512x512x32", ref_store(&s32, s_in, 0, B), nv2a_rt_store(&s32, s_in, 0, A));
    TIME("load 640x480x32", ref_load(&l32, s_in, 0, 0, B), nv2a_rt_load(&l32, s_in, A));
    TIME("store 640x480x32", ref_store(&l32, s_in, 0, B), nv2a_rt_store(&l32, s_in, 0, A));
    TIME("store 640x480x16", ref_store(&l16, s_in, 0, B), nv2a_rt_store(&l16, s_in, 0, A));
}

int main(int c, char **v)
{
    static const uint32_t cf[] = { 1, 2, 3, 8 }, width[] = { 1, 3, 63, 64, 65, 130, 640 };
    size_t max = 1024u * 1024 * 4 + 2 * PAD + 16;
    uint32_t lw, lh, ld, bpp, f, i;

    s_a = malloc(max); s_b = malloc(max); s_in = malloc(max); s_snap = malloc(max); s_mask = malloc(max);
    if (!s_a || !s_b || !s_in || !s_snap || !s_mask)
        return 1;
    noise(s_in, max);
    if (c > 1 && !strcmp(v[1], "time")) {
        timing();
        return 0;
    }
    for (bpp = 1; bpp <= 8; bpp++)
        for (i = 0; i < 1u << bpp; i++)
            CHECK(d3d8_expand_channel(i, bpp) == i * 255u / ((1u << bpp) - 1u), "%u of %u bits", i, bpp);
    for (lw = 0; lw <= 8; lw++)
        for (lh = 0; lh <= 8; lh++) {
            for (bpp = 1; bpp <= 4; bpp <<= 1) {
                rect(1u << lw, 1u << lh, 1, bpp);
                for (ld = 1; ld <= 3 && lw + lh < 11; ld++)
                    rect(1u << lw, 1u << lh, 1u << ld, bpp);
            }
            for (f = 0; f < 4; f++)
                surface(1u << lw, 1u << lh, f == 3 ? 4 : 2, cf[f], 1u | lw << 8 | lh << 16);
        }
    rect(1024, 512, 1, 4);
    for (i = 0; i < 7; i++)
        for (f = 0; f < 4; f++)
            surface(width[i], i & 1 ? 1 : 37, f == 3 ? 4 : 2, cf[f], 0);
    printf("%d checks, %d failed\n", s_checks, s_bad);
    return s_bad != 0;
}
