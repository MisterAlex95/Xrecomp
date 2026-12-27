/* Which host cores the runtime runs on (host_cpus.h). */
#if defined(__linux__)
#define _GNU_SOURCE
#endif
#include "host_cpus.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__linux__)
#include <sched.h>
#if defined(__linux__)
#include <errno.h>
#include <pthread.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif
#endif

/* One number from <root>/cpu<n>/<file>, 0 if absent or unreadable. */
static unsigned long read_cpu_value(const char *root, int cpu, const char *file)
{
    char path[512];
    unsigned long v = 0;
    FILE *f;
    snprintf(path, sizeof path, "%s/cpu%d/%s", root, cpu, file);
    f = fopen(path, "r");
    if (!f) return 0;
    if (fscanf(f, "%lu", &v) != 1) v = 0;
    fclose(f);
    return v;
}

uint64_t recomp_big_core_mask(const char *root, uint64_t allowed,
                              unsigned long *slow_khz, unsigned long *fast_khz)
{
    unsigned long val[64];
    unsigned long lo = 0, hi = 0;
    int cpu, pass;
    uint64_t big = 0;

    if (slow_khz) *slow_khz = 0;
    if (fast_khz) *fast_khz = 0;
    /* pass 0: cpufreq maxima; pass 1: cpu_capacity, if no core had a maximum */
    for (pass = 0; pass < 2; pass++) {
        int seen = 0;
        lo = hi = 0;
        for (cpu = 0; cpu < 64; cpu++) {
            val[cpu] = 0;
            if (!(allowed >> cpu & 1)) continue;
            val[cpu] = read_cpu_value(root, cpu, pass == 0 ? "cpufreq/cpuinfo_max_freq" : "cpu_capacity");
            if (!val[cpu]) continue;
            seen++;
            if (!lo || val[cpu] < lo) lo = val[cpu];
            if (val[cpu] > hi) hi = val[cpu];
        }
        if (seen) break;
    }
    if (pass == 2 || lo == hi)
        return allowed;                 /* nothing readable, or all cores alike */
    for (cpu = 0; cpu < 64; cpu++)
        if ((allowed >> cpu & 1) && val[cpu] > lo)
            big |= (uint64_t)1 << cpu;
    if (slow_khz) *slow_khz = lo;
    if (fast_khz) *fast_khz = hi;
    return big ? big : allowed;
}

static const char *s_sysfs_root;   /* NULL: the real tree */

void recomp_host_cpus_set_sysfs_root(const char *root)
{
    s_sysfs_root = root;
}

int recomp_fastest_core(const char *root, uint64_t allowed,
                        unsigned long *value, int *by_capacity)
{
    int cpu, pass, best = -1, lowest = -1;
    unsigned long best_v = 0;

    if (value) *value = 0;
    if (by_capacity) *by_capacity = 0;
    if (!root)
        root = s_sysfs_root ? s_sysfs_root : "/sys/devices/system/cpu";
    for (cpu = 0; cpu < 64; cpu++)
        if (allowed >> cpu & 1) { lowest = cpu; break; }
    if (lowest < 0)
        return -1;
    /* pass 0: cpufreq maxima; pass 1: cpu_capacity, if no core had a maximum */
    for (pass = 0; pass < 2 && best < 0; pass++)
        for (cpu = lowest; cpu < 64; cpu++) {
            unsigned long v;
            if (!(allowed >> cpu & 1)) continue;
            v = read_cpu_value(root, cpu, pass == 0 ? "cpufreq/cpuinfo_max_freq" : "cpu_capacity");
            if (v > best_v) {          /* strictly: the lowest index keeps a tie */
                best_v = v;
                best = cpu;
                if (by_capacity) *by_capacity = pass;
            }
        }
    if (best < 0)
        return lowest;                 /* nothing readable */
    if (value) *value = best_v;
    return best;
}

static void mask_text(uint64_t m, char *buf, size_t size)
{
    int cpu = 0;
    size_t used = 0;
    buf[0] = '\0';
    while (cpu < 64 && used + 8 < size) {
        int start;
        if (!(m >> cpu & 1)) { cpu++; continue; }
        start = cpu;
        while (cpu + 1 < 64 && (m >> (cpu + 1) & 1)) cpu++;
        used += (size_t)snprintf(buf + used, size - used, "%s%d", used ? "," : "", start);
        if (cpu > start)
            used += (size_t)snprintf(buf + used, size - used, "-%d", cpu);
        cpu++;
    }
}

