/* What a runtime measures of itself for the Benchmark and its « Compare » (docs/android/app-shell.md, « Game
 * performance »), libc only:
 *   - the optimisations a run can turn off while the game runs, to compare with and without in one APK;
 *   - the CPU time of the runtime's threads by role: work, where a wall time mixes work and waiting;
 *   - running totals the renderer adds to. */
#ifndef XBOXRECOMP_HOST_MEASURE_H
#define XBOXRECOMP_HOST_MEASURE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Optimisations that can be turned off --------------------------------------------------------------------
 * Each is on by default and must be safe to turn off and on at any moment of a run. */
enum {
    HOST_OPT_GEOM,       /* "geom": the geometry caches (src/gpu/nv2a_gl.c) */
    HOST_OPT_WORDS,      /* "words": the pushbuffer's data taken by runs (src/kernel/nv2a_pb_scan.c) */
    HOST_OPT_RENDERER,   /* "vulkan" or "opengl": "off", the other renderer draws (src/gpu/nv2a_gpu.c) */
    HOST_OPT_COUNT
};

extern unsigned host_opt_off_bits;        /* read through host_opt_on */

static inline int host_opt_on(int opt)
{
    return !(__atomic_load_n(&host_opt_off_bits, __ATOMIC_RELAXED) & (1u << opt));
}

void host_opt_set(int opt, int on);
/* This runtime has the optimisation (the renderer that holds it, when it is chosen): it is in host_opt_name. */
void host_opt_offer(int opt);
/* The same under another name; NULL: not offered any more, and on. */
void host_opt_offer_as(int opt, const char *name);
/* The i-th optimisation the runtime offers, NULL past the last. */
const char *host_opt_name(int i);
/* Exactly this one is off from now ("none", "" or NULL: every one on). 0, or -1 for a name not offered (nothing
 * changes). Any thread. */
int host_opt_only_off(const char *name);
/* "none", the name of the one that is off, or "several". */
const char *host_opt_off_name(void);

/* ---- CPU time by role ----------------------------------------------------------------------------------------- */
enum { HOST_CPU_GUEST, HOST_CPU_EXEC, HOST_CPU_APU, HOST_CPU_OTHER, HOST_CPU_ROLES };

/* The calling thread does this work from now ("guest-main", "guest-worker", "executor", "apu"; any other name is
 * OTHER). Called again by the same thread: its new role. */
void host_cpu_thread(const char *role);
/* CPU nanoseconds since the process started, by role; OTHER is the rest of the process (the GL driver's threads, the
 * window, the app). A thread that ended keeps what the last call before its end saw. Linux and Android; elsewhere
 * (or without the threads' clocks) returns 0 and out is zero. */
int host_cpu_times(uint64_t out[HOST_CPU_ROLES]);

/* ---- Totals (one writer: the renderer's thread) ---------------------------------------------------------------- */
enum { HOST_COUNT_DRAWS, HOST_COUNT_ARRAYS, HOST_COUNT_SENT_BYTES, HOST_COUNT_HASHED_BYTES,
       HOST_COUNT_GPU_NS, HOST_COUNT_GPU_FRAMES,     /* the GPU's own work, and the frames it was measured for */
       HOST_COUNTS };

extern uint64_t host_counts[HOST_COUNTS];

static inline void host_tally(int what, uint64_t n)
{
    __atomic_store_n(&host_counts[what], host_counts[what] + n, __ATOMIC_RELAXED);
}

/* The process's memory in RAM, in MB; 0 when unknown. */
double host_rss_mb(void);

#ifdef __cplusplus
}
#endif

#endif /* XBOXRECOMP_HOST_MEASURE_H */
