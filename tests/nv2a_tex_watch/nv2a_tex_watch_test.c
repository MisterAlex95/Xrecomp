/* The look at an eighth of a long unchanged texture (src/gpu/nv2a_tex_watch.h): unchanged bytes stay unchanged, one
 * changed byte anywhere is seen within eight looks, a change that spans every part at the first one, and after a change
 * the texture is hashed whole until it is watched again. */
#include "nv2a_tex_watch.h"

#include <stdio.h>
#include <stdlib.h>

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { s_fail++; printf("FAIL %d: ", __LINE__); printf(__VA_ARGS__); putchar('\n'); } } while (0)

int main(void)
{
    static const uint32_t size[] = { 32768, 32768 + 128, 43688, 349524, 100001 };
    uint32_t s, i, k, n, at;

    for (s = 0; s < sizeof size / sizeof size[0]; s++) {
        uint8_t *p = malloc(size[s]);
        Nv2aTexWatch w = { { 0 }, 0, 0 };

        n = size[s];
        for (i = 0; i < n; i++)
            p[i] = (uint8_t)(i * 31u + (i >> 9));
        CHECK(!nv2a_tex_watch_same(&w, p, n), "%u bytes: not watched yet, and called the same", n);
        nv2a_tex_watch_start(&w, p, n);
        for (i = 0; i < 40; i++)
            CHECK(nv2a_tex_watch_same(&w, p, n), "%u bytes: look %u saw a change that is not there", n, i);
        for (at = 0; at < n; at = at == n - 1 ? n : at + 509 < n ? at + 509 : n - 1) {
            nv2a_tex_watch_start(&w, p, n);
            p[at] ^= 0x10;
            for (k = 0; k < NV2A_TEX_WATCH_PARTS && nv2a_tex_watch_same(&w, p, n); k++)
                ;
            CHECK(k < NV2A_TEX_WATCH_PARTS, "%u bytes: a change at %u was never seen", n, at);
            CHECK(!nv2a_tex_watch_same(&w, p, n), "%u bytes: watched on after a change", n);
            p[at] ^= 0x10;
        }
        for (k = 0; k < NV2A_TEX_WATCH_PARTS; k++) {
            nv2a_tex_watch_start(&w, p, n);
            w.turn = k;
            for (i = 0; i < NV2A_TEX_WATCH_PARTS * NV2A_TEX_WATCH_BLOCK; i += 64)
                p[8192 + i] ^= 1;
            CHECK(!nv2a_tex_watch_same(&w, p, n), "%u bytes: 4 KB changed, not seen by part %u", n, k);
            for (i = 0; i < NV2A_TEX_WATCH_PARTS * NV2A_TEX_WATCH_BLOCK; i += 64)
                p[8192 + i] ^= 1;
        }
        free(p);
    }
    printf("nv2a_tex_watch: %s\n", s_fail ? "FAILED" : "ok");
    return s_fail != 0;
}
