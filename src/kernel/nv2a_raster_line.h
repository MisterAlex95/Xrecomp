/*
 * nv2a_raster_line.h - the scanline NV_PCRTC_RASTER (0x600808) reports.
 *
 * On the console the register is the line the CRTC is scanning out: the
 * visible lines, then on through the vertical blank to the end of the frame
 * (524 of a 480-line mode), then 0 again. D3D's GetRasterStatus reads it and
 * nothing else. It says "in vertical blank" for 0 and for a line at or past
 * the height of the buffer shown, which is not always the mode's: under an
 * anti-aliased buffer twice as high, the lines of the blank are lines to it.
 * The aperture is plain memory here and nothing scans out, so the register
 * read 0 for ever: a blank that never ends.
 *
 * The blank starts at the vblank (so the line and the interrupt agree), or
 * every refresh period when vblanks are off.
 *
 * Two readers:
 *   - lifted code that reads the register by its offset gets the line of that
 *     very moment (xbox_NvRasterAt, emitted by tools/recomp/lifter.py), as a
 *     title may wait for a window of a few lines, 30 us each;
 *   - any other read finds what the register poll thread stored last. A pass
 *     can take longer than the blank or the whole refresh, so xbox_RasterPoll
 *     makes sure both halves are seen.
 *
 * Pure: times and rates are arguments (tests/nv2a_raster_line).
 */
#ifndef NV2A_RASTER_LINE_H
#define NV2A_RASTER_LINE_H

#include <stdint.h>

/* The lines of a whole frame of a mode, from its visible ones. */
static inline uint32_t xbox_RasterTotal(uint32_t visible)
{
    return visible == 576u ? 625u : visible == 720u ? 750u : visible == 1080u ? 1125u : 525u;
}

/* The line at now_ns; the last vertical blank began at blank_ns. */
static inline uint32_t xbox_RasterLine(uint64_t blank_ns, uint64_t now_ns, uint32_t hz, uint32_t visible)
{
    uint64_t period = 1000000000ull / (hz ? hz : 60u);
    uint64_t at = now_ns > blank_ns ? (now_ns - blank_ns) % period : 0;
    uint32_t total = xbox_RasterTotal(visible);
    return (visible + (uint32_t)(at * total / period)) % total;
}

typedef struct {
    int      started;
    uint64_t frame;             /* the refresh of the last pass */
    uint64_t blank_ns;
    int      in_blank;          /* what the last pass said */
} XboxRasterPoll;

/* One pass of the poll thread: the line, except that the first pass of a
 * refresh says "blank" and, when the pass before said so too, a line half-way
 * down. */
static inline uint32_t xbox_RasterPoll(XboxRasterPoll *r, uint64_t blank_ns, uint64_t now_ns, uint32_t hz,
                                       uint32_t visible)
{
    uint64_t period = 1000000000ull / (hz ? hz : 60u);
    uint64_t frame = now_ns > blank_ns ? (now_ns - blank_ns) / period : 0;
    uint32_t line = xbox_RasterLine(blank_ns, now_ns, hz, visible);
    if (!r->started || frame != r->frame || blank_ns != r->blank_ns)
        line = r->in_blank ? visible / 2u : visible;
    r->started = 1;
    r->frame = frame;
    r->blank_ns = blank_ns;
    r->in_blank = line == 0 || line >= visible;
    return line;
}

#endif /* NV2A_RASTER_LINE_H */
