/* The last rumble a game asked for, for whoever shows it (the Android app's bottom screen): how strong, until when.
 * One atomic word a reader takes without a lock. POSIX only; no source of its own, xinput_device.c and host_pad.c
 * keep one each. */
#ifndef RUMBLE_NOTE_H
#define RUMBLE_NOTE_H

#include <stdint.h>
#include <time.h>

static inline uint64_t rumble_note_ms(void)
{
    struct timespec t;

    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u;
}

/* low, high: the motors, 0..65535; ms: how long. The top 16 bits are the stronger one, the rest when it ends. */
static inline void rumble_note_set(uint64_t *note, uint16_t low, uint16_t high, uint32_t ms)
{
    uint64_t level = low > high ? low : high;

    __atomic_store_n(note, level << 48 | ((rumble_note_ms() + ms) & 0xFFFFFFFFFFFFull), __ATOMIC_RELAXED);
}

/* 0 when there is none now. */
static inline unsigned rumble_note_get(const uint64_t *note)
{
    uint64_t v = __atomic_load_n(note, __ATOMIC_RELAXED);

    return (v & 0xFFFFFFFFFFFFull) > rumble_note_ms() ? (unsigned)(v >> 48) : 0;
}

#endif