uint64_t recomp_host_cpus_init(void)
{
#if defined(__linux__)
    const char *env = getenv("RECOMP_BIG_CORES");
    int on;
    cpu_set_t set;
    uint64_t allowed = 0, big;
    unsigned long slow = 0, fast = 0;
    char a[96], b[96];
    int cpu;

# if defined(__ANDROID__)
    on = !(env && *env == '0');
# else
    on = env && *env == '1';
# endif
    if (!on)
        return 0;
    if (sched_getaffinity(0, sizeof set, &set) != 0)
        return 0;
    for (cpu = 0; cpu < 64 && cpu < CPU_SETSIZE; cpu++)
        if (CPU_ISSET(cpu, &set)) allowed |= (uint64_t)1 << cpu;
    big = recomp_big_core_mask("/sys/devices/system/cpu", allowed, &slow, &fast);
    mask_text(allowed, a, sizeof a);
    if (big == allowed) {
        printf("host cpus: %s, all alike: affinity left alone\n", a);
        fflush(stdout);
        return 0;
    }
    mask_text(big, b, sizeof b);
    CPU_ZERO(&set);
    for (cpu = 0; cpu < 64 && cpu < CPU_SETSIZE; cpu++)
        if (big >> cpu & 1) CPU_SET(cpu, &set);
    if (sched_setaffinity(0, sizeof set, &set) != 0) {
        fprintf(stderr, "host cpus: could not restrict to the fast cores %s\n", b);
        return 0;
    }
    printf("host cpus: runtime on the fast cores %s of %s (max %lu vs %lu on the slow ones; RECOMP_BIG_CORES=0 to undo)\n",
           b, a, fast, slow);
    fflush(stdout);
    recomp_host_cpus_track(big);
    return big;
#else
    return 0;
#endif
}

/* ── The runtime's threads (XBA-50) ─────────────────────────────────────── */

#if defined(__linux__)
#define TRACK_MAX 256
static struct { pid_t tid; uint64_t mask; int gang; } s_track[TRACK_MAX];
static int s_track_n;
static pthread_mutex_t s_track_lock = PTHREAD_MUTEX_INITIALIZER;

static uint64_t (*s_get_call)(int);
static int (*s_set_call)(int, uint64_t);

static uint64_t mask_of(pid_t tid)
{
    cpu_set_t set;
    uint64_t m = 0;
    if (s_get_call)
        return s_get_call((int)tid);
    if (sched_getaffinity(tid, sizeof set, &set) != 0)
        return 0;
    for (int cpu = 0; cpu < 64 && cpu < CPU_SETSIZE; cpu++)
        if (CPU_ISSET(cpu, &set)) m |= (uint64_t)1 << cpu;
    return m;
}

static int set_mask(pid_t tid, uint64_t m)
{
    cpu_set_t set;
    if (s_set_call)
        return s_set_call((int)tid, m);
    CPU_ZERO(&set);
    for (int cpu = 0; cpu < 64 && cpu < CPU_SETSIZE; cpu++)
        if (m >> cpu & 1) CPU_SET(cpu, &set);
    return sched_setaffinity(tid, sizeof set, &set);
}
#endif

void recomp_host_cpus_track(uint64_t mask)
{
#if defined(__linux__)
    pid_t tid = (pid_t)syscall(SYS_gettid);
    int i;
    if (!mask)
        mask = mask_of(tid);
    if (!mask)
        return;
    pthread_mutex_lock(&s_track_lock);
    for (i = 0; i < s_track_n; i++)
        if (s_track[i].tid == tid)
            break;
    if (i == s_track_n) {
        /* Full: reuse the slot of a thread that has gone. */
        if (s_track_n == TRACK_MAX) {
            for (i = 0; i < TRACK_MAX; i++)
                if (sched_getaffinity(s_track[i].tid, sizeof(cpu_set_t), &(cpu_set_t){0}) != 0 && errno == ESRCH)
                    break;
            if (i == TRACK_MAX) {
                pthread_mutex_unlock(&s_track_lock);
                return;
            }
        } else {
            s_track_n++;
        }
    }
    s_track[i].tid = tid;
    s_track[i].mask = mask;
    s_track[i].gang = 0;
    pthread_mutex_unlock(&s_track_lock);
#else
    (void)mask;
#endif
}

void recomp_host_cpus_untrack(void)
{
#if defined(__linux__)
    pid_t tid = (pid_t)syscall(SYS_gettid);
    pthread_mutex_lock(&s_track_lock);
    for (int i = 0; i < s_track_n; i++)
        if (s_track[i].tid == tid) {
            s_track[i] = s_track[--s_track_n];
            break;
        }
    pthread_mutex_unlock(&s_track_lock);
#endif
}

int recomp_host_cpus_restore(void)
{
#if defined(__linux__)
    int changed = 0, gone = 0, failed = 0;
    pthread_mutex_lock(&s_track_lock);
    for (int i = 0; i < s_track_n; i++) {
        uint64_t now = mask_of(s_track[i].tid);
        if (!now) {
            gone++;             /* exited (ESRCH): its slot is reused later */
            continue;
        }
        if (now == s_track[i].mask)
            continue;
        if (set_mask(s_track[i].tid, s_track[i].mask) == 0)
            changed++;
        else
            failed++;
    }
    pthread_mutex_unlock(&s_track_lock);
    if (changed || failed) {
        printf("host cpus: %d runtime thread(s) back on their cores after resume%s\n", changed,
               failed ? " (some could not be moved)" : "");
        fflush(stdout);
    }
    (void)gone;
    return changed;
#else
    return 0;
#endif
}

/* ── The title's threads, on one core together ───────────────────────────── */

void recomp_host_cpus_set_calls(uint64_t (*get)(int), int (*set)(int, uint64_t))
{
#if defined(__linux__)
    s_get_call = get;
    s_set_call = set;
#else
    (void)get;
    (void)set;
#endif
}

