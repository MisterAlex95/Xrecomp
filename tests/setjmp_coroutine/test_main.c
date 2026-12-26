/* Coroutines made of setjmp / longjmp (docs/technical/stack-switching.md):
 * recomp_setjmp_slot, recomp_guest_longjmp and recomp_stack_switch_here
 * against guest code written as the lifter emits it.
 *
 * The scheduler has the shape of Psychonauts' script threads: one jmp_buf per
 * coroutine, armed from both sides in turn, each side jumping through a copy
 * of what the other one left in it:
 *
 *   resume(co): copy = co->buf; if (setjmp(co->buf) == 0) {
 *                   if (co is new) { g_back = co->buf; esp = co->top; body(co); longjmp(g_back); }
 *                   else longjmp(copy); }
 *   yield(co):  copy = co->buf; if (setjmp(co->buf) == 0) longjmp(copy);
 *
 *   1. more coroutines than a thread has jump buffers of its own, in turn
 *      and yielding from under several frames: each comes back where it left,
 *      with its host frames, registers and esp; they end, and others start
 *      on the same stacks
 *   2. a coroutine that starts another one
 *   3. a body that returns out of the function that loaded esp: its caller
 *      goes on, on the first stack
 *   4. one stack: a jump through a copy of a jmp_buf, over several frames
 *   5. esp put back inside the function's own frame is no other stack
 */
#define RECOMP_GENERATED_CODE
#include "recomp_types.h"
#include "recomp_stack_switch.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern ptrdiff_t g_xbox_mem_offset;

#define GUEST_BASE 0x00100000u
#define GUEST_SIZE 0x00800000u
#define MAIN_TOP   0x00200000u
#define CO_VA(i)   (0x00201000u + (uint32_t)(i) * 0x100u)
#define CO_TOP(i)  (0x00300000u + ((uint32_t)(i) + 1u) * 0x4000u)
#define G_BACK     0x00210000u
#define COS        70

#define VA_RESUME   0x00011000u
#define SITE_RESUME 0x00011040u
#define VA_LEAVE    0x00012000u
#define SITE_LEAVE  0x00012040u
#define VA_RET      0x00013000u

/* co: +0 jmp_buf (0x40), +0x4C state, +0x50 top, +0x54 index */
enum { CO_NEW = 1, CO_RUNNING = 3, CO_PARKED = 4, CO_DONE = 5 };

static uint8_t *guest;
static int failures;
#define CHECK(x) do { if (!(x)) { if (failures++ < 20) fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); } } while (0)

static unsigned steps[COS];
static int nested = -1;     /* scenario 2: the coroutine that this one starts */
static int in_place;        /* scenario 5: entries on another stack: none */

static void guest_setjmp(void)          /* the CRT's */
{
    uint32_t b = MEM32(esp + 4);
    MEM32(b + 0x00) = g_ebp;
    MEM32(b + 0x04) = ebx;
    MEM32(b + 0x08) = edi;
    MEM32(b + 0x0C) = esi;
    MEM32(b + 0x10) = esp;
    MEM32(b + 0x14) = MEM32(esp);
    MEM32(b + 0x18) = 0xFFFFFFFFu;
    eax = 0;
    esp += 4;
}

static void copy_buf(uint32_t to, uint32_t from) { memcpy((void *)XBOX_PTR(to), (const void *)XBOX_PTR(from), 0x40); }

#define GUEST_SETJMP() \
    { int _sjv = setjmp(*recomp_setjmp_slot(MEM32(esp))); if (_sjv) { ebp = g_seh_ebp; eax = (uint32_t)_sjv; } \
      else { PUSH32(esp, VA_RET); guest_setjmp(); } }
#define GUEST_LONGJMP() \
    if (!recomp_guest_longjmp(MEM32(esp), MEM32(esp + 4))) { fprintf(stderr, "a longjmp found no way\n"); exit(1); }

static void sub_yield(void)             /* yield(co) */
{
    uint32_t ebp = g_ebp;
    PUSH32(esp, ebp); ebp = esp; g_ebp = ebp; g_seh_ebp = ebp;
    esp = esp - 0x40;
    PUSH32(esp, esi);
    esi = MEM32(ebp + 8);
    MEM32(esi + 0x4C) = CO_PARKED;
    copy_buf(ebp - 0x40, esi);
    PUSH32(esp, 0);
    PUSH32(esp, esi);
    g_ebp = ebp; g_seh_ebp = ebp;
    GUEST_SETJMP();
    esp = esp + 8;
    if (eax == 0) {
        PUSH32(esp, 1);
        PUSH32(esp, ebp - 0x40);
        g_ebp = ebp; g_seh_ebp = ebp;
        GUEST_LONGJMP();
    }
    POP32(esp, esi);
    esp = ebp; POP32(esp, ebp);
    g_ebp = ebp; g_seh_ebp = ebp; esp += 4;
}

static void sub_resume(void);
static void call1(void (*fn)(void), uint32_t arg)
{
    PUSH32(esp, arg);
    PUSH32(esp, VA_RET);
    fn();
    esp += 4;
}

