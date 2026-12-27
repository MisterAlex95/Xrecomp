/* A colour surface in guest memory, as the GPU back ends read and write it: its layout, and the conversion between its
 * pixels and the RGBA8 texture a back end draws into. Shared by nv2a_gl.c and nv2a_vk.c, so that both store the same
 * bytes; no graphics API here. */
#ifndef XBOXRECOMP_NV2A_RT_H
#define XBOXRECOMP_NV2A_RT_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "d3d/d3d8_swizzle.h"
#include "nv2a_backend.h"

/* w x h pixels of bpp bytes (2 or 4) at guest address va, rows pitch bytes apart, or in Morton order
 * (swz: 0, or 1 | log2w << 8 | log2h << 16). cfmt: SET_SURFACE_FORMAT's colour format (bits 0-3). */
typedef struct {
    uint32_t va, pitch, bpp, w, h, swz, cfmt;
} Nv2aRtLayout;

/* The layout surface s draws into (the whole rows, from (0, 0) to the end of its clip). 0: not one a back end holds. */
static inline int nv2a_rt_layout(const Nv2aSurface *s, Nv2aRtLayout *l)
{
    l->va = s->color_va;
    l->pitch = s->pitch;
    l->bpp = s->bytes_per_pixel;
    l->cfmt = s->format & 0xF;
    l->swz = 0;
    if (l->bpp != 2 && l->bpp != 4)
        return 0;
    if (((s->format >> 8) & 0xF) == 2) {
        uint32_t lw = (s->format >> 16) & 0xF, lh = (s->format >> 24) & 0xF;
        l->w = 1u << lw;
        l->h = 1u << lh;
        l->swz = 1u | lw << 8 | lh << 16;
    } else {
        if (!s->pitch)
            return 0;
        l->w = s->pitch / l->bpp;
        l->h = s->clip_y + s->height;
        if (l->w < s->clip_x + s->width)
            l->w = s->clip_x + s->width;
    }
    return l->w && l->h && l->w <= 4096 && l->h <= 4096;
}

/* Bytes of guest memory the surface spans. */
static inline uint32_t nv2a_rt_len(const Nv2aRtLayout *l)
{
    if (l->swz)
        return l->w * l->h * l->bpp;
    return l->h ? l->pitch * (l->h - 1) + l->w * l->bpp : 0;
}

/* What tells two cached textures at one address apart: the pitch only for a linear format, the palette only for the
 * paletted one. The words of another texture stay in both registers, and each value made one more copy of the same
 * texture. */
static inline uint32_t nv2a_tex_key_pitch(const Nv2aTexture *t)
{
    return d3d8_format_is_swizzled(t->color) || d3d8_format_dxt_block_bytes(t->color) ? 0 : t->pitch;
}

static inline uint32_t nv2a_tex_key_palette(const Nv2aTexture *t)
{
    return t->color == 0x0B ? t->palette : 0;
}

/* Bytes 0 and 2 change places. Turning the halves round first is one instruction a vector on arm64 (rev32). */
static inline uint32_t nv2a_rt_swap_rb(uint32_t c)
{
    return ((c << 16 | c >> 16) & 0x00FF00FFu) | (c & 0xFF00FF00u);
}

/* n guest pixels side by side at p -> RGBA bytes at o. */
static inline void nv2a_rt_rgba(const Nv2aRtLayout *l, const uint8_t *__restrict p, uint8_t *__restrict o, uint32_t n)
{
    uint32_t i, c;
    uint16_t t;

    if (l->bpp == 4) {
        for (i = 0; i < n; i++) {
            memcpy(&c, p + (size_t)i * 4, 4);
            c = nv2a_rt_swap_rb(c);
            memcpy(o + (size_t)i * 4, &c, 4);
        }
    } else if (l->cfmt == 0x1 || l->cfmt == 0x2) {   /* X1R5G5B5 */
        for (i = 0; i < n; i++) {
            memcpy(&t, p + (size_t)i * 2, 2);
            /* (v * 255 + 15) / 31, without the division */
            c = 0xFF000000u | (((t >> 10) & 0x1Fu) * 527u + 23u) >> 6 | ((((t >> 5) & 0x1Fu) * 527u + 23u) >> 6) << 8
              | (((t & 0x1Fu) * 527u + 23u) >> 6) << 16;
            memcpy(o + (size_t)i * 4, &c, 4);
        }
    } else {
        for (i = 0; i < n; i++) {
            memcpy(&t, p + (size_t)i * 2, 2);
            c = 0xFF000000u | ((uint32_t)t >> 11) << 3 | (((uint32_t)t >> 5) & 0x3Fu) << 10 | (t & 0x1Fu) << 19;
            memcpy(o + (size_t)i * 4, &c, 4);
        }
    }
}