#if defined(__linux__)
/* Frames before the wanted core is asked for again; twice as many each time it was lost soon after, up to the last. */
#define GANG_WAIT_FIRST 30u
#define GANG_WAIT_MOST 480u

static uint64_t s_gang_want, s_gang_allowed, s_gang_now;    /* all under s_track_lock */
static uint32_t s_gang_wait = GANG_WAIT_FIRST, s_gang_left, s_gang_held;
static unsigned s_gang_said;

static int core_of(uint64_t m)
{
    int c = 0;
    if (!m)
        return -1;
    while (!(m >> c & 1))
        c++;
    return c;
}

/* The whole gang on `to`; 0 when the host refuses it (nobody is left behind: the caller tries another core). */
static int gang_move(uint64_t to)
{
    int i;
    for (i = 0; i < s_track_n; i++)
        if (s_track[i].gang && set_mask(s_track[i].tid, to) != 0 && errno != ESRCH)
            return 0;
    for (i = 0; i < s_track_n; i++)
        if (s_track[i].gang)
            s_track[i].mask = to;       /* what a resume puts back */
    s_gang_now = to;
    return 1;
}

/* On the wanted core, or the fastest other one the host gives. */
static void gang_place(void)
{
    uint64_t left = s_gang_allowed & ~s_gang_want;

    if (gang_move(s_gang_want)) {
        s_gang_held = 0;
        return;
    }
    s_gang_left = s_gang_wait;
    while (left) {
        uint64_t next = (uint64_t)1 << recomp_fastest_core(NULL, left, NULL, NULL), was = s_gang_now;
        if (gang_move(next)) {
            if (next != was && s_gang_said++ < 3)
                fprintf(stderr, "  [KERNEL] the host has paused cpu %d: the guest threads are on cpu %d until it"
                                " is back%s\n", core_of(s_gang_want), core_of(next),
                        s_gang_said == 3 ? " (not said again)" : "");
            return;
        }
        left &= ~next;
    }
    s_gang_now = 0;                     /* no core at all: every look tries again */
}
#endif

int recomp_host_cpus_gang_join(uint64_t want, uint64_t allowed)
{
#if defined(__linux__)
    pid_t tid = (pid_t)syscall(SYS_gettid);
    int core;

    recomp_host_cpus_track(want);
    pthread_mutex_lock(&s_track_lock);
    if (s_gang_want != want)
        s_gang_now = 0;
    s_gang_want = want;
    s_gang_allowed = allowed;
    for (int i = 0; i < s_track_n; i++)
        if (s_track[i].tid == tid)
            s_track[i].gang = 1;
    if (!s_gang_now || !gang_move(s_gang_now))
        gang_place();
    core = core_of(s_gang_now);
    pthread_mutex_unlock(&s_track_lock);
    return core;
#else
    (void)want;
    (void)allowed;
    return -1;
#endif
}

int recomp_host_cpus_gang_look(void)
{
#if defined(__linux__)
    int core, moved = 0;

    pthread_mutex_lock(&s_track_lock);
    for (int i = 0; i < s_track_n && !moved; i++)
        if (s_track[i].gang) {
            uint64_t m = mask_of(s_track[i].tid);
            moved = m && m != s_gang_now;
        }
    if (s_gang_now == s_gang_want) {
        if (moved) {
            s_gang_wait = s_gang_held > 600 ? GANG_WAIT_FIRST
                        : s_gang_wait < GANG_WAIT_MOST ? s_gang_wait * 2 : GANG_WAIT_MOST;
            gang_place();
        } else if (s_gang_held < 0xFFFFFFFFu) {
            s_gang_held++;
        }
    } else if (s_gang_want && (!s_gang_left || !--s_gang_left)) {
        gang_place();
    } else if (moved && !gang_move(s_gang_now)) {
        gang_place();
    }
    core = core_of(s_gang_now);
    pthread_mutex_unlock(&s_track_lock);
    return core;
#else
    return -1;
#endif
}

#if defined(__linux__)
static __thread uint64_t s_avoid_from;   /* the mask recomp_host_cpus_avoid moved this thread from, 0: none */
#endif

uint64_t recomp_host_cpus_avoid(uint64_t avoid)
{
#if defined(__linux__)
    pid_t tid = (pid_t)syscall(SYS_gettid);
    uint64_t now = mask_of(tid), want = now & ~avoid;
    if (!now || !want || want == now)
        return 0;
    if (set_mask(tid, want) != 0)
        return 0;
    if (!s_avoid_from)
        s_avoid_from = now;
    recomp_host_cpus_track(want);
    return want;
#else
    (void)avoid;
    return 0;
#endif
}

int recomp_host_cpus_avoid_undo(void)
{
#if defined(__linux__)
    uint64_t from = s_avoid_from;
    if (!from)
        return 0;
    s_avoid_from = 0;
    if (set_mask((pid_t)syscall(SYS_gettid), from) != 0)
        return 0;
    recomp_host_cpus_track(from);
    return 1;
#else
    return 0;
#endif
}
