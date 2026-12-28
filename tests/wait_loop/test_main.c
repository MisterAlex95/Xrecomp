/* Waiting loops of lifted code (kernel_wait_loop.c): each shape seen in a title goes to sleep and still sees the change
 * at once; loops that work, however tight, are never put to sleep. The loops are written as the lifter writes them:
 * registers in g_cpu, RECOMP_BACK_EDGE at the jump back. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "kernel.h"
#include "xbox_memory_layout.h"
#include "platform/host_time.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

extern ptrdiff_t g_xbox_mem_offset;
#define G32(va) (*(volatile uint32_t *)((uintptr_t)(uint32_t)(va) + (uintptr_t)g_xbox_mem_offset))
#define EDGE(va) do { if (__atomic_load_n(&g_xbox_guest_cpu_preempt, __ATOMIC_RELAXED)) xbox_GuestCpuPreempt(va); } while (0)
#define WAIT_MS 150

typedef void (*recomp_func_t)(void);
recomp_func_t recomp_lookup(uint32_t xbox_va);
recomp_func_t recomp_lookup(uint32_t xbox_va) { (void)xbox_va; return NULL; }
recomp_func_t recomp_lookup_manual(uint32_t xbox_va);
recomp_func_t recomp_lookup_manual(uint32_t xbox_va) { (void)xbox_va; return NULL; }

static int failures;
static uint32_t s_word, s_count, s_data;       /* guest addresses */
static volatile uint64_t s_set_ns;

static void check(int ok, const char *what, const char *detail)
{
    printf("  %-86s %s%s%s\n", what, ok ? "PASS" : "FAIL", ok ? "" : " -- ", ok ? "" : detail);
    failures += !ok;
}

static uint64_t cpu_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
}

static DWORD WINAPI setter(LPVOID p)
{
    (void)p;
    Sleep(WAIT_MS);
    s_set_ns = xbox_HostNowNs();
    G32(s_word) = 1;
    return 0;
}

/* A compare with memory, as `cmp [mem], eax; je itself`. */
static void wait_compare(void)
{
    g_eax = 0;
    while (G32(s_word) == g_eax)
        EDGE(0x00011000u);
}

/* The same with a count of its rounds in memory. */
static void wait_counting(void)
{
    do {
        g_eax = G32(s_count) + 1;
        G32(s_count) = g_eax;
        g_eax = G32(s_word);
        if (g_eax)
            break;
        EDGE(0x00012000u);
    } while (1);
}

/* A delay routine between two looks: `dec [esp]; jnz` 400 times. */
static void wait_delay(void)
{
    while (!G32(s_word)) {
        g_esp -= 8;
        G32(g_esp) = 400;
        do {
            g_eax = G32(g_esp) - 1;
            G32(g_esp) = g_eax;
            if (!g_eax)
                break;
            EDGE(0x00013000u);
        } while (1);
        g_esp += 8;
        EDGE(0x00013100u);
    }
}

static void waits(const char *name, void (*loop)(void))
{
    uint64_t t0, c0, wall, cpu, late;
    long naps, us;
    uint32_t va;
    HANDLE t;
    char d[160], w[100];

    G32(s_word) = 0;
    xbox_WaitLoopStats(&naps, &us, &va);
    t = CreateThread(NULL, 0, setter, NULL, 0, NULL);
    t0 = xbox_HostNowNs();
    c0 = cpu_ns();
    loop();
    late = xbox_HostNowNs() - s_set_ns;
    cpu = cpu_ns() - c0;
    wall = xbox_HostNowNs() - t0;
    WaitForSingleObject(t, INFINITE);
    CloseHandle(t);
    xbox_WaitLoopStats(&naps, &us, &va);
    snprintf(d, sizeof d, "%.1f ms of CPU in %.1f ms, %ld naps, %.2f ms late", cpu / 1e6, wall / 1e6, naps, late / 1e6);
    printf("    %s: %s\n", name, d);
    snprintf(w, sizeof w, "%s: the thread sleeps for most of it", name);
    check(naps > 20 && cpu * 2 < wall, w, d);
    snprintf(w, sizeof w, "%s: the change is seen within a few ms", name);
    check(late < 20000000ull, w, d);
}

