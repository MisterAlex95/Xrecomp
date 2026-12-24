/* See host_measure.h. */
#define _GNU_SOURCE
#include "host_measure.h"

#include <stdio.h>
#include <string.h>

unsigned host_opt_off_bits;
uint64_t host_counts[HOST_COUNTS];

static const char *s_opt_name[HOST_OPT_COUNT] = {"geom", "words", "renderer"};
static unsigned s_opt_offered;

void host_opt_set(int opt, int on)
{
    if (on)
        __atomic_and_fetch(&host_opt_off_bits, ~(1u << opt), __ATOMIC_RELAXED);
    else
        __atomic_or_fetch(&host_opt_off_bits, 1u << opt, __ATOMIC_RELAXED);
}

void host_opt_offer(int opt)
{
    __atomic_or_fetch(&s_opt_offered, 1u << opt, __ATOMIC_RELAXED);
}

void host_opt_offer_as(int opt, const char *name)
{
    if (name) {
        s_opt_name[opt] = name;
        host_opt_offer(opt);
    } else {
        host_opt_set(opt, 1);
        __atomic_and_fetch(&s_opt_offered, ~(1u << opt), __ATOMIC_RELAXED);
    }
}

const char *host_opt_name(int i)
{
    unsigned offered = __atomic_load_n(&s_opt_offered, __ATOMIC_RELAXED);
    for (int o = 0; o < HOST_OPT_COUNT; o++)
        if ((offered & (1u << o)) && i-- == 0)
            return s_opt_name[o];
    return NULL;
}

int host_opt_only_off(const char *name)
{
    unsigned bits = 0;
    if (name && *name && strcmp(name, "none") != 0) {
        for (int o = 0; o < HOST_OPT_COUNT; o++)
            if (strcmp(name, s_opt_name[o]) == 0)
                bits = 1u << o;
        if (!(bits & __atomic_load_n(&s_opt_offered, __ATOMIC_RELAXED)))
            return -1;
    }
    __atomic_store_n(&host_opt_off_bits, bits, __ATOMIC_RELAXED);
    return 0;
}

const char *host_opt_off_name(void)
{
    unsigned bits = __atomic_load_n(&host_opt_off_bits, __ATOMIC_RELAXED);
    if (!bits)
        return "none";
    for (int o = 0; o < HOST_OPT_COUNT; o++)
        if (bits == 1u << o)
            return s_opt_name[o];
    return "several";
}

#if defined(__linux__)   /* Android too */
#include <pthread.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#define THREADS 256
static pthread_mutex_t s_mu = PTHREAD_MUTEX_INITIALIZER;
static struct {
    int tid;                    /* 0: free */
    int role;
    uint64_t seen;              /* its clock when last read */
} s_th[THREADS];
static uint64_t s_role_ns[HOST_CPU_ROLES];

/* A thread's CPU clock by its id, as pthread_getcpuclockid builds it from a pthread_t (which a thread that ended no
 * longer has): fails once the thread is gone. */
static int tid_clock(int tid, uint64_t *ns)
{
    struct timespec ts;
    clockid_t c = (clockid_t)((~(unsigned)tid << 3) | 6u);
    if (clock_gettime(c, &ts) != 0)
        return 0;
    *ns = (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
    return 1;
}

static void sweep(void)
{
    for (int i = 0; i < THREADS; i++) {
        uint64_t t;
        if (!s_th[i].tid)
            continue;
        if (!tid_clock(s_th[i].tid, &t) || t < s_th[i].seen) {   /* gone (or another thread has its id) */
            s_th[i].tid = 0;
            continue;
        }
        s_role_ns[s_th[i].role] += t - s_th[i].seen;
        s_th[i].seen = t;
    }
}

void host_cpu_thread(const char *role)
{
    int tid = (int)syscall(SYS_gettid), at = -1;
    int r = !role ? HOST_CPU_OTHER : !strncmp(role, "guest", 5) ? HOST_CPU_GUEST
          : !strcmp(role, "executor") ? HOST_CPU_EXEC : !strcmp(role, "apu") ? HOST_CPU_APU : HOST_CPU_OTHER;

    if (r == HOST_CPU_OTHER)
        return;                 /* the rest of the process */
    pthread_mutex_lock(&s_mu);
    sweep();
    for (int i = 0; i < THREADS && (at < 0 || s_th[at].tid != tid); i++)
        if (s_th[i].tid == tid || (!s_th[i].tid && at < 0))
            at = i;
    if (at >= 0) {
        s_th[at].tid = tid;
        s_th[at].role = r;
        if (!tid_clock(tid, &s_th[at].seen))
            s_th[at].tid = 0;
    }
    pthread_mutex_unlock(&s_mu);
}

int host_cpu_times(uint64_t out[HOST_CPU_ROLES])
{
    struct timespec ts;
    uint64_t all, known = 0;

    pthread_mutex_lock(&s_mu);
    sweep();
    memcpy(out, s_role_ns, sizeof s_role_ns);
    pthread_mutex_unlock(&s_mu);
    for (int r = 0; r < HOST_CPU_OTHER; r++)
        known += out[r];
    if (!known || clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts) != 0) {
        memset(out, 0, HOST_CPU_ROLES * sizeof *out);
        return 0;
    }
    all = (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
    out[HOST_CPU_OTHER] = all > known ? all - known : 0;
    return 1;
}

double host_rss_mb(void)
{
    unsigned long size, rss = 0;
    FILE *f = fopen("/proc/self/statm", "r");
    if (!f)
        return 0;
    if (fscanf(f, "%lu %lu", &size, &rss) != 2)
        rss = 0;
    fclose(f);
    return (double)rss * (double)sysconf(_SC_PAGESIZE) / 1048576.0;
}
#else
void host_cpu_thread(const char *role)
{
    (void)role;
}

int host_cpu_times(uint64_t out[HOST_CPU_ROLES])
{
    memset(out, 0, HOST_CPU_ROLES * sizeof *out);
    return 0;
}

double host_rss_mb(void)
{
    return 0;
}
#endif
