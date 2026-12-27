/* recomp_big_core_mask (XBA-25): the fast cores of a big.LITTLE host, and
 * recomp_fastest_core (WP-E): the guest's one core, read from a fake
 * /sys/devices/system/cpu tree. */
#if !defined(_WIN32)
#define _GNU_SOURCE   /* sched_getaffinity, CPU_* (XBA-50) */
#endif
#include "host_cpus.h"
#include <errno.h>
#include <pthread.h>
#include <sched.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: " __VA_ARGS__); printf("\n"); failures++; } } while (0)

static char root[256];

static void put(int cpu, const char *file, unsigned long v)
{
    char path[512], dir[512];
    FILE *f;
    snprintf(dir, sizeof dir, "%s/cpu%d", root, cpu);
    mkdir(dir, 0755);
    snprintf(dir, sizeof dir, "%s/cpu%d/cpufreq", root, cpu);
    mkdir(dir, 0755);
    snprintf(path, sizeof path, "%s/cpu%d/%s", root, cpu, file);
    f = fopen(path, "w");
    if (f) { fprintf(f, "%lu\n", v); fclose(f); }
}

static void clean(void)
{
    char cmd[512];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", root);
    if (system(cmd) != 0) { /* best effort */ }
}

#if defined(__linux__)
/* A host that pauses cores: a paused one is refused, and a thread pinned to it is given every core. */
static uint64_t f_mask[4], f_paused;
static int f_tid[4], f_n;

static uint64_t *f_of(int tid)
{
    int i;
    for (i = 0; i < f_n; i++)
        if (f_tid[i] == tid) return &f_mask[i];
    f_tid[f_n] = tid;
    f_mask[f_n] = 0xFF;
    return &f_mask[f_n++];
}
static uint64_t f_get(int tid) { return *f_of(tid); }
static int f_set(int tid, uint64_t m)
{
    if (!(m & ~f_paused)) { errno = EINVAL; return -1; }
    *f_of(tid) = m;
    return 0;
}
static void f_pause(uint64_t cores)
{
    int i;
    f_paused = cores;
    for (i = 0; i < f_n; i++)
        if (!(f_mask[i] & ~cores)) f_mask[i] = 0xFF;
}

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cv = PTHREAD_COND_INITIALIZER;
static int g_joined, g_end;
static void *gang_thread(void *unused)
{
    (void)unused;
    recomp_host_cpus_gang_join(0x80, 0xF8);
    pthread_mutex_lock(&g_mu);
    g_joined++;
    pthread_cond_broadcast(&g_cv);
    while (!g_end) pthread_cond_wait(&g_cv, &g_mu);
    pthread_mutex_unlock(&g_mu);
    recomp_host_cpus_untrack();
    return NULL;
}

static int all_on(uint64_t m)
{
    int i;
    for (i = 0; i < f_n; i++)
        if (f_mask[i] != m) return 0;
    return 1;
}

static void gang(void)
{
    pthread_t t[2];
    int i, k;

    recomp_host_cpus_set_sysfs_root(root);
    recomp_host_cpus_set_calls(f_get, f_set);
    CHECK(recomp_host_cpus_gang_join(0x80, 0xF8) == 7, "gang: the first on the prime core");
    f_pause(0x80 | 0x40);
    CHECK(f_mask[0] == 0xFF, "gang: the fake host widens a paused core's threads");
    for (i = 0; i < 2; i++) {           /* they join while it is paused */
        pthread_create(&t[i], NULL, gang_thread, NULL);
        pthread_mutex_lock(&g_mu);
        while (g_joined < i + 1) pthread_cond_wait(&g_cv, &g_mu);
        pthread_mutex_unlock(&g_mu);
    }
    CHECK(f_n == 3 && all_on(0x08), "gang: all on the next fastest core (%#llx)", (unsigned long long)f_mask[0]);
    for (i = 0; i < 100; i++) recomp_host_cpus_gang_look();
    CHECK(all_on(0x08), "gang: they stay there while it is paused");
    f_pause(0);
    for (i = 0; i < 40 && !all_on(0x80); i++) recomp_host_cpus_gang_look();
    CHECK(all_on(0x80), "gang: back on the prime core within a second");
    f_pause(0x80);
    CHECK(recomp_host_cpus_gang_look() == 3 && all_on(0x08), "gang: one look after a pause they are together again");
    CHECK(recomp_host_cpus_restore() == 0, "gang: a resume finds nothing to put back");
    f_mask[1] = 0xFF;                   /* a cpuset move, of one of them */
    CHECK(recomp_host_cpus_gang_look() == 3 && all_on(0x08), "gang: the one moved is put back");
    f_pause(0x80 | 0x08);
    CHECK(recomp_host_cpus_gang_look() == 4 && all_on(0x10), "gang: the second core paused too: the third");
    for (k = 0; k < 6; k++) {           /* lost each time it comes back: asked for less and less often */
        f_pause(0);
        for (i = 0; i < 600 && !all_on(0x80); i++) recomp_host_cpus_gang_look();
        CHECK(all_on(0x80), "gang: back again, time %d", k);
        f_pause(0x80);
        recomp_host_cpus_gang_look();
    }
    f_pause(0);
    for (i = 0; !all_on(0x80) && i < 1000; i++) recomp_host_cpus_gang_look();
    CHECK(i >= 400 && i <= 480, "gang: after losing it again and again it is asked for every 8 s (%d frames)", i);
    f_pause(0xFF);
    CHECK(recomp_host_cpus_gang_look() == -1, "gang: no core at all");
    f_pause(0);
    CHECK(recomp_host_cpus_gang_look() == 7 && all_on(0x80), "gang: and the prime core at the next look");
    pthread_mutex_lock(&g_mu);
    g_end = 1;
    pthread_cond_broadcast(&g_cv);
    pthread_mutex_unlock(&g_mu);
    for (i = 0; i < 2; i++) pthread_join(t[i], NULL);
    recomp_host_cpus_untrack();
    recomp_host_cpus_set_calls(NULL, NULL);
    recomp_host_cpus_set_sysfs_root(NULL);
}
#endif