static void work(uint32_t co, int depth)        /* yields from under `depth` more frames */
{
    volatile uint32_t mine = co ^ (uint32_t)depth;
    uint32_t before = esp;
    if (depth) {
        PUSH32(esp, 0x5A5A0000u | (uint32_t)depth);
        work(co, depth - 1);
        CHECK(MEM32(esp) == (0x5A5A0000u | (uint32_t)depth));
        esp += 4;
    } else {
        ebx = co;
        call1(sub_yield, co);
        CHECK(ebx == co);
    }
    CHECK(mine == (co ^ (uint32_t)depth) && esp == before);
}

static void body(uint32_t co)
{
    uint32_t i = MEM32(co + 0x54);
    int rounds = 5 + (int)(i % 3);
    for (int r = 0; r < rounds; r++) {
        steps[i]++;
        if (r == 1 && nested >= 0 && (uint32_t)nested != i) {
            uint32_t other = CO_VA(nested);
            CHECK(recomp_stack_context() != 0);
            call1(sub_resume, other);
            CHECK(MEM32(other + 0x4C) == CO_PARKED);
        }
        work(co, (int)((i + (uint32_t)r) % 4));
    }
}

static void sub_resume(void)            /* resume(co) */
{
    uint32_t ebp = g_ebp;
    uint32_t _ss_from = 0, _ss_in = recomp_stack_switch_entered(VA_RESUME);
    if (_ss_in) ebp = g_ebp;
    if (_ss_in == SITE_RESUME) goto _ss_in_site;

    PUSH32(esp, ebp); ebp = esp; g_ebp = ebp; g_seh_ebp = ebp;
    esp = esp - 0x4C;
    PUSH32(esp, ebx);
    PUSH32(esp, esi);
    esi = MEM32(ebp + 8);
    copy_buf(ebp - 0x4C, esi);
    PUSH32(esp, 0);
    PUSH32(esp, esi);
    g_ebp = ebp; g_seh_ebp = ebp;
    GUEST_SETJMP();
    esp = esp + 8;
    if (eax != 0) goto back;
    if (MEM32(esi + 0x4C) == CO_NEW) {
        copy_buf(G_BACK + 0x40 * MEM32(esi + 0x54), esi);
        MEM32(esi + 0x4C) = CO_RUNNING;
        MEM32(ebp - 12) = MEM32(esi + 0x50);
        _ss_from = esp;
        esp = MEM32(ebp - 12);
        g_ebp = ebp; g_seh_ebp = ebp;
        if (recomp_stack_switch_here(VA_RESUME, SITE_RESUME, _ss_from)) { return; }
_ss_in_site: ;
        esi = MEM32(ebp + 8);
        CHECK(esp == MEM32(esi + 0x50));
        body(esi);
        MEM32(esi + 0x4C) = CO_DONE;
        PUSH32(esp, 1);
        PUSH32(esp, G_BACK + 0x40 * MEM32(esi + 0x54));
        g_ebp = ebp; g_seh_ebp = ebp;
        GUEST_LONGJMP();
    }
    MEM32(esi + 0x4C) = CO_RUNNING;
    PUSH32(esp, 1);
    PUSH32(esp, ebp - 0x4C);
    g_ebp = ebp; g_seh_ebp = ebp;
    GUEST_LONGJMP();
back:
    POP32(esp, esi);
    POP32(esp, ebx);
    esp = ebp; POP32(esp, ebp);
    g_ebp = ebp; g_seh_ebp = ebp; esp += 4;
}

/* 3 and 5: loads esp from its argument, goes on there and returns. */
static uint32_t leave_ctx;
static void sub_leave(void)
{
    uint32_t ebp = g_ebp;
    uint32_t _ss_from = 0, _ss_in = recomp_stack_switch_entered(VA_LEAVE);
    if (_ss_in) ebp = g_ebp;
    if (_ss_in == SITE_LEAVE) goto _ss_in_site;

    PUSH32(esp, ebp); ebp = esp; g_ebp = ebp; g_seh_ebp = ebp;
    esp = esp - 0x20;
    _ss_from = esp;
    esp = MEM32(ebp + 8) ? MEM32(ebp + 8) : ebp - 8;
    g_ebp = ebp; g_seh_ebp = ebp;
    if (recomp_stack_switch_here(VA_LEAVE, SITE_LEAVE, _ss_from)) { return; }
    in_place++;
_ss_in_site: ;
    leave_ctx = recomp_stack_context();
    PUSH32(esp, 7);
    eax = MEM32(ebp + 8) + MEM32(esp);
    esp = ebp; POP32(esp, ebp);
    g_ebp = ebp; g_seh_ebp = ebp; esp += 4;
}

static void deep_jump(int depth, uint32_t buf)
{
    PUSH32(esp, 0);
    if (depth)
        deep_jump(depth - 1, buf);
    PUSH32(esp, 5);
    PUSH32(esp, buf);
    GUEST_LONGJMP();
}

