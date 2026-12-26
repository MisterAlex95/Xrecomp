/* Guest stack switching: one host stack per guest stack (XBA-101).
 *
 * Lifted code keeps its return path on the host stack: a guest `call` is a C
 * call, a guest `ret` a C return. A title that switches stacks by hand (a
 * fiber or coroutine scheduler: `xchg esp, [mem]` or `mov esp, [mem]`, then a
 * `ret` that continues on the other stack) breaks that: the C return goes
 * back to the caller on the old stack, with the other side's registers.
 *
 * The lifter marks such a function (tools/recomp/translator.py,
 * stack_switch_sites) and, at its ret, hands the switch to
 * recomp_stack_switch_ret(). The runtime gives every guest stack a host
 * context of its own and switches host stacks there: the side being left is
 * suspended in that call, and the side being resumed comes back out of the
 * same call it was suspended in, or, the first time, starts at the address the
 * guest ret pops. Format, rules and limits: docs/technical/stack-switching.md.
 *
 * Declared again for the generated code in templates/runtime/recomp_types.h. */
#ifndef XBOXRECOMP_RECOMP_STACK_SWITCH_H
#define XBOXRECOMP_RECOMP_STACK_SWITCH_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Called by a lifted function at its ret when it loaded esp from memory
 * before it. g_esp points at the return address the guest ret pops.
 *   saved_esp   esp when the function left its stack (what it stored)
 *   loaded_esp  esp right after it loaded the other one
 *   entry_ret   the return address it was called with (MEM32(esp) at entry)
 *   ret_imm     N of its `ret N`
 *   site        the guest address of the esp load
 * Returns when this side is resumed, with g_esp pointing at the return
 * address again; the caller then pops it as usual. Returns at once, the old
 * behaviour, when switching is off or the host has no context switch. */
void recomp_stack_switch_ret(uint32_t saved_esp, uint32_t loaded_esp, uint32_t entry_ret,
                             uint32_t ret_imm, uint32_t site);

/* A stack switch the lifter recognised but cannot carry (no ret after it in
 * the function). Records it once in the discovery file and the log. */
void recomp_stack_switch_unhandled(uint32_t site);

/* Coroutines made of setjmp / longjmp (stack-switching.md « Coroutines made of
 * setjmp / longjmp »): a function that arms a jmp_buf, loads esp and goes on on
 * the new stack, with no ret to switch at.
 *
 * recomp_stack_switch_here: called right after such a load, g_esp on the new
 * stack, g_ebp the function's frame. Starts a context that enters `func` again
 * at `site`, and suspends this one. 0: no other stack, go on in place. 1: the
 * function returned on the other side: return too. A longjmp back to this
 * context never comes back here. saved_esp: esp before the load.
 *
 * recomp_stack_switch_entered: at the top of such a function: the site to go
 * to (its ebp is g_ebp), or 0 for an ordinary call.
 *
 * recomp_stack_switch_jump: run context `ctx` of this thread, which calls
 * land(arg) on its own host stack: a native longjmp is valid there. The
 * running one is suspended; saved_esp is the esp it leaves. 0, nothing done,
 * when no such context is suspended; land NULL only asks. */
int recomp_stack_switch_here(uint32_t func, uint32_t site, uint32_t saved_esp);
uint32_t recomp_stack_switch_entered(uint32_t func);
int recomp_stack_switch_jump(uint32_t ctx, void (*land)(void *), void *arg, uint32_t saved_esp);

/* The host context the calling thread runs on: 0 on the thread's own stack,
 * otherwise a number unique for the process's life. A native longjmp is only
 * valid to a buffer armed in the same context (docs/technical/stack-switching.md
 * « Limits »). */
uint32_t recomp_stack_context(void);

/* 1 when this host can switch stacks (POSIX arm64 / x86-64) and
 * RECOMP_STACK_SWITCH is not 0. */
int recomp_stack_switch_enabled(void);

/* Tests: contexts alive on the calling thread (its own stack included once
 * switching has started), and contexts started since the process began. */
unsigned recomp_stack_switch_live(void);
unsigned recomp_stack_switch_started(void);

#ifdef __cplusplus
}
#endif

#endif /* XBOXRECOMP_RECOMP_STACK_SWITCH_H */