/* A checksum over memory: the pointer is in a register. */
static void work_pointer(uint64_t until)
{
    do {
        g_ecx = 4096;
        g_esi = s_data;
        do {
            g_eax += G32(g_esi);
            g_esi += 4;
            g_ecx -= 4;
            if (!g_ecx)
                break;
            EDGE(0x00021000u);
        } while (1);
        EDGE(0x00021100u);
        g_edx++;
    } while (xbox_HostNowNs() < until);
}

/* Registers the same at each edge, the count on the stack. */
static void work_stack(uint64_t until)
{
    g_esp -= 16;
    G32(g_esp + 8) = 0;
    do {
        G32(g_esp + 8) = G32(g_esp + 8) + 1;
        g_eax = 0;
        EDGE(0x00022000u);
    } while (xbox_HostNowNs() < until);
    g_esp += 16;
}

static void works(const char *name, void (*loop)(uint64_t))
{
    long naps, us;
    uint32_t va;
    char d[80];

    xbox_WaitLoopStats(&naps, &us, &va);
    loop(xbox_HostNowNs() + 200000000ull);
    xbox_WaitLoopStats(&naps, &us, &va);
    snprintf(d, sizeof d, "%ld naps", naps);
    check(naps == 0, name, d);
}

/* A thread that goes to wait in the kernel in the middle of its search leaves nothing behind: the other threads' loops
 * go through the check as before (a title loading a level ran at a tenth of its speed). */
static void search_left(void)
{
    uint64_t t0 = xbox_HostNowNs(), until;
    long slow = 0;
    int up = 0;
    char d[80];

    g_eax = 1;
    while (!up && xbox_HostNowNs() - t0 < 1000000000ull) {
        g_eax = g_eax * 1664525u + 1013904223u;          /* never the same twice: the search goes on */
        if (__atomic_load_n(&g_xbox_guest_cpu_preempt, __ATOMIC_RELAXED)) {
            xbox_GuestCpuPreempt(0x00031000u);
            up = __atomic_load_n(&g_xbox_guest_cpu_preempt, __ATOMIC_RELAXED) != 0;
        }
    }
    check(up, "a search holds the flag up", "never");
    xbox_WaitLoopBlocked();                              /* what a blocking kernel call does first (kernel_park.c) */
    until = xbox_HostNowNs() + 50000000ull;
    g_esp -= 64;                                         /* another place than the last tick's: no new search */
    while (xbox_HostNowNs() < until) {
        g_esp ^= 32;
        if (__atomic_load_n(&g_xbox_guest_cpu_preempt, __ATOMIC_RELAXED)) {
            slow++;
            xbox_GuestCpuPreempt(0x00032000u + (uint32_t)(slow & 1));
        }
    }
    g_esp = (g_esp | 32) + 32;
    snprintf(d, sizeof d, "%ld times in 50 ms", slow);
    check(slow < 200, "one that is left lowers it: a tick now and then", d);
}

int main(int argc, char **argv)
{
    FILE *f = fopen(argc > 1 ? argv[1] : "tools/conformance/test.xbe", "rb");
    static unsigned char xbe[1 << 20];
    size_t n = f ? fread(xbe, 1, sizeof xbe, f) : 0;
    uint32_t stack;

    setvbuf(stdout, NULL, _IONBF, 0);
    if (f)
        fclose(f);
    if (!n || !xbox_MemoryLayoutInit(xbe, n)) {
        printf("cannot map guest memory\n");
        return 2;
    }
    s_word = xbox_HeapAlloc(16, 16);
    s_count = s_word + 4;
    s_data = xbox_HeapAlloc(4096, 4096);
    stack = xbox_HeapAlloc(4096, 4096);
    g_esp = stack + 2048;
    g_ebp = g_esp + 256;
    g_xbox_guest_cpu_yields = 1;       /* as code lifted with --back-edge-yield says before main */
    xbox_GuestCpuJoin();

    waits("a compare", wait_compare);
    waits("a count in memory", wait_counting);
    waits("a delay routine", wait_delay);
    works("a pointer that moves is work", work_pointer);
    works("a count on the stack is work", work_stack);
    waits("a compare again", wait_compare);
    search_left();
    xbox_GuestCpuPart();
    printf("\n%d failure(s)\n", failures);
    return failures ? 1 : 0;
}
