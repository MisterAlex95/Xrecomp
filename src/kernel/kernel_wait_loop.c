/*
 * kernel_wait_loop.c - a guest thread that goes round a loop until someone else changes something, put to sleep.
 *
 * A title waits for the vblank counter, another thread's flag or an interrupt's result by looking again and again: the
 * console had nothing else to run. Here that is a host core at full speed for most of a frame (three quarters of the
 * main thread in one title held at 30 fps), heat and battery on a handheld, and time taken from the thread it waits for.
 *
 * The loops look like nothing in particular (a compare, a counter in memory, a call to a delay routine, a jump to
 * itself), so they are known by what they do: nothing changes from one round to the next. Lifted code looks at a flag
 * at each loop back edge (RECOMP_BACK_EDGE). A host thread raises it every millisecond or so; a guest thread that is at
 * the same edge twice in a row then has its registers and the top of its stack hashed at each edge, and a sequence that
 * comes back to where it was several times over is a wait (Brent's cycle search: the round may cross inner loops). The
 * thread sleeps WL_NAP_US, goes round once more, and again, until a round ends elsewhere.
 *
 * A loop that works moves a pointer or a count in a register or on its stack, so it is never taken for a wait. One that
 * only counted in global memory would be slowed, not broken: the thread runs the same instructions either way.
 *
 * RECOMP_WAIT_LOOP=0: off.
 */
#include "kernel.h"
#include "xbox_memory_layout.h"
#include "platform/host_time.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WL_TICK_MS 1u            /* while a title waits this way */
#define WL_TICK_IDLE_MS 4u       /* while none was seen for WL_IDLE_NS */
#define WL_IDLE_NS 2000000000ull
#define WL_MAX_EDGES 4096u       /* a search given up */
#define WL_MIN_EDGES 64u         /* rounds that must come back the same: at least this many edges */
#define WL_MIN_LAPS 3u           /* and this many rounds */
#define WL_KNOWN 4
#define WL_MAX_ROUNDS_NS 400000ull   /* the rounds that prove it: a loop that sleeps or works in between is left alone */

#define GUEST32(va) (*(volatile uint32_t *)((uintptr_t)(uint32_t)(va) + (uintptr_t)g_xbox_mem_offset))

extern ptrdiff_t g_xbox_mem_offset;

static int s_on = -1;
static volatile LONG s_started, s_looking;
static volatile uint64_t s_last_nap_ns;
static volatile LONG s_naps, s_nap_us, s_nap_va;

typedef struct {
    int looking;                     /* 0 no, 1 searching, 2 the round is known */
    int counted;                     /* in s_looking */
    int slept;                       /* the round has been proved: one more after each nap is enough */
    uint32_t tick_va, tick_esp;      /* where the last tick found the thread */
    uint64_t tick_ns, not_before_ns, back_off_ns;
    uint32_t known[WL_KNOWN], known_at;
    uint64_t mark;
    uint32_t edges, power, len, at, laps;
    uint64_t since_ns;               /* the first of the rounds counted */
} WaitLoop;
static XBOX_THREAD_LOCAL WaitLoop t_wl;

static uint64_t mix(uint64_t h, uint32_t v)
{
    h = (h ^ v) * 0x9E3779B97F4A7C15ull;
    return h ^ (h >> 29);
}

static uint64_t state_hash(uint32_t va)
{
    uint64_t h = mix(0x243F6A8885A308D3ull, va);
    uint32_t esp_ = g_esp, ebp_ = g_ebp, i, top = (uint32_t)xbox_GetMappedSize();

    h = mix(h, g_eax); h = mix(h, g_ecx); h = mix(h, g_edx); h = mix(h, g_ebx);
    h = mix(h, g_esi); h = mix(h, g_edi); h = mix(h, esp_); h = mix(h, ebp_);
    if (!(esp_ & 3u) && esp_ >= 0x1000u && top > 64u && esp_ < top - 64u)
        for (i = 0; i < 64u; i += 4u)
            h = mix(h, GUEST32(esp_ + i));
    if (!(ebp_ & 3u) && ebp_ > esp_ + 64u && ebp_ - esp_ < 0x10000u && ebp_ < top)
        for (i = 4; i <= 32u; i += 4u)
            h = mix(h, GUEST32(ebp_ - i));
    return h;
}

/* The flag stays up while a thread needs every edge; once per thread, whatever way it left a nap (a state load may take
 * it elsewhere). */
static void look_flag(int on)
{
    if (t_wl.counted == on)
        return;
    t_wl.counted = on;
    if (on) {
        InterlockedIncrement(&s_looking);
        xbox_GuestCpuLook(1);
    } else if (InterlockedDecrement(&s_looking) <= 0) {
        xbox_GuestCpuLook(0);
    }
}

static void look_end(WaitLoop *w, int found)
{
    w->looking = w->slept = 0;
    look_flag(0);
    if (found) {
        w->back_off_ns = 0;
    } else {
        w->back_off_ns = w->back_off_ns ? w->back_off_ns * 2 : 2000000ull;
        if (w->back_off_ns > 64000000ull)
            w->back_off_ns = 64000000ull;
        w->not_before_ns = xbox_HostNowNs() + w->back_off_ns;
    }
}

