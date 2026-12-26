/* The hash the render back ends tell by whether guest memory (a texture, a vertex range) changed. Not cryptographic;
 * a collision costs a stale texture. */
#ifndef XRECOMP_HOST_HASH_H
#define XRECOMP_HOST_HASH_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* Four independent lanes: one multiply chain is latency bound, and textures (every sampled one hashed once a frame)
 * and vertex ranges (~3 MB a frame in Oakvale) are the bulk of what is hashed. No statistics: the callers count. */
static inline uint64_t host_hash4(const uint8_t *p, size_t n)
{
    uint64_t h0 = 0x9E3779B97F4A7C15ull ^ n, h1 = 0xC2B2AE3D27D4EB4Full,
             h2 = 0x165667B19E3779F9ull, h3 = 0x27D4EB2F165667C5ull, w[4];
    size_t i;

    for (i = 0; i + 32 <= n; i += 32) {
        memcpy(w, p + i, 32);
        h0 = (h0 ^ w[0]) * 0xFF51AFD7ED558CCDull; h0 ^= h0 >> 29;
        h1 = (h1 ^ w[1]) * 0xFF51AFD7ED558CCDull; h1 ^= h1 >> 29;
        h2 = (h2 ^ w[2]) * 0xFF51AFD7ED558CCDull; h2 ^= h2 >> 29;
        h3 = (h3 ^ w[3]) * 0xFF51AFD7ED558CCDull; h3 ^= h3 >> 29;
    }
    for (; i < n; i++)
        h0 = (h0 ^ p[i]) * 0x100000001B3ull;
    return h0 ^ (h1 * 31u) ^ (h2 * 961u) ^ (h3 * 29791u);
}

/* What host_probe4 reads of n bytes. */
static inline size_t host_probe4_bytes(size_t n) { return n <= 1024 ? n : 768; }

/* A cheap second look at bytes already hashed this frame: all of a short range, the start, the middle and the end of
 * a long one. A title that puts other vertices in a buffer changes its first ones. */
static inline uint64_t host_probe4(const uint8_t *p, size_t n)
{
    if (n <= 1024)
        return host_hash4(p, n);
    return host_hash4(p, 256) ^ host_hash4(p + n / 2 - 128, 256) * 31u ^ host_hash4(p + n - 256, 256) * 961u;
}

#endif
