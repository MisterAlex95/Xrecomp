/*
 * NV_PCRTC_RASTER (0x600808), the scanline D3D's GetRasterStatus reads.
 *
 * The rule first (nv2a_raster_line.h), with made-up times: the blank then the
 * lines in order, the vblank count restarting the frame, no vblank clock, a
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
    static const uint32_t height[] = { 480, 576, 720, 1080 };
    XboxRasterLine r;
    uint64_t t;
    uint32_t v, prev, i;
    int blanks, lines, ordered, bounded;

    printf("rule\n");
    for (i = 0; i < 4; i++) {
        char what[80];
        memset(&r, 0, sizeof r);
        xbox_RasterLine(&r, 7, 100 * MS, 60, height[i]);
        blanks = lines = 0; ordered = bounded = 1; prev = 0;
        for (t = 100 * MS + 250 * US; t < 116 * MS; t += 250 * US) {
            v = xbox_RasterLine(&r, 7, t, 60, height[i]);
            if (v == 0) blanks++; else lines++;
            if (v < prev) ordered = 0;
            if (v >= height[i]) bounded = 0;
            prev = v;
        }
        snprintf(what, sizeof what, "%u lines: blank, then every line once, in order", height[i]);
        check(blanks >= 4 && blanks <= 7 && lines > 50 && ordered && bounded
              && prev > height[i] * 9 / 10, what);
    }

    memset(&r, 0, sizeof r);
    xbox_RasterLine(&r, 1, 0, 60, 480);
    check(xbox_RasterLine(&r, 1, 9 * MS, 60, 480) > 0, "mid-frame is a line");
    check(xbox_RasterLine(&r, 2, 9 * MS + 1, 60, 480) == 0, "a new vblank count is the blank at once");
    check(xbox_RasterLine(&r, 2, 9 * MS + 1000 * US, 60, 480) == 0, "still the blank 1 ms later");
    check(xbox_RasterLine(&r, 2, 12 * MS, 60, 480) > 0, "a line 3 ms later");

    /* No vblank clock: the count stays, the line still runs. */
    memset(&r, 0, sizeof r);
    blanks = lines = 0; prev = 1;
    for (t = 0; t < 1000 * MS; t += 250 * US) {
        v = xbox_RasterLine(&r, 0, t, 60, 480);
        if (v == 0 && prev) blanks++;
        if (v && !prev) lines++;
        prev = v;
    }
    check(blanks >= 59 && blanks <= 60 && lines >= 59, "no vblank clock: 60 blanks a second");

    /* The poll thread away longer than the blank, then than the refresh. */
    for (i = 5; i <= 40; i += 7) {
        char what[80];
        memset(&r, 0, sizeof r);
        blanks = lines = 0;
        for (t = 0; t < 1000 * MS; t += i * MS) {
            v = xbox_RasterLine(&r, (uint32_t)(t * 60 / (1000 * MS)), t, 60, 480);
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
    xbox_MemoryLayoutShutdown();
    free(xbe);
    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures != 0;
}
