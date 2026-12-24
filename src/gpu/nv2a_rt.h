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

/* Byte offset of pixel (x, y); mx, my: the swizzle masks (xbox_swizzle_masks, once per surface). */
static inline size_t nv2a_rt_off(const Nv2aRtLayout *l, uint32_t x, uint32_t y, uint32_t mx, uint32_t my)
{
    return l->swz ? (size_t)(swizzle_deposit(x, mx) | swizzle_deposit(y, my)) * l->bpp
                  : (size_t)y * l->pitch + (size_t)x * l->bpp;
}

/* Bytes of guest memory the surface spans. */
static inline uint32_t nv2a_rt_len(const Nv2aRtLayout *l)
{
    if (l->swz)
        return l->w * l->h * l->bpp;
    return l->h ? l->pitch * (l->h - 1) + l->w * l->bpp : 0;
}

/* One guest pixel as RGBA bytes. */
static inline void nv2a_rt_rgba(const Nv2aRtLayout *l, const uint8_t *p, uint8_t *o)
{
    if (l->bpp == 4) {
        o[0] = p[2];
        o[1] = p[1];
        o[2] = p[0];
        o[3] = p[3];
    } else if (l->cfmt == 0x1 || l->cfmt == 0x2) {   /* X1R5G5B5 */
        uint32_t t = (uint32_t)p[0] | ((uint32_t)p[1] << 8);
        o[0] = (uint8_t)((((t >> 10) & 0x1F) * 255u + 15u) / 31u);
        o[1] = (uint8_t)((((t >> 5) & 0x1F) * 255u + 15u) / 31u);
        o[2] = (uint8_t)(((t & 0x1F) * 255u + 15u) / 31u);
        o[3] = 0xFF;
    } else {
        uint32_t t = (uint32_t)p[0] | ((uint32_t)p[1] << 8);
        o[0] = (uint8_t)(((t >> 11) & 0x1F) << 3);
        o[1] = (uint8_t)(((t >> 5) & 0x3F) << 2);
        o[2] = (uint8_t)((t & 0x1F) << 3);
        o[3] = 0xFF;
    }
}

/* The surface at mem (its va in host memory) -> w x h RGBA pixels, but for its first w0 x h0 ones, left as they are:
 * what an image that grew from that size still lacks. */
static inline void nv2a_rt_load_outside(const Nv2aRtLayout *l, const uint8_t *mem, uint32_t w0, uint32_t h0,
                                        uint8_t *rgba)
{
    uint32_t x, y, mx = 0, my = 0;

    if (l->swz)
        xbox_swizzle_masks(l->w, l->h, &mx, &my);
    for (y = 0; y < l->h; y++)
        for (x = y < h0 ? w0 : 0; x < l->w; x++)
            nv2a_rt_rgba(l, mem + nv2a_rt_off(l, x, y, mx, my), rgba + ((size_t)y * l->w + x) * 4);
}

/* The whole surface. */
static inline void nv2a_rt_load(const Nv2aRtLayout *l, const uint8_t *mem, uint8_t *rgba)
{
    nv2a_rt_load_outside(l, mem, 0, 0, rgba);
}

/* A read-back pixel as 0xAARRGGBB: argb says the four bytes are that word already (desktop GL's BGRA read-back),
 * else they are R, G, B, A. */
static inline uint32_t nv2a_rt_word(const uint8_t *p, int argb)
{
    uint32_t c;

    if (argb) {
        memcpy(&c, p, 4);
        return c;
    }
    return ((uint32_t)p[3] << 24) | ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2];
}

/* w x h read-back pixels (nv2a_rt_word) -> the surface at mem, in its own format and layout. 16-bit surfaces in
 * theirs: X1R5G5B5 (colour formats 1 and 2, the X bit 0 and 1: Z1R5G5B5 / O1R5G5B5) or R5G6B5. Fable's back buffer is
 * X1R5G5B5 (0x121), which it samples as LU_X1R5G5B5. */