/* n read-back pixels -> guest pixels side by side at o. argb says a pixel's four bytes are the word 0xAARRGGBB already
 * (desktop GL's BGRA read-back), else they are R, G, B, A. 16-bit surfaces in their own format: X1R5G5B5 (colour
 * formats 1 and 2, the X bit 0 and 1: Z1R5G5B5 / O1R5G5B5) or R5G6B5. Fable's back buffer is X1R5G5B5 (0x121), which it
 * samples as LU_X1R5G5B5. */
static inline void nv2a_rt_guest(const Nv2aRtLayout *l, const uint8_t *__restrict p, int argb, uint8_t *__restrict o,
                                 uint32_t n)
{
    const uint32_t x_bit = l->cfmt == 0x2 ? 0x8000u : 0, r = argb ? 16 : 0, b = argb ? 0 : 16;
    uint32_t i, c;
    uint16_t v;

    if (l->bpp == 4) {
        if (argb) {
            memcpy(o, p, (size_t)n * 4);
            return;
        }
        for (i = 0; i < n; i++) {
            memcpy(&c, p + (size_t)i * 4, 4);
            c = nv2a_rt_swap_rb(c);
            memcpy(o + (size_t)i * 4, &c, 4);
        }
    } else if (l->cfmt == 0x1 || l->cfmt == 0x2) {
        for (i = 0; i < n; i++) {
            memcpy(&c, p + (size_t)i * 4, 4);
            v = (uint16_t)(x_bit | ((c >> (r + 3)) & 0x1Fu) << 10 | ((c >> 11) & 0x1Fu) << 5 | ((c >> (b + 3)) & 0x1Fu));
            memcpy(o + (size_t)i * 2, &v, 2);
        }
    } else {
        for (i = 0; i < n; i++) {
            memcpy(&c, p + (size_t)i * 4, 4);
            v = (uint16_t)(((c >> (r + 3)) & 0x1Fu) << 11 | ((c >> 10) & 0x3Fu) << 5 | ((c >> (b + 3)) & 0x1Fu));
            memcpy(o + (size_t)i * 2, &v, 2);
        }
    }
}

/* A swizzled surface goes through this many pixels of its rows at a time, unswizzled on the stack. */
#define NV2A_RT_RUN 64u

/* n pixels of a swizzled surface's row, from the deposited x *ox on, side by side. */
static inline void nv2a_rt_gather(const Nv2aRtLayout *l, const uint8_t *__restrict mem, uint32_t *ox, uint32_t oy,
                                  uint32_t mx, uint8_t *__restrict o, uint32_t n)
{
    uint32_t i;

    if (l->bpp == 4)
        for (i = 0; i < n; i++, *ox = swizzle_step(*ox, mx))
            memcpy(o + (size_t)i * 4, mem + (size_t)(*ox | oy) * 4, 4);
    else
        for (i = 0; i < n; i++, *ox = swizzle_step(*ox, mx))
            memcpy(o + (size_t)i * 2, mem + (size_t)(*ox | oy) * 2, 2);
}

/* The surface at mem (its va in host memory) -> w x h RGBA pixels, but for its first w0 x h0 ones, left as they are:
 * what an image that grew from that size still lacks. */