int main(void)
{
    const char *tmp = getenv("TMPDIR");
    unsigned long lo, hi;
    uint64_t m;
    int cpu;

    snprintf(root, sizeof root, "%s/host_cpus_test_%d", tmp && *tmp ? tmp : "/tmp", (int)getpid());
    clean();
    mkdir(root, 0755);

    /* Snapdragon 8 Gen 2 (AYN Thor): 3 x A510 @ 2.0 GHz, 2 x A715 + 2 x A710 @ 2.8, 1 x X3 @ 3.2 */
    for (cpu = 0; cpu < 3; cpu++) put(cpu, "cpufreq/cpuinfo_max_freq", 2016000);
    for (cpu = 3; cpu < 7; cpu++) put(cpu, "cpufreq/cpuinfo_max_freq", 2803200);
    put(7, "cpufreq/cpuinfo_max_freq", 3187200);
    m = recomp_big_core_mask(root, 0xFF, &lo, &hi);
    CHECK(m == 0xF8, "8 Gen 2: want cpus 3-7 (0xF8), got %#llx", (unsigned long long)m);
    CHECK(lo == 2016000 && hi == 3187200, "8 Gen 2 maxima: %lu %lu", lo, hi);

#if defined(__linux__)
    gang();
#endif
    /* the guest's one core (RECOMP_GUEST_CPUS=one, WP-E): the prime core, not
     * the lowest fast one; with capacities alongside, the maxima decide */
    put(0, "cpu_capacity", 280); put(1, "cpu_capacity", 280); put(2, "cpu_capacity", 280);
    for (cpu = 3; cpu < 7; cpu++) put(cpu, "cpu_capacity", 855);
    put(7, "cpu_capacity", 1024);
    {
        unsigned long v;
        int cap = -1, c;
        c = recomp_fastest_core(root, 0xF8, &v, &cap);        /* the Thor's runtime: cpus 3-7 */
        CHECK(c == 7 && v == 3187200 && cap == 0, "fastest of 3-7: want cpu 7 at 3187200, got %d at %lu (cap %d)", c, v, cap);
        c = recomp_fastest_core(root, 0xFF, &v, &cap);
        CHECK(c == 7, "fastest of 0-7: want cpu 7, got %d", c);
        c = recomp_fastest_core(root, 0x78, &v, &cap);        /* cpus 3-6 alike: the lowest */
        CHECK(c == 3 && v == 2803200, "tie among 3-6: want cpu 3, got %d at %lu", c, v);
        c = recomp_fastest_core(root, 0x50, &v, &cap);        /* cpus 4 and 6 */
        CHECK(c == 4, "tie of 4 and 6: want cpu 4, got %d", c);
        c = recomp_fastest_core(root, 0x07, &v, &cap);        /* the slow cluster only */
        CHECK(c == 0 && v == 2016000, "tie among 0-2: want cpu 0, got %d", c);
        c = recomp_fastest_core(root, 0, &v, &cap);
        CHECK(c == -1, "nothing allowed: want -1, got %d", c);
        /* NULL root: the one set for tests */
        recomp_host_cpus_set_sysfs_root(root);
        c = recomp_fastest_core(NULL, 0xF8, &v, &cap);
        CHECK(c == 7, "set root: want cpu 7, got %d", c);
        recomp_host_cpus_set_sysfs_root(NULL);
    }

    /* only some cores allowed: the slow cluster is the slowest *allowed* one */
    m = recomp_big_core_mask(root, 0x78, &lo, &hi);         /* cpus 3-6: all alike */
    CHECK(m == 0x78, "cpus 3-6 alike: want them all, got %#llx", (unsigned long long)m);
    m = recomp_big_core_mask(root, 0x88, &lo, &hi);         /* cpu 3 and cpu 7 */
    CHECK(m == 0x80, "cpus 3 and 7: want cpu 7, got %#llx", (unsigned long long)m);

    /* every core alike: the mask stays as it was */
    clean(); mkdir(root, 0755);
    for (cpu = 0; cpu < 4; cpu++) put(cpu, "cpufreq/cpuinfo_max_freq", 3000000);
    m = recomp_big_core_mask(root, 0x0F, &lo, &hi);
    CHECK(m == 0x0F && lo == 0 && hi == 0, "alike: want 0xF and no maxima, got %#llx", (unsigned long long)m);

    /* no cpufreq (some VMs): cpu_capacity instead */
    clean(); mkdir(root, 0755);
    put(0, "cpu_capacity", 400); put(1, "cpu_capacity", 400); put(2, "cpu_capacity", 1024); put(3, "cpu_capacity", 1024);
    m = recomp_big_core_mask(root, 0x0F, &lo, &hi);
    CHECK(m == 0x0C, "cpu_capacity: want cpus 2-3, got %#llx", (unsigned long long)m);
    {
        /* no cpufreq: the guest's core by capacity, the lowest of the biggest */
        unsigned long v;
        int cap = -1, c = recomp_fastest_core(root, 0x0F, &v, &cap);
        CHECK(c == 2 && v == 1024 && cap == 1, "capacity: want cpu 2 at 1024, got %d at %lu (cap %d)", c, v, cap);
    }

    /* nothing readable: unchanged */
    clean(); mkdir(root, 0755);
    m = recomp_big_core_mask(root, 0x0F, &lo, &hi);
    CHECK(m == 0x0F, "empty tree: want 0xF, got %#llx", (unsigned long long)m);
    {
        /* nothing readable: the lowest allowed core, speed unknown */
        unsigned long v = 1;
        int cap = -1, c = recomp_fastest_core(root, 0x0C, &v, &cap);
        CHECK(c == 2 && v == 0 && cap == 0, "empty tree: want cpu 2 at 0, got %d at %lu", c, v);
    }

    clean();
    /* recomp_host_cpus_init on this host: off unless RECOMP_BIG_CORES=1 outside Android */
#if !defined(__ANDROID__)
    unsetenv("RECOMP_BIG_CORES");
    CHECK(recomp_host_cpus_init() == 0, "off by default outside Android");
#endif
#if defined(__linux__)
    {
        /* XBA-50: a tracked thread whose mask Android widened (a cpuset move
         * on going to the background) gets its own back on resume. */
        cpu_set_t set, all;
        int first = -1, n = 0;
        sched_getaffinity(0, sizeof all, &all);
        for (cpu = 0; cpu < 64 && cpu < CPU_SETSIZE; cpu++)
            if (CPU_ISSET(cpu, &all)) { if (first < 0) first = cpu; n++; }
        if (n >= 2) {
            CPU_ZERO(&set);
            CPU_SET(first, &set);
            sched_setaffinity(0, sizeof set, &set);
            recomp_host_cpus_track(0);                  /* intended: that one core */
            CHECK(recomp_host_cpus_restore() == 0, "nothing drifted yet");
            sched_setaffinity(0, sizeof all, &all);     /* the "cpuset move" */
            CHECK(recomp_host_cpus_restore() == 1, "one thread put back");
            sched_getaffinity(0, sizeof set, &set);
            CHECK(CPU_COUNT(&set) == 1 && CPU_ISSET(first, &set), "back on cpu %d", first);
            recomp_host_cpus_untrack();                 /* an ending thread: no longer moved */
            sched_setaffinity(0, sizeof all, &all);
            CHECK(recomp_host_cpus_restore() == 0, "untracked: left alone");

            /* XBA-305: off the guest's core (the first one here) and back. */
            uint64_t guest = (uint64_t)1 << first, now;
            now = recomp_host_cpus_avoid(guest);
            sched_getaffinity(0, sizeof set, &set);
            CHECK(now && !(now & guest) && CPU_COUNT(&set) == n - 1 && !CPU_ISSET(first, &set),
                  "off cpu %d (mask %#llx)", first, (unsigned long long)now);
            CHECK(recomp_host_cpus_avoid(guest) == 0, "already off: nothing to do");
            sched_setaffinity(0, sizeof all, &all);     /* the "cpuset move": put back off the guest's core */
            CHECK(recomp_host_cpus_restore() == 1, "tracked with the mask that avoids the guest's core");
            sched_getaffinity(0, sizeof set, &set);
            CHECK(!CPU_ISSET(first, &set), "still off cpu %d after the restore", first);
            CHECK(recomp_host_cpus_avoid_undo() == 1, "undone");
            sched_getaffinity(0, sizeof set, &set);
            CHECK(CPU_COUNT(&set) == n && CPU_ISSET(first, &set), "back on every core");
            CHECK(recomp_host_cpus_avoid_undo() == 0, "nothing more to undo");
            CPU_ZERO(&set);
            CPU_SET(first, &set);
            sched_setaffinity(0, sizeof set, &set);
            CHECK(recomp_host_cpus_avoid(guest) == 0, "never on no core at all");
            sched_setaffinity(0, sizeof all, &all);
            recomp_host_cpus_untrack();
        } else {
            puts("one core only: the restore check is skipped");
        }
    }
#endif
    if (failures) { printf("%d failure(s)\n", failures); return 1; }
    puts("PASS: host cpus");
    return 0;
}