static inline void nv2a_rt_store(const Nv2aRtLayout *l, const uint8_t *buf, int argb, uint8_t *mem)
{
    uint32_t x, y, mx = 0, my = 0;
    int x555 = l->cfmt == 0x1 || l->cfmt == 0x2;
    uint32_t x_bit = l->cfmt == 0x2 ? 0x8000u : 0;

    if (l->swz)
        xbox_swizzle_masks(l->w, l->h, &mx, &my);
    for (y = 0; y < l->h; y++) {
        const uint8_t *row = buf + (size_t)y * l->w * 4;
        if (l->bpp == 4 && !l->swz) {
            uint32_t *o = (uint32_t *)(mem + (size_t)y * l->pitch);
            if (argb) {
                memcpy(o, row, (size_t)l->w * 4);
            } else {
                for (x = 0; x < l->w; x++, row += 4)
                    o[x] = nv2a_rt_word(row, 0);
            }
            continue;
        }
        for (x = 0; x < l->w; x++, row += 4) {
            uint32_t c = nv2a_rt_word(row, argb);
            uint8_t *p = mem + nv2a_rt_off(l, x, y, mx, my);
            if (l->bpp == 4) {
                memcpy(p, &c, 4);
            } else if (x555) {
                uint16_t v = (uint16_t)(x_bit | (((c >> 19) & 0x1F) << 10)
                                        | (((c >> 11) & 0x1F) << 5) | ((c >> 3) & 0x1F));
                memcpy(p, &v, 2);
            } else {
                uint16_t v = (uint16_t)((((c >> 19) & 0x1F) << 11) | (((c >> 10) & 0x3F) << 5)
                                        | ((c >> 3) & 0x1F));
                memcpy(p, &v, 2);
            }
        }
    }
}

/* What the guest CPU changed in the surface: the pixels of mem that differ from snap (the bytes as they were when the
 * back end's texture and guest memory last agreed) go to rgba (w x h, only those pixels written), mask gets one byte a
 * pixel (1: changed). */
typedef struct {
    uint32_t px, runs;              /* changed pixels, and runs of them along rows */
    uint32_t x0, y0, x1, y1;        /* the box around them */
} Nv2aRtDiff;

static inline void nv2a_rt_diff(const Nv2aRtLayout *l, const uint8_t *mem, const uint8_t *snap,
                                uint8_t *rgba, uint8_t *mask, Nv2aRtDiff *d)
{
    uint32_t x, y, mx = 0, my = 0;

    d->px = d->runs = 0;
    d->x0 = l->w;
    d->y0 = l->h;
    d->x1 = d->y1 = 0;
    if (l->swz)
        xbox_swizzle_masks(l->w, l->h, &mx, &my);
    for (y = 0; y < l->h; y++) {
        int prev = 0;
        for (x = 0; x < l->w; x++) {
            size_t off = nv2a_rt_off(l, x, y, mx, my);
            int ch = memcmp(mem + off, snap + off, l->bpp) != 0;
            mask[(size_t)y * l->w + x] = (uint8_t)ch;
            if (ch) {
                nv2a_rt_rgba(l, mem + off, rgba + ((size_t)y * l->w + x) * 4);
                if (!prev)
                    d->runs++;
                d->px++;
                if (x < d->x0) d->x0 = x;
                if (x >= d->x1) d->x1 = x + 1;
                if (y < d->y0) d->y0 = y;
                if (y >= d->y1) d->y1 = y + 1;
            }
            prev = ch;
        }
    }
}

/* The pixels of the box the diff left out, for a back end that uploads the box whole. */
static inline void nv2a_rt_fill_box(const Nv2aRtLayout *l, const uint8_t *mem, uint8_t *rgba,
                                    const uint8_t *mask, const Nv2aRtDiff *d)
{
    uint32_t x, y, mx = 0, my = 0;

    if (l->swz)
        xbox_swizzle_masks(l->w, l->h, &mx, &my);
    for (y = d->y0; y < d->y1; y++)
        for (x = d->x0; x < d->x1; x++)
            if (!mask[(size_t)y * l->w + x])
                nv2a_rt_rgba(l, mem + nv2a_rt_off(l, x, y, mx, my), rgba + ((size_t)y * l->w + x) * 4);
}

#endif
