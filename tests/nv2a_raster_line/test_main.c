/*
 * NV_PCRTC_RASTER (0x600808), the scanline D3D's GetRasterStatus reads.
 *
 * The rule first (nv2a_raster_line.h), with made-up times: every line of a
 * frame in order from the vertical blank on, past the visible ones, and a
 * poll thread too slow for the blank or for the whole refresh. Then the
 * runtime: the register is read as a title reads it, and both of a title's
 * waits (for the blank to end, for it to begin) must end. Plain memory that
 * nobody writes reads 0, "in the blank", for ever.
 */
#include "nv2a_raster_line.h"
#include "xbox_memory_layout.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

uint32_t xbox_NvRasterAt(uint32_t va);
int xbox_Nv2aPollHold(int hold, int loaded);

typedef void (*recomp_func_t)(void);
recomp_func_t recomp_lookup(unsigned int va) { (void)va; return 0; }
recomp_func_t recomp_lookup_manual(unsigned int va) { (void)va; return 0; }

#define US 1000ull
#define MS 1000000ull

static int failures;

static void check(int ok, const char *what)
{
    printf("  %-66s %s\n", what, ok ? "PASS" : "FAIL");
    if (!ok) failures++;
}

/* D3D's reading of the register: 0 or past the height is the blank. */
static int in_blank(uint32_t raster, uint32_t height)
{
    raster &= 0x7FFu;
    return raster == 0 || raster >= height;
}

static void rule(void)
{
    static const struct { uint32_t hz, visible, total; } m[] = {
        { 60, 480, 525 }, { 50, 576, 625 }, { 60, 720, 750 }, { 60, 1080, 1125 } };
    XboxRasterPoll p;
    uint32_t i, v;
    uint64_t t;
    int blanks, lines;
    char what[80];

    printf("rule\n");
    for (i = 0; i < 4; i++) {
        static unsigned char seen[1200];
        uint64_t period = 1000000000ull / m[i].hz, t0 = 100 * MS;
        uint32_t prev = m[i].visible, n = 0;
        int ordered = 1;
        memset(seen, 0, sizeof seen);
        for (t = t0; t < t0 + period; t += 2 * US) {
            v = xbox_RasterLine(t0, t, m[i].hz, m[i].visible);
            if (v != prev && v != (prev + 1) % m[i].total) ordered = 0;
            if (!seen[v]) n++;
            seen[v] = 1;
            prev = v;
        }
        snprintf(what, sizeof what, "%u lines: from the blank, all %u lines of the frame in order",
                 m[i].visible, m[i].total);
        check(xbox_RasterLine(t0, t0, m[i].hz, m[i].visible) == m[i].visible && n == m[i].total && ordered, what);
    }
    check(xbox_RasterLine(500, 400, 60, 480) == 480, "a clock read just before the vblank: the blank");
    /* A buffer twice the mode's height (anti-aliased): the blank's lines are lines to D3D. */
    v = xbox_RasterLine(0, 700 * US, 60, 480);
    check(v > 490 && v < 510 && !in_blank(v, 960) && in_blank(v, 480), "the blank counts on past the visible lines");

    /* The poll thread away longer than the blank, then than the refresh. */
    for (i = 5; i <= 40; i += 7) {
        memset(&p, 0, sizeof p);
        blanks = lines = 0;
        for (t = 0; t < 1000 * MS; t += i * MS) {
            v = xbox_RasterPoll(&p, t / (16 * MS) * (16 * MS), t, 60, 480);
            if (in_blank(v, 480)) blanks++; else lines++;
        }
        snprintf(what, sizeof what, "a pass every %u ms still shows both halves", i);
        check(blanks >= 8 && lines >= 8, what);
    }
}

static double now_s(void)
{
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return (double)ts.tv_sec + ts.tv_nsec / 1e9;
}

static void *load(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    void *b = NULL;
    long len;
    if (!f) return NULL;
    if (!fseek(f, 0, SEEK_END) && (len = ftell(f)) > 0) {
        rewind(f);
        b = malloc((size_t)len);
        *n = b ? fread(b, 1, (size_t)len, f) : 0;
    }
    fclose(f);
    return b;
}

int main(int argc, char **argv)
{
    size_t n = 0;
    void *xbe = load(argc > 1 ? argv[1] : "tools/conformance/test.xbe", &n);
    volatile uint32_t *reg;
    double end;
    int k, ended = 0, began = 0;

    setvbuf(stdout, NULL, _IONBF, 0);
    rule();

    printf("runtime\n");
    if (!xbe || !xbox_MemoryLayoutInit(xbe, n)) {
        printf("cannot start the memory layout\n");
        return 2;
    }
    reg = (volatile uint32_t *)((uintptr_t)0xFD600808u + xbox_GetMemoryOffset());
    for (k = 0; k < 10; k++) {
        end = now_s() + 2;
        while (in_blank(*reg, 480) && now_s() < end) { }
        ended += !in_blank(*reg, 480) || now_s() < end;
        end = now_s() + 2;
        while (!in_blank(*reg, 480) && now_s() < end) { }
        began += in_blank(*reg, 480) || now_s() < end;
        if (ended != k + 1 || began != k + 1)
            break;
    }
    check(ended == 10, "a title's wait for the end of the vertical blank ends");
    check(began == 10, "a title's wait for the vertical blank ends");
    /* Lifted code: a window of two lines, in the blank then in the picture, each found within a few refreshes. */
    for (k = 0; k < 2; k++) {
        uint32_t lo = k ? 100 : 490, v = 0;
        end = now_s() + 0.2;
        do
            v = *(volatile uint32_t *)((uintptr_t)xbox_NvRasterAt(0xFD600808u) + xbox_GetMemoryOffset());
        while ((v < lo || v > lo + 1) && now_s() < end);
        check(v >= lo && v <= lo + 1, k ? "a two-line window of the picture is met" : "a two-line window of the blank is met");
    }
    check(xbox_NvRasterAt(0x1234u) == 0x1234u, "another address is left alone");
#ifndef _WIN32
    /* KeTickCount goes on by milliseconds while the poll thread is away (a long draw, the frame cap's sleep). */
    {
        volatile uint32_t *tick = (volatile uint32_t *)((uintptr_t)(XBOX_KERNEL_DATA_BASE + KDATA_TICK_COUNT)
                                                        + xbox_GetMemoryOffset());
        uint32_t first, last, now, steps = 0, back = 0;
        int held = xbox_Nv2aPollHold(1, 0);
        first = last = *tick;
        end = now_s() + 0.2;
        while (now_s() < end) {
            now = *tick;
            if (now != last) steps++;
            if ((int32_t)(now - last) < 0) back++;
            last = now;
        }
        check(held == 1, "the poll thread is held");
        check(last - first >= 150 && last - first <= 260 && steps >= 20 && !back,
              "KeTickCount runs on without the poll thread, in small steps");
        (void)xbox_Nv2aPollHold(0, 0);
    }
#endif
    xbox_MemoryLayoutShutdown();
    free(xbe);
    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures != 0;
}