static inline void nv2a_rt_load_outside(const Nv2aRtLayout *l, const uint8_t *mem, uint32_t w0, uint32_t h0,
                                        uint8_t *rgba)
{
    uint32_t x, y, n, r, ox, oy = 0, mx, my;
    uint8_t tmp[4 * NV2A_RT_RUN * 4];

    if (!l->swz) {
        for (y = 0; y < l->h; y++) {
            x = y < h0 ? w0 : 0;
            if (x < l->w)
                nv2a_rt_rgba(l, mem + (size_t)y * l->pitch + (size_t)x * l->bpp, rgba + ((size_t)y * l->w + x) * 4,
                             l->w - x);
        }
        return;
    }
    xbox_swizzle_masks(l->w, l->h, &mx, &my);
    if (!(w0 && h0) && xbox_swizzle_by4(l->w, l->h, l->bpp)) {
        for (y = 0; y < l->h; y += 4, oy = swizzle_step(oy, my & ~15u))
            for (x = 0, ox = 0; x < l->w; x += n) {
                n = l->w - x < NV2A_RT_RUN ? l->w - x : NV2A_RT_RUN;
                xbox_unswizzle_rows4(tmp, (size_t)n * l->bpp, mem, n, &ox, oy, mx, l->bpp);
                for (r = 0; r < 4; r++)
                    nv2a_rt_rgba(l, tmp + (size_t)r * n * l->bpp, rgba + ((size_t)(y + r) * l->w + x) * 4, n);
            }
        return;
    }
    for (y = 0; y < l->h; y++, oy = swizzle_step(oy, my)) {
        x = y < h0 ? w0 : 0;
        for (ox = swizzle_deposit(x, mx); x < l->w; x += n) {
            n = l->w - x < NV2A_RT_RUN ? l->w - x : NV2A_RT_RUN;
            nv2a_rt_gather(l, mem, &ox, oy, mx, tmp, n);
            nv2a_rt_rgba(l, tmp, rgba + ((size_t)y * l->w + x) * 4, n);
        }
    }
}

/* The whole surface. */
static inline void nv2a_rt_load(const Nv2aRtLayout *l, const uint8_t *mem, uint8_t *rgba)
{
    nv2a_rt_load_outside(l, mem, 0, 0, rgba);
}

/* w x h read-back pixels (nv2a_rt_guest's argb) -> the surface at mem, in its own format and layout. */
static inline void nv2a_rt_store(const Nv2aRtLayout *l, const uint8_t *buf, int argb, uint8_t *mem)
{
    uint32_t x, y, n, r, i, ox, oy = 0, mx, my;
    uint8_t tmp[4 * NV2A_RT_RUN * 4];

    if (!l->swz) {
        for (y = 0; y < l->h; y++)
            nv2a_rt_guest(l, buf + (size_t)y * l->w * 4, argb, mem + (size_t)y * l->pitch, l->w);
        return;
    }
    xbox_swizzle_masks(l->w, l->h, &mx, &my);
    if (xbox_swizzle_by4(l->w, l->h, l->bpp)) {
        for (y = 0; y < l->h; y += 4, oy = swizzle_step(oy, my & ~15u))
            for (x = 0, ox = 0; x < l->w; x += n) {
                n = l->w - x < NV2A_RT_RUN ? l->w - x : NV2A_RT_RUN;
                for (r = 0; r < 4; r++)
                    nv2a_rt_guest(l, buf + ((size_t)(y + r) * l->w + x) * 4, argb, tmp + (size_t)r * n * l->bpp, n);
                xbox_swizzle_rows4(mem, tmp, (size_t)n * l->bpp, n, &ox, oy, mx, l->bpp);
            }
        return;
    }
    for (y = 0; y < l->h; y++, oy = swizzle_step(oy, my))
        for (x = 0, ox = 0; x < l->w; x += n) {
            n = l->w - x < NV2A_RT_RUN ? l->w - x : NV2A_RT_RUN;
            nv2a_rt_guest(l, buf + ((size_t)y * l->w + x) * 4, argb, tmp, n);
            for (i = 0; i < n; i++, ox = swizzle_step(ox, mx))
                memcpy(mem + (size_t)(ox | oy) * l->bpp, tmp + (size_t)i * l->bpp, l->bpp);
        }
}

/* What the guest CPU changed in the surface: the pixels of mem that differ from snap (the bytes as they were when the
 * back end's texture and guest memory last agreed). mask gets one byte a pixel (1: changed), and they go to rgba (w x h),
 * where the pixels between them may be written too, with what guest memory holds. */
typedef struct {
    uint32_t px, runs;              /* changed pixels, and runs of them along rows */
    uint32_t x0, y0, x1, y1;        /* the box around them */
} Nv2aRtDiff;