static void new_co(int i)
{
    uint32_t co = CO_VA(i);
    memset((void *)XBOX_PTR(co), 0, 0x100);
    MEM32(co + 0x4C) = CO_NEW;
    MEM32(co + 0x50) = CO_TOP(i);
    MEM32(co + 0x54) = (uint32_t)i;
    steps[i] = 0;
}

recomp_func_t recomp_lookup(uint32_t va);
recomp_func_t recomp_lookup(uint32_t va)
{
    return va == VA_RESUME ? sub_resume : va == VA_LEAVE ? sub_leave : NULL;
}
recomp_func_t recomp_lookup_manual(uint32_t va);
recomp_func_t recomp_lookup_manual(uint32_t va) { (void)va; return NULL; }

static void resume_from_main(int i)
{
    uint32_t before = esp;
    ebx = 0x0000A0A0u;
    esi = 0x0000A1A1u;
    call1(sub_resume, CO_VA(i));
    CHECK(esp == before && ebx == 0x0000A0A0u && esi == 0x0000A1A1u);
    CHECK(recomp_stack_context() == 0);
}

int main(void)
{
    int before;

    if (!recomp_stack_switch_enabled()) {
        printf("setjmp_coroutine: this host has no stack switch\n");
        return 77;
    }
    guest = calloc(1, GUEST_SIZE);
    g_xbox_mem_offset = (ptrdiff_t)((uintptr_t)guest - GUEST_BASE);
    esp = MAIN_TOP - 0x1000;
    g_ebp = g_seh_ebp = MAIN_TOP;

    /* 1 */
    for (int pass = 0; pass < 3; pass++) {
        for (int i = 0; i < COS; i++)
            new_co(i);
        for (int r = 0, live = 1; live; r++) {
            live = 0;
            for (int k = 0; k < COS; k++) {
                int i = r & 1 ? COS - 1 - k : k;
                if (MEM32(CO_VA(i) + 0x4C) == CO_DONE)
                    continue;
                live = 1;
                /* From another depth of the main stack every time. */
                uint32_t at = esp;
                esp -= 16u * (uint32_t)(r % 3);
                if (MEM32(CO_VA(i) + 0x4C) == CO_NEW || steps[i] < 5 + (unsigned)i % 3)
                    resume_from_main(i);
                else {
                    esp = at;           /* it ends through the way back of its start: from that depth */
                    resume_from_main(i);
                    CHECK(MEM32(CO_VA(i) + 0x4C) == CO_DONE);
                }
                esp = at;
            }
        }
        for (int i = 0; i < COS; i++)
            CHECK(steps[i] == 5 + (unsigned)i % 3);
    }
    CHECK(recomp_stack_switch_started() == 3 * COS);
    CHECK(recomp_stack_switch_live() <= COS + 1);       /* the later ones took the ended ones' place */
    printf("  1. %d coroutines, three times: %s\n", COS, failures ? "FAIL" : "ok");

    /* 2 */
    before = failures;
    new_co(0);
    new_co(1);
    nested = 1;
    for (int r = 0; r < 3; r++)
        resume_from_main(0);
    nested = -1;
    CHECK(steps[0] == 3 && steps[1] == 1);
    resume_from_main(1);        /* started by a coroutine, resumed by the main stack */
    CHECK(steps[1] == 2 && MEM32(CO_VA(1) + 0x4C) == CO_PARKED);
    resume_from_main(0);
    CHECK(steps[0] == 4);
    printf("  2. a coroutine that starts another: %s\n", failures > before ? "FAIL" : "ok");

    /* 3 */
    before = failures;
    {
        uint32_t at = esp;
        unsigned live = recomp_stack_switch_live();
        for (int i = 0; i < 100; i++) {
            call1(sub_leave, 0x00700000u);
            CHECK(esp == at && eax == 0x00700007u && leave_ctx != 0 && recomp_stack_context() == 0);
        }
        CHECK(in_place == 0 && recomp_stack_switch_live() == live);
        printf("  3. a return from the new stack: %s\n", failures > before ? "FAIL" : "ok");

        /* 5 */
        before = failures;
        call1(sub_leave, 0);
        CHECK(esp == at && eax == 7 && in_place == 1 && leave_ctx == 0);
        printf("  5. esp inside its own frame: %s\n", failures > before ? "FAIL" : "ok");
    }

    /* 4 */
    before = failures;
    {
        uint32_t ebp = g_ebp, at = esp;
        volatile int landed = 0;
        PUSH32(esp, 0);
        PUSH32(esp, 0x00780000u);
        GUEST_SETJMP();
        if (eax == 0) {
            copy_buf(0x00780100u, 0x00780000u);
            memset((void *)XBOX_PTR(0x00780000u), 0, 0x40);
            deep_jump(6, 0x00780100u);
        }
        landed = (int)eax;
        esp += 8;
        CHECK(landed == 5 && esp == at && ebp == g_ebp);
        printf("  4. a jump through a copy: %s\n", failures > before ? "FAIL" : "ok");
    }

    printf("setjmp_coroutine: %s\n", failures ? "FAIL" : "ok");
    return failures ? 1 : 0;
}
