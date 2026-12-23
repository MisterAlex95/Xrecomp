/*
 * nv2a_raster_line.h - the scanline NV_PCRTC_RASTER (0x600808) reports.
 *
 * On the console the register is the line the CRTC is scanning out. D3D's
 * GetRasterStatus reads it and nothing else: 0, or a line past the mode's
 * height, is "in vertical blank", anything between is the line. The aperture
 * is plain memory here and nothing scans out, so the register read 0 for
 * ever: a vertical blank that never ends, and a title that waits for a
 * scanline, or for the blank to be over, spun without a kernel call.
 *
 * The register poll thread publishes this line once per pass. The vertical
 * blank starts when the guest's vblank count moves (so the line and the
 * vblank interrupt agree), or every refresh period when vblanks are off. It
 * reads 0 for all of it: D3D takes that as the blank at any height.
 *
 * A pass can take longer than the blank, or than the whole refresh (a long
 * push buffer walk), and a title may wait for either half. So the first pass
 * of a refresh always says "blank", and when the pass before said it too, a
 * line half-way down: neither wait can be missed for ever.
 *
 * Pure: count, time and rate are arguments (tests/nv2a_raster_line).
 */
#ifndef NV2A_RASTER_LINE_H
#define NV2A_RASTER_LINE_H

#include <stdint.h>

typedef struct {
    int      started;
    uint32_t vblanks;           /* the count the current refresh started on */
    uint64_t start_ns;          /* when it did */
    uint32_t line;              /* what the last pass said */
} XboxRasterLine;

/* visible: the mode's active lines; the blank is 45 lines of 525, the share
 * of a 480-line frame (720p has 30 of 750, 576i 49 of 625: near enough). */
static inline uint32_t xbox_RasterLine(XboxRasterLine *r, uint32_t vblanks,
                                       uint64_t now_ns, uint32_t hz, uint32_t visible)
{
    uint64_t period = 1000000000ull / (hz ? hz : 60u), blank = period * 45u / 525u, at;
    int fresh = !r->started || vblanks != r->vblanks;

    if (fresh) {
        r->start_ns = now_ns;
    } else if (now_ns - r->start_ns >= period) {
        r->start_ns += (now_ns - r->start_ns) / period * period;
        fresh = 1;
    }
    r->started = 1;
    r->vblanks = vblanks;
    at = now_ns - r->start_ns;
    if (fresh)
        r->line = r->line ? 0u : visible / 2u;
    else if (at < blank)
        r->line = 0;
    else
        r->line = 1u + (uint32_t)((at - blank) * (visible - 1u) / (period - blank));
    return r->line;
}

#endif /* NV2A_RASTER_LINE_H */
