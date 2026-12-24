/* host_measure.h: turning an optimisation off by name, and CPU time by role (work, not waiting). */
#define _GNU_SOURCE
#include "host_measure.h"

#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static int s_fail;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); s_fail++; } } while (0)

static void burn_ms(int ms)      /* CPU time, whatever the machine's load */
{
    struct timespec a, b;
    volatile unsigned x = 0;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &a);
    do {
        for (int i = 0; i < 10000; i++)
            x += (unsigned)i;
        clock_gettime(CLOCK_THREAD_CPUTIME_ID, &b);
    } while ((b.tv_sec - a.tv_sec) * 1000 + (b.tv_nsec - a.tv_nsec) / 1000000 < ms);
}

static pthread_barrier_t s_ready, s_go, s_done, s_end;

static void *worker(void *role)
{
    host_cpu_thread(role);
    pthread_barrier_wait(&s_ready);
    pthread_barrier_wait(&s_go);
    if (strcmp(role, "apu"))     /* the APU thread only waits */
        burn_ms(!strcmp(role, "executor") ? 60 : 30);
    pthread_barrier_wait(&s_done);
    pthread_barrier_wait(&s_end);
    return NULL;
}

int main(void)
{
    static char *const role[4] = {"guest-main", "guest-worker", "executor", "apu"};
    uint64_t a[HOST_CPU_ROLES], b[HOST_CPU_ROLES], c[HOST_CPU_ROLES];
    pthread_t t[4];

    CHECK(host_opt_on(HOST_OPT_GEOM));
    CHECK(host_opt_name(0) == NULL);
    CHECK(host_opt_only_off("geom") == -1 && host_opt_on(HOST_OPT_GEOM));   /* not offered here */
    host_opt_offer(HOST_OPT_GEOM);
    CHECK(host_opt_name(0) && !strcmp(host_opt_name(0), "geom") && !host_opt_name(1));
    CHECK(host_opt_only_off("geom") == 0 && !host_opt_on(HOST_OPT_GEOM));
    CHECK(!strcmp(host_opt_off_name(), "geom"));
    CHECK(host_opt_only_off("no-such") == -1 && !host_opt_on(HOST_OPT_GEOM));
    CHECK(host_opt_only_off("none") == 0 && host_opt_on(HOST_OPT_GEOM));
    CHECK(!strcmp(host_opt_off_name(), "none"));
    host_opt_set(HOST_OPT_GEOM, 0);
    CHECK(host_opt_only_off(NULL) == 0 && host_opt_on(HOST_OPT_GEOM));

    host_tally(HOST_COUNT_DRAWS, 3);
    host_tally(HOST_COUNT_DRAWS, 4);
    CHECK(host_counts[HOST_COUNT_DRAWS] == 7 && host_counts[HOST_COUNT_ARRAYS] == 0);

#if defined(__linux__)
    pthread_barrier_init(&s_ready, NULL, 5);
    pthread_barrier_init(&s_go, NULL, 5);
    pthread_barrier_init(&s_done, NULL, 5);
    pthread_barrier_init(&s_end, NULL, 5);
    for (int i = 0; i < 4; i++)
        pthread_create(&t[i], NULL, worker, role[i]);
    pthread_barrier_wait(&s_ready);
    CHECK(host_cpu_times(a));
    pthread_barrier_wait(&s_go);
    pthread_barrier_wait(&s_done);
    burn_ms(40);                 /* this thread has no role: OTHER */
    CHECK(host_cpu_times(b));
#define MS(r) ((double)(b[r] - a[r]) / 1e6)
    printf("guest %.1f, executor %.1f, apu %.1f, other %.1f ms\n", MS(0), MS(1), MS(2), MS(3));
    CHECK(MS(HOST_CPU_GUEST) >= 59 && MS(HOST_CPU_GUEST) < 80);   /* the two guest threads' 30 ms */
    CHECK(MS(HOST_CPU_EXEC) >= 59 && MS(HOST_CPU_EXEC) < 80);
    CHECK(MS(HOST_CPU_APU) < 10);
    CHECK(MS(HOST_CPU_OTHER) >= 39 && MS(HOST_CPU_OTHER) < 60);
    pthread_barrier_wait(&s_end);
    for (int i = 0; i < 4; i++)
        pthread_join(t[i], NULL);
    CHECK(host_cpu_times(c));                                      /* threads gone: their time stays */
    CHECK(c[HOST_CPU_GUEST] >= b[HOST_CPU_GUEST] && c[HOST_CPU_EXEC] >= b[HOST_CPU_EXEC]);
    CHECK(host_rss_mb() > 0.1);
#else
    (void)a; (void)b; (void)c; (void)t; (void)role; (void)worker;
#endif
    printf(s_fail ? "%d failed\n" : "ok\n", s_fail);
    return s_fail != 0;
}
