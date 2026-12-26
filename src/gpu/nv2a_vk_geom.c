/* See nv2a_vk_geom.h. */
#include "nv2a_vk_geom.h"
#include "platform/host_hash.h"
#include "platform/host_measure.h"

#include <string.h>

#define MAX_RANGES 4096                 /* a power of two */
#define MAX_BYTES (64u << 20)           /* kept */
#define PAST 4                          /* readable after a range */

typedef struct {
    uint32_t va, len;                   /* len 0: empty */
    uint64_t hash, probe;               /* host_hash4, host_probe4 */
    uint32_t since;                     /* the frame these bytes were first seen in */
    uint32_t checked, used;             /* frames */
    HostVkPiece kept;                     /* kept.buf: these bytes, from frame to frame */
    uint64_t in;                        /* else: the command buffer they were copied for */
    VkBuffer buf;
    VkDeviceSize off;
} Entry;
static Entry s_e[MAX_RANGES];
static uint32_t s_n;
static size_t s_bytes;                  /* kept */
static struct { uint32_t sent, bytes; uint64_t hashed; } s_st;

static uint32_t place(uint32_t va, uint32_t len)
{
    uint32_t h = (va * 2654435761u) ^ (len * 0x85EBCA6Bu);

    return (h ^ (h >> 15)) & (MAX_RANGES - 1);
}

static void forget(Entry *e)
{
    if (e->kept.buf) {
        s_bytes -= e->len;
        host_vk_piece_free(&e->kept);
    }
}

/* What no batch used in the last `age` frames goes. */
static void evict(uint32_t frame, uint32_t age)
{
    static Entry keep[MAX_RANGES];
    uint32_t i, at, n = 0;

    for (i = 0; i < MAX_RANGES; i++) {
        if (!s_e[i].len)
            continue;
        if (frame - s_e[i].used < age)
            keep[n++] = s_e[i];
        else
            forget(&s_e[i]);
    }
    memset(s_e, 0, sizeof s_e);
    for (i = 0; i < n; i++) {
        for (at = place(keep[i].va, keep[i].len); s_e[at].len; at = (at + 1) & (MAX_RANGES - 1))
            ;
        s_e[at] = keep[i];
    }
    s_n = n;
}

void nv_vk_geom_drop(void) { evict(0, 0); }

static int full(uint32_t num) { return s_n >= MAX_RANGES / 8 * num || s_bytes >= MAX_BYTES / 8 * num; }

static uint64_t hash(const uint8_t *p, uint32_t n)
{
    s_st.hashed += n;
    host_tally(HOST_COUNT_HASHED_BYTES, n);
    return host_hash4(p, n);
}

static uint64_t probe(const uint8_t *p, uint32_t n)
{
    s_st.hashed += host_probe4_bytes(n);
    host_tally(HOST_COUNT_HASHED_BYTES, host_probe4_bytes(n));
    return host_probe4(p, n);
}

static void sent(uint32_t n)
{
    s_st.sent++;
    s_st.bytes += n;
    host_tally(HOST_COUNT_SENT_BYTES, n);
}

int nv_vk_geom_get(const uint8_t *guest, uint32_t va, uint32_t len, uint32_t frame, VkBuffer *buf, VkDeviceSize *off)
{
    uint32_t at = place(va, len);
    uint64_t h;
    Entry *e;
    void *p;

    for (e = &s_e[at]; e->len && !(e->va == va && e->len == len); e = &s_e[at = (at + 1) & (MAX_RANGES - 1)])
        ;
    if (!e->len) {
        if (full(6)) {
            evict(frame, 60);
            if (full(4))
                evict(frame, 2);
            if (full(5))
                evict(frame, 0);
            return nv_vk_geom_get(guest, va, len, frame, buf, off);
        }
        e->va = va;
        e->len = len;
        e->hash = hash(guest, len);
        e->probe = probe(guest, len);
        e->since = frame;
        s_n++;
    } else if (!e->kept.buf || e->checked != frame || probe(guest, len) != e->probe) {
        h = hash(guest, len);
        if (h != e->hash) {
            forget(e);
            e->hash = h;
            e->probe = probe(guest, len);
            e->since = frame;
            e->in = 0;
        }
    }
    e->checked = e->used = frame;
    /* The same bytes a frame later: worth a place of their own. */
    if (!e->kept.buf && e->since != frame && host_vk_piece_make(&e->kept, len + PAST)) {
        memcpy(e->kept.map, guest, len);
        s_bytes += len;
        sent(len);
    }
    if (e->kept.buf) {
        *buf = e->kept.buf;
        *off = e->kept.mem.off;
        return 1;
    }
    if (e->in != host_vk_now()) {
        if (!(p = host_vk_stream(len + PAST, 16, &e->buf, &e->off)))
            return 0;
        memcpy(p, guest, len);
        e->in = host_vk_now();
        sent(len);
    }
    *buf = e->buf;
    *off = e->off;
    return 1;
}

void nv_vk_geom_stats(uint32_t *n, uint32_t *kb, uint32_t *hashed, uint32_t *held, uint32_t *held_kb)
{
    *n = s_st.sent;
    *kb = s_st.bytes >> 10;
    *hashed = (uint32_t)(s_st.hashed >> 10);
    *held = s_n;
    *held_kb = (uint32_t)(s_bytes >> 10);
    memset(&s_st, 0, sizeof s_st);
}
