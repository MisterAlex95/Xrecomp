/*
 * kernel_guest_priority.c - a guest thread that raises its priority runs alone.
 *
 * On the console's one CPU a thread that raises itself is not switched away
 * from, for one that is not above it, before it lowers itself or waits, and
 * titles lock that way, without a lock: CRI's sound library brackets its lists
 * with SetThreadPriority(15) and back, and its vertical-blank thread, one above
 * normal, reads them. Grand Theft Auto San Andreas goes to 2 to see that a read
 * is not over and to note that it waits; the streaming thread, in between,
 * ended the read and saw nobody to wake, and the game waited for good. The host's scheduler gives no such promise, neither on
 * one core (a nice level is a share, not an order) nor under the guest CPU
 * lock (round robin). Now and then the server met a decoder half set up:
 * Dead or Alive 3 and Soulcalibur II stopped on a division by zero.
 *
 * The rule here, at the kernel calls, which is where such a thread starts
 * its work (it wakes from a wait) and where the bracket begins and ends:
 *  - a thread raising itself first lets those above its old priority finish
 *    what they are at: on the console it would not have been running;
 *  - until it lowers itself, waits or ends, the others that are not above it
 *    stay in their kernel calls, and with the guest CPU lock none of them
 *    takes the CPU from it.
 * Both give up after 2 ms: brackets last microseconds, and a thread that
 * raises itself for good must not stop the rest.
 *
 * RECOMP_GUEST_PRIORITY=0 turns it off.
 */
#include "kernel.h"
#include "platform/host_time.h"
#include <stdlib.h>

#define SLOTS 64
#define GIVE_UP_US 2000
#define SLOT_BITS 7
#define LOOK_NS 50000u

typedef struct {
    volatile LONG used, obj, priority;
    volatile LONG out;                  /* in a kernel call: runs no guest code */
    const int *volatile stopped;        /* above 0: suspended, on its way to a stop */
} Slot;

static Slot s_slot[SLOTS];
/* The thread that runs alone: since when (25 bits of microseconds) over 1 +
 * its slot, one word so that neither is read without the other. 0: none. */
static volatile LONG s_alone;
static int s_off = -1;
static XBOX_THREAD_LOCAL int t_slot;    /* 1 + the thread's slot, 0: no guest thread */
static XBOX_THREAD_LOCAL LONG t_alone;  /* what it put in s_alone */

#ifndef _WIN32
static int suspended(int i) { const int *w = s_slot[i].stopped; return w && __atomic_load_n(w, __ATOMIC_RELAXED) > 0; }
#else
static int suspended(int i) { (void)i; return 0; }      /* the host stops it where it is */
#endif
static LONG get(volatile LONG *v) { return InterlockedCompareExchange(v, 0, 0); }
static LONG stamp(void) { return (LONG)((uint32_t)(xbox_HostNowNs() / 1000u) << SLOT_BITS | (uint32_t)t_slot); }
static int past(LONG since) { return (((uint32_t)stamp() >> SLOT_BITS) - ((uint32_t)since >> SLOT_BITS) & 0x1FFFFFFu) > GIVE_UP_US; }

void xbox_GuestPriorityReloadConfig(void)
{
    const char *e = getenv("RECOMP_GUEST_PRIORITY");
    s_off = e && *e == '0';
}

void xbox_GuestPriorityJoin(uint32_t obj)
{
    int i;

    if (s_off < 0)
        xbox_GuestPriorityReloadConfig();
    for (i = 0; !t_slot && i < SLOTS; i++)
        if (InterlockedCompareExchange(&s_slot[i].used, 1, 0) == 0) {
            InterlockedExchange(&s_slot[i].obj, (LONG)obj);
            InterlockedExchange(&s_slot[i].out, 0);
#ifndef _WIN32
            s_slot[i].stopped = recomp_thread_suspend_word();
#endif
            InterlockedExchange(&s_slot[i].priority, xbox_KeQueryBasePriorityThread(GetCurrentThread()));
            t_slot = i + 1;
        }
}