static inline void nv2a_rt_differ(const uint8_t *__restrict a, const uint8_t *__restrict b, uint32_t bpp,
                                  uint8_t *__restrict mask, uint32_t n)
{
    uint32_t i;

    if (bpp == 4)
        for (i = 0; i < n; i++) {
            uint32_t p, q;
            memcpy(&p, a + (size_t)i * 4, 4);
            memcpy(&q, b + (size_t)i * 4, 4);
            mask[i] = p != q;
        }
    else
        for (i = 0; i < n; i++) {
            uint16_t p, q;
            memcpy(&p, a + (size_t)i * 2, 2);
            memcpy(&q, b + (size_t)i * 2, 2);
            mask[i] = p != q;
        }
}

static inline void nv2a_rt_diff(const Nv2aRtLayout *l, const uint8_t *mem, const uint8_t *snap,
                                uint8_t *rgba, uint8_t *mask, Nv2aRtDiff *d)
{
    uint32_t x, y, n, a, b, px, runs, ox, oz, oy = 0, mx = 0, my = 0;
    uint8_t now[NV2A_RT_RUN * 4], was[NV2A_RT_RUN * 4];

    d->px = d->runs = 0;
    d->x0 = l->w;
    d->y0 = l->h;
    d->x1 = d->y1 = 0;
    if (l->swz)
        xbox_swizzle_masks(l->w, l->h, &mx, &my);
    for (y = 0; y < l->h; y++, oy = swizzle_step(oy, my)) {
        const uint8_t *row = mem + (size_t)y * l->pitch, *old = snap + (size_t)y * l->pitch;
        uint8_t *m = mask + (size_t)y * l->w, *o = rgba + (size_t)y * l->w * 4;

        if (l->swz) {
            for (x = 0, ox = oz = 0; x < l->w; x += n) {
                n = l->w - x < NV2A_RT_RUN ? l->w - x : NV2A_RT_RUN;
                nv2a_rt_gather(l, mem, &ox, oy, mx, now, n);
                nv2a_rt_gather(l, snap, &oz, oy, mx, was, n);
                if (memcmp(now, was, (size_t)n * l->bpp) == 0) {
                    memset(m + x, 0, n);
                    continue;
                }
                nv2a_rt_differ(now, was, l->bpp, m + x, n);
                nv2a_rt_rgba(l, now, o + (size_t)x * 4, n);
            }
        } else if (memcmp(row, old, (size_t)l->w * l->bpp) == 0) {
            memset(m, 0, l->w);
            continue;
        } else {
            nv2a_rt_differ(row, old, l->bpp, m, l->w);
        }
        for (a = 0; a < l->w && !m[a]; a++)
            ;
        if (a == l->w)
            continue;
        for (b = l->w; !m[b - 1]; b--)
            ;
        if (!l->swz)
            nv2a_rt_rgba(l, row + (size_t)a * l->bpp, o + (size_t)a * 4, b - a);
        for (x = a, px = 0; x < b; x++)
            px += m[x];
        for (x = a + 1, runs = 1; x < b; x++)
            runs += m[x] & (m[x - 1] ^ 1u);
        d->px += px;
        d->runs += runs;
        if (a < d->x0) d->x0 = a;
        if (b > d->x1) d->x1 = b;
        if (y < d->y0) d->y0 = y;
        d->y1 = y + 1;
    }
}

/* The pixels of the box the diff left out, for a back end that uploads the box whole. */
static inline void nv2a_rt_fill_box(const Nv2aRtLayout *l, const uint8_t *mem, uint8_t *rgba, const Nv2aRtDiff *d)
{
    uint32_t x, y, n, ox, mx = 0, my = 0;
    uint8_t tmp[NV2A_RT_RUN * 4];

    if (l->swz)
        xbox_swizzle_masks(l->w, l->h, &mx, &my);
    for (y = d->y0; y < d->y1; y++) {
        uint8_t *o = rgba + (size_t)y * l->w * 4;
        if (!l->swz) {
            nv2a_rt_rgba(l, mem + (size_t)y * l->pitch + (size_t)d->x0 * l->bpp, o + (size_t)d->x0 * 4, d->x1 - d->x0);
            continue;
        }
        for (x = d->x0, ox = swizzle_deposit(x, mx); x < d->x1; x += n) {
            n = d->x1 - x < NV2A_RT_RUN ? d->x1 - x : NV2A_RT_RUN;
            nv2a_rt_gather(l, mem, &ox, swizzle_deposit(y, my), mx, tmp, n);
            nv2a_rt_rgba(l, tmp, o + (size_t)x * 4, n);
        }
    }
}

#endif
