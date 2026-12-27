/* A large texture that has not changed for a while, looked at an eighth a frame: did the title write to it?
 *
 * Both back ends hash a texture's guest bytes once a frame, and in a race or a large level that is 15 MB a frame of
 * bytes that never change. Here one block of 512 bytes in eight is read, another one each time: a new texture at the
 * address, a label or a picture spans many blocks and is seen at once, a change of a few texels within eight looks. A
 * texture that has just changed, or is small, is not watched but hashed whole. */
#ifndef XBOXRECOMP_NV2A_TEX_WATCH_H
#define XBOXRECOMP_NV2A_TEX_WATCH_H

#include <stdint.h>
#include "platform/host_hash.h"

#define NV2A_TEX_WATCH_PARTS 8u
#define NV2A_TEX_WATCH_BLOCK 512u
#define NV2A_TEX_WATCH_BYTES 32768u     /* smaller ones are hashed whole */
#define NV2A_TEX_WATCH_AFTER 120u       /* frames without a change */

typedef struct {
    uint64_t part[NV2A_TEX_WATCH_PARTS];
    uint32_t turn;
    int on;                             /* part[] is what the texture was sent from */
} Nv2aTexWatch;

static inline uint64_t nv2a_tex_watch_part(const uint8_t *p, uint32_t bytes, uint32_t k)
{
    uint64_t h = k;
    uint32_t at;

    for (at = k * NV2A_TEX_WATCH_BLOCK; at < bytes; at += NV2A_TEX_WATCH_PARTS * NV2A_TEX_WATCH_BLOCK) {
        uint32_t n = bytes - at < NV2A_TEX_WATCH_BLOCK ? bytes - at : NV2A_TEX_WATCH_BLOCK;
        h = (h ^ host_hash4(p + at, n)) * 0x9E3779B97F4A7C15ull;
    }
    return h;
}

/* Before the whole hash that says the bytes are still the ones sent: a write in between is seen by that one. */
static inline void nv2a_tex_watch_start(Nv2aTexWatch *w, const uint8_t *p, uint32_t bytes)
{
    uint32_t k;

    for (k = 0; k < NV2A_TEX_WATCH_PARTS; k++)
        w->part[k] = nv2a_tex_watch_part(p, bytes, k);
    w->on = 1;
}

/* This frame's look: 1 when nothing has changed, 0 when the texture is to be hashed whole. */
static inline int nv2a_tex_watch_same(Nv2aTexWatch *w, const uint8_t *p, uint32_t bytes)
{
    uint32_t k = w->turn++ % NV2A_TEX_WATCH_PARTS;

    if (w->on && nv2a_tex_watch_part(p, bytes, k) == w->part[k])
        return 1;
    w->on = 0;
    return 0;
}

#endif