static void alone_end(void)
{
    if (t_alone && InterlockedCompareExchange(&s_alone, 0, t_alone) == t_alone)
        xbox_GuestCpuBlocked();         /* those queued for the CPU look again */
    t_alone = 0;
}

void xbox_GuestPriorityPart(void)
{
    alone_end();
    if (t_slot)
        s_slot[t_slot - 1].stopped = NULL;
    if (t_slot)
        InterlockedExchange(&s_slot[t_slot - 1].used, 0);
    t_slot = 0;
}

int xbox_GuestPriorityMine(void)
{
    return t_alone && get(&s_alone) == t_alone && !past(t_alone);
}

int xbox_GuestPriorityOther(void)
{
    LONG who = get(&s_alone);

    if (!who || who == t_alone)
        return 0;
    if (t_slot && get(&s_slot[t_slot - 1].priority)
                      > get(&s_slot[((uint32_t)who & ((1u << SLOT_BITS) - 1)) - 1].priority))
        return 0;                       /* above it: the console would run this one */
    if (past(who)) {
        InterlockedCompareExchange(&s_alone, 0, who);
        return 0;
    }
    return 1;
}

/* KeSetBasePriorityThread, inside the call: obj is `self`'s own or another's. */
void xbox_GuestPrioritySet(uint32_t obj, int self, int32_t priority)
{
    LONG was, t0;
    int i, busy;

    if (!self) {
        for (i = 0; i < SLOTS; i++)
            if (get(&s_slot[i].used) && (uint32_t)get(&s_slot[i].obj) == obj)
                InterlockedExchange(&s_slot[i].priority, priority);
        return;
    }
    if (!t_slot)
        return;
    InterlockedExchange(&s_slot[t_slot - 1].obj, (LONG)obj);
    was = InterlockedExchange(&s_slot[t_slot - 1].priority, priority);
    if (priority < was) {
        alone_end();
        return;
    }
    if (priority == was || xbox_GuestPriorityMine() || s_off || xbox_IrqlThisThreadBlocksDpcs())
        return;
    t0 = stamp();
    while (t_alone = stamp(), InterlockedCompareExchange(&s_alone, t_alone, 0) != 0) {
        t_alone = 0;
        if (!xbox_GuestPriorityOther())
            continue;                   /* it has just ended, or given up on */
        if (past(t0))
            return;
        xbox_HostSleepNs(LOOK_NS);
    }
    /* Those above it that were at work: they stop at their next kernel call. */
    do {
        for (i = busy = 0; i < SLOTS; i++)
            busy |= i != t_slot - 1 && get(&s_slot[i].used) && !get(&s_slot[i].out)
                 && get(&s_slot[i].priority) > was && !suspended(i);
        if (busy) {
            xbox_GuestCpuBlocked();
            xbox_HostSleepNs(LOOK_NS);
        }
    } while (busy && !past(t0));
}

void xbox_GuestPriorityEnter(int may_block)
{
    if (!t_slot)
        return;
    InterlockedExchange(&s_slot[t_slot - 1].out, 1);
    if (may_block)
        alone_end();
}

/* The end of a kernel call: held, whether it let go of the guest CPU. */
void xbox_GuestPriorityLeave(int held)
{
    if (!t_slot) {
        if (held)
            xbox_GuestCpuAcquire();
        return;
    }
    for (;;) {
        int wait = !xbox_IrqlThisThreadBlocksDpcs();    /* at DISPATCH no thread is switched */
        while (wait && xbox_GuestPriorityOther())
            xbox_HostSleepNs(LOOK_NS);
        if (held)
            xbox_GuestCpuAcquire();
        InterlockedExchange(&s_slot[t_slot - 1].out, 0);
        if (!wait || !xbox_GuestPriorityOther())
            return;
        /* Raised while this one queued for the CPU, and it may not have been seen. */
        InterlockedExchange(&s_slot[t_slot - 1].out, 1);
        if (held)
            xbox_GuestCpuRelease(XBOX_GUEST_CPU_CALLBACK, 0);
    }
}