int xbox_WaitLoopEdge(uint32_t va)
{
    WaitLoop *w = &t_wl;
    uint64_t h;

    if (!w->looking) {
        uint64_t now = xbox_HostNowNs();
        int again, known = 0, i;

        if (!InterlockedCompareExchange(&s_looking, 0, 0))
            xbox_GuestCpuLook(0);                    /* the tick is answered */
        if (now - w->tick_ns < 500000ull)
            return 0;                                /* the flag is up for another thread's search */
        again = w->tick_va == va && w->tick_esp == g_esp && now - w->tick_ns < 20000000ull;
        for (i = 0; i < WL_KNOWN; i++)
            known |= w->known[i] == va;
        w->tick_va = va;
        w->tick_esp = g_esp;
        w->tick_ns = now;
        if (!known && (!again || now < w->not_before_ns))   /* a wait seen before: at the first tick */
            return 0;
        w->looking = 1;
        w->mark = state_hash(va);
        w->edges = w->len = 0;
        w->power = 1;
        look_flag(1);
        return 0;
    }
    h = state_hash(va);
    if (w->looking == 1) {
        w->len++;
        if (h == w->mark) {
            w->looking = 2;
            w->at = w->laps = 0;
            w->since_ns = xbox_HostNowNs();
        } else if (++w->edges >= WL_MAX_EDGES) {
            look_end(w, 0);
        } else if (w->len == w->power) {
            w->mark = h;
            w->power *= 2;
            w->len = 0;
        }
        return 0;
    }
    if (++w->at < w->len)
        return 0;
    w->at = 0;
    if (h != w->mark) {
        look_end(w, w->slept);                       /* what it waited for came */
        return 0;
    }
    if (!w->slept && (++w->laps < WL_MIN_LAPS || (uint64_t)w->laps * w->len < WL_MIN_EDGES))
        return 0;
    if (xbox_HostNowNs() - w->since_ns > WL_MAX_ROUNDS_NS) {
        look_end(w, 0);
        return 0;
    }
    if (w->known[w->known_at] != va) {
        int i;
        for (i = 0; i < WL_KNOWN && w->known[i] != va; i++)
            ;
        w->known_at = i < WL_KNOWN ? (uint32_t)i : (w->known_at + 1) % WL_KNOWN;
        w->known[w->known_at] = va;
    }
    look_flag(0);                                    /* the others need not look while this one sleeps */
    return 1;
}

/* The nap: WL_NAP_US, or until the timer thread has run a vblank's or a timer's work, which is what most of these loops
 * wait for (and a host may wake a sleeper milliseconds late, macOS does). */
#if defined(_WIN32)
void xbox_WaitLoopNap(void) { xbox_HostSleepNs(WL_NAP_US * 1000ull); }
void xbox_WaitLoopWake(void) { }
#else
static pthread_mutex_t s_nap_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_nap_cv;
static pthread_once_t s_nap_once = PTHREAD_ONCE_INIT;
static volatile LONG s_nappers;

static void nap_init(void)
{
    xbox_HostCondInit(&s_nap_cv);
}

void xbox_WaitLoopNap(void)
{
    pthread_once(&s_nap_once, nap_init);
    pthread_mutex_lock(&s_nap_mu);
    InterlockedIncrement(&s_nappers);
    xbox_HostCondWaitNs(&s_nap_cv, &s_nap_mu, WL_NAP_US * 1000ull);
    InterlockedDecrement(&s_nappers);
    pthread_mutex_unlock(&s_nap_mu);
}

void xbox_WaitLoopWake(void)
{
    if (InterlockedCompareExchange(&s_nappers, 0, 0) <= 0)
        return;
    pthread_mutex_lock(&s_nap_mu);
    pthread_cond_broadcast(&s_nap_cv);
    pthread_mutex_unlock(&s_nap_mu);
}
#endif

void xbox_WaitLoopSlept(uint32_t va, uint64_t ns)
{
    look_flag(1);
    s_last_nap_ns = xbox_HostNowNs();
    t_wl.since_ns = s_last_nap_ns;
    t_wl.slept = 1;
    InterlockedIncrement(&s_naps);
    InterlockedExchangeAdd(&s_nap_us, (LONG)(ns / 1000u));
    InterlockedExchange(&s_nap_va, (LONG)va);
}

/* The thread is about to wait on the host: whatever it looks for, the others must not pay for it at each edge
 * meanwhile. (During a nap the thread is not counted.) */
void xbox_WaitLoopBlocked(void)
{
    if (t_wl.counted)
        look_end(&t_wl, t_wl.slept);
}

void xbox_WaitLoopThreadEnd(void)
{
    look_flag(0);
    memset(&t_wl, 0, sizeof t_wl);
}

void xbox_WaitLoopStats(long *naps, long *slept_us, uint32_t *va)
{
    *naps = (long)InterlockedExchange(&s_naps, 0);
    *slept_us = (long)InterlockedExchange(&s_nap_us, 0);
    *va = (uint32_t)InterlockedCompareExchange(&s_nap_va, 0, 0);
}

static DWORD WINAPI tick_thread(LPVOID unused)
{
    (void)unused;
    xbox_HostThreadFloat("wait loop");
    for (;;) {
        uint64_t last = s_last_nap_ns;
        Sleep(last && xbox_HostNowNs() - last < WL_IDLE_NS ? WL_TICK_MS : WL_TICK_IDLE_MS);
        xbox_GuestCpuLook(1);
    }
}

/* The first guest thread of a title whose loops have the check. */
void xbox_WaitLoopStart(void)
{
    HANDLE t;

    if (s_on < 0) {
        const char *e = getenv("RECOMP_WAIT_LOOP");
        s_on = !(e && e[0] == '0');
    }
    if (!s_on || !g_xbox_guest_cpu_yields || InterlockedCompareExchange(&s_started, 1, 0) != 0)
        return;
    t = CreateThread(NULL, 0, tick_thread, NULL, 0, NULL);
    if (t)
        CloseHandle(t);
}
