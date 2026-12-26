/**
 * Xbox Static Recompilation - Runtime Type Definitions
 *
 * Type definitions and helper macros used by mechanically translated
 * x86 -> C code. Each original x86 function is translated to a C
 * function that uses these types and macros.
 *
 * This is a reusable template for ANY Xbox game. Game-specific
 * customization should go in separate headers.
 *
 * Memory model:
 *   Xbox data sections are mapped to their original VAs via
 *   CreateFileMapping + MapViewOfFileEx (see xbox_memory.h).
 *   Recompiled code accesses globals via pointer casts, e.g.:
 *     *(uint32_t*)0x003B2360
 *
 * Register model:
 *   Volatile registers (eax, ecx, edx, esp) are global variables,
 *   matching real x86 behavior where these registers are shared
 *   across all code. This enables correct argument passing via the
 *   simulated stack and return value communication via eax.
 *
 *   Callee-saved registers (ebx, esi, edi) are also global because
 *   callers pass implicit parameters through them (e.g. 'this' via
 *   esi in thiscall). The callee-save contract is enforced by
 *   PUSH32/POP32 instructions in the generated code, not by C local
 *   variable scoping.
 *
 *   ebp is NOT global - it stays local in each function because many
 *   FPO (Frame Pointer Omission) functions use it as scratch without
 *   save/restore. For SEH functions, g_seh_ebp bridges the gap.
 *
 * Calling convention:
 *   All translated functions are void(void). Arguments are passed
 *   on the simulated Xbox stack (via push instructions before call).
 *   Return values are communicated through g_eax.
 *   The call instruction pushes the real guest return address (the VA of
 *   the instruction after the call); ret discards it with esp += 4.
 *   The value is never used to transfer control -- control flow is C
 *   call/return -- but it must be correct because guest code reads it
 *   (__SEH_prolog's scope table, _alloca probes, "mov eax, [esp]").
 */

#ifndef RECOMP_TYPES_H
#define RECOMP_TYPES_H

#include <stdint.h>
#include <stddef.h>
#include <string.h>
/* math.h is load-bearing, and its absence was invisible.
 *
 * The lifter emits sqrt() and fabs() for fsqrt/fabs -- 146 of them in one of
 * Halo's nine chunks alone -- and now sin/cos/tan/atan2/log2/exp2/fmod for the
 * x87 transcendentals. With no declaration in scope, C89 implicit declaration
 * makes every one of them return `int`: the caller reads EAX instead of XMM0 and
 * gets garbage, then converts that garbage to double. Vector normalisation is
 * 1/sqrt(x), so this corrupts every matrix the title builds.
 *
 * Nothing reported it because generated code is compiled with /w (see the game
 * CMakeLists) -- MSVC's C4013 was emitted and discarded. Same failure as the
 * missing stdlib.h in kernel_bridge.c, in a hotter path. */
#include <math.h>
#if defined(_M_IX86) || defined(_M_X64) || defined(__i386__) || defined(__x86_64__)
#include <xmmintrin.h>
#include <emmintrin.h>
#endif

/* MSVC's __forceinline -> gcc/clang equivalent on POSIX. */
#if !defined(_MSC_VER) && !defined(__forceinline)
#define __forceinline inline __attribute__((always_inline))
#endif

/* Guest debug output: INT 2D, the Xbox kernel debug trap.
 *
 * eax selects the service, ecx carries its argument. Service 1 prints the
 * ANSI_STRING ecx points at -- what OutputDebugStringA compiles to. The int3
 * that always follows is the slide byte the kernel steps over, so the lifter
 * emits nothing for it; lifting it to __debugbreak() terminated the process
 * with STATUS_BREAKPOINT the first time a title tried to print. */
void recomp_debug_service(uint32_t service, uint32_t arg_va);

/* MSVC's __debugbreak() intrinsic -> gcc/clang equivalent.
 * The auto-generated code emits __debugbreak for x86 INT 3 instructions.
 * !defined(__debugbreak) is not enough on its own: MinGW declares __debugbreak
 * as a function, not a macro, so that test passes and the macro is defined
 * anyway. Any windows.h reaching this TU afterwards then fails to declare it.
 * Excluding _WIN32 outright leaves the SDK's own int3 intrinsic in place. */
#if !defined(_MSC_VER) && !defined(_WIN32) && !defined(__debugbreak)
#define __debugbreak() __builtin_trap()
#endif

/* ================================================================
 * Memory offset
 * ================================================================ */

/**
 * Memory offset from Xbox VA to actual mapped address.
 * When Xbox memory is mapped at the original address (0x00010000),
 * this is 0 and the MEM macros are simple identity casts.
 * When mapped elsewhere, this adjusts all memory accesses.
 *
 * Set once during memory initialization, then read-only.
 */
extern ptrdiff_t g_xbox_mem_offset;

/* Bounds of the title's executable sections, filled in by
 * xbox_MemoryLayoutInit from the XBE's own section table. Zero means "not
 * loaded yet", which RECOMP_ICALL_IS_CODE treats as allow.
 *
 * These replace a hardcoded 0x00400000 cutoff that was only ever right for one
 * title -- see the comment where they are defined in xbox_memory_layout.c. */
/* --force-return: read once at startup, so the check at each forced ret is a
 * load rather than a getenv. Zero unless RECOMP_FORCE_RETURN is set, which is
 * what lets a build carrying forced functions behave normally by default. */
extern int g_force_return;

extern uint32_t g_xbox_code_lo;
extern uint32_t g_xbox_code_hi;

/* Is this indirect-call target plausibly code?
 *
 * Synthetic kernel thunks live at 0xFE0000xx and are dispatched by
 * recomp_lookup_kernel, so they are always allowed. Everything else has to lie
 * inside an executable section of the loaded title. A target that fails this is
 * a garbage pointer that reached a call site, and calling it would be worse
 * than dropping it. */
#define RECOMP_ICALL_IS_CODE(_va) \
    ((_va) >= 0xFE000000u || g_xbox_code_hi == 0u || \
     ((_va) >= g_xbox_code_lo && (_va) < g_xbox_code_hi))

/* ================================================================
 * Global registers
 * ================================================================ */

/**
 * Volatile x86 registers (caller-saved):
 *   eax - return values, general accumulator
 *   ecx - 'this' pointer for thiscall, loop counter
 *   edx - high dword of multiply/divide, general
 *   esp - stack pointer (initialized to top of Xbox stack)
 *
 * Callee-saved x86 registers (also global):
 *   ebx, esi, edi - global because callers pass implicit parameters
 *   through them. The callee-save contract is enforced by generated
 *   PUSH32/POP32 instructions.
 *
 * NOT global: ebp - stays local in each function because FPO
 * functions use it as scratch. For SEH, g_seh_ebp bridges the gap.
 */
/* Per-thread register state.
 *
 * These started as plain globals, which works exactly as long as one thread
 * runs recompiled code. Halo is the first title to create real workers (its
 * cache/file loader), and the runtime papered over that by running every worker
 * synchronously inside PsCreateSystemThreadEx -- so a worker that blocks
 * waiting for work never returns and startup deadlocks.
 *
 * On hardware each thread has its own register set, so model it that way.
 * Thread-local costs an indirection per access; a deadlock costs the title. */
#if defined(_MSC_VER)
#  define RECOMP_TLS __declspec(thread)
#elif defined(__GNUC__) || defined(__clang__)
#  define RECOMP_TLS __thread
#else
#  define RECOMP_TLS _Thread_local
#endif

/* Register storage, shared with the runtime (src/kernel/xbox_memory_layout.h
 * has the same definitions). */
#ifndef RECOMP_MMX_DEFINED
#define RECOMP_MMX_DEFINED
typedef union RecompMmx {
    int8_t   b[8];
    uint8_t  ub[8];
    int16_t  w[4];
    uint16_t uw[4];
    int32_t  d[2];
    uint32_t ud[2];
    uint64_t q;
} RecompMmx;
#endif

#ifndef RECOMP_XMM_DEFINED
#define RECOMP_XMM_DEFINED
typedef union RecompXmm {
    float    f[4];
    double   d[2];
    uint32_t u[4];
    int32_t  i[4];
    uint64_t q[2];
} RecompXmm;
#endif

/* The guest CPU: every per-thread register in one thread-local struct.
 *
 * Each register used to be its own thread-local variable (g_eax, g_esp,
 * g_xmm0, ...). On Mach-O every thread-local is reached through its own
 * descriptor and a call to _tlv_get_addr, so a lifted function paid one call
 * per register it touched: 27-33 % of the guest thread's own CPU in Fable.
 * In one struct a function resolves the thread's block once (the address is
 * constant per thread, and clang hoists it across calls), and on ELF hosts a
 * dlopen'd library (Android's libmain.so) pays one TLSDESC call instead of
 * one per register.
 *
 * The old names stay: g_eax is a macro for g_cpu.r_eax, so code that reads or
 * writes registers compiles unchanged. What no longer compiles is a
 * declaration of one of them (`extern RECOMP_TLS uint32_t g_eax;`): delete
 * it, this header declares them all. Taking an address (&g_esp) still gives
 * the calling thread's register.
 *
 * Defined identically in templates/runtime/recomp_types.h and
 * src/kernel/xbox_memory_layout.h (a translation unit can include both, hence
 * the guard). The members are r_eax, r_esp, ... rather than eax, esp: in
 * generated code `ebx` is itself a macro (for g_ebx), so a member called ebx
 * would be rewritten when g_ebx expands. Designated initializers name them
 * (`RecompCpu g_cpu = { .r_fs_base = ... }`). The generated code and the
 * runtime must agree on the layout; tools/recomp/test_cpu_struct.py checks
 * that the two copies match. */
#ifndef RECOMP_CPU_DEFINED
#define RECOMP_CPU_DEFINED
/* The guest frame shadow stack (XBA-247, docs/technical/xbox-save-states.md).
 *
 * Lifted code keeps its return path in host frames and ebp in a C local, so
 * the host frames of a parked thread cannot be read. Every lifted function
 * that may reach a park point (a kernel call or a host wait; the translator's
 * _park_plan) records itself on entry: one RecompFrame, the guest esp it was
 * entered with (it points at its return address) and g_ebp, the ebp its
 * caller published before the call. It drops the frame at every return. So at
 * any park point the thread's whole guest call chain is in memory: a save
 * state reads it (the chain signature) and a load compares it. Functions that
 * can never park, and calls into them, pay nothing.
 *
 * The frames are a heap array per host thread (1024 of them and two spare),
 * allocated the first time the thread enters such a function
 * (recomp_frames_slow); g_cpu keeps only the pointers, so the thread-local
 * block stays the register file and fits any static TLS reserve. Past 1024
 * frames (deep recursion) the frames go to a spare slot, shared and never
 * read: the code stays correct, the chain is unreadable (OVERFLOW). The
 * registers come first and are a RecompCpuRegs (the same members,
 * RECOMP_CPU_REGS): what the park records copy and the state stores. */
#define RECOMP_FRAME_SLOTS 1024
typedef struct RecompFrame {
    uint32_t f_ebp;             /* g_ebp at the function's entry: its caller's published ebp */
    uint32_t f_esp;             /* guest esp at its entry (at its return address); not `esp`:
                                 * generated code has a macro of that name */
} RecompFrame;

#define RECOMP_CPU_REGS \
    uint32_t r_eax, r_ecx, r_edx, r_esp, r_ebx, r_esi, r_edi; \
    uint32_t r_ebp;             /* last frame published by `mov ebp, esp` */ \
    uint32_t r_seh_ebp;         /* SEH prolog/epilog frame bridge */ \
    uint32_t r_fs_base;         /* linear base of fs: (this thread's TIB) */ \
    uint32_t r_eflags;          /* EFLAGS image: pushfd, popfd, calls */ \
    uint32_t r_mxcsr;           /* SSE control/status */ \
    int r_df;                   /* EFLAGS.DF */ \
    int r_fp_top;               /* x87 stack top */ \
    int r_fp_cmp; \
    uint16_t r_fp_control_word; \
    uint16_t r_fp_cc;           /* x87 status word condition bits */ \
    double r_fp_stack[8]; \
    RecompXmm r_xmm0, r_xmm1, r_xmm2, r_xmm3, r_xmm4, r_xmm5, r_xmm6, r_xmm7; \
    RecompMmx r_mm0, r_mm1, r_mm2, r_mm3, r_mm4, r_mm5, r_mm6, r_mm7;

typedef struct RecompCpuRegs {
    RECOMP_CPU_REGS
} RecompCpuRegs;

typedef struct RecompCpu {
    RECOMP_CPU_REGS
    RecompFrame *r_ftop;        /* the next frame (XBA-247); NULL until the first */
    RecompFrame *r_fbase;       /* the thread's frames, RECOMP_FRAME_SLOTS + 2 */
    RecompFrame *r_flimit;      /* r_fbase + RECOMP_FRAME_SLOTS; r_fbase while resuming (XBA-250) */
    void *r_resume;             /* the thread's resume plan while it re-enters its chain (XBA-250), else NULL */
} RecompCpu;

/* What the lifter emits in a function that may park (XBA-247):
 *
 *   void sub_X(void)
 *   {
 *       RECOMP_FRAME_ENTRY();
 *       ...
 *       RECOMP_FRAME_LEAVE(); return;     (at every return, and at the end)
 *   }
 *
 * ENTRY: one compare on the way in (the array exists and has room), the
 * frame's two words and the top bumped; LEAVE: the top put back. Nothing per
 * call. A longjmp or an SEH resume over frames puts the top back too
 * (xbox_SehRuntimeSnapshot). -DRECOMP_FRAME_SHADOW=0 compiles them out: a
 * measurement switch for tools/bench, not a build option (no chains then). */
#if defined(__GNUC__) || defined(__clang__)
#define RECOMP_FRAME_COLD inline __attribute__((cold))
#define RECOMP_FRAME_RARE(x) __builtin_expect(!!(x), 0)
#else
#define RECOMP_FRAME_COLD __inline
#define RECOMP_FRAME_RARE(x) (x)
#endif
void *calloc(size_t, size_t);
extern RECOMP_TLS RecompCpu g_cpu;
/* The guest CPU through a reserved thread slot, in Android's generated code (XBA-273).
 *
 * On Android the lifted code lives in a library loaded with dlopen (a title pack's libtitle.so, or libmain.so for a
 * title linked in, which System.loadLibrary dlopens too) and g_cpu belongs to libmain.so. Bionic gives such a library
 * no static TLS (bionic docs/elf-tls.md: no surplus for dlopen), so every lifted function that touches a register
 * began with a TLS descriptor call into bionic's dynamic resolver, about twenty instructions, once per call of the
 * function (XBA-37, XBA-238: +27..31 % on call-heavy code against an executable).
 *
 * Bionic reserves a slot of the thread block for the app: TLS_SLOT_APP (bionic tls_defines.h, index 2 on arm64:
 * "Available for use by apps in API level 29 and later"; the app's minSdk is 30). Generated code reads g_cpu's address
 * from it: mrs + ldr + cbnz, and the first time a thread gets there (the slot of a new thread is zero) the binding
 * below, which reaches &g_cpu the usual way and stores it. The read is an asm without memory operands, so the compiler
 * treats it as constant and keeps one per function, across calls, as it did with the TLS address; what a function
 * sees is always this thread's g_cpu (a slot once set never changes; a stale zero only takes the binding again).
 *
 * Why it is safe for the app's packs: the slot holds the address of libmain.so's g_cpu for the calling thread. A
 * pack never owns it (libtitle.so links against libmain.so), libmain.so is never unloaded (the game's process ends
 * with recomp_quit), and a thread's slot dies with its thread, so a pack dlclosed after a failed load, or a new pack,
 * finds the same g_cpu. Nothing else in the game's process is known to use TLS_SLOT_APP (in-tree code, consoles/,
 * third_party and SDL2 checked when this landed; GPU drivers use their own TLS_SLOT_OPENGL slots); as a canary the
 * runtime binds it on each guest thread it starts and logs a foreign value (recomp_cpu_slot_check).
 * Initial-exec TLS is not an option (no static TLS for dlopen'ed libraries on bionic), and a context pointer passed
 * to every function would change every signature of the generated code.
 *
 * Only generated code reads the slot: the runtime keeps g_cpu (one call per runtime function, off the hot paths).
 * Other hosts are unchanged: an executable already reaches g_cpu at a fixed offset (Linux, Windows), and Mach-O
 * reserves its thread slots for the system. -DRECOMP_CPU_SLOT=0 restores the TLS access (tools/bench variant
 * cpuslot0); RECOMP_CPU_SLOT_INDEX moves the slot (tools/bench emulates bionic's on glibc, see bench_main.c). */
#ifndef RECOMP_CPU_SLOT
#  if defined(RECOMP_GENERATED_CODE) && defined(__ANDROID__) && defined(__aarch64__) && \
      (defined(__clang__) || defined(__GNUC__))
#    define RECOMP_CPU_SLOT 1
#  else
#    define RECOMP_CPU_SLOT 0
#  endif
#endif
#if RECOMP_CPU_SLOT
#  if !defined(__aarch64__)
#    error "RECOMP_CPU_SLOT: arm64 only"
#  endif
#  ifndef RECOMP_CPU_SLOT_INDEX
#    define RECOMP_CPU_SLOT_INDEX 2     /* bionic TLS_SLOT_APP */
#  endif
#  define RECOMP_CPU_SLOT_STR2(x) #x
#  define RECOMP_CPU_SLOT_STR(x) RECOMP_CPU_SLOT_STR2(x)
/* The binding is inside the asm, so the compiler sees one value that is never null and has no slow path to lay out
 * (in C, the null arm was threaded through the whole function: a bind before each register access, a cloned body,
 * callee-saved registers spilled and the test repeated in loops). It is the standard TLS descriptor sequence for
 * g_cpu, whose call preserves every register but x0 and x30 (the AArch64 TLSDESC convention), then the store. x30
 * is kept on the stack around that call rather than declared clobbered: a clobber would make every leaf function
 * save and restore it on the fast path (2 instructions per call); below sp is free on AArch64 (no red zone), and sp
 * stays 16-byte aligned. */
static inline __attribute__((always_inline)) RecompCpu *recomp_cpu(void)
{
    RecompCpu *p;
    __asm__("mrs %0, tpidr_el0\n\t"
            "ldr %0, [%0, #" RECOMP_CPU_SLOT_STR(RECOMP_CPU_SLOT_INDEX) " * 8]\n\t"
            "cbnz %0, 1f\n\t"
            "str x30, [sp, #-16]!\n\t"
            "adrp x0, :tlsdesc:g_cpu\n\t"
            "ldr x1, [x0, :tlsdesc_lo12:g_cpu]\n\t"
            "add x0, x0, :tlsdesc_lo12:g_cpu\n\t"
            ".tlsdesccall g_cpu\n\t"
            "blr x1\n\t"
            "ldr x30, [sp], #16\n\t"
            "mrs x1, tpidr_el0\n\t"
            "add %0, x1, x0\n\t"
            "str %0, [x1, #" RECOMP_CPU_SLOT_STR(RECOMP_CPU_SLOT_INDEX) " * 8]\n"
            "1:"
            : "=r"(p) : : "x0", "x1", "cc");
    return p;
}
#  define RECOMP_CPU_REF (*recomp_cpu())
#else
#  define RECOMP_CPU_REF g_cpu
#endif
/* The thread's first frame (the array allocated), or past the last slot the
 * spare. Without memory, a scratch pair: frames go nowhere, the chain is
 * unreadable, the code runs. */
static RECOMP_FRAME_COLD RecompFrame *recomp_frames_slow(void)
{
    static RecompFrame s_nowhere[2];
    if (!RECOMP_CPU_REF.r_fbase) {
        RecompFrame *f = (RecompFrame *)calloc(RECOMP_FRAME_SLOTS + 2, sizeof *f);
        if (!f)
            return s_nowhere;
        RECOMP_CPU_REF.r_fbase = f;
        RECOMP_CPU_REF.r_flimit = RECOMP_CPU_REF.r_resume ? f : f + RECOMP_FRAME_SLOTS;
        RECOMP_CPU_REF.r_ftop = f;
        return RECOMP_CPU_REF.r_ftop;
    }
    /* Resuming (XBA-250): the limit was lowered to the base so every entry comes here; the frame is the next one.
     * A plan is never deeper than the slots (an OVERFLOW chain is not resumable). */
    if (RECOMP_FRAME_RARE(RECOMP_CPU_REF.r_resume != 0))
        return RECOMP_CPU_REF.r_ftop && RECOMP_CPU_REF.r_ftop < RECOMP_CPU_REF.r_fbase + RECOMP_FRAME_SLOTS ? RECOMP_CPU_REF.r_ftop : RECOMP_CPU_REF.r_fbase;
    /* Past the slots: the two spares, the second shared by everything deeper (never read). The first keeps the
     * top exact for a function 1024 deep; deeper, the chain says OVERFLOW whatever the top. */
    return RECOMP_CPU_REF.r_ftop == RECOMP_CPU_REF.r_flimit ? RECOMP_CPU_REF.r_flimit : RECOMP_CPU_REF.r_flimit + 1;
}
#if !defined(RECOMP_FRAME_SHADOW) || RECOMP_FRAME_SHADOW
#define RECOMP_FRAME_ENTRY() \
    RecompFrame *_gff = RECOMP_CPU_REF.r_ftop; \
    if (RECOMP_FRAME_RARE((uintptr_t)_gff >= (uintptr_t)RECOMP_CPU_REF.r_flimit)) _gff = recomp_frames_slow(); \
    _gff->f_ebp = RECOMP_CPU_REF.r_ebp; _gff->f_esp = RECOMP_CPU_REF.r_esp; RECOMP_CPU_REF.r_ftop = _gff + 1
#define RECOMP_FRAME_LEAVE() (RECOMP_CPU_REF.r_ftop = _gff)
/* The same with a resume entry (XBA-250): while the thread re-enters its saved chain (r_resume set, the limit
 * lowered so the compare above already fails), the frame is recorded and the function jumps to its resume
 * block (_recomp_resume, emitted by the lifter at its end), which goes to the call it was in. The check is
 * inside the slow path: nothing more on the way in. */
#define RECOMP_FRAME_ENTRY_R() \
    RecompFrame *_gff = RECOMP_CPU_REF.r_ftop; \
    if (RECOMP_FRAME_RARE((uintptr_t)_gff >= (uintptr_t)RECOMP_CPU_REF.r_flimit)) { \
        _gff = recomp_frames_slow(); \
        if (RECOMP_FRAME_RARE(RECOMP_CPU_REF.r_resume != 0)) { \
            _gff->f_ebp = RECOMP_CPU_REF.r_ebp; _gff->f_esp = RECOMP_CPU_REF.r_esp; RECOMP_CPU_REF.r_ftop = _gff + 1; \
            goto _recomp_resume; \
        } \
    } \
    _gff->f_ebp = RECOMP_CPU_REF.r_ebp; _gff->f_esp = RECOMP_CPU_REF.r_esp; RECOMP_CPU_REF.r_ftop = _gff + 1
#else
#define RECOMP_FRAME_ENTRY() (void)0
#define RECOMP_FRAME_LEAVE() (void)0
#define RECOMP_FRAME_ENTRY_R() if (0) goto _recomp_resume
#endif
/* The runtime's side of a resume entry (src/kernel/xbox_resume.c): the site the function re-enters (a call's
 * return VA, or 0x80000000 | the VA of a host wait), the ebp it held there, the target of an indirect call re-made,
 * and a site the function has no entry for (fatal). The ebp comes from its own call, not an out-parameter: an
 * address-taken local would give every function that may park a stack slot and a longer prologue. */
uint32_t recomp_resume_site(uint32_t func);
uint32_t recomp_resume_ebp(void);
uint32_t recomp_resume_target(void);
void recomp_resume_lost(uint32_t func, uint32_t site);
/* A constant the compiler must not fold into its neighbours: the resume block's function VA, which it would
 * otherwise share with the return addresses the normal path pushes (an add more on that path, measured on arm64). */
#if defined(__GNUC__) || defined(__clang__)
#define RECOMP_OPAQUE32(x) __extension__ ({ uint32_t _rso = (x); __asm__("" : "+r"(_rso)); _rso; })
#else
#define RECOMP_OPAQUE32(x) (x)
#endif

extern RECOMP_TLS RecompCpu g_cpu;

#define g_eax             RECOMP_CPU_REF.r_eax
#define g_ecx             RECOMP_CPU_REF.r_ecx
#define g_edx             RECOMP_CPU_REF.r_edx
#define g_esp             RECOMP_CPU_REF.r_esp
#define g_ebx             RECOMP_CPU_REF.r_ebx
#define g_esi             RECOMP_CPU_REF.r_esi
#define g_edi             RECOMP_CPU_REF.r_edi
#define g_ebp             RECOMP_CPU_REF.r_ebp
#define g_seh_ebp         RECOMP_CPU_REF.r_seh_ebp
#define g_fs_base         RECOMP_CPU_REF.r_fs_base
#define g_eflags          RECOMP_CPU_REF.r_eflags
#define g_mxcsr           RECOMP_CPU_REF.r_mxcsr
#define g_df              RECOMP_CPU_REF.r_df
#define g_fp_top          RECOMP_CPU_REF.r_fp_top
#define g_fp_cmp          RECOMP_CPU_REF.r_fp_cmp
#define g_fp_control_word RECOMP_CPU_REF.r_fp_control_word
#define g_fp_cc           RECOMP_CPU_REF.r_fp_cc
#define g_fp_stack        RECOMP_CPU_REF.r_fp_stack
#define g_xmm0            RECOMP_CPU_REF.r_xmm0
#define g_xmm1            RECOMP_CPU_REF.r_xmm1
#define g_xmm2            RECOMP_CPU_REF.r_xmm2
#define g_xmm3            RECOMP_CPU_REF.r_xmm3
#define g_xmm4            RECOMP_CPU_REF.r_xmm4
#define g_xmm5            RECOMP_CPU_REF.r_xmm5
#define g_xmm6            RECOMP_CPU_REF.r_xmm6
#define g_xmm7            RECOMP_CPU_REF.r_xmm7
#define g_mm0             RECOMP_CPU_REF.r_mm0
#define g_mm1             RECOMP_CPU_REF.r_mm1
#define g_mm2             RECOMP_CPU_REF.r_mm2
#define g_mm3             RECOMP_CPU_REF.r_mm3
#define g_mm4             RECOMP_CPU_REF.r_mm4
#define g_mm5             RECOMP_CPU_REF.r_mm5
#define g_mm6             RECOMP_CPU_REF.r_mm6
#define g_mm7             RECOMP_CPU_REF.r_mm7
#endif /* RECOMP_CPU_DEFINED */

/* x87 stack. Per-thread for the same reason the integer registers are:
 * arguments are passed in st(0)/st(1) across call boundaries. */

/**
 * SEH frame pointer bridge.
 *
 * __SEH_prolog sets up ebp for the caller, but since ebp is a local
 * variable in each function, the caller can't see the prolog's change.
 * The prolog writes g_seh_ebp, and the caller reads it after the call.
 * Similarly, __SEH_epilog reads g_seh_ebp at entry and writes it at exit.
 */
/* Linear base of the fs segment: where the fake TIB lives. Generated code
 * adds this to every fs-relative address, so page zero stays unmapped and a
 * null dereference faults instead of hitting the TIB. Must match
 * XBOX_FS_BASE in src/kernel/xbox_memory_layout.h.
 *
 * Per-thread, because a TIB is. fs:[0] is the SEH chain head and fs:[4]
 * reaches the CRT's per-thread data, so a single shared base makes every
 * guest thread the same thread as far as the CRT is concerned. */
#define XBOX_FS_BASE g_fs_base


/* ---- non-local jumps (setjmp / longjmp) --------------------------------
 *
 * A recompiled function is a real C function, so restoring the guest esp is
 * only half of a longjmp: the abandoned frames are still on the native stack,
 * and control returns into them once the resume point finishes. Pairing each
 * guest jmp_buf with a native one -- taken at the setjmp call site, the only
 * place a native setjmp is valid -- makes the guest jump a native jump, so the
 * frames actually unwind.
 *
 * recomp_setjmp_slot() returns the native buffer for a guest jmp_buf address,
 * allocating one on first use. recomp_guest_longjmp() restores the guest
 * registers the CRT's longjmp would and jumps; it returns 0, without jumping,
 * for a buffer that has no native counterpart, leaving the caller to fall back
 * to the guest's own longjmp.
 */
/* Atomic read-modify-write, for the lock-prefixed instructions.
 *
 * "lock xadd" and "lock cmpxchg" are what InterlockedIncrement and
 * InterlockedCompareExchange compile to, so they carry a title's reference
 * counts and its lock-free lists. They used to lift to a TODO comment, which
 * meant a refcount that never moved and a compare-and-swap that never swapped
 * -- harmless while every guest thread ran synchronously, and not once the
 * runtime began spawning real ones.
 *
 * Genuinely atomic, not merely correct in isolation: the guest's own threads
 * now run on real host threads, so a read-modify-write that races is exactly
 * the bug these instructions exist to prevent.
 */
#if defined(_MSC_VER)
#include <intrin.h>
#define RECOMP_ATOMIC_ADD32(p, v)     ((uint32_t)_InterlockedExchangeAdd((volatile long *)(p), (long)(v)))
#define RECOMP_ATOMIC_CAS32(p, cmp, val)     ((uint32_t)_InterlockedCompareExchange((volatile long *)(p),                                            (long)(val), (long)(cmp)))
#else
#define RECOMP_ATOMIC_ADD32(p, v)     ((uint32_t)__sync_fetch_and_add((volatile uint32_t *)(p), (uint32_t)(v)))
#define RECOMP_ATOMIC_CAS32(p, cmp, val)     ((uint32_t)__sync_val_compare_and_swap((volatile uint32_t *)(p),                                            (uint32_t)(cmp), (uint32_t)(val)))
#endif

/* The other locked read-modify-writes (XBA-78). `lock inc/dec/add/sub/and/
 * or/xor/not/neg/bts/btr/btc [mem]` lift as the unlocked instruction on a
 * local copy inside a compare-and-swap loop (RECOMP_ATOMIC_CASn), so the
 * flags come out exactly as the unlocked form computes them; a bit string
 * (`bts [mem], reg`) uses fetch-or/and/xor on the dword holding the bit; and
 * `xchg` with a memory operand, locked by the hardware whether or not it has
 * the prefix, is an atomic exchange. Before, the locked forms were no-ops
 * (RECOMP_UNIMPL) and xchg was a plain load and store. */
#if defined(_MSC_VER)
#define RECOMP_ATOMIC_CAS8(p, cmp, val)  ((uint8_t)_InterlockedCompareExchange8((volatile char *)(p), (char)(val), (char)(cmp)))
#define RECOMP_ATOMIC_CAS16(p, cmp, val) ((uint16_t)_InterlockedCompareExchange16((volatile short *)(p), (short)(val), (short)(cmp)))
#define RECOMP_ATOMIC_XCHG8(p, v)   ((uint8_t)_InterlockedExchange8((volatile char *)(p), (char)(v)))
#define RECOMP_ATOMIC_XCHG16(p, v)  ((uint16_t)_InterlockedExchange16((volatile short *)(p), (short)(v)))
#define RECOMP_ATOMIC_XCHG32(p, v)  ((uint32_t)_InterlockedExchange((volatile long *)(p), (long)(v)))
#define RECOMP_ATOMIC_OR32(p, v)    ((uint32_t)_InterlockedOr((volatile long *)(p), (long)(v)))
#define RECOMP_ATOMIC_AND32(p, v)   ((uint32_t)_InterlockedAnd((volatile long *)(p), (long)(v)))
#define RECOMP_ATOMIC_XOR32(p, v)   ((uint32_t)_InterlockedXor((volatile long *)(p), (long)(v)))
#define RECOMP_ATOMIC_CAS64(p, cmp, val) ((uint64_t)_InterlockedCompareExchange64((volatile __int64 *)(p), (__int64)(val), (__int64)(cmp)))
#else
#define RECOMP_ATOMIC_CAS8(p, cmp, val)  ((uint8_t)__sync_val_compare_and_swap((volatile uint8_t *)(p), (uint8_t)(cmp), (uint8_t)(val)))
#define RECOMP_ATOMIC_CAS16(p, cmp, val) ((uint16_t)__sync_val_compare_and_swap((volatile uint16_t *)(p), (uint16_t)(cmp), (uint16_t)(val)))
#define RECOMP_ATOMIC_XCHG8(p, v)   ((uint8_t)__atomic_exchange_n((volatile uint8_t *)(p), (uint8_t)(v), __ATOMIC_SEQ_CST))
#define RECOMP_ATOMIC_XCHG16(p, v)  ((uint16_t)__atomic_exchange_n((volatile uint16_t *)(p), (uint16_t)(v), __ATOMIC_SEQ_CST))
#define RECOMP_ATOMIC_XCHG32(p, v)  ((uint32_t)__atomic_exchange_n((volatile uint32_t *)(p), (uint32_t)(v), __ATOMIC_SEQ_CST))
#define RECOMP_ATOMIC_OR32(p, v)    ((uint32_t)__sync_fetch_and_or((volatile uint32_t *)(p), (uint32_t)(v)))
#define RECOMP_ATOMIC_AND32(p, v)   ((uint32_t)__sync_fetch_and_and((volatile uint32_t *)(p), (uint32_t)(v)))
#define RECOMP_ATOMIC_XOR32(p, v)   ((uint32_t)__sync_fetch_and_xor((volatile uint32_t *)(p), (uint32_t)(v)))
/* cmpxchg8b. The guest qword may be only 4-byte aligned, which a 64-bit
 * atomic on arm64 does not allow: an aligned one is a real 64-bit CAS, an
 * unaligned one goes under a lock. */
#define RECOMP_ATOMIC_CAS64(p, cmp, val) recomp_atomic_cas64((volatile uint64_t *)(p), (uint64_t)(cmp), (uint64_t)(val))
static inline uint64_t recomp_atomic_cas64(volatile uint64_t *p, uint64_t cmp, uint64_t val)
{
    if (((uintptr_t)p & 7u) == 0) {
        __atomic_compare_exchange_n(p, &cmp, val, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
        return cmp;     /* the old value either way */
    }
    {   /* unaligned: a CAS on each aligned dword would not be atomic as a
         * pair; one runtime-wide lock (xbox_memory_layout.c) for them all */
        extern volatile int g_recomp_cas64_lock;
        uint64_t old;
        while (__sync_lock_test_and_set(&g_recomp_cas64_lock, 1))
            ;
        __builtin_memcpy(&old, (const void *)p, 8);
        if (old == cmp)
            __builtin_memcpy((void *)p, &val, 8);
        __sync_lock_release(&g_recomp_cas64_lock);
        return old;
    }
}
#endif

/* arm64 faults on an atomic at an unaligned address; x86 allows it (a split
 * lock), and a title can have one (XBA-71, from review). On arm64 a 16- or
 * 32-bit atomic at an unaligned address goes under the same runtime-wide lock
 * as cmpxchg8b's (g_recomp_cas64_lock); aligned ones are untouched. */
#if !defined(_MSC_VER) && defined(__aarch64__)
extern volatile int g_recomp_cas64_lock;
static inline void recomp_ua_lock(void)
{
    while (__sync_lock_test_and_set(&g_recomp_cas64_lock, 1))
        ;
}
static inline void recomp_ua_unlock(void)
{
    __sync_lock_release(&g_recomp_cas64_lock);
}
static inline uint16_t recomp_ua_cas16(volatile uint16_t *p, uint16_t cmp, uint16_t val)
{
    uint16_t old;
    if (!((uintptr_t)p & 1u))
        return __sync_val_compare_and_swap(p, cmp, val);
    recomp_ua_lock();
    __builtin_memcpy(&old, (const void *)p, sizeof old);
    if (old == cmp) __builtin_memcpy((void *)p, &val, sizeof val);
    recomp_ua_unlock();
    return old;
}
static inline uint16_t recomp_ua_xchg16(volatile uint16_t *p, uint16_t v)
{
    uint16_t old;
    if (!((uintptr_t)p & 1u))
        return __atomic_exchange_n(p, v, __ATOMIC_SEQ_CST);
    recomp_ua_lock();
    __builtin_memcpy(&old, (const void *)p, sizeof old);
    __builtin_memcpy((void *)p, &v, sizeof v);
    recomp_ua_unlock();
    return old;
}
static inline uint32_t recomp_ua_cas32(volatile uint32_t *p, uint32_t cmp, uint32_t val)
{
    uint32_t old;
    if (!((uintptr_t)p & 3u))
        return __sync_val_compare_and_swap(p, cmp, val);
    recomp_ua_lock();
    __builtin_memcpy(&old, (const void *)p, sizeof old);
    if (old == cmp) __builtin_memcpy((void *)p, &val, sizeof val);
    recomp_ua_unlock();
    return old;
}
static inline uint32_t recomp_ua_xchg32(volatile uint32_t *p, uint32_t v)
{
    uint32_t old;
    if (!((uintptr_t)p & 3u))
        return __atomic_exchange_n(p, v, __ATOMIC_SEQ_CST);
    recomp_ua_lock();
    __builtin_memcpy(&old, (const void *)p, sizeof old);
    __builtin_memcpy((void *)p, &v, sizeof v);
    recomp_ua_unlock();
    return old;
}
static inline uint32_t recomp_ua_add32(volatile uint32_t *p, uint32_t v)
{
    uint32_t old;
    if (!((uintptr_t)p & 3u))
        return __sync_fetch_and_add(p, v);
    recomp_ua_lock();
    __builtin_memcpy(&old, (const void *)p, sizeof old);
    { uint32_t nv = old + v; __builtin_memcpy((void *)p, &nv, sizeof nv); }
    recomp_ua_unlock();
    return old;
}
static inline uint32_t recomp_ua_or32(volatile uint32_t *p, uint32_t v)
{
    uint32_t old;
    if (!((uintptr_t)p & 3u))
        return __sync_fetch_and_or(p, v);
    recomp_ua_lock();
    __builtin_memcpy(&old, (const void *)p, sizeof old);
    { uint32_t nv = old | v; __builtin_memcpy((void *)p, &nv, sizeof nv); }
    recomp_ua_unlock();
    return old;
}
static inline uint32_t recomp_ua_and32(volatile uint32_t *p, uint32_t v)
{
    uint32_t old;
    if (!((uintptr_t)p & 3u))
        return __sync_fetch_and_and(p, v);
    recomp_ua_lock();
    __builtin_memcpy(&old, (const void *)p, sizeof old);
    { uint32_t nv = old & v; __builtin_memcpy((void *)p, &nv, sizeof nv); }
    recomp_ua_unlock();
    return old;
}
static inline uint32_t recomp_ua_xor32(volatile uint32_t *p, uint32_t v)
{
    uint32_t old;
    if (!((uintptr_t)p & 3u))
        return __sync_fetch_and_xor(p, v);
    recomp_ua_lock();
    __builtin_memcpy(&old, (const void *)p, sizeof old);
    { uint32_t nv = old ^ v; __builtin_memcpy((void *)p, &nv, sizeof nv); }
    recomp_ua_unlock();
    return old;
}
#undef RECOMP_ATOMIC_ADD32
#undef RECOMP_ATOMIC_CAS32
#undef RECOMP_ATOMIC_CAS16
#undef RECOMP_ATOMIC_XCHG16
#undef RECOMP_ATOMIC_XCHG32
#undef RECOMP_ATOMIC_OR32
#undef RECOMP_ATOMIC_AND32
#undef RECOMP_ATOMIC_XOR32
#define RECOMP_ATOMIC_ADD32(p, v)        recomp_ua_add32((volatile uint32_t *)(p), (uint32_t)(v))
#define RECOMP_ATOMIC_CAS32(p, cmp, val) recomp_ua_cas32((volatile uint32_t *)(p), (uint32_t)(cmp), (uint32_t)(val))
#define RECOMP_ATOMIC_CAS16(p, cmp, val) recomp_ua_cas16((volatile uint16_t *)(p), (uint16_t)(cmp), (uint16_t)(val))
#define RECOMP_ATOMIC_XCHG16(p, v)       recomp_ua_xchg16((volatile uint16_t *)(p), (uint16_t)(v))
#define RECOMP_ATOMIC_XCHG32(p, v)       recomp_ua_xchg32((volatile uint32_t *)(p), (uint32_t)(v))
#define RECOMP_ATOMIC_OR32(p, v)         recomp_ua_or32((volatile uint32_t *)(p), (uint32_t)(v))
#define RECOMP_ATOMIC_AND32(p, v)        recomp_ua_and32((volatile uint32_t *)(p), (uint32_t)(v))
#define RECOMP_ATOMIC_XOR32(p, v)        recomp_ua_xor32((volatile uint32_t *)(p), (uint32_t)(v))
#endif

#include <setjmp.h>
jmp_buf *recomp_setjmp_slot(uint32_t buf_va);
int recomp_guest_longjmp(uint32_t buf_va, uint32_t value);

/* Exception-frame anchors (XBA-112, src/kernel/xbox_seh.h).
 *
 * A function whose exception frame has resume targets (__except blocks,
 * catch continuations) takes a native setjmp right after it registers the
 * frame; a handler's jump to one of those targets becomes a longjmp back to
 * it plus a goto. The BSD-style _setjmp on POSIX hosts: it does not save the
 * signal mask, which on bionic (Android) would be a sigprocmask system call
 * on every call of such a function. tools/recomp --no-seh-anchors leaves the
 * anchors out. */
#if defined(_WIN32)
#  define RECOMP_SETJMP(jb)     setjmp(jb)
#else
#  define RECOMP_SETJMP(jb)     _setjmp(jb)
#endif
#ifndef RECOMP_SEH_DESC_DEFINED
#define RECOMP_SEH_DESC_DEFINED
typedef struct recomp_seh_desc {
    uint32_t        func_va;
    uint32_t        n_resume;
    const uint32_t *resume;
} recomp_seh_desc;
#endif
jmp_buf *recomp_seh_anchor(uint32_t reg, uint32_t ebp, const recomp_seh_desc *d);

/* Guest stack switches (XBA-101): a function that loads esp from memory and
 * returns on the other stack (a fiber or coroutine switch) calls
 * recomp_stack_switch_ret at its ret, and the runtime switches host stacks
 * with it -- one host stack per guest stack. recomp_stack_context() names the
 * host stack the thread runs on (0: its own); a native longjmp is only valid
 * within one. Contract: src/kernel/recomp_stack_switch.h; design and limits:
 * docs/technical/stack-switching.md. */
void recomp_stack_switch_ret(uint32_t saved_esp, uint32_t loaded_esp, uint32_t entry_ret,
                             uint32_t ret_imm, uint32_t site);
void recomp_stack_switch_unhandled(uint32_t site);
int recomp_stack_switch_here(uint32_t func, uint32_t site, uint32_t saved_esp);
uint32_t recomp_stack_switch_entered(uint32_t func);
uint32_t recomp_stack_context(void);

/* EFLAGS.DF, and the signed step the string instructions take because of it.
 *
 * `cld`/`std` used to lift to a comment and every string instruction stepped
 * forwards regardless. That is right almost everywhere -- DF is 0 by ABI and
 * the compiler restores it -- but MSVC's strrchr is `std; repne scasb` from
 * the terminator backwards, so it scanned forwards off the end of the string
 * and returned a pointer into whatever followed. The Xbox Dashboard uses it to
 * split "y:\default.xip" into a mount path; with strrchr wrong the archive
 * registered itself under its own full filename, no resource in it could ever
 * be found by name, and the dashboard rebooted rather than showing a UI.
 * memmove's overlapping case is the same instruction and the same bug.
 */
#define RECOMP_DF_STEP(n) (g_df ? -(int32_t)(n) : (int32_t)(n))

/* EFLAGS as pushfd and popfd see it.
 *
 * The arithmetic flags are lazy: a jcc rebuilds them from the instruction
 * that set them, and the lifter writes them into g_eflags (publish_flags in
 * lifter.py) right before a pushfd, and before a call, a ret or a tail jump
 * whose other side reads them, so a callee that returns its answer in ZF or
 * CF reaches its caller.
 * The rest of the word lives in g_eflags too: popfd loads it, masked to the
 * bits a P3 lets ring 0 write (CF PF AF ZF SF TF IF DF OF IOPL NT AC ID),
 * with bit 1 always set. The ID bit (21) round-trips, which is how code
 * learns the CPU has cpuid; a jcc right after popfd reads its flags from
 * here.
 *
 * recomp_pushfd builds the pushed word from g_eflags, with DF from g_df,
 * which std/cld keep. IF (bit 9) is kept by cli and sti (recomp_cli,
 * recomp_sti), and a popfd that changes it tells the runtime as they do:
 * `pushfd; cli; ...; popfd` is how ring-0 code brackets a critical section,
 * and the popfd is what lets interrupts in again. */
#define RECOMP_EFL_WRITABLE 0x00247FD5u
#define RECOMP_EFL_IF       0x00000200u

/* The guest's EFLAGS.IF changed on this thread (cli, sti, popfd). The
 * runtime masks device interrupts while it is clear, on the same gate a
 * raise to DISPATCH_LEVEL takes (kernel_hal.c). Called on a change only. */
void xbox_GuestInterruptFlag(int enabled);

static inline uint32_t recomp_pushfd(void) {
    return (g_eflags & ~0x400u) | 0x2u | (g_df ? 0x400u : 0u);
}
static inline void recomp_popfd(uint32_t v) {
    uint32_t was = g_eflags;
    g_eflags = (v & RECOMP_EFL_WRITABLE) | 0x2u;
    g_df = (int)((v >> 10) & 1u);
    if ((was ^ g_eflags) & RECOMP_EFL_IF)
        xbox_GuestInterruptFlag((g_eflags & RECOMP_EFL_IF) != 0);
}
static inline void recomp_cli(void) {
    if (g_eflags & RECOMP_EFL_IF) {
        g_eflags &= ~RECOMP_EFL_IF;
        xbox_GuestInterruptFlag(0);
    }
}
static inline void recomp_sti(void) {
    if (!(g_eflags & RECOMP_EFL_IF)) {
        g_eflags |= RECOMP_EFL_IF;
        xbox_GuestInterruptFlag(1);
    }
}

/* hlt at guest address va: wait for the next interrupt. The runtime runs
 * what is pending, then lets the host thread and the guest CPU go briefly. */
void xbox_Halt(uint32_t va);

/* sgdt/sidt and lgdt/lidt: which = 0 GDTR, 1 IDTR; the value is the
 * pseudo-descriptor, limit in bits 0-15 and base in bits 16-47. */
uint64_t xbox_ReadDtr(int which);
void     xbox_WriteDtr(int which, uint64_t value);
/* A read of [reg + 0x600808], the NV2A's scanline: the register is brought up to this moment first. Returns va. */
uint32_t xbox_NvRasterAt(uint32_t va);
/* An APU register (0xFE800000 - 0xFE82FFFF) whose address the lifter knows:
 * the register model called at once, where a plain access is a host fault that
 * the runtime decodes. size: 1, 2 or 4 bytes. */
uint32_t recomp_apu_read(uint32_t va, unsigned size);
void     recomp_apu_write(uint32_t va, uint32_t value, unsigned size);
/* A store through a pointer in a function that holds an APU register's address. */
#define RECOMP_APU_ST32(va, value) do { \
    uint32_t _apu_va = (uint32_t)(va), _apu_v = (uint32_t)(value); \
    if (_apu_va - 0xFE800000u < 0x30000u) recomp_apu_write(_apu_va, _apu_v, 4); \
    else MEM32(_apu_va) = _apu_v; } while (0)

/* A branch the generated code expects never to take: the divide error below,
 * and other faults the CPU would raise. */
#if defined(__GNUC__) || defined(__clang__)
#define RECOMP_UNLIKELY(x) __builtin_expect(!!(x), 0)
#define RECOMP_LIKELY(x) __builtin_expect(!!(x), 1)
#else
#define RECOMP_UNLIKELY(x) (x)
#define RECOMP_LIKELY(x) (x)
#endif

/* #DE: a div/idiv at guest address `va` whose divisor is zero, or whose
 * quotient does not fit the destination. The lifted instruction has changed
 * no register when this is called, as on the CPU. The runtime raises it as a
 * guest exception (STATUS_INTEGER_DIVIDE_BY_ZERO / _OVERFLOW, xbox_seh.h):
 * a handler that resumes at its __except block does not return here; with
 * no handler it reports the fault and stops. */
void recomp_divide_error(uint32_t va, uint32_t divisor);

/* A lifted body ran off its end: its last instruction (at `va`) is not a
 * terminator and no function starts where the analysis stopped it, so the
 * body was cut short (tools/recomp, WP2). Returning would skip the rest of
 * the guest function, its pops and its `ret n`, and leave the guest stack
 * off for every caller. The runtime prints one line, writes a discovery
 * entry ({"t":"cut_body"}) and stops the way an unhandled exception does;
 * it does not return. */
void recomp_cut_body(uint32_t va);

/* String port I/O (ins*, outs*) met in lifted code, at `va`: almost always
 * data or padding decoded as code (tools/recomp Lifter._misdecoded,
 * XBA-139). Reached, the runtime prints one [MISDECODE] line, writes an
 * "unimpl" discovery entry and stops the way recomp_cut_body does; with
 * RECOMP_MISDECODE_TRAP=0 it reports the site once and returns, and the
 * instruction stays the no-op it was. */
void recomp_misdecoded(const char *text, uint32_t va);

/* cpuid: out[0..3] = eax, ebx, ecx, edx for leaf `leaf` (subleaf unused).
 * The runtime answers as the Xbox's Coppermine-class Pentium III. */
void xbox_Cpuid(uint32_t leaf, uint32_t subleaf, uint32_t out[4]);

/* x87 control and status. Thread-local for the same reason the x87 stack
   above is: one guest routine can lift to several C functions, so a compare
   and the FNSTSW that reads it can land in different bodies, and the control
   word has to survive a call. (g_fp_stack/g_fp_top are declared above.) */
/* SSE control and status (MXCSR), reset value 0x1F80: every exception
 * masked, rounding to nearest. Like the x87 control word it is guest state
 * that STMXCSR stores and LDMXCSR loads; the host's MXCSR is never changed.
 * The rounding-control bits (13-14) steer CVTSS2SI/CVTSD2SI. The exception
 * flags (bits 0-5) are not modelled and read as clear, as the x87 status
 * word's exception byte is not. */
/* x87 precision control (control word bits 8-9). The stack is double-backed,
 * which matches PC=53 and is close enough for PC=64, but PC=24 -- what the
 * Xbox runs with -- rounds every arithmetic result to float. A title that
 * compares a freshly computed value against the same value stored as a float
 * relies on that: Burnout 3's sorted draw list re-inserts a node by walking
 * while `v > next` / `v < prev`, and with v left at double precision it sits
 * between its own stored copy and a neighbour and walks back and forth
 * forever, which froze every race at the start line.
 *
 * PC narrows the significand only; the exponent keeps the register's range.
 * So a plain (float) cast is right only inside float's range -- outside it,
 * it would turn a large intermediate into inf (and inf*0 into NaN) or flush a
 * tiny one to 0, where the x87 carries on. Those go the long way. */
#if defined(__GNUC__) || defined(__clang__)
__attribute__((cold, noinline))
#endif
static double recomp_fp_round24_wide(double x) {
    int e;
    x = frexp(x, &e);                      /* |x| in [0.5, 1): float-exact range */
    return ldexp((double)(float)x, e);
}
/* The test is on the bits (XBA-273): the magnitude of a double orders like its bit pattern, so "|x| in [FLT_MIN,
 * FLT_MAX]" is one unsigned compare; 0 is the zero pattern, and inf or NaN the patterns from 0x7FF0...0 up. The same
 * cases as the float compares it replaces (fabs, three fcmp and their constants: about 12 instructions down to 6 on
 * arm64, at every x87 operation of a PC=24 title), tools/recomp/test_fp_round24.py checks it bit for bit. */
static inline double recomp_fp_round24(double x) {
    uint64_t u;
    memcpy(&u, &x, sizeof u);
    u &= 0x7FFFFFFFFFFFFFFFull;
    if (u - 0x3810000000000000ull <= 0x47EFFFFFE0000000ull - 0x3810000000000000ull   /* FLT_MIN .. FLT_MAX */
        || u == 0 || u >= 0x7FF0000000000000ull)
        return (double)(float)x;
    return recomp_fp_round24_wide(x);
}
#define RECOMP_FP_PC(x) ((g_fp_control_word & 0x300u) ? (double)(x) : recomp_fp_round24(x))
#define RECOMP_FCMP_CC(c) ((uint16_t)((c)==2 ? 0x4500u : (c)<0 ? 0x0100u : (c)>0 ? 0u : 0x4000u))
/* Values in the existing double-backed stack are all representable as normal
 * x87 extended values, including binary64 subnormals. Empty stack tags and
 * unsupported extended encodings are not represented by this stack model. */
static inline uint16_t recomp_fxam(double value) {
    return (uint16_t)((signbit(value) ? 0x0200u : 0u) |
        (isnan(value) ? 0x0100u : isinf(value) ? 0x0500u :
         value == 0.0 ? 0x4000u : 0x0400u));
}

/* Result of an x87 compare, in the shape the status word wants:
 *   -1 less, 0 equal, 1 greater, 2 unordered (either operand is NaN).
 * The unordered case is not a curiosity: `fucompp` of a value with itself
 * followed by `test ah, 0x44; jp` is how this era's CRT asks "is this a NaN",
 * and collapsing it to "equal" answers no every time. */
#define RECOMP_FCMP(a, b)     (((a) != (a) || (b) != (b)) ? 2 : (a) < (b) ? -1 : (a) > (b) ? 1 : 0)
/* x87 rounding to an integral value under the guest RC bits (control word
 * bits 10-11: 0 nearest-even, 1 down, 2 up, 3 toward zero). FRNDINT rounds
 * this way, and so does FIST before its store; neither may follow the HOST's
 * rounding mode, which the guest's fldcw never reaches. MSVC's CRT floor() and
 * ceil() are `fldcw RC=down/up` (via _ctrlfp) around _frnd, a bare frndint,
 * so a frndint lifted as rint() made both of them round to nearest.
 * NaN, the infinities and values already integral come back unchanged, and a
 * zero result keeps the operand's sign, as FRNDINT's does. */
/* The rounding itself, for an operand already known finite or whose NaN / infinity the caller rejects (FIST). */
static inline double recomp_round_rc(double value, uint16_t control) {
    switch((control>>10)&3) {
    case 1: return floor(value);
    case 2: return ceil(value);
    case 3: return trunc(value);
    default: {
#if defined(__aarch64__) && (defined(__clang__) || (defined(__GNUC__) && __GNUC__ >= 10))
        /* Ties to even whatever the host's rounding mode: one frintn (XBA-273; the floor, compares and fmod below
         * cost every fistp of a title some ten instructions). tools/recomp/test_fp_round24.py compares the two. */
        return __builtin_roundeven(value);
#else
        /* A tie means |lo| < 2^52, where lo converts exactly: its parity is its low bit. It was fmod(lo, 2.0) != 0,
         * which a compiler that knows fmod leaves errno alone (-fno-math-errno) calls before the tie test, at
         * every rounding. */
        double lo=floor(value), fraction=value-lo;
        if(fraction>0.5 || (fraction==0.5 && ((uint64_t)(int64_t)lo & 1u))) return lo+1.0;
        return lo;
#endif
    }
    }
}
static inline double recomp_frndint(double value, uint16_t control) {
    double rounded;
    if (!isfinite(value)) return value;
    rounded = recomp_round_rc(value, control);
    return rounded == 0.0 ? copysign(0.0, value) : rounded;
}
/* x87 integer stores use the guest RC bits, independently of host rounding.
 * Masked invalid conversions store the signed integer-indefinite value.
 *
 * The limit is 2^(bits-1) as an exact constant (lifter speed 6): it was ldexp(1.0, bits - 1), which no compiler folds, so
 * every fistp of a title (MSVC's _ftol, every float-to-int cast, is one) called into libm, about 50 instructions,
 * and the call made the compiler reload the guest registers after it. NaN and the infinities fail both compares, as
 * they failed the isfinite test before; the sign of a zero, which recomp_frndint keeps, does not reach an integer.
 * tools/recomp/test_fp_round24.py compares it with the code before, bit for bit. */
static inline int64_t recomp_fist(double value, uint16_t control, unsigned bits) {
    double rounded = recomp_round_rc(value, control);
    double limit = (double)(UINT64_C(1) << ((bits - 1u) & 63u));
    if (!(rounded >= -limit && rounded < limit))
        return bits==64?INT64_MIN:-(INT64_C(1)<<(bits-1));
    return (int64_t)rounded;
}

/* fld/fstp tbyte: 64-bit significand with an explicit integer bit, 15-bit
 * exponent biased by 16383, sign on top. The stack is double, so a load
 * rounds to 53 bits and a store is exact. */
static inline double recomp_f80_load(uint64_t mant, uint16_t se) {
    int e = se & 0x7fff;
    double v = e == 0x7fff ? ((mant << 1) ? NAN : INFINITY)
                           : ldexp((double)mant, e - 16383 - 63);
    return (se & 0x8000u) ? -v : v;
}
static inline uint16_t recomp_f80_store(double v, uint64_t *mant) {
    union { double d; uint64_t u; } bits;
    uint16_t sign = signbit(v) ? 0x8000u : 0u;
    int e;
    bits.d = v;
    if (v != v) { *mant = 0x8000000000000000ull | (bits.u << 11); return sign | 0x7fffu; }
    if (isinf(v)) { *mant = 0x8000000000000000ull; return sign | 0x7fffu; }
    if (v == 0.0) { *mant = 0; return sign; }
    v = frexp(fabs(v), &e);
    *mant = (uint64_t)(int64_t)ldexp(v, 63) << 1;
    return (uint16_t)(sign | (e + 16382));
}

/* Trig range failure leaves both value and stack depth unchanged. */
static inline int recomp_fp_trig_in_range(double value) {
    if (isfinite(value) && fabs(value) >= 0x1p63) {
        g_fp_cc |= 0x0400u;
        return 0;
    }
    g_fp_cc &= (uint16_t)~0x0400u;
    return 1;
}

/* x87 FSIN, FCOS, FSINCOS and FPTAN values, for an operand that
 * recomp_fp_trig_in_range has let through.
 *
 * The x87 reduces the operand modulo pi/4 with a 66-bit pi,
 * 0xC90FDAA22168C234C * 2^-66, not the true pi libm reduces with. The
 * reduced argument is off by k * (pi - pi66) / 4 for k eighth-turns removed,
 * so the hardware returns f(x * (1 + D)), D = (pi - pi66) / pi66, where libm
 * returns f(x). At x = 1e10 the two cosines differ in the 11th digit, and the
 * x87's fsin(pi) is 1.2246063538223773e-16, not 1.2246467991473532e-16. A
 * title that runs sin() on an accumulated, never-wrapped angle drifts from
 * libm that way on a Pentium III, so the recompiled one has to drift too.
 *
 * 1 + D rounds to 1, so the shift is applied as a correction to libm's s and
 * c by angle addition, in the versine form (v = 1 - cos e = 2 sin^2(e/2)):
 * the correction stays small next to s and the sum rounds once, which keeps a
 * result near a zero of the function accurate. Below |e| = 2^-26 (|x| under
 * about 1.16e13) sin e is e and v is below half an ulp, so that costs no
 * libm call beyond the other one of the pair. tests/x87_trig/model.py derives
 * the vectors and the error budget (a third of the conformance tolerance).
 * tan = sin/cos loses relative accuracy as cos(x * (1 + D)) nears 0, as the
 * hardware's own tan does there; the budget sweep leaves out |cos| < 1e-2.
 *
 * For |x| <= pi/4 the hardware does no reduction and libm's value is
 * returned as it is. No precision-control rounding: PC only narrows FADD,
 * FSUB, FMUL, FDIV and FSQRT, and the transcendentals always deliver 64 bits.
 * Inf and NaN give NaN (invalid is masked), as libm's do. */
#define RECOMP_X87_PI66_D 1.2874146789751208e-21 /* 0x1.8518e2da2e893p-70 */
static inline int recomp_x87_reduces(double x) {
    return isfinite(x) && fabs(x) > 0.78539816339744830962;
}
static inline void recomp_x87_sincos_pi66(double x, double *s, double *c) {
    double e = x * RECOMP_X87_PI66_D, se, v, sx = sin(x), cx = cos(x);
    if (fabs(e) < 1.4901161193847656e-08) { /* 2^-26 */
        se = e; v = 0.0;
    } else {
        double h = sin(0.5 * e);
        se = sin(e); v = 2.0 * h * h;
    }
    *s = sx + (cx * se - sx * v);
    *c = cx - (sx * se + cx * v);
}
static inline double recomp_x87_sin(double x) {
    double s, c;
    if (!recomp_x87_reduces(x)) return sin(x);
    recomp_x87_sincos_pi66(x, &s, &c);
    return s;
}
static inline double recomp_x87_cos(double x) {
    double s, c;
    if (!recomp_x87_reduces(x)) return cos(x);
    recomp_x87_sincos_pi66(x, &s, &c);
    return c;
}
/* Returns the sine; *c is the cosine FSINCOS then pushes. */
static inline double recomp_x87_sincos(double x, double *c) {
    double s;
    if (!recomp_x87_reduces(x)) { *c = cos(x); return sin(x); }
    recomp_x87_sincos_pi66(x, &s, c);
    return s;
}
static inline double recomp_x87_tan(double x) {
    double s, c;
    if (!recomp_x87_reduces(x)) return tan(x);
    recomp_x87_sincos_pi66(x, &s, &c);
    return s / c;
}

static inline double recomp_fscale(double value, double scale) {
    if (isnan(value) || isnan(scale)) return value + scale;
    if (scale == INFINITY)
        return value == 0.0 ? NAN : copysign(INFINITY, value);
    if (scale == -INFINITY)
        return isinf(value) ? NAN : copysign(0.0, value);
    /* Finite exponents beyond this clamp already overflow/underflow double.
     * Avoid an undefined float-to-int cast for the much larger x87 inputs. */
    return scalbn(value, scale > 4096 ? 4096 : scale < -4096 ? -4096 : (int)scale);
}

static inline double recomp_fprem(double a, double b, int nearest) {
    int quotient = 0, ea = 0, eb = 0;
    unsigned q;
    double result;
    if (isfinite(a) && isfinite(b) && a != 0.0 && b != 0.0) {
        frexp(a, &ea); frexp(b, &eb);
        if (ea - eb >= 64) {
            /* Intel permits 32..63 bits of quotient per partial reduction.
             * Keep C2 set; the guest repeats until a complete reduction. */
            g_fp_cc |= 0x0400u;
            return fmod(a, scalbn(b, ea - eb - 32));
        }
    }
    result = remquo(a, b, &quotient);
    /* remquo's quotient is round-to-nearest; FPREM chops. Step back one in
     * magnitude, on the low bits remquo returns, before reading C0/C3/C1. */
    q = (unsigned)(quotient < 0 ? -quotient : quotient);
    if (!nearest && result != 0.0 && isfinite(result) && signbit(result) != signbit(a)) {
        result += copysign(fabs(b), a);
        q -= 1u;
    }
    /* C0/C3/C1 contain quotient bits 2/1/0; C2 says complete. */
    g_fp_cc = (uint16_t)(((q & 4u) << 6) | ((q & 2u) << 13) | ((q & 1u) << 9));
    return result;
}

/* CVTSS2SI/CVTSD2SI (and the truncating CVTT forms) to a 32-bit integer.
 * The non-truncating forms round under MXCSR.RC (bits 13-14), which uses the
 * x87 RC encoding, so recomp_frndint does the rounding. A C cast would always
 * truncate, and is undefined out of range; the hardware answers NaN, the
 * infinities and out-of-range values with the integer indefinite. */
static inline int32_t recomp_cvt_si32(double value, uint32_t mxcsr, int truncate) {
    double rounded = truncate ? (isfinite(value) ? trunc(value) : value)
                              : recomp_frndint(value, (uint16_t)(((mxcsr >> 13) & 3u) << 10));
    if (!(rounded >= -2147483648.0 && rounded <= 2147483647.0))
        return (int32_t)0x80000000u;
    return (int32_t)rounded;
}

/* ================================================================
 * ICALL trace ring buffer (for debugging indirect calls)
 * ================================================================ */

/** Size of the ring buffer (must be power of 2). */
#define ICALL_TRACE_SIZE 16

/** Ring buffer of recent indirect call target VAs: written only with
 *  RECOMP_ICALL_TRACE=1 (g_recomp_flat.trace, below). */
extern volatile uint32_t g_icall_trace[ICALL_TRACE_SIZE];

/** Current write index into the ring buffer. */
extern volatile uint32_t g_icall_trace_idx;

/** Total count of indirect calls executed (RECOMP_ICALL_TRACE=1 only). */
extern volatile uint64_t g_icall_count;

/**
 * Called when an indirect call target cannot be resolved.
 * Implement this in your game-specific code to log diagnostics.
 * The va parameter is the Xbox VA that failed to resolve.
 */
void recomp_icall_fail_log(uint32_t va);

/* Report an indirect call whose target is not code (a null or wild
 * function pointer). Rate-limited per address by the implementation,
 * because these usually arrive inside a loop -- which is exactly why
 * they must be reported: silently skipping one turns a diagnosable null
 * vtable call into an unexplained hang. */
void recomp_icall_not_code_log(uint32_t va);

/* Indirect-branch target feedback. The ring buffer above is crash forensics --
 * 16 entries, overwritten constantly. This is a durable, deduplicated record of
 * every target the title ever reached, for feeding back into the next codegen
 * run (tools/recomp/icall_feedback.py).
 *
 * The header is pulled in only when the feature is on, so a default build needs
 * neither the file nor src/kernel on its include path. Disabled,
 * RECOMP_ICALL_OBSERVE discards its arguments without expanding them, so the
 * RECOMP_ICALL_SEEN_* constants need not exist either. */
#ifdef RECOMP_ICALL_FEEDBACK
#include "recomp_icall_feedback.h"
#else
#define RECOMP_ICALL_OBSERVE(va, flags) ((void)0)
#define RECOMP_ICALL_OBSERVE_SITE(site, va) ((void)0)
#endif

/**
 * Function entry trace, emitted only for addresses passed to
 * tools.recomp --trace-functions. Bring-up is largely "which of these
 * init calls does it not come back from", and answering that by
 * overriding a function loses the body you were trying to observe.
 */
/* The guest's time source.
 *
 * Xbox's QueryPerformanceCounter is a bare rdtsc and its
 * QueryPerformanceFrequency returns the CPU clock as a constant, so the guest
 * divides this by 733,333,333 to get seconds. Returning the host TSC would
 * make that division wrong by the ratio of the two clocks; the runtime scales
 * to the console's rate instead. */
uint64_t xbox_ReadTimeStampCounter(void);

/* x86 port I/O (`in`/`out`). width is 1, 2 or 4 bytes. The runtime models
 * the ports titles are known to read (the field pin at 0x80C0) and logs the
 * first access to any other. */
uint32_t xbox_PortIn(uint32_t port, int width);
void     xbox_PortOut(uint32_t port, uint32_t value, int width);

/* `mov` to and from control (crN) and debug (drN) registers. The XDK reads
 * cr0/cr4 and reloads cr3 to flush the TLB after writing a page table. The
 * host has nothing to flush: the runtime keeps one value per register, starts
 * them as the console's kernel leaves them, and logs the first write of each. */
uint32_t xbox_ReadCr(int n);
void     xbox_WriteCr(int n, uint32_t value);
uint32_t xbox_ReadDr(int n);
void     xbox_WriteDr(int n, uint32_t value);

void recomp_trace_enter(const char *name, uint32_t va);
#define RECOMP_TRACE_ENTER(name, va) recomp_trace_enter((name), (va))
void recomp_trace_exit(const char *name, uint32_t va);
#define RECOMP_TRACE_EXIT(name, va) recomp_trace_exit((name), (va))
void recomp_trace_esp(const char *name, const char *tag);
#define RECOMP_TRACE_ESP(name, tag) recomp_trace_esp((name), (tag))


/* ================================================================
 * Memory access helpers
 * ================================================================ */

/**
 * Translate an Xbox VA to an actual pointer.
 * Mask to 32-bit first: Xbox addresses are 32-bit and arithmetic
 * in the recompiled code can overflow. Without the mask, a 64-bit
 * uintptr_t cast preserves the overflow bits, landing us 4GB+ past
 * our mapping and causing access violations.
 */
#define XBOX_PTR(addr) ((uintptr_t)(uint32_t)(addr) + g_xbox_mem_offset)

/* The 16-bit, 64-bit and floating-point accesses go through may_alias types
 * (XBA-138). A host fault on a guest access becomes a guest exception built
 * from g_cpu (xbox_seh_fault.c), so every guest register written before the
 * access must be in g_cpu when it faults. 8- and 32-bit accesses may alias
 * the uint32_t registers under the C aliasing rules and get that for free;
 * a uint16_t, int64_t, float or double access cannot, and gcc and clang
 * sank (or merged away) `esp -= 8` and other register writes past it, so a
 * handler saw esp 8 too high and stale registers (tests/seh_fault_regs).
 * may_alias makes them alias like a char access. MSVC does no type-based
 * alias analysis, so nothing changes there. */
#if defined(__GNUC__) || defined(__clang__)
#  define RECOMP_MAY_ALIAS __attribute__((__may_alias__))
#else
#  define RECOMP_MAY_ALIAS
#endif
typedef uint16_t RECOMP_MAY_ALIAS recomp_u16_alias;
typedef int16_t  RECOMP_MAY_ALIAS recomp_s16_alias;
typedef int64_t  RECOMP_MAY_ALIAS recomp_s64_alias;
typedef float    RECOMP_MAY_ALIAS recomp_f32_alias;
typedef double   RECOMP_MAY_ALIAS recomp_f64_alias;

/** Read/write N bytes at a flat Xbox memory address. */
#define MEM8(addr)   (*(volatile uint8_t  *)XBOX_PTR(addr))
#define MEM16(addr)  (*(volatile recomp_u16_alias *)XBOX_PTR(addr))
#define MEM32(addr)  (*(volatile uint32_t *)XBOX_PTR(addr))

/** Signed memory reads. */
#define SMEM8(addr)  (*(volatile int8_t   *)XBOX_PTR(addr))
#define SMEM16(addr) (*(volatile recomp_s16_alias *)XBOX_PTR(addr))
#define SMEM32(addr) (*(volatile int32_t  *)XBOX_PTR(addr))
#define SMEM64(addr) (*(volatile recomp_s64_alias *)XBOX_PTR(addr))

/** Float/double memory access. */
#define MEMF(addr)   (*(volatile recomp_f32_alias *)XBOX_PTR(addr))
#define MEMD(addr)   (*(volatile recomp_f64_alias *)XBOX_PTR(addr))

/* Guest memory that does not alias g_cpu, in the generated code (XBA-38).
 *
 * With the types above, a guest store may alias the uint32_t registers in
 * g_cpu by the C aliasing rules, so after every MEM32 store the compiler
 * reloads each register it had in a host register, and keeps every register
 * write in memory order around it. Guest memory never holds g_cpu, so in the
 * generated code the accesses go through one-member structs instead, a type
 * nothing in g_cpu can alias (tools/bench, x86-64 clang 19: -30 % on the SSE
 * workload, -7 % on x87, the integer ones unchanged).
 *
 * What XBA-138's may_alias types gave is kept: a host fault on a guest access
 * becomes a guest exception built from g_cpu, so every register written
 * before an access must be in g_cpu when it faults (tests/seh_fault_regs).
 * recomp_guest_base's asm reads g_cpu ("m" input) and hands back the guest
 * memory base the access adds to its address: every g_cpu store before it in
 * program order has happened before the access, and since the asm only reads
 * memory, nothing has to be reloaded after it. It emits no instruction and,
 * being the base rather than the whole address, leaves the address modes
 * alone (passing the address through it cost +5..10 % on loops).
 *
 * Generated code only: hand-written runtime C may reach the same guest bytes
 * through plain uint32_t pointers, which a struct type would not alias.
 * RECOMP_GUEST_MEM_NOALIAS=0 restores the types above (tools/bench variant
 * memalias0). MSVC does no type-based alias analysis: nothing to change. */
#ifndef RECOMP_GUEST_MEM_NOALIAS
#  if defined(RECOMP_GENERATED_CODE) && (defined(__GNUC__) || defined(__clang__))
#    define RECOMP_GUEST_MEM_NOALIAS 1
#  else
#    define RECOMP_GUEST_MEM_NOALIAS 0
#  endif
#endif
#if RECOMP_GUEST_MEM_NOALIAS
typedef struct { uint8_t  v; } recomp_gm_u8;
typedef struct { uint16_t v; } recomp_gm_u16;
typedef struct { uint32_t v; } recomp_gm_u32;
typedef struct { int8_t   v; } recomp_gm_s8;
typedef struct { int16_t  v; } recomp_gm_s16;
typedef struct { int32_t  v; } recomp_gm_s32;
typedef struct { int64_t  v; } recomp_gm_s64;
typedef struct { float    v; } recomp_gm_f32;
typedef struct { double   v; } recomp_gm_f64;
static inline uintptr_t recomp_guest_base(void)
{
    uintptr_t b = (uintptr_t)g_xbox_mem_offset;
    __asm__("" : "+r"(b) : "m"(RECOMP_CPU_REF));
    return b;
}
#define RECOMP_GM(T, addr) \
    (((volatile T *)((uintptr_t)(uint32_t)(addr) + recomp_guest_base()))->v)
#undef MEM8
#undef MEM16
#undef MEM32
#undef SMEM8
#undef SMEM16
#undef SMEM32
#undef SMEM64
#undef MEMF
#undef MEMD
#define MEM8(addr)   RECOMP_GM(recomp_gm_u8,  addr)
#define MEM16(addr)  RECOMP_GM(recomp_gm_u16, addr)
#define MEM32(addr)  RECOMP_GM(recomp_gm_u32, addr)
#define SMEM8(addr)  RECOMP_GM(recomp_gm_s8,  addr)
#define SMEM16(addr) RECOMP_GM(recomp_gm_s16, addr)
#define SMEM32(addr) RECOMP_GM(recomp_gm_s32, addr)
#define SMEM64(addr) RECOMP_GM(recomp_gm_s64, addr)
#define MEMF(addr)   RECOMP_GM(recomp_gm_f32, addr)
#define MEMD(addr)   RECOMP_GM(recomp_gm_f64, addr)
#endif

/* Stack slots without volatile and without the g_cpu barrier (XBA-307).
 *
 * In a function the lifter proves keeps its stack to itself
 * (tools/recomp/stack_fast.py: no esp or frame-ebp value leaves as data, no
 * stack switch, ebp a frame pointer from its prologue on), [esp+N], [ebp+N]
 * and push/pop are lifted to the STK forms below: plain loads and stores the
 * compiler may forward, merge and keep in registers between calls. A stack
 * slot is not MMIO, and since it is not reachable from anywhere else in the
 * function, nothing else in it can observe the order.
 *
 * One type for every width. Two accesses the compiler sees through types
 * that do not alias may be reordered (recomp_gm_u16 vs recomp_gm_u32 do not
 * alias, nor recomp_gm_f64 vs recomp_gm_u32), and stack slots are typed
 * differently by different instructions: `fstp qword [esp]; mov eax,
 * [esp+4]`, two dword pushes read back as an fld qword argument. So every
 * 32-, 64-bit and floating-point STK access is made of recomp_gm_u32 words
 * (a float or double moved through its bits, MEM32's own type: it is ordered
 * with every MEM32 and XMM lane access too), and 8- and 16-bit ones are
 * may_alias, which alias everything. None of the word accesses aliases the
 * registers in g_cpu, which is the point.
 *
 * Inlining: a callee's accesses meet the caller's once the compiler inlines
 * a direct call (the lifted functions are ordinary C functions of one
 * chunk). Its arguments live in the caller's frame, and a caller that is not
 * fast reaches them through typed MEM accesses, as does a callee's pointer
 * into its caller's frame. RECOMP_STK_FENCE (a compiler barrier, no
 * instruction) at every lifted function's entry and before every return
 * keeps both sides apart. Not inlined, a call already is such a barrier, so
 * it costs nothing there.
 *
 * Faults: a stack access does not go through recomp_guest_base, so g_cpu
 * may not hold every register when one faults; only a corrupt esp or a
 * guest stack overflow past guest memory can fault there, and the guest
 * exception then sees some registers stale (a handler that continues gets
 * the exact host context back, xbox_seh.h). Every other access still has
 * the barrier, whose asm (clang: reads memory) also completes every earlier
 * stack store before it.
 *
 * RECOMP_STK_FAST=0 (tools/bench variant stk0) makes the STK forms the MEM
 * forms again and the fence nothing: the code before XBA-307. XBA_RECOMP_STK=0
 * in the lifter's environment emits MEM forms in the first place. */
#ifndef RECOMP_STK_FAST
#  define RECOMP_STK_FAST RECOMP_GUEST_MEM_NOALIAS
#endif
#if RECOMP_STK_FAST && RECOMP_GUEST_MEM_NOALIAS
typedef struct RECOMP_MAY_ALIAS { uint8_t  v; } recomp_stk_u8;
typedef struct RECOMP_MAY_ALIAS { int8_t   v; } recomp_stk_s8;
typedef struct RECOMP_MAY_ALIAS { uint16_t v; } recomp_stk_u16;
typedef struct RECOMP_MAY_ALIAS { int16_t  v; } recomp_stk_s16;
#define RECOMP_STK(T, addr) \
    (((T *)((uintptr_t)(uint32_t)(addr) + (uintptr_t)g_xbox_mem_offset))->v)
#define STK32(addr)  RECOMP_STK(recomp_gm_u32, addr)
#define STK16(addr)  RECOMP_STK(recomp_stk_u16, addr)
#define STK8(addr)   RECOMP_STK(recomp_stk_u8, addr)
#define STKS16(addr) RECOMP_STK(recomp_stk_s16, addr)
#define STKS8(addr)  RECOMP_STK(recomp_stk_s8, addr)
static inline uint64_t recomp_stk_ld64(uint32_t a)
{
    return (uint64_t)STK32(a) | ((uint64_t)STK32(a + 4u) << 32);
}
static inline void recomp_stk_st64(uint32_t a, uint64_t v)
{
    STK32(a) = (uint32_t)v;
    STK32(a + 4u) = (uint32_t)(v >> 32);
}
static inline float recomp_stk_ldf(uint32_t a)
{
    uint32_t w = STK32(a); float f; memcpy(&f, &w, 4); return f;
}
static inline void recomp_stk_stf(uint32_t a, float f)
{
    uint32_t w; memcpy(&w, &f, 4); STK32(a) = w;
}
static inline double recomp_stk_ldd(uint32_t a)
{
    uint64_t w = recomp_stk_ld64(a); double d; memcpy(&d, &w, 8); return d;
}
static inline void recomp_stk_std(uint32_t a, double d)
{
    uint64_t w; memcpy(&w, &d, 8); recomp_stk_st64(a, w);
}
#define STKS32(addr)        ((int32_t)STK32(addr))
#define STKS32_W(addr, v)   (STK32(addr) = (uint32_t)(int32_t)(v))
#define STKS64(addr)        ((int64_t)recomp_stk_ld64(addr))
#define STKS64_W(addr, v)   recomp_stk_st64((addr), (uint64_t)(int64_t)(v))
#define STKF(addr)          recomp_stk_ldf(addr)
#define STKF_W(addr, v)     recomp_stk_stf((addr), (float)(v))
#define STKD(addr)          recomp_stk_ldd(addr)
#define STKD_W(addr, v)     recomp_stk_std((addr), (double)(v))
#define STK_PUSH32(sp, val) do { uint32_t _pv = (uint32_t)(val); (sp) -= 4; STK32(sp) = _pv; } while (0)
#define STK_POP32(sp, dst)  do { uint32_t _pv = STK32(sp); (sp) += 4; (dst) = _pv; } while (0)
#define RECOMP_STK_FENCE()  __asm__ __volatile__("" ::: "memory")
#else
#define STK32(addr)         MEM32(addr)
#define STK16(addr)         MEM16(addr)
#define STK8(addr)          MEM8(addr)
#define STKS16(addr)        SMEM16(addr)
#define STKS8(addr)         SMEM8(addr)
#define STKS32(addr)        SMEM32(addr)
#define STKS32_W(addr, v)   (SMEM32(addr) = (v))
#define STKS64(addr)        SMEM64(addr)
#define STKS64_W(addr, v)   (SMEM64(addr) = (v))
#define STKF(addr)          MEMF(addr)
#define STKF_W(addr, v)     (MEMF(addr) = (v))
#define STKD(addr)          MEMD(addr)
#define STKD_W(addr, v)     (MEMD(addr) = (v))
#define STK_PUSH32(sp, val) PUSH32(sp, val)
#define STK_POP32(sp, dst)  POP32(sp, dst)
#define RECOMP_STK_FENCE()  ((void)0)
#endif
/* The XMM lane forms: MEM32 or STK32 words (XMM_MEM below). */
#define STK_XMM(addr)          recomp_stk_xmm(addr)
#define STK_XMM_STORE(addr, v) recomp_stk_xmm_store((addr), (v))

/* rep stos's fast path (tools/recomp/lifter.py _lift_rep_stos, XBA-38):
 * `count` elements of `size` bytes (1, 2 or 4) of `value` at the host
 * address of a forward fill the lifter has checked stays below the MMIO
 * range. One memset when every byte of the element is the same (zeroing, the
 * usual case), else a plain loop the compiler turns into wide stores. */
static inline void recomp_rep_fill(void *dst, uint32_t value, size_t count, unsigned size)
{
    uint8_t *d = (uint8_t *)dst;
    size_t i;
    if (size == 1 || (size == 2 && (uint8_t)value == (uint8_t)(value >> 8)) ||
        (size == 4 && value == (value & 0xFFu) * 0x01010101u)) {
        memset(d, (int)(value & 0xFFu), count * size);
    } else if (size == 2) {
        uint16_t v = (uint16_t)value;
        for (i = 0; i < count; i++) memcpy(d + 2 * i, &v, 2);
    } else {
        for (i = 0; i < count; i++) memcpy(d + 4 * i, &value, 4);
    }
}

/* FSAVE's protected-mode image. Only state represented by the double-stack
 * model is restored: CW, TOP, condition codes and eight registers.
 * Tags, exception bits and the instruction/data pointers are not modeled; the
 * image holds zeros there until the x87 environment is tracked. */
static inline void recomp_fnsave(uint32_t address, int short_env) {
    unsigned stride = short_env ? 2u : 4u;
    unsigned env = 7u * stride;
    unsigned i;
    for (i = 0; i < env; ++i) MEM8(address + i) = 0;
    MEM16(address) = g_fp_control_word;
    MEM16(address + stride) = (uint16_t)((g_fp_top << 11) | g_fp_cc);
    for (i = 0; i < 8; ++i) {
        uint64_t mant;
        uint16_t se = recomp_f80_store(g_fp_stack[(g_fp_top + i) & 7u], &mant);
        uint32_t slot = address + env + 10u * i;
        MEM32(slot) = (uint32_t)mant;
        MEM32(slot + 4) = (uint32_t)(mant >> 32);
        MEM16(slot + 8) = se;
    }
    g_fp_control_word = 0x037fu;
    g_fp_top = 0;
    g_fp_cc = 0;
    g_fp_cmp = 0;
}

static inline void recomp_frstor(uint32_t address, int short_env) {
    unsigned stride = short_env ? 2u : 4u;
    unsigned env = 7u * stride;
    unsigned i;
    uint16_t status = MEM16(address + stride);
    g_fp_control_word = MEM16(address);
    g_fp_top = (status >> 11) & 7u;
    g_fp_cc = status & 0x4700u;
    g_fp_cmp = (g_fp_cc & 0x0400u) ? 2 : (g_fp_cc & 0x4000u) ? 0
        : (g_fp_cc & 0x0100u) ? -1 : 1;
    for (i = 0; i < 8; ++i) {
        uint32_t slot = address + env + 10u * i;
        uint64_t mant = ((uint64_t)MEM32(slot + 4) << 32) | MEM32(slot);
        g_fp_stack[(g_fp_top + i) & 7u] = recomp_f80_load(mant, MEM16(slot + 8));
    }
}

/* FNINIT: the state FNSAVE leaves (control word 0x037F, TOP 0, no
 * condition codes); the registers keep their values, as their tags (not
 * modelled) would say empty. */
static inline void recomp_fninit(void) {
    g_fp_control_word = 0x037fu;
    g_fp_top = 0;
    g_fp_cc = 0;
    g_fp_cmp = 0;
}

/* FNSTENV / FLDENV: the environment at the head of the FSAVE image (28
 * bytes, or 14 with an operand-size prefix). Like FNSAVE's, the tag word
 * and the instruction and data pointers read 0. FNSTENV then masks every
 * x87 exception, as the CPU does; FLDENV takes CW, TOP and C0-C3 back. */
static inline void recomp_fnstenv(uint32_t address, int short_env) {
    unsigned stride = short_env ? 2u : 4u;
    unsigned i;
    for (i = 0; i < 7u * stride; ++i) MEM8(address + i) = 0;
    MEM16(address) = g_fp_control_word;
    MEM16(address + stride) = (uint16_t)((g_fp_top << 11) | g_fp_cc);
    g_fp_control_word |= 0x003fu;
}
static inline void recomp_fldenv(uint32_t address, int short_env) {
    unsigned stride = short_env ? 2u : 4u;
    uint16_t status = MEM16(address + stride);
    g_fp_control_word = MEM16(address);
    g_fp_top = (status >> 11) & 7u;
    g_fp_cc = status & 0x4700u;
    g_fp_cmp = (g_fp_cc & 0x0400u) ? 2 : (g_fp_cc & 0x4000u) ? 0
        : (g_fp_cc & 0x0100u) ? -1 : 1;
}

/* FXTRACT: returns the unbiased exponent (the new ST1) and stores the
 * significand, in [1, 2) with x's sign (the new ST0). A zero gives -inf and
 * the zero (divide-by-zero, masked); an infinity +inf and itself; a NaN
 * itself twice. */
static inline double recomp_fxtract(double x, double *significand) {
    int e;
    *significand = x;
    if (x != x) return x;
    if (x == 0.0) return -INFINITY;
    if (isinf(x)) return INFINITY;
    *significand = frexp(x, &e) * 2.0;
    return (double)(e - 1);
}

/* FBLD / FBSTP: an 18-digit packed BCD integer in 10 bytes, two digits a
 * byte from the least significant, the sign in bit 7 of byte 9. FBSTP rounds
 * under the guest RC bits; a value that does not fit (|x| >= 10^18, or not
 * finite) stores the packed-BCD indefinite (invalid, masked). */
static inline double recomp_fbld(uint32_t address) {
    double v = 0.0;
    int i;
    for (i = 8; i >= 0; --i) {
        uint8_t b = MEM8(address + (uint32_t)i);
        v = v * 100.0 + (double)((b >> 4) * 10 + (b & 15));
    }
    return (MEM8(address + 9) & 0x80u) ? -v : v;
}
static inline void recomp_fbstp(uint32_t address, double value, uint16_t control) {
    double r = recomp_frndint(value, control);
    uint64_t n;
    int i;
    if (!(fabs(r) < 1e18)) {
        for (i = 0; i < 7; ++i) MEM8(address + (uint32_t)i) = 0;
        MEM8(address + 7) = 0xC0u;
        MEM8(address + 8) = 0xFFu;
        MEM8(address + 9) = 0xFFu;
        return;
    }
    n = (uint64_t)fabs(r);
    for (i = 0; i < 9; ++i) {
        unsigned lo = (unsigned)(n % 10u), hi = (unsigned)(n / 10u % 10u);
        MEM8(address + (uint32_t)i) = (uint8_t)((hi << 4) | lo);
        n /= 100u;
    }
    MEM8(address + 9) = signbit(r) ? 0x80u : 0u;
}

/* FXSAVE / FXRSTOR: the 512-byte image (Intel SDM vol. 1, 10.5.1). FCW,
 * FSW, MXCSR, ST0-ST7 (16-byte slots, stack order) and XMM0-XMM7 are kept;
 * the abridged tag byte reads all valid (0xFF) as FNSAVE's tag word does,
 * the pointers and MXCSR_MASK read 0 (a Pentium III's), and the reserved
 * tail is left alone. The mm registers are not aliased onto the x87 stack
 * here, so an image saved after MMX code holds the x87 values. */
static inline void recomp_fxsave(uint32_t address) {
    unsigned i;
    for (i = 0; i < 32u; ++i) MEM8(address + i) = 0;
    MEM16(address) = g_fp_control_word;
    MEM16(address + 2) = (uint16_t)((g_fp_top << 11) | g_fp_cc);
    MEM8(address + 4) = 0xFFu;
    MEM32(address + 24) = g_mxcsr;
    for (i = 0; i < 8; ++i) {
        uint64_t mant;
        uint16_t se = recomp_f80_store(g_fp_stack[(g_fp_top + i) & 7u], &mant);
        uint32_t slot = address + 32u + 16u * i;
        MEM32(slot) = (uint32_t)mant;
        MEM32(slot + 4) = (uint32_t)(mant >> 32);
        MEM16(slot + 8) = se;
        MEM16(slot + 10) = 0; MEM32(slot + 12) = 0;
    }
    {
        const RecompXmm *x[8] = { &g_xmm0, &g_xmm1, &g_xmm2, &g_xmm3,
                                  &g_xmm4, &g_xmm5, &g_xmm6, &g_xmm7 };
        for (i = 0; i < 8; ++i) {
            unsigned k;
            for (k = 0; k < 4; ++k)
                MEM32(address + 160u + 16u * i + 4u * k) = x[i]->u[k];
        }
    }
}
static inline void recomp_fxrstor(uint32_t address) {
    unsigned i;
    uint16_t status = MEM16(address + 2);
    g_fp_control_word = MEM16(address);
    g_fp_top = (status >> 11) & 7u;
    g_fp_cc = status & 0x4700u;
    g_fp_cmp = (g_fp_cc & 0x0400u) ? 2 : (g_fp_cc & 0x4000u) ? 0
        : (g_fp_cc & 0x0100u) ? -1 : 1;
    g_mxcsr = MEM32(address + 24);
    for (i = 0; i < 8; ++i) {
        uint32_t slot = address + 32u + 16u * i;
        uint64_t mant = ((uint64_t)MEM32(slot + 4) << 32) | MEM32(slot);
        g_fp_stack[(g_fp_top + i) & 7u] = recomp_f80_load(mant, MEM16(slot + 8));
    }
    {
        RecompXmm *x[8] = { &g_xmm0, &g_xmm1, &g_xmm2, &g_xmm3,
                            &g_xmm4, &g_xmm5, &g_xmm6, &g_xmm7 };
        for (i = 0; i < 8; ++i) {
            unsigned k;
            for (k = 0; k < 4; ++k)
                x[i]->u[k] = MEM32(address + 160u + 16u * i + 4u * k);
        }
    }
}

/* ================================================================
 * SSE / XMM register state
 *
 * XMM is 128 bits of architectural state, not a scalar float. Modelling
 * it as a `float` made movaps/movups transfer 4 of 16 bytes and silently
 * drop the upper three lanes, and left the packed arithmetic with no
 * representation at all.
 *
 * The registers are global for the same reason the volatile GPRs are:
 * one guest routine can lift to several C functions, so a value produced
 * in one body and read in the next has to outlive the body that wrote it.
 * A function-local declaration would also shadow these, and the local
 * starts zeroed -- a returned float would silently read as 0.0.
 *
 * On x86-64 the packed helpers are SSE intrinsics -- each is one
 * instruction, and Black's XMV YCbCr->RGB blit is addps/mulps/shufps
 * almost end to end -- with tests/xmm_helpers pinning the whole set,
 * lane for lane and bit for bit, against the scalar reference that
 * stays below for every other host. The guest semantics the scalar
 * forms spell out (MINPS returning src on unordered, CMPNEQPS being
 * the unordered form) are exactly the hardware's, so the intrinsic
 * forms read the same.
 * ================================================================ */



/* -- construction -- */

static inline RecompXmm XMM_ZERO(void) {
    RecompXmm r; r.q[0] = 0; r.q[1] = 0; return r;
}

/** movss from memory: lane 0 set, upper lanes zeroed. */
static inline RecompXmm XMM_SCALAR(float v) {
    RecompXmm r = XMM_ZERO(); r.f[0] = v; return r;
}

/** movsd from memory: low double set, high double zeroed. */
static inline RecompXmm XMM_SCALAR_DOUBLE(double v) {
    RecompXmm r = XMM_ZERO(); r.d[0] = v; return r;
}

/** movd: 32 raw bits into lane 0, upper lanes zeroed. */
static inline RecompXmm XMM_SCALAR_BITS(uint32_t bits) {
    RecompXmm r = XMM_ZERO(); r.u[0] = bits; return r;
}

/* -- guest memory --
 * Addresses are guest VAs, so they go through MEM32 like every other
 * access. Done lane-wise, which is also unaligned-safe for movups. */

static inline RecompXmm XMM_MEM(uint32_t addr) {
    RecompXmm r;
    r.u[0] = MEM32(addr);      r.u[1] = MEM32(addr + 4);
    r.u[2] = MEM32(addr + 8);  r.u[3] = MEM32(addr + 12);
    return r;
}

static inline void XMM_STORE(uint32_t addr, RecompXmm v) {
    MEM32(addr)      = v.u[0]; MEM32(addr + 4)  = v.u[1];
    MEM32(addr + 8)  = v.u[2]; MEM32(addr + 12) = v.u[3];
}

/* The same on a stack slot of a function the lifter proved keeps its stack to
 * itself (XBA-307, STK32 above). */
static inline RecompXmm recomp_stk_xmm(uint32_t addr) {
    RecompXmm r;
    r.u[0] = STK32(addr);      r.u[1] = STK32(addr + 4);
    r.u[2] = STK32(addr + 8);  r.u[3] = STK32(addr + 12);
    return r;
}

static inline void recomp_stk_xmm_store(uint32_t addr, RecompXmm v) {
    STK32(addr)      = v.u[0]; STK32(addr + 4)  = v.u[1];
    STK32(addr + 8)  = v.u[2]; STK32(addr + 12) = v.u[3];
}

/* movlps/movhps move 8 bytes into or out of one half, leaving the
 * other half alone. */
#define XMM_LOAD_LOW(dst, addr)   recomp_xmm_load_half(&(dst), (addr), 0)
#define XMM_LOAD_HIGH(dst, addr)  recomp_xmm_load_half(&(dst), (addr), 1)
#define XMM_STORE_LOW(addr, src)  recomp_xmm_store_half((addr), (src), 0)
#define XMM_STORE_HIGH(addr, src) recomp_xmm_store_half((addr), (src), 1)

static inline void recomp_xmm_load_half(RecompXmm *dst, uint32_t addr,
                                        int high) {
    dst->u[high * 2]     = MEM32(addr);
    dst->u[high * 2 + 1] = MEM32(addr + 4);
}

static inline void recomp_xmm_store_half(uint32_t addr, RecompXmm src,
                                         int high) {
    MEM32(addr)     = src.u[high * 2];
    MEM32(addr + 4) = src.u[high * 2 + 1];
}

/** movlhps: dst high = src low. */
static inline RecompXmm XMM_MOVE_LOW_TO_HIGH(RecompXmm a, RecompXmm b) {
    RecompXmm r; r.q[0] = a.q[0]; r.q[1] = b.q[0]; return r;
}

/** movhlps: dst low = src high. */
static inline RecompXmm XMM_MOVE_HIGH_TO_LOW(RecompXmm a, RecompXmm b) {
    RecompXmm r; r.q[0] = b.q[1]; r.q[1] = a.q[1]; return r;
}

/* -- packed arithmetic -------------------------------------------
 *
 * x86-64: each helper below is one instruction over the register's
 * 128 bits, carried in and out whole (MOVUPS, through
 * _mm_loadu_ps/_mm_storeu_ps -- RecompXmm carries no alignment
 * guarantee, so the unaligned forms are the honest ones). Nothing in
 * this set preserves upper lanes; the one exception in the family,
 * cvtpi2ps further down, builds its own register. The XMV decoder's
 * YCbCr->RGB blit is addps/mulps/shufps almost end to end, and a
 * lane-at-a-time loop behind a function call paid four times the
 * arithmetic for it.
 *
 * The semantics carried over exactly:
 *  - MINPS/MAXPS return the second operand when the lanes are
 *    unordered or equal, which is the same tie-break the scalar
 *    ternary had -- not a C fminf/fmaxf.
 *  - the compare masks are the hardware predicates: EQ/LT/LE ordered
 *    (false when either lane is NaN), NEQ/NLT/NLE unordered (true
 *    when either lane is NaN).
 *  - RCPPS/RSQRTPS and the packed conversions are the same datapath
 *    as their scalar forms; tests/xmm_helpers pins every helper
 *    against an independent scalar reference over NaN, infinity and
 *    denormal lanes, which is where the predicates' unordered
 *    behaviour actually shows up.
 * XMM_SHUFFLE stays scalar below: SHUFPS takes a compile-time
 * immediate, MSVC rejects _mm_shuffle_ps with a variable one, and the
 * lifter's literal lands here through a function parameter -- the
 * same reason PSHUFW kept its lane loop. */
/* MINSS/MAXSS, MINSD/MAXSD: the second operand when the two are equal or
 * unordered, which is what the C says. clang on arm64 does not keep to it when
 * it can see that operand is zero (a register just xorps'd): it makes
 * fminnm/fmaxnm of it, -0 for min(-0, +0) and a NaN for a signalling one. The
 * operand is hidden from it there; no instruction added. */
#if defined(__aarch64__) && defined(__GNUC__)
#define RECOMP_SSE_SECOND(b) __asm__("" : "+w"(b))
#else
#define RECOMP_SSE_SECOND(b) ((void)0)
#endif
static inline float recomp_minss(float a, float b) { RECOMP_SSE_SECOND(b); return a < b ? a : b; }
static inline float recomp_maxss(float a, float b) { RECOMP_SSE_SECOND(b); return a > b ? a : b; }
static inline double recomp_minsd(double a, double b) { RECOMP_SSE_SECOND(b); return a < b ? a : b; }
static inline double recomp_maxsd(double a, double b) { RECOMP_SSE_SECOND(b); return a > b ? a : b; }

/* These instructions deliberately approximate and treat denormals as zero.
 * Exact division changes Newton refinement and zero-mask idioms. Kept out
 * of the branch below: the scalar .ss forms are lifter output in their own
 * right (rcpss/rsqrtss write one lane), and the packed helpers test the
 * packed forms against exactly these. */
static inline float recomp_rcpss(float x) {
#if defined(_M_IX86) || defined(_M_X64) || defined(__i386__) || defined(__x86_64__)
    return _mm_cvtss_f32(_mm_rcp_ss(_mm_set_ss(x)));
#else
    return 1.0f / (fpclassify(x) == FP_SUBNORMAL ? copysignf(0.0f, x) : x);
#endif
}
static inline float recomp_rsqrtss(float x) {
#if defined(_M_IX86) || defined(_M_X64) || defined(__i386__) || defined(__x86_64__)
    return _mm_cvtss_f32(_mm_rsqrt_ss(_mm_set_ss(x)));
#else
    return 1.0f / sqrtf(fpclassify(x) == FP_SUBNORMAL ? copysignf(0.0f, x) : x);
#endif
}

/* The full SSE compare predicate set, by CMPPS/CMPSS immediate:
 * 0 EQ, 1 LT, 2 LE, 3 UNORD, 4 NEQ, 5 NLT, 6 NLE, 7 ORD. The N forms are
 * the negations, so they are true when either side is NaN. The lifter
 * emits this directly for the scalar .ss compares (one lane, one call),
 * so it lives on every host; with a literal predicate at the call site
 * the switch folds to a comiss+setcc. */
static inline int recomp_cmp_pred(float a, float b, int p) {
    switch (p & 7) {
    case 0:  return a == b;
    case 1:  return a < b;
    case 2:  return a <= b;
    case 3:  return a != a || b != b;
    case 4:  return !(a == b);
    case 5:  return !(a < b);
    case 6:  return !(a <= b);
    default: return !(a != a || b != b);
    }
}

#if defined(_M_X64) || defined(__x86_64__)

static inline RecompXmm RECOMP_XM_FROM128(__m128 x) {
    RecompXmm r; _mm_storeu_ps(r.f, x); return r;
}
static inline RecompXmm RECOMP_XM_FROMI128(__m128i x) {
    RecompXmm r; _mm_storeu_si128((__m128i *)r.u, x); return r;
}
#define RECOMP_XM_A(a) (_mm_loadu_ps((a).f))
#define RECOMP_XM_B(b) (_mm_loadu_ps((b).f))

#define RECOMP_XMM_INTRIN2(NAME, INTRIN)                                \
    static inline RecompXmm NAME(RecompXmm a, RecompXmm b) {            \
        return RECOMP_XM_FROM128(INTRIN(RECOMP_XM_A(a), RECOMP_XM_B(b))); \
    }

/* The unary forms keep the two-operand signature the lifter emits; the
 * first argument is ignored, as it was in the scalar lane loops. */
#define RECOMP_XMM_INTRIN1(NAME, INTRIN)                                \
    static inline RecompXmm NAME(RecompXmm a, RecompXmm b) {            \
        (void)a;                                                        \
        return RECOMP_XM_FROM128(INTRIN(RECOMP_XM_B(b)));               \
    }

RECOMP_XMM_INTRIN2(XMM_ADD, _mm_add_ps)
RECOMP_XMM_INTRIN2(XMM_SUB, _mm_sub_ps)
RECOMP_XMM_INTRIN2(XMM_MUL, _mm_mul_ps)
RECOMP_XMM_INTRIN2(XMM_DIV, _mm_div_ps)
/* MINPS/MAXPS return the second operand when the lanes are unordered or
 * equal -- that is the hardware's tie-break, not a C fmin/fmax. */
RECOMP_XMM_INTRIN2(XMM_MIN, _mm_min_ps)
RECOMP_XMM_INTRIN2(XMM_MAX, _mm_max_ps)

RECOMP_XMM_INTRIN2(XMM_AND,  _mm_and_ps)
RECOMP_XMM_INTRIN2(XMM_OR,   _mm_or_ps)
RECOMP_XMM_INTRIN2(XMM_XOR,  _mm_xor_ps)
/* ANDNPS is ~dst & src, not dst & ~src. */
RECOMP_XMM_INTRIN2(XMM_ANDN, _mm_andnot_ps)

/* Compares produce an all-ones or all-zero mask per lane, and the
 * compare intrinsics return exactly that mask vector. EQ/LT/LE are the
 * ordered forms (false when either lane is NaN); NEQ is the unordered
 * form, so it is true when a lane is NaN. */
RECOMP_XMM_INTRIN2(XMM_CMP_EQ,  _mm_cmpeq_ps)
RECOMP_XMM_INTRIN2(XMM_CMP_LT,  _mm_cmplt_ps)
RECOMP_XMM_INTRIN2(XMM_CMP_LE,  _mm_cmple_ps)
RECOMP_XMM_INTRIN2(XMM_CMP_NEQ, _mm_cmpneq_ps)

/* The full SSE compare predicate set, by CMPPS/CMPSS immediate:
 * 0 EQ, 1 LT, 2 LE, 3 UNORD, 4 NEQ, 5 NLT, 6 NLE, 7 ORD. The N forms are
 * the negations, so they are true when either side is NaN. The lifter
 * writes the immediate as a literal, but through this parameter MSVC
 * will not accept it as an intrinsic immediate -- hence the switch,
 * one named (SSE, not VEX) predicate per case. */
static inline RecompXmm XMM_CMP_PRED(RecompXmm a, RecompXmm b, int p) {
    __m128 m;
    switch (p & 7) {
    case 0:  m = _mm_cmpeq_ps(RECOMP_XM_A(a), RECOMP_XM_B(b)); break;
    case 1:  m = _mm_cmplt_ps(RECOMP_XM_A(a), RECOMP_XM_B(b)); break;
    case 2:  m = _mm_cmple_ps(RECOMP_XM_A(a), RECOMP_XM_B(b)); break;
    case 3:  m = _mm_cmpunord_ps(RECOMP_XM_A(a), RECOMP_XM_B(b)); break;
    case 4:  m = _mm_cmpneq_ps(RECOMP_XM_A(a), RECOMP_XM_B(b)); break;
    case 5:  m = _mm_cmpnlt_ps(RECOMP_XM_A(a), RECOMP_XM_B(b)); break;
    case 6:  m = _mm_cmpnle_ps(RECOMP_XM_A(a), RECOMP_XM_B(b)); break;
    default: m = _mm_cmpord_ps(RECOMP_XM_A(a), RECOMP_XM_B(b)); break;
    }
    return RECOMP_XM_FROM128(m);
}
/* Packed unary ops; the first argument is unused, as for the binary forms. */
RECOMP_XMM_INTRIN1(XMM_SQRT,  _mm_sqrt_ps)
RECOMP_XMM_INTRIN1(XMM_RSQRT, _mm_rsqrt_ps)
RECOMP_XMM_INTRIN1(XMM_RCP,   _mm_rcp_ps)

/** movmskps: the four lane sign bits, packed into the low nibble. */
static inline uint32_t XMM_MOVEMASK(RecompXmm a) {
    return (uint32_t)_mm_movemask_ps(RECOMP_XM_A(a));
}

/** unpcklps / unpckhps: interleave the low or high halves. */
RECOMP_XMM_INTRIN2(XMM_UNPACK_LOW,  _mm_unpacklo_ps)
RECOMP_XMM_INTRIN2(XMM_UNPACK_HIGH, _mm_unpackhi_ps)

#elif defined(__aarch64__) && defined(__ARM_NEON) && !defined(RECOMP_XMM_NO_NEON)

/* arm64 (XBA-238): the same set on Advanced SIMD. The scalar lane loops
 * below compiled to a vector of 64-bit pairs split and rejoined around
 * every float op (clang and gcc both: the union is passed as two x
 * registers), several instructions per mulps. Each helper here is the
 * per-lane IEEE operation the loop spells out, so the results are the
 * loop's on the same core, bit for bit (tests/xmm_helpers compares them
 * on arm64): add/sub/mul/div/sqrt are the scalar instructions' vector
 * forms under the same FPCR, MINPS/MAXPS keep the second operand when
 * unordered or equal (a compare and a select, not fmin/fmax), EQ/LT/LE
 * are the ordered compares and NEQ their negation. RCP/RSQRT, the
 * predicate switch and movmskps stay as the loops. RECOMP_XMM_NO_NEON
 * builds the loops instead. */
#include <arm_neon.h>
#define RECOMP_XMM_NEON 1

static inline float32x4_t recomp_xn_f(RecompXmm a) { return vld1q_f32(a.f); }
static inline uint32x4_t  recomp_xn_u(RecompXmm a) { return vld1q_u32(a.u); }
static inline RecompXmm recomp_xn_from_f(float32x4_t v) {
    RecompXmm r; vst1q_f32(r.f, v); return r;
}
static inline RecompXmm recomp_xn_from_u(uint32x4_t v) {
    RecompXmm r; vst1q_u32(r.u, v); return r;
}
#define RECOMP_XMM_NEON_F(NAME, EXPR)                                     \
    static inline RecompXmm NAME(RecompXmm a, RecompXmm b) {              \
        float32x4_t x = recomp_xn_f(a), y = recomp_xn_f(b);               \
        (void)x; (void)y;                                                 \
        return recomp_xn_from_f(EXPR);                                    \
    }
#define RECOMP_XMM_NEON_U(NAME, EXPR)                                     \
    static inline RecompXmm NAME(RecompXmm a, RecompXmm b) {              \
        float32x4_t x = recomp_xn_f(a), y = recomp_xn_f(b);               \
        uint32x4_t ux = recomp_xn_u(a), uy = recomp_xn_u(b);              \
        (void)x; (void)y; (void)ux; (void)uy;                             \
        return recomp_xn_from_u(EXPR);                                    \
    }

RECOMP_XMM_NEON_F(XMM_ADD, vaddq_f32(x, y))
RECOMP_XMM_NEON_F(XMM_SUB, vsubq_f32(x, y))
RECOMP_XMM_NEON_F(XMM_MUL, vmulq_f32(x, y))
RECOMP_XMM_NEON_F(XMM_DIV, vdivq_f32(x, y))
/* The compare's mask, hidden from the optimiser: with a constant operand
 * (minps against a register just zeroed by xorps) clang turns the compare
 * and select into fminnm/fmaxnm, which gives -0 for min(-0, +0) and a NaN
 * for a signalling one, where the x86 gives its second operand. No
 * instruction added. */
static inline uint32x4_t recomp_xn_mask(uint32x4_t m) {
#if defined(__GNUC__)
    __asm__("" : "+w"(m));
#endif
    return m;
}
RECOMP_XMM_NEON_F(XMM_MIN, vbslq_f32(recomp_xn_mask(vcltq_f32(x, y)), x, y))
RECOMP_XMM_NEON_F(XMM_MAX, vbslq_f32(recomp_xn_mask(vcgtq_f32(x, y)), x, y))

RECOMP_XMM_NEON_U(XMM_AND,  vandq_u32(ux, uy))
RECOMP_XMM_NEON_U(XMM_OR,   vorrq_u32(ux, uy))
RECOMP_XMM_NEON_U(XMM_XOR,  veorq_u32(ux, uy))
/* ANDNPS is ~dst & src: bic is first & ~second. */
RECOMP_XMM_NEON_U(XMM_ANDN, vbicq_u32(uy, ux))

RECOMP_XMM_NEON_U(XMM_CMP_EQ,  vceqq_f32(x, y))
RECOMP_XMM_NEON_U(XMM_CMP_LT,  vcltq_f32(x, y))
RECOMP_XMM_NEON_U(XMM_CMP_LE,  vcleq_f32(x, y))
RECOMP_XMM_NEON_U(XMM_CMP_NEQ, vmvnq_u32(vceqq_f32(x, y)))

static inline RecompXmm XMM_CMP_PRED(RecompXmm a, RecompXmm b, int p) {
    RecompXmm r; int i;
    for (i = 0; i < 4; ++i)
        r.u[i] = recomp_cmp_pred(a.f[i], b.f[i], p) ? 0xFFFFFFFFu : 0u;
    return r;
}
/* Packed unary ops; the first argument is unused, as for the binary forms. */
RECOMP_XMM_NEON_F(XMM_SQRT, vsqrtq_f32(y))
static inline RecompXmm XMM_RSQRT(RecompXmm a, RecompXmm b) {
    RecompXmm r; int i; (void)a;
    for (i = 0; i < 4; ++i) r.f[i] = recomp_rsqrtss(b.f[i]);
    return r;
}
static inline RecompXmm XMM_RCP(RecompXmm a, RecompXmm b) {
    RecompXmm r; int i; (void)a;
    for (i = 0; i < 4; ++i) r.f[i] = recomp_rcpss(b.f[i]);
    return r;
}

/** movmskps: the four lane sign bits, packed into the low nibble. */
static inline uint32_t XMM_MOVEMASK(RecompXmm a) {
    return ((a.u[0] >> 31) & 1u) | (((a.u[1] >> 31) & 1u) << 1)
         | (((a.u[2] >> 31) & 1u) << 2) | (((a.u[3] >> 31) & 1u) << 3);
}

/** unpcklps / unpckhps: interleave the low or high halves (raw bits). */
RECOMP_XMM_NEON_U(XMM_UNPACK_LOW,  vzip1q_u32(ux, uy))
RECOMP_XMM_NEON_U(XMM_UNPACK_HIGH, vzip2q_u32(ux, uy))

#else /* arm64 Advanced SIMD */

#define RECOMP_XMM_LANEWISE(name, expr)                                   \
    static inline RecompXmm name(RecompXmm a, RecompXmm b) {              \
        RecompXmm r; int i;                                               \
        for (i = 0; i < 4; ++i) { (void)a; (void)b; r.f[i] = (expr); }    \
        return r;                                                         \
    }

RECOMP_XMM_LANEWISE(XMM_ADD, a.f[i] + b.f[i])
RECOMP_XMM_LANEWISE(XMM_SUB, a.f[i] - b.f[i])
RECOMP_XMM_LANEWISE(XMM_MUL, a.f[i] * b.f[i])
RECOMP_XMM_LANEWISE(XMM_DIV, a.f[i] / b.f[i])
/* MINPS/MAXPS return the second operand when the lanes are unordered or
 * equal -- that is the hardware's tie-break, not a C fmin/fmax. */
RECOMP_XMM_LANEWISE(XMM_MIN, (a.f[i] < b.f[i]) ? a.f[i] : b.f[i])
RECOMP_XMM_LANEWISE(XMM_MAX, (a.f[i] > b.f[i]) ? a.f[i] : b.f[i])

#define RECOMP_XMM_BITWISE(name, expr)                                    \
    static inline RecompXmm name(RecompXmm a, RecompXmm b) {              \
        RecompXmm r; int i;                                               \
        for (i = 0; i < 4; ++i) { (void)a; (void)b; r.u[i] = (expr); }    \
        return r;                                                         \
    }

RECOMP_XMM_BITWISE(XMM_AND,  a.u[i] & b.u[i])
RECOMP_XMM_BITWISE(XMM_OR,   a.u[i] | b.u[i])
RECOMP_XMM_BITWISE(XMM_XOR,  a.u[i] ^ b.u[i])
/* ANDNPS is ~dst & src, not dst & ~src. */
RECOMP_XMM_BITWISE(XMM_ANDN, (~a.u[i]) & b.u[i])

/* Compares produce an all-ones or all-zero mask per lane. EQ/LT/LE are
 * the ordered forms (false when either lane is NaN); NEQ is the
 * unordered form, so it is true when a lane is NaN. */
RECOMP_XMM_BITWISE(XMM_CMP_EQ,  (a.f[i] == b.f[i]) ? 0xFFFFFFFFu : 0u)
RECOMP_XMM_BITWISE(XMM_CMP_LT,  (a.f[i] <  b.f[i]) ? 0xFFFFFFFFu : 0u)
RECOMP_XMM_BITWISE(XMM_CMP_LE,  (a.f[i] <= b.f[i]) ? 0xFFFFFFFFu : 0u)
RECOMP_XMM_BITWISE(XMM_CMP_NEQ, (a.f[i] == b.f[i]) ? 0u : 0xFFFFFFFFu)

/* The full SSE compare predicate set, by CMPPS/CMPSS immediate:
 * 0 EQ, 1 LT, 2 LE, 3 UNORD, 4 NEQ, 5 NLT, 6 NLE, 7 ORD. The N forms are
 * the negations, so they are true when either side is NaN. recomp_cmp_pred,
 * shared above, is this table. */
static inline RecompXmm XMM_CMP_PRED(RecompXmm a, RecompXmm b, int p) {
    RecompXmm r; int i;
    for (i = 0; i < 4; ++i)
        r.u[i] = recomp_cmp_pred(a.f[i], b.f[i], p) ? 0xFFFFFFFFu : 0u;
    return r;
}
/* Packed unary ops; the first argument is unused, as for the binary forms. */
RECOMP_XMM_LANEWISE(XMM_SQRT,  sqrtf(b.f[i]))
RECOMP_XMM_LANEWISE(XMM_RSQRT, recomp_rsqrtss(b.f[i]))
RECOMP_XMM_LANEWISE(XMM_RCP, recomp_rcpss(b.f[i]))

/** movmskps: the four lane sign bits, packed into the low nibble. */
static inline uint32_t XMM_MOVEMASK(RecompXmm a) {
    return ((a.u[0] >> 31) & 1u) | (((a.u[1] >> 31) & 1u) << 1)
         | (((a.u[2] >> 31) & 1u) << 2) | (((a.u[3] >> 31) & 1u) << 3);
}

/** unpcklps / unpckhps: interleave the low or high halves. */
static inline RecompXmm XMM_UNPACK_LOW(RecompXmm a, RecompXmm b) {
    RecompXmm r;
    r.u[0] = a.u[0]; r.u[1] = b.u[0]; r.u[2] = a.u[1]; r.u[3] = b.u[1];
    return r;
}

static inline RecompXmm XMM_UNPACK_HIGH(RecompXmm a, RecompXmm b) {
    RecompXmm r;
    r.u[0] = a.u[2]; r.u[1] = b.u[2]; r.u[2] = a.u[3]; r.u[3] = b.u[3];
    return r;
}

#endif /* x86-64 XMM intrinsics */

/** shufps: lanes 0-1 selected out of `a`, lanes 2-3 out of `b`. Scalar on
 * every host: the immediate selects a lane index per output lane, MSVC
 * takes _mm_shuffle_ps only with a compile-time constant, and the lifter's
 * literal reaches this through a parameter. At real call sites the
 * compiler inlines the literal and folds the loop to the same moves the
 * instruction would make. */
static inline RecompXmm XMM_SHUFFLE(RecompXmm a, RecompXmm b, uint32_t imm) {
    RecompXmm r;
    r.u[0] = a.u[(imm >> 0) & 3u]; r.u[1] = a.u[(imm >> 2) & 3u];
    r.u[2] = b.u[(imm >> 4) & 3u]; r.u[3] = b.u[(imm >> 6) & 3u];
    return r;
}

/* ================================================================
 * Flag computation helpers
 *
 * These macros compute x86 flags for conditional branches.
 * Used by the lifter's pattern-matching output:
 *   cmp a, b; jcc target  ->  if (COND(a, b)) goto target;
 * ================================================================ */

/* Unsigned comparison conditions (from CMP a, b -> a - b) */
#define CMP_EQ(a, b)  ((uint32_t)(a) == (uint32_t)(b))
#define CMP_NE(a, b)  ((uint32_t)(a) != (uint32_t)(b))
#define CMP_B(a, b)   ((uint32_t)(a) <  (uint32_t)(b))   /* below (CF=1) */
#define CMP_AE(a, b)  ((uint32_t)(a) >= (uint32_t)(b))   /* above or equal */
#define CMP_BE(a, b)  ((uint32_t)(a) <= (uint32_t)(b))   /* below or equal */
#define CMP_A(a, b)   ((uint32_t)(a) >  (uint32_t)(b))   /* above */

/* Signed comparison conditions */
/* x86 evaluates the signed conditions at the operand width, not at 32 bits.
   The generated code passes LO8/HI8/LO16 sub-register reads straight in, and
   those zero-extend, so recover the width and sign-extend before comparing. */
#define RECOMP_FLAG_WIDTH(a, b) (sizeof(a) < sizeof(b) ? sizeof(a) : sizeof(b))
#define RECOMP_SIGNED(value, width) \
    ((width) == 1u ? (int32_t)(int8_t)(uint8_t)(uint32_t)(value) \
     : (width) == 2u ? (int32_t)(int16_t)(uint16_t)(uint32_t)(value) \
     : (int32_t)(uint32_t)(value))
#define CMP_L(a, b)   (RECOMP_SIGNED(a, RECOMP_FLAG_WIDTH(a, b)) <  \
                       RECOMP_SIGNED(b, RECOMP_FLAG_WIDTH(a, b)))  /* less */
#define CMP_GE(a, b)  (RECOMP_SIGNED(a, RECOMP_FLAG_WIDTH(a, b)) >= \
                       RECOMP_SIGNED(b, RECOMP_FLAG_WIDTH(a, b)))  /* >= */
#define CMP_LE(a, b)  (RECOMP_SIGNED(a, RECOMP_FLAG_WIDTH(a, b)) <= \
                       RECOMP_SIGNED(b, RECOMP_FLAG_WIDTH(a, b)))  /* <= */
#define CMP_G(a, b)   (RECOMP_SIGNED(a, RECOMP_FLAG_WIDTH(a, b)) >  \
                       RECOMP_SIGNED(b, RECOMP_FLAG_WIDTH(a, b)))  /* > */

/* TEST-based conditions (AND without storing result) */
#define TEST_Z(a, b)  (((uint32_t)(a) & (uint32_t)(b)) == 0)  /* ZF=1 */
#define TEST_NZ(a, b) (((uint32_t)(a) & (uint32_t)(b)) != 0)  /* ZF=0 */
#define TEST_S(a, b)  (RECOMP_SIGNED((uint32_t)(a) & (uint32_t)(b), \
                                     RECOMP_FLAG_WIDTH(a, b)) < 0)  /* SF=1 */

/* ================================================================
 * Arithmetic with carry/overflow detection
 * ================================================================ */

/** Add with carry flag. Returns result, sets *cf. */
static inline uint32_t ADD32_CF(uint32_t a, uint32_t b, int *cf) {
    uint32_t r = a + b;
    *cf = (r < a);
    return r;
}

/** Sub with carry (borrow) flag. Returns result, sets *cf. */
static inline uint32_t SUB32_CF(uint32_t a, uint32_t b, int *cf) {
    *cf = (a < b);
    return a - b;
}

/* ================================================================
 * Rotation / shift helpers
 * ================================================================ */

/* x86 masks the rotate count to 5 bits, and THEN the rotate is modulo the
 * operand's own width -- so `rol al, 16` is a rotate by zero and `rol ax, 31`
 * is a rotate by 15. A narrow rotate performed at 32 bits is not a rotate at
 * all: the bits that should wrap around at bit 7 or 15 land above the operand
 * and are discarded by the store, which turns `ror al, 2` on 0x01 into 0x00
 * where x86 gives 0x40.
 *
 * The zero case is separated out because `val >> (32 - 0)` is a shift of a
 * uint32_t by 32, which is undefined behaviour -- it happened to survive
 * because x86 masks shift counts to 5 bits and gives back `val`, but the
 * compiler is under no obligation to agree, least of all at -O2. */
static inline uint32_t ROL32(uint32_t val, int n) {
    n &= 31;
    return n ? ((val << n) | (val >> (32 - n))) : val;
}

static inline uint32_t ROR32(uint32_t val, int n) {
    n &= 31;
    return n ? ((val >> n) | (val << (32 - n))) : val;
}

/* rcl/rcr: rotate through the carry flag.
 *
 * The carry is a bit sitting one place above the operand's top bit, so the
 * rotation is over width+1 bits. That is also why a count is reduced modulo
 * width+1 for the 8- and 16-bit forms rather than modulo the width: a byte
 * rotates through nine positions, not eight. The 32-bit form takes the count
 * masked to five bits and no further, which is already inside 33.
 *
 * `cf` carries in and out.
 */
static inline uint32_t RC_ROT(uint32_t val, unsigned n, int *cf,
                              unsigned width, int left) {
    unsigned mod = width + 1u;
    uint64_t mask = (width >= 32u) ? 0xFFFFFFFFull
                                   : ((((uint64_t)1 << width) - 1u));
    uint64_t x = (((uint64_t)(*cf & 1)) << width) | ((uint64_t)val & mask);

    n &= 31u;
    if (width < 32u)
        n %= mod;
    if (n) {
        uint64_t full = (((uint64_t)1 << mod) - 1u);
        x = left ? ((x << n) | (x >> (mod - n)))
                 : ((x >> n) | (x << (mod - n)));
        x &= full;
    }
    *cf = (int)((x >> width) & 1);
    return (uint32_t)(x & mask);
}

static inline uint8_t ROL8(uint8_t val, int n) {
    n = (n & 31) % 8;
    return n ? (uint8_t)((val << n) | (val >> (8 - n))) : val;
}

static inline uint8_t ROR8(uint8_t val, int n) {
    n = (n & 31) % 8;
    return n ? (uint8_t)((val >> n) | (val << (8 - n))) : val;
}

static inline uint16_t ROL16(uint16_t val, int n) {
    n = (n & 31) % 16;
    return n ? (uint16_t)((val << n) | (val >> (16 - n))) : val;
}

static inline uint16_t ROR16(uint16_t val, int n) {
    n = (n & 31) % 16;
    return n ? (uint16_t)((val >> n) | (val << (16 - n))) : val;
}

/* ================================================================
 * Sign/zero extension
 * ================================================================ */

#define ZX8(v)   ((uint32_t)(uint8_t)(v))
#define ZX16(v)  ((uint32_t)(uint16_t)(v))
#define SX8(v)   ((uint32_t)(int32_t)(int8_t)(v))
#define SX16(v)  ((uint32_t)(int32_t)(int16_t)(v))

/* ================================================================
 * Byte/word register access
 *
 * These macros extract or set partial registers, matching x86
 * behavior where writing AL doesn't affect bits 8-31 of EAX.
 * ================================================================ */

/** Extract low byte (al, bl, cl, dl). */
#define LO8(r)  ((uint8_t)((r) & 0xFF))
/** Extract high byte of low word (ah, bh, ch, dh). */
#define HI8(r)  ((uint8_t)(((r) >> 8) & 0xFF))
/** Extract low word (ax, bx, cx, dx). */
#define LO16(r) ((uint16_t)((r) & 0xFFFF))

/** Set low byte, preserving upper 24 bits. */
#define SET_LO8(r, v)  ((r) = ((r) & 0xFFFFFF00u) | ((uint32_t)(uint8_t)(v)))
/** Set high byte of low word, preserving other bits. */
#define SET_HI8(r, v)  ((r) = ((r) & 0xFFFF00FFu) | (((uint32_t)(uint8_t)(v)) << 8))
/** Set low word, preserving upper 16 bits. */
#define SET_LO16(r, v) ((r) = ((r) & 0xFFFF0000u) | ((uint32_t)(uint16_t)(v)))

/* ================================================================
 * Stack simulation
 *
 * For push/pop heavy prologues in the generated code.
 * ================================================================ */

/**
 * Push a 32-bit value onto the simulated stack.
 * Evaluates val BEFORE decrementing sp, matching x86 semantics
 * where push [esp+N] reads the operand before adjusting ESP.
 */
#define PUSH32(sp, val) do { \
    uint32_t _pv = (uint32_t)(val); \
    (sp) -= 4; \
    MEM32(sp) = _pv; \
} while(0)

/**
 * x86 parity flag: 1 when the low byte of the result has an EVEN number of set
 * bits (that is what PF means). Used by the x87 float-compare idiom
 * `fnstsw ax; test ah, mask; jp/jnp`, which is how all pre-SSE code branches on
 * a float comparison. Without a real parity here the branch was hardcoded and
 * every such comparison went one fixed direction.
 */
static inline int recomp_parity8(uint32_t x) {
    x &= 0xFFu; x ^= x >> 4; x ^= x >> 2; x ^= x >> 1;
    return (int)(~x & 1u);   /* 1 = even parity (PF set) */
}
#define RECOMP_PARITY8(x) recomp_parity8((uint32_t)(x))

/**
 * Pop a 32-bit value from the simulated stack.
 * Writes dst AFTER incrementing sp: for `pop esp` (dst == sp) x86 leaves ESP
 * equal to the popped value, not popped value + 4 (Intel SDM, POP). The old
 * read-then-increment order left every lifted `pop esp` 4 bytes high, so the
 * round-to-int idiom `push esp; push eax; ...; pop eax; pop esp` drifted the
 * stack and later pops read the wrong slots.
 */
#define POP32(sp, dst) do { \
    uint32_t _pv = MEM32(sp); \
    (sp) += 4; \
    (dst) = _pv; \
} while(0)

/* ================================================================
 * Byte swap (for endian conversion if needed)
 *
 * Xbox is little-endian like x86, so these are rarely needed,
 * but some games use bswap for network byte order or data parsing.
 * ================================================================ */

static inline uint32_t BSWAP32(uint32_t v) {
    return ((v >> 24) & 0xFF) | ((v >> 8) & 0xFF00) |
           ((v << 8) & 0xFF0000) | ((v << 24) & 0xFF000000u);
}

static inline uint16_t BSWAP16(uint16_t v) {
    return (uint16_t)((v >> 8) | (v << 8));
}

/* bsf/bsr: the index of the lowest / highest set bit of a NON-ZERO value
 * (the lift tests for zero first: x86 then leaves the destination alone).
 * One host instruction each, where a C loop over the 32 bits stayed a loop
 * at -O2; RtlAllocateHeap's free-list bitmap is the hot user. */
#if defined(_MSC_VER)
#include <intrin.h>
static inline uint32_t RECOMP_BSF32(uint32_t v) {
    unsigned long i; _BitScanForward(&i, v); return (uint32_t)i;
}
static inline uint32_t RECOMP_BSR32(uint32_t v) {
    unsigned long i; _BitScanReverse(&i, v); return (uint32_t)i;
}
#else
#define RECOMP_BSF32(v) ((uint32_t)__builtin_ctz((uint32_t)(v)))
#define RECOMP_BSR32(v) ((uint32_t)(31 - __builtin_clz((uint32_t)(v))))
#endif

/* ================================================================
 * Indirect call dispatch
 *
 * The dispatch system resolves Xbox virtual addresses to native
 * function pointers at runtime. Three lookup sources are checked:
 *   1. Manual overrides (hand-written reimplementations)
 *   2. Generated dispatch table (auto-recompiled functions)
 *   3. Kernel thunk bridge (Xbox kernel function replacements)
 * ================================================================ */

/**
 * Generic function pointer type for all recompiled functions.
 * All translated functions are void(void) - arguments and return
 * values are passed through global registers and the simulated stack.
 */
#ifndef RECOMP_DISPATCH_H  /* avoid conflict with recomp_dispatch.h */
typedef void (*recomp_func_t)(void);

/**
 * Look up a recompiled function by its Xbox VA.
 * Returns NULL if the VA is not in the generated dispatch table.
 */
recomp_func_t recomp_lookup(uint32_t xbox_va);

/**
 * Build the flat, directly-indexed dispatch table.
 *
 * Turns recomp_lookup from a binary search over every translated function into
 * a bounds check and one indexed load -- the C form of Microsoft's
 * `jmp [table + guest_eip*8]`. Call it once at startup, before any recompiled
 * code runs.
 *
 * Entirely optional: if it is never called, or returns 0 because the allocation
 * failed, recomp_lookup keeps using the binary search and everything still
 * works. Costs 8 bytes per byte of guest code span (see
 * recomp_dispatch_flat_bytes), allocated with calloc so the untouched middle
 * stays uncommitted.
 *
 * Returns 1 if the flat table is in use, 0 if the search is.
 */
int recomp_dispatch_init(void);

/** Bytes held by the flat table, or 0 if it was never built. */
size_t recomp_dispatch_flat_bytes(void);

/**
 * Look up a kernel thunk function by its synthetic VA.
 * Kernel thunks live at 0xFE000000+ (synthetic addresses assigned
 * during kernel bridge initialization).
 * Returns NULL if the VA is not a kernel thunk.
 */
recomp_func_t recomp_lookup_kernel(uint32_t xbox_va);

/**
 * Look up a manually overridden function by its Xbox VA.
 * Manual overrides take priority over generated code.
 * Returns NULL if no manual override exists for this VA.
 */
recomp_func_t recomp_lookup_manual(uint32_t xbox_va);
#endif

/* The flat dispatch table, as the generated recomp_dispatch.c exports it
 * (XBA-38): the indirect-call macros below index it inline, so a call to a
 * translated function costs a bounds check and a load instead of two
 * out-of-line lookups (recomp_lookup_manual, then recomp_lookup).
 *
 * span stays 0 until recomp_dispatch_init() built the table, so every lookup
 * misses and takes the slow path (manual, generated, kernel) as before. The
 * table holds recomp_lookup_manual's override for every translated VA it
 * covers (recomp_dispatch_init asks it once per entry), so a hit is what the
 * slow path would have returned: an override at a VA that is not a
 * translated function is still found by the slow path, since that slot is
 * empty. recomp_lookup_manual must therefore answer the same for a VA for the
 * whole run, which every override table does (a fixed list of addresses).
 *
 * The window (XBA-277): base/span/table publish only the part of the table
 * that lies inside the title's code range [g_xbox_code_lo, g_xbox_code_hi)
 * as recomp_dispatch_init found it, so a hit is a target
 * RECOMP_ICALL_IS_CODE lets through and the macros call it without asking:
 * the check, the trace switch and the lookups are the miss path's. With the
 * range not set yet (code_hi 0) or the trace on, the window is empty (span
 * 0) and every call takes the miss path, as before. The window is that of
 * the range at init: the title's main calls recomp_dispatch_init after
 * xbox_MemoryLayoutInit (templates/new-game, win32_runtime.c), and the range
 * is the title image's for the whole run; recomp_dispatch_init computes the
 * window again on every call.
 *
 * trace: the indirect-call ring buffer and counter below (g_icall_trace,
 * g_icall_count) are crash and hang forensics. Written on every call they
 * were a shared cache line bounced between guest threads, so they are kept
 * only when RECOMP_ICALL_TRACE=1 is in the environment when
 * recomp_dispatch_init runs; otherwise nothing on a hit and one predictable
 * branch on a miss. */
#ifndef RECOMP_FLAT_DISPATCH_DEFINED   /* the generated recomp_dispatch.c has it too */
#define RECOMP_FLAT_DISPATCH_DEFINED
typedef struct recomp_flat_dispatch {
    void (**table)(void);
    uint32_t base;
    uint32_t span;
    uint32_t trace;
} recomp_flat_dispatch_t;
#endif
extern recomp_flat_dispatch_t g_recomp_flat;

#define RECOMP_FLAT_LOOKUP(_va) \
    (((uint32_t)(_va) - g_recomp_flat.base) < g_recomp_flat.span \
        ? g_recomp_flat.table[(uint32_t)(_va) - g_recomp_flat.base] : (void (*)(void))0)

#define RECOMP_ICALL_TRACE_NOTE(_va) do { \
    if (RECOMP_UNLIKELY(g_recomp_flat.trace)) { \
        g_icall_trace[g_icall_trace_idx & (ICALL_TRACE_SIZE-1)] = (_va); \
        g_icall_trace_idx++; \
        g_icall_count++; \
    } \
} while (0)

/**
 * RECOMP_ABI_CALL - call a resolved target, optionally checking the ABI.
 *
 * ebx, esi and edi are callee-saved on x86, and the recompiler keeps them in
 * globals rather than on the host's stack. So a lifted function that never
 * reaches its own epilogue -- the usual cause is a decode that lost sync on
 * embedded data -- does not merely lose its own state, it silently corrupts
 * every caller's.
 *
 * That failure is invisible at the crash site: the caller carries on with a
 * wrong loop cursor and simply does less work. Half-Life 2's C++ static
 * initialiser walks 5,305 constructors with esi as the cursor and edi as the
 * limit; a single callee returning with those changed ended the walk early and
 * left Source with no registered interfaces, with no error anywhere.
 *
 * Build with -DRECOMP_ABI_CHECK to have every indirect call verify them and
 * name the first offenders. esp is deliberately not checked: the convention
 * decides whether the callee pops arguments, so there is no single correct
 * value -- but there is one invariant that holds under every convention:
 * the callee at least pops its own return address, so esp must come back
 * at least 4 higher than it went in. Coming back lower means the epilogue
 * never ran, which is the failure this exists to catch.
 *
 * Covers direct calls as well as indirect: tools/recomp emits every direct
 * call through this macro, which expands to a plain call when the flag is
 * off. That matters because CRT and static-initialiser paths -- where these
 * clobbers actually bite -- are almost entirely direct calls.
 * Generated code emits a direct call as a plain C call to the symbol, with no
 * macro to hook, so a direct callee that clobbers these registers is invisible
 * here. That matters more than it sounds -- CRT and static-initialiser paths
 * are almost entirely direct calls, so this found nothing at all on Half-Life
 * 2's static init, where the clobber demonstrably exists. It is the right tool
 * for vtable-dispatch-heavy code and the wrong one for early boot.
 */
#ifdef RECOMP_ABI_CHECK
void recomp_abi_violation_log(uint32_t va, uint32_t ebx0, uint32_t esi0,
                              uint32_t edi0, uint32_t esp0);
#define RECOMP_ABI_CALL(va, fn) do { \
    uint32_t _ab = g_ebx, _as = g_esi, _ad = g_edi, _ap = g_esp; \
    (fn)(); \
    if (g_ebx != _ab || g_esi != _as || g_edi != _ad || g_esp < _ap + 4) \
        recomp_abi_violation_log((va), _ab, _as, _ad, _ap); \
} while(0)
#elif defined(RECOMP_CALL_PROFILE)
/* Opt-in profiling: every direct call reports its target to the project, which
 * keeps the counts (a project defines recomp_call_profile_hit). Diffing the counts
 * of two situations shows which functions one of them runs and the other does not. */
void recomp_call_profile_hit(uint32_t va);
#define RECOMP_ABI_CALL(va, fn) do { recomp_call_profile_hit(va); (fn)(); } while(0)
#else
#define RECOMP_ABI_CALL(va, fn) (fn)()
#endif

/* A guarded arm of an indirect call. When a recorded run saw a call site
 * reach only a few translated functions, the lifter compares the target
 * against each and calls the match directly (RECOMP_ABI_CALL), falling back
 * to RECOMP_ICALL_SAFE_AT for anything else -- so an unseen target is slow,
 * never wrong. Under RECOMP_ICALL_FEEDBACK the arms are counted, so a run
 * can say how often the guards held; otherwise they cost nothing. */
#ifdef RECOMP_ICALL_FEEDBACK
extern volatile uint64_t g_icall_guard_hits;
extern volatile uint64_t g_icall_guard_misses;
#define RECOMP_ICALL_GUARD_HIT()  ((void)g_icall_guard_hits++)
#define RECOMP_ICALL_GUARD_MISS() ((void)g_icall_guard_misses++)
#else
#define RECOMP_ICALL_GUARD_HIT()  ((void)0)
#define RECOMP_ICALL_GUARD_MISS() ((void)0)
#endif

/* Every loop back edge in code lifted with --back-edge-yield (tools.recomp;
 * off by default, so a title lifted without it has none): the guest CPU's
 * quantum check. A guest thread that has waited its quantum for the CPU
 * (RECOMP_GUEST_LOCK) sets the flag, and the holder hands over at its next
 * back edge, as the console's timer tick preempted it wherever it was; a
 * kernel call checks the quantum too, but a frame of lifted code can go
 * without one. With the lock off the flag is never set: one relaxed atomic
 * load and a branch not taken per back edge. */
#if defined(_MSC_VER)
#include <intrin.h>
#define RECOMP_LOAD_RELAXED32(p) \
    ((int32_t)__iso_volatile_load32((const volatile __int32 *)(p)))
#else
#define RECOMP_LOAD_RELAXED32(p) __atomic_load_n((p), __ATOMIC_RELAXED)
#endif
extern int32_t g_xbox_guest_cpu_preempt;
extern int32_t g_xbox_guest_cpu_yields;   /* this code has the check: kernel_guest_cpu.c */
void xbox_GuestCpuPreempt(uint32_t va);
#define RECOMP_BACK_EDGE(va) \
    do { if (RECOMP_LOAD_RELAXED32(&g_xbox_guest_cpu_preempt)) \
             xbox_GuestCpuPreempt(va); } while (0)
/* The same in a function with an ebp local (XBA-250): ebp published before the thread may wait, as before a
 * poll wait or a hlt, so a save state taken there knows it and a resume from another run puts it back. */
#define RECOMP_BACK_EDGE_EBP(ebp_, va) \
    do { if (RECOMP_LOAD_RELAXED32(&g_xbox_guest_cpu_preempt)) { \
             g_ebp = (ebp_); xbox_GuestCpuPreempt(va); } } while (0)

/* The back edge of a loop that only polls one memory word (`test [mem], imm;
 * jne/je itself`; tools/recomp/translator.py, _mark_poll_loops): the thread
 * is waiting for someone else to change the word, and the runtime may block
 * it until that can have happened (xbox_memory_layout.c). while_set: the
 * loop goes on while the masked bits are set (jne), else while they are
 * clear. The loop tests the word again afterwards. */
int xbox_GuestPollWait(volatile uint32_t *word, uint32_t mask, int while_set,
                       uint32_t va);
#define RECOMP_POLL_WAIT(addr, mask, while_set, va) \
    (void)xbox_GuestPollWait((volatile uint32_t *)&MEM32(addr), (mask), (while_set), (va))

/* The indirect-call dispatch every macro below shares (XBA-277).
 *
 * The hit: a target in g_recomp_flat's window (above: inside the code range,
 * the trace off) is called at once, a bounds check and a load. Everything
 * else goes the way it always went: the trace note, RECOMP_ICALL_IS_CODE,
 * the call site's record, then the manual, generated and kernel lookups
 * (recomp_lookup indexes the full flat table itself, so an override folded
 * into it is found by recomp_lookup_manual first, as before). A target the
 * window misses cannot be one the inline lookup of the full table would
 * have found inside the code range, so the miss path no longer indexes it.
 * Under RECOMP_ICALL_FEEDBACK there is no hit path: every call is recorded
 * (RECOMP_ICALL_OBSERVE) as before.
 *
 * trace_stmt, site_stmt and fail_stmt: what a macro adds (the trace note,
 * the site record, the guest stack a failed call leaves). */
#ifndef RECOMP_ICALL_FEEDBACK
#define RECOMP_ICALL_HIT_(_va) { \
    recomp_func_t _hit = RECOMP_FLAT_LOOKUP(_va); \
    if (RECOMP_LIKELY(_hit != 0)) { RECOMP_ABI_CALL(_va, _hit); break; } \
}
/* Hits recorded in every build (XBA-304): the window starts empty and a
 * target the miss path resolved goes into it here (the generated
 * recomp_dispatch.c: only a translated function, as the slow path answered
 * it), so the slots filled are the targets the run reached that the
 * analysis found, and a hit pays nothing. RECOMP_ICALL_RECORD=0: the whole
 * table is the window again and this does nothing. */
void (*recomp_icall_install(uint32_t xbox_va, void (*fn)(void)))(void);   /* returns fn */
#define RECOMP_ICALL_INSTALL_(_va, _fn) recomp_icall_install((_va), (_fn))
#else
#define RECOMP_ICALL_HIT_(_va) /* every call is recorded */
#define RECOMP_ICALL_INSTALL_(_va, _fn) (_fn)
#endif

/* The interpreter (XBA-303, src/kernel/xbox_interp.h): a target the lookups
 * miss -- in the image's code with no dispatch entry, or mapped guest memory
 * outside it (exec_outside_image) -- is interpreted until it reaches lifted
 * code again, and named in the discovery file for the next Prepare. The
 * runtime answers NULL (the old skip, and its report) with RECOMP_INTERP=0,
 * for a wild pointer, or for bytes that are not code. A weak reference: a
 * harness without the runtime links and keeps the skip. */
#if defined(__GNUC__) || defined(__clang__)
void (*xbox_InterpIcallMiss(uint32_t va, int outside))(void) __attribute__((weak));
#define RECOMP_ICALL_INTERP_(_va, outside) \
    (xbox_InterpIcallMiss ? xbox_InterpIcallMiss((_va), (outside)) : (void (*)(void))0)
#else
#define RECOMP_ICALL_INTERP_(_va, outside) ((void (*)(void))0)
#endif

/* A direct call target the analysis did not lift (the translator's
 * unresolved-call stubs): interpreted when the runtime can, else the stub's
 * old skip runs. */
#define RECOMP_STUB_INTERP(va) do { \
    void (*_sif)(void) = RECOMP_ICALL_INTERP_((uint32_t)(va), 0); \
    if (_sif) { _sif(); return; } \
} while (0)

#define RECOMP_ICALL_DISPATCH_(xbox_va, trace_stmt, site_stmt, fail_stmt) \
    uint32_t _va = (uint32_t)(xbox_va); \
    RECOMP_ICALL_HIT_(_va) \
    trace_stmt; \
    /* Skip garbage VAs outside code section + kernel thunk range */ \
    if (!RECOMP_ICALL_IS_CODE(_va)) { \
        recomp_func_t _ifn = RECOMP_ICALL_INTERP_(_va, 1); \
        if (_ifn) { RECOMP_ABI_CALL(_va, _ifn); break; } \
        recomp_icall_not_code_log(_va); \
        fail_stmt; break; \
    } \
    site_stmt; \
    recomp_func_t _fn = recomp_lookup_manual(_va); \
    if (!_fn) _fn = recomp_lookup(_va); \
    if (!_fn) _fn = recomp_lookup_kernel(_va); \
    if (_fn) { RECOMP_ICALL_OBSERVE(_va, RECOMP_ICALL_SEEN_RESOLVED); \
               _fn = RECOMP_ICALL_INSTALL_(_va, _fn); \
               RECOMP_ABI_CALL(_va, _fn); } \
    else { RECOMP_ICALL_OBSERVE(_va, RECOMP_ICALL_SEEN_UNRESOLVED); \
           if ((_fn = RECOMP_ICALL_INTERP_(_va, 0)) != 0) RECOMP_ABI_CALL(_va, _fn); \
           else { recomp_icall_fail_log(_va); fail_stmt; } }

/**
 * RECOMP_ICALL - Indirect call through the dispatch table.
 *
 * Looks up the Xbox VA and calls the translated function.
 * Falls back to kernel bridge for kernel thunk synthetic VAs.
 * The caller must PUSH32 the guest return address before this macro.
 * If not found, pops it back off to keep the stack balanced.
 *
 * RECOMP_ICALL_IS_CODE skips garbage VAs that come from uninitialized vtable
 * pointers. Kernel thunks at 0xFE000000+ are never blocked.
 *
 * Nothing to customize: the range comes from g_xbox_code_lo/g_xbox_code_hi,
 * which the memory layout fills in from the sections it actually mapped. This
 * used to say "change the VA range check to match your game's code range",
 * left over from a hardcoded 0x00400000 cutoff that was only ever right for
 * one title. Editing this header per project is no longer a thing.
 */
#define RECOMP_ICALL(xbox_va) do { \
    RECOMP_ICALL_DISPATCH_(xbox_va, RECOMP_ICALL_TRACE_NOTE(_va), (void)0, \
                           g_esp += 4; eax = 0) \
} while(0)

/**
 * RECOMP_ICALL_SAFE - Stack-safe indirect call.
 *
 * Restores g_esp to saved_esp (pre-argument value) on lookup failure,
 * preventing stdcall argument leaks on failed vtable calls.
 * Use this when the caller pushes arguments that the callee would
 * normally clean up (stdcall convention).
 */
#define RECOMP_ICALL_SAFE(xbox_va, saved_esp) do { \
    RECOMP_ICALL_DISPATCH_(xbox_va, RECOMP_ICALL_TRACE_NOTE(_va), (void)0, \
                           g_esp = (saved_esp); eax = 0) \
} while(0)

/* Caller cleanup: a failed call pops only its return address. */
#define RECOMP_ICALL_SAFE_CC(xbox_va, saved_esp) do { \
    (void)(saved_esp); \
    RECOMP_ICALL_DISPATCH_(xbox_va, RECOMP_ICALL_TRACE_NOTE(_va), (void)0, \
                           g_esp += 4; eax = 0) \
} while(0)

/**
 * RECOMP_ICALL_SAFE_AT - RECOMP_ICALL_SAFE that also names the call SITE.
 *
 * `site` is the guest address of the `call` instruction. Under
 * RECOMP_ICALL_FEEDBACK the runtime records which targets each site reaches
 * (icall_sites.dump), which is what lets the lifter guard a site with direct
 * calls on the next generation. Everything else is RECOMP_ICALL_SAFE.
 */
#define RECOMP_ICALL_SAFE_AT(xbox_va, saved_esp, site) do { \
    RECOMP_ICALL_DISPATCH_(xbox_va, RECOMP_ICALL_TRACE_NOTE(_va), \
                           RECOMP_ICALL_OBSERVE_SITE((site), _va), \
                           g_esp = (saved_esp); eax = 0) \
} while(0)

/* Caller cleanup: a failed call pops only its return address. */
#define RECOMP_ICALL_SAFE_AT_CC(xbox_va, saved_esp, site) do { \
    (void)(saved_esp); \
    RECOMP_ICALL_DISPATCH_(xbox_va, RECOMP_ICALL_TRACE_NOTE(_va), \
                           RECOMP_ICALL_OBSERVE_SITE((site), _va), \
                           g_esp += 4; eax = 0) \
} while(0)

/**
 * RECOMP_ITAIL - Indirect tail call (jmp through function pointer).
 *
 * No return address is pushed - reuses the current frame's return addr.
 * Used for tail-call optimization where the original code uses
 * jmp [reg] instead of call [reg].
 *
 * A target that cannot be run returns to the caller as the jumping function
 * itself would have: its return address popped and, with RECOMP_ITAIL_RET,
 * the N bytes of its own `ret N` (the lifter passes N when every ret of the
 * function agrees on it). The target would have popped the same arguments,
 * since it runs on the jumper's frame. Popping the return address alone left
 * a stdcall's arguments on the guest stack: Fable's `mov ecx, [ecx+8];
 * mov eax, [ecx]; jmp [eax+0x38]` thunk (ret 0x18) moved its caller's esp
 * 24 bytes down at every null slot it met, and the callers above then popped
 * object pointers as return addresses (WP8 of the profile-free report).
 * A target outside the code goes through recomp_icall_not_code_log, as in
 * RECOMP_ICALL: a null or wild pointer, not a function to discover.
 */
#define RECOMP_ITAIL_RET(xbox_va, ret_imm) do { \
    RECOMP_ICALL_DISPATCH_(xbox_va, (void)0, (void)0, \
                           g_esp += 4u + (uint32_t)(ret_imm); g_eax = 0) \
} while(0)
#define RECOMP_ITAIL(xbox_va) RECOMP_ITAIL_RET(xbox_va, 0u)

/* ================================================================
 * Register name aliases for generated code
 *
 * Map x86 volatile register names to global variables.
 * These #defines allow the generated code to use natural register
 * names (eax, ecx, edx, esp) which the preprocessor maps to the
 * corresponding globals (g_eax, g_ecx, g_edx, g_esp).
 *
 * Only active when RECOMP_GENERATED_CODE is defined (in generated
 * .c files) to avoid polluting hand-written code.
 * ================================================================ */

#ifdef RECOMP_GENERATED_CODE
#define eax g_eax
#define ecx g_ecx
#define edx g_edx
#define esp g_esp
#define ebx g_ebx
#define esi g_esi
#define edi g_edi

/* ================================================================
 * MMX register file
 *
 * The Xbox is a Pentium III and every XDK codec leans on MMX: the WMV
 * decoder's IDCT and motion compensation are almost nothing else. Modelled the
 * same way as RecompXmm -- a union of lane views over one 64-bit register --
 * because that is what the instructions are: the same bits read as bytes,
 * words or dwords.
 *
 * mm0..mm7 alias the x87 stack on real hardware. Nothing here does, and
 * nothing needs to: a title that interleaves the two calls emms between, and
 * emms is a no-op for us. Modelling the aliasing would mean giving up the
 * separate x87 model that the FPU work depends on, to reproduce a hazard the
 * hardware exists to let software avoid.
 * ================================================================ */



static inline RecompMmx MMX_ZERO(void) { RecompMmx r; r.q = 0; return r; }

/* CVTPS2PI follows MXCSR; CVTTPS2PI truncates regardless of its rounding mode.
 * Use SSE scalar conversions to avoid touching the host x87/MMX register file.
 * Non-x86 hosts use their floating-point environment for rounding instead. */
static inline int32_t MMX_CVT_F2I(float v, int truncate)
{
#if defined(_M_IX86) || defined(_M_X64) || defined(__i386__) || defined(__x86_64__)
    return truncate ? _mm_cvttss_si32(_mm_set_ss(v))
                    : _mm_cvtss_si32(_mm_set_ss(v));
#else
    double rounded = truncate ? trunc((double)v) : nearbyint((double)v);
    if (!(rounded >= -2147483648.0 && rounded <= 2147483647.0))
        return (int32_t)0x80000000u;       /* integer indefinite */
    return (int32_t)rounded;
#endif
}

static inline RecompMmx MMX_FROM_PS(float lo, float hi, int truncate)
{
    RecompMmx r;
    r.d[0] = MMX_CVT_F2I(lo, truncate);
    r.d[1] = MMX_CVT_F2I(hi, truncate);
    return r;
}

static inline int32_t recomp_sse_d2i(double v, int truncate) {
#if defined(_M_IX86) || defined(_M_X64) || defined(__i386__) || defined(__x86_64__)
    return truncate ? _mm_cvttsd_si32(_mm_set_sd(v))
                    : _mm_cvtsd_si32(_mm_set_sd(v));
#else
    double rounded = truncate ? trunc(v) : nearbyint(v);
    return rounded >= -2147483648.0 && rounded < 2147483648.0
        ? (int32_t)rounded : INT32_MIN;
#endif
}
#if defined(_M_X64) || defined(__x86_64__)
/* cvtps2dq / cvttps2dq: the packed forms give exactly the per-lane
 * results of the scalar cvtss2si / cvttss2si under the same MXCSR,
 * including integer indefinite (0x80000000) for NaN, infinity and
 * out-of-range lanes. tests/xmm_helpers pins the rounding corners
 * (exact halves, the +-2^31 boundary) against the scalar path. */
static inline RecompXmm XMM_CVT_PS2DQ(RecompXmm v, int truncate) {
    __m128 f = RECOMP_XM_A(v);
    __m128i d;
    if (truncate) d = _mm_cvttps_epi32(f);
    else          d = _mm_cvtps_epi32(f);
    return RECOMP_XM_FROMI128(d);
}
#else
static inline RecompXmm XMM_CVT_PS2DQ(RecompXmm v, int truncate) {
    RecompXmm r; int i;
    for (i = 0; i < 4; ++i) r.i[i] = MMX_CVT_F2I(v.f[i], truncate);
    return r;
}
#endif

/** cvtpi2ps: two signed dwords in, two singles out, into the LOW half of the
 * destination -- lanes 2 and 3 keep whatever they held. That detail is the
 * whole instruction: code that builds a float4 from two of these relies on
 * the first one surviving the second. */
#if defined(_M_X64) || defined(__x86_64__)
/* MOVQ carries the two dwords into the low half, cvtdq2ps converts them,
 * and the shuffle lays the pair over the destination's low half with
 * 0xE4 -- lanes 2 and 3 of the destination pass through untouched, the
 * "first one survives the second" contract the comment above spells out.
 * Conversion rounding is the current MXCSR mode, as the scalar cast was. */
static inline RecompXmm XMM_FROM_PI(RecompXmm dst, RecompMmx src)
{
    __m128 lo = _mm_cvtepi32_ps(_mm_cvtsi64_si128(src.q));
    return RECOMP_XM_FROM128(_mm_shuffle_ps(lo, RECOMP_XM_A(dst), 0xE4));
}
#else
static inline RecompXmm XMM_FROM_PI(RecompXmm dst, RecompMmx src)
{
    dst.f[0] = (float)src.d[0];
    dst.f[1] = (float)src.d[1];
    return dst;
}
#endif

static inline RecompMmx MMX_MEM(uint32_t addr) {
    RecompMmx r;
    memcpy(&r, (const void *)XBOX_PTR(addr), 8);
    return r;
}

static inline void MMX_STORE(uint32_t addr, RecompMmx v) {
    memcpy((void *)XBOX_PTR(addr), &v, 8);
}

static inline RecompMmx MMX_FROM32(uint32_t v) {
    RecompMmx r; r.q = 0; r.ud[0] = v; return r;
}

/* -- saturation helpers ---------------------------------------- */
static inline int16_t recomp_sat_i16(int32_t v) {
    return (int16_t)(v > 32767 ? 32767 : (v < -32768 ? -32768 : v));
}
static inline int8_t recomp_sat_i8(int32_t v) {
    return (int8_t)(v > 127 ? 127 : (v < -128 ? -128 : v));
}
static inline uint8_t recomp_sat_u8(int32_t v) {
    return (uint8_t)(v > 255 ? 255 : (v < 0 ? 0 : v));
}

static inline uint16_t recomp_sat_u16(int32_t v) {
    return (uint16_t)(v > 65535 ? 65535 : (v < 0 ? 0 : v));
}

/* -- integer arithmetic, lane-wise, wrapping --------------------
 *
 * x86-64: SSE2 is part of the ABI, so every helper below is one
 * intrinsic over the value's 64 bits, carried in and out through
 * MOVQ (_mm_cvtsi64_si128 / _mm_cvtsi128_si64). The same titles run
 * their video decoders (XMV's IDCT and motion compensation are MMX
 * throughout) through these, and a lane-at-a-time loop behind a
 * function call is ten to fifty times the cost of the instruction.
 * The 64-bit semantics are exact: the count of a variable shift is
 * the whole register and saturates at the lane width, which is what
 * PSRLW and friends already do. PSHUFW, PINSRW and PEXTRW stay
 * scalar: MSVC demands compile-time immediates for their intrinsics,
 * and the lifter does not guarantee one. */
#if defined(_M_X64) || defined(__x86_64__)

static inline RecompMmx RECOMP_MM_FROM128(__m128i x) {
    RecompMmx r; r.q = _mm_cvtsi128_si64(x); return r;
}
#define RECOMP_MM_A(a) (_mm_cvtsi64_si128((a).q))
#define RECOMP_MM_B(b) (_mm_cvtsi64_si128((b).q))

#define RECOMP_MMX_INTRIN2(NAME, INTRIN)                                \
    static inline RecompMmx NAME(RecompMmx a, RecompMmx b) {            \
        return RECOMP_MM_FROM128(INTRIN(RECOMP_MM_A(a), RECOMP_MM_B(b))); \
    }

RECOMP_MMX_INTRIN2(MMX_PADDB, _mm_add_epi8)
RECOMP_MMX_INTRIN2(MMX_PADDW, _mm_add_epi16)
RECOMP_MMX_INTRIN2(MMX_PADDD, _mm_add_epi32)
RECOMP_MMX_INTRIN2(MMX_PSUBB, _mm_sub_epi8)
RECOMP_MMX_INTRIN2(MMX_PSUBW, _mm_sub_epi16)
RECOMP_MMX_INTRIN2(MMX_PSUBD, _mm_sub_epi32)
RECOMP_MMX_INTRIN2(MMX_PADDSB, _mm_adds_epi8)
RECOMP_MMX_INTRIN2(MMX_PADDSW, _mm_adds_epi16)
RECOMP_MMX_INTRIN2(MMX_PSUBSB, _mm_subs_epi8)
RECOMP_MMX_INTRIN2(MMX_PSUBSW, _mm_subs_epi16)
RECOMP_MMX_INTRIN2(MMX_PADDUSB, _mm_adds_epu8)
RECOMP_MMX_INTRIN2(MMX_PADDUSW, _mm_adds_epu16)
RECOMP_MMX_INTRIN2(MMX_PSUBUSB, _mm_subs_epu8)
RECOMP_MMX_INTRIN2(MMX_PSUBUSW, _mm_subs_epu16)
RECOMP_MMX_INTRIN2(MMX_PMULLW, _mm_mullo_epi16)
RECOMP_MMX_INTRIN2(MMX_PMULHW, _mm_mulhi_epi16)
RECOMP_MMX_INTRIN2(MMX_PAVGB, _mm_avg_epu8)
RECOMP_MMX_INTRIN2(MMX_PAVGW, _mm_avg_epu16)
RECOMP_MMX_INTRIN2(MMX_PMINSW, _mm_min_epi16)
RECOMP_MMX_INTRIN2(MMX_PMAXSW, _mm_max_epi16)
RECOMP_MMX_INTRIN2(MMX_PMINUB, _mm_min_epu8)
RECOMP_MMX_INTRIN2(MMX_PMAXUB, _mm_max_epu8)
RECOMP_MMX_INTRIN2(MMX_PMULHUW, _mm_mulhi_epu16)
RECOMP_MMX_INTRIN2(MMX_PCMPEQB, _mm_cmpeq_epi8)
RECOMP_MMX_INTRIN2(MMX_PCMPEQW, _mm_cmpeq_epi16)
RECOMP_MMX_INTRIN2(MMX_PCMPEQD, _mm_cmpeq_epi32)
RECOMP_MMX_INTRIN2(MMX_PCMPGTB, _mm_cmpgt_epi8)
RECOMP_MMX_INTRIN2(MMX_PCMPGTW, _mm_cmpgt_epi16)
RECOMP_MMX_INTRIN2(MMX_PCMPGTD, _mm_cmpgt_epi32)
RECOMP_MMX_INTRIN2(MMX_PMADDWD, _mm_madd_epi16)
RECOMP_MMX_INTRIN2(MMX_PAND, _mm_and_si128)
RECOMP_MMX_INTRIN2(MMX_PANDN, _mm_andnot_si128)   /* dst = ~a & b, as the instruction reads */
RECOMP_MMX_INTRIN2(MMX_POR, _mm_or_si128)
RECOMP_MMX_INTRIN2(MMX_PXOR, _mm_xor_si128)

/* The variable-count shifts take the whole 64-bit count; the hardware
 * itself saturates it at the lane width (count >= 16 reads as 16), which
 * is the same "zero lanes / sign fill" the scalar version clamps to. */
static inline RecompMmx MMX_PSLLW(RecompMmx a, uint64_t cnt) {
    return RECOMP_MM_FROM128(_mm_sll_epi16(RECOMP_MM_A(a),
                                           _mm_cvtsi64_si128(cnt)));
}
static inline RecompMmx MMX_PSRLW(RecompMmx a, uint64_t cnt) {
    return RECOMP_MM_FROM128(_mm_srl_epi16(RECOMP_MM_A(a),
                                           _mm_cvtsi64_si128(cnt)));
}
static inline RecompMmx MMX_PSLLD(RecompMmx a, uint64_t cnt) {
    return RECOMP_MM_FROM128(_mm_sll_epi32(RECOMP_MM_A(a),
                                           _mm_cvtsi64_si128(cnt)));
}
static inline RecompMmx MMX_PSRLD(RecompMmx a, uint64_t cnt) {
    return RECOMP_MM_FROM128(_mm_srl_epi32(RECOMP_MM_A(a),
                                           _mm_cvtsi64_si128(cnt)));
}
static inline RecompMmx MMX_PSLLQ(RecompMmx a, uint64_t cnt) {
    return RECOMP_MM_FROM128(_mm_sll_epi64(RECOMP_MM_A(a),
                                           _mm_cvtsi64_si128(cnt)));
}
static inline RecompMmx MMX_PSRLQ(RecompMmx a, uint64_t cnt) {
    return RECOMP_MM_FROM128(_mm_srl_epi64(RECOMP_MM_A(a),
                                           _mm_cvtsi64_si128(cnt)));
}
static inline RecompMmx MMX_PSRAW(RecompMmx a, uint64_t cnt) {
    return RECOMP_MM_FROM128(_mm_sra_epi16(RECOMP_MM_A(a),
                                           _mm_cvtsi64_si128(cnt)));
}
static inline RecompMmx MMX_PSRAD(RecompMmx a, uint64_t cnt) {
    return RECOMP_MM_FROM128(_mm_sra_epi32(RECOMP_MM_A(a),
                                           _mm_cvtsi64_si128(cnt)));
}

/* The high unpacks take the upper half of each 64-bit operand, which is
 * the lower unpack of each operand shifted down four bytes. The pack
 * instructions fill a whole 128 bits from two operands; the MMX form's
 * result is their low half. */
static inline RecompMmx MMX_PUNPCKLBW(RecompMmx a, RecompMmx b) {
    return RECOMP_MM_FROM128(_mm_unpacklo_epi8(RECOMP_MM_A(a), RECOMP_MM_B(b)));
}
static inline RecompMmx MMX_PUNPCKHBW(RecompMmx a, RecompMmx b) {
    return RECOMP_MM_FROM128(_mm_unpacklo_epi8(
        _mm_srli_si128(RECOMP_MM_A(a), 4), _mm_srli_si128(RECOMP_MM_B(b), 4)));
}
static inline RecompMmx MMX_PUNPCKLWD(RecompMmx a, RecompMmx b) {
    return RECOMP_MM_FROM128(_mm_unpacklo_epi16(RECOMP_MM_A(a), RECOMP_MM_B(b)));
}
static inline RecompMmx MMX_PUNPCKHWD(RecompMmx a, RecompMmx b) {
    return RECOMP_MM_FROM128(_mm_unpacklo_epi16(
        _mm_srli_si128(RECOMP_MM_A(a), 4), _mm_srli_si128(RECOMP_MM_B(b), 4)));
}
static inline RecompMmx MMX_PUNPCKLDQ(RecompMmx a, RecompMmx b) {
    return RECOMP_MM_FROM128(_mm_unpacklo_epi32(RECOMP_MM_A(a), RECOMP_MM_B(b)));
}
static inline RecompMmx MMX_PUNPCKHDQ(RecompMmx a, RecompMmx b) {
    return RECOMP_MM_FROM128(_mm_unpacklo_epi32(
        _mm_srli_si128(RECOMP_MM_A(a), 4), _mm_srli_si128(RECOMP_MM_B(b), 4)));
}
/* The pack instructions are the one place the 64-bit and 128-bit forms
 * differ in shape: the MMX form's result is [sat(a) low dword, sat(b) high
 * dword], while the XMM form lays a's sat over the low half and b's over
 * the high half of 128 bits. Packing each operand against itself and
 * taking a's low dword next to b's brings the XMM result back to the MMX
 * layout. */
static inline RecompMmx MMX_PACKSSWB(RecompMmx a, RecompMmx b) {
    __m128i pa = _mm_packs_epi16(RECOMP_MM_A(a), RECOMP_MM_A(a));
    __m128i pb = _mm_packs_epi16(RECOMP_MM_B(b), RECOMP_MM_B(b));
    return RECOMP_MM_FROM128(_mm_unpacklo_epi32(pa, pb));
}
static inline RecompMmx MMX_PACKUSWB(RecompMmx a, RecompMmx b) {
    __m128i pa = _mm_packus_epi16(RECOMP_MM_A(a), RECOMP_MM_A(a));
    __m128i pb = _mm_packus_epi16(RECOMP_MM_B(b), RECOMP_MM_B(b));
    return RECOMP_MM_FROM128(_mm_unpacklo_epi32(pa, pb));
}
static inline RecompMmx MMX_PACKSSDW(RecompMmx a, RecompMmx b) {
    __m128i pa = _mm_packs_epi32(RECOMP_MM_A(a), RECOMP_MM_A(a));
    __m128i pb = _mm_packs_epi32(RECOMP_MM_B(b), RECOMP_MM_B(b));
    return RECOMP_MM_FROM128(_mm_unpacklo_epi32(pa, pb));
}

/* MOVEMASK over the zero-extended value leaves bits 8-15 clear, and SAD
 * over it leaves the high half's partial sum zero: both read as the MMX
 * form's 64-bit result without extra work. */
static inline uint32_t MMX_PMOVMSKB(RecompMmx a) {
    return (uint32_t)_mm_movemask_epi8(RECOMP_MM_A(a));
}
static inline RecompMmx MMX_PSADBW(RecompMmx a, RecompMmx b) {
    return RECOMP_MM_FROM128(_mm_sad_epu8(RECOMP_MM_A(a), RECOMP_MM_B(b)));
}

/* Lane selectors MSVC refuses to take from a variable: scalar, and rare
 * enough in a video decoder that it does not matter. */
static inline RecompMmx MMX_PSHUFW(RecompMmx a, uint32_t imm) {
    RecompMmx r; int i;
    for (i = 0; i < 4; i++) r.uw[i] = a.uw[(imm >> (i * 2)) & 3];
    return r;
}
static inline RecompMmx MMX_PINSRW(RecompMmx a, uint32_t v, uint32_t imm) {
    RecompMmx r = a; r.uw[imm & 3] = (uint16_t)v; return r;
}
static inline uint32_t MMX_PEXTRW(RecompMmx a, uint32_t imm) {
    return (uint32_t)a.uw[imm & 3];
}

#else /* x86-64 MMX intrinsics */

/* -- integer arithmetic, lane-wise, wrapping -------------------- */
#define RECOMP_MMX_BINOP(NAME, LANES, FIELD, EXPR)                      \
    static inline RecompMmx NAME(RecompMmx a, RecompMmx b) {            \
        RecompMmx r; int i;                                             \
        for (i = 0; i < (LANES); i++) { (void)b; r.FIELD[i] = (EXPR); } \
        return r;                                                       \
    }

RECOMP_MMX_BINOP(MMX_PADDB, 8, b, (int8_t)((uint8_t)a.b[i] + (uint8_t)b.b[i]))
RECOMP_MMX_BINOP(MMX_PADDW, 4, w, (int16_t)((uint16_t)a.w[i] + (uint16_t)b.w[i]))
RECOMP_MMX_BINOP(MMX_PADDD, 2, d, (int32_t)((uint32_t)a.d[i] + (uint32_t)b.d[i]))
RECOMP_MMX_BINOP(MMX_PSUBB, 8, b, (int8_t)((uint8_t)a.b[i] - (uint8_t)b.b[i]))
RECOMP_MMX_BINOP(MMX_PSUBW, 4, w, (int16_t)((uint16_t)a.w[i] - (uint16_t)b.w[i]))
RECOMP_MMX_BINOP(MMX_PSUBD, 2, d, (int32_t)((uint32_t)a.d[i] - (uint32_t)b.d[i]))
RECOMP_MMX_BINOP(MMX_PADDSB, 8, b, recomp_sat_i8((int32_t)a.b[i] + b.b[i]))
RECOMP_MMX_BINOP(MMX_PADDSW, 4, w, recomp_sat_i16((int32_t)a.w[i] + b.w[i]))
RECOMP_MMX_BINOP(MMX_PSUBSB, 8, b, recomp_sat_i8((int32_t)a.b[i] - b.b[i]))
RECOMP_MMX_BINOP(MMX_PSUBSW, 4, w, recomp_sat_i16((int32_t)a.w[i] - b.w[i]))
RECOMP_MMX_BINOP(MMX_PADDUSB, 8, ub,
                 recomp_sat_u8((int32_t)a.ub[i] + b.ub[i]))
RECOMP_MMX_BINOP(MMX_PSUBUSB, 8, ub,
                 recomp_sat_u8((int32_t)a.ub[i] - b.ub[i]))
RECOMP_MMX_BINOP(MMX_PADDUSW, 4, uw,
                 recomp_sat_u16((int32_t)a.uw[i] + b.uw[i]))
RECOMP_MMX_BINOP(MMX_PSUBUSW, 4, uw,
                 recomp_sat_u16((int32_t)a.uw[i] - b.uw[i]))
RECOMP_MMX_BINOP(MMX_PMULLW, 4, w, (int16_t)((int32_t)a.w[i] * b.w[i]))
RECOMP_MMX_BINOP(MMX_PMULHW, 4, w, (int16_t)(((int32_t)a.w[i] * b.w[i]) >> 16))
RECOMP_MMX_BINOP(MMX_PAVGB, 8, ub, (uint8_t)(((int32_t)a.ub[i] + b.ub[i] + 1) >> 1))
RECOMP_MMX_BINOP(MMX_PAVGW, 4, uw, (uint16_t)(((int32_t)a.uw[i] + b.uw[i] + 1) >> 1))
RECOMP_MMX_BINOP(MMX_PMINSW, 4, w, (a.w[i] < b.w[i] ? a.w[i] : b.w[i]))
RECOMP_MMX_BINOP(MMX_PMAXSW, 4, w, (a.w[i] > b.w[i] ? a.w[i] : b.w[i]))
RECOMP_MMX_BINOP(MMX_PMINUB, 8, ub, (a.ub[i] < b.ub[i] ? a.ub[i] : b.ub[i]))
RECOMP_MMX_BINOP(MMX_PMAXUB, 8, ub, (a.ub[i] > b.ub[i] ? a.ub[i] : b.ub[i]))
RECOMP_MMX_BINOP(MMX_PMULHUW, 4, uw, (uint16_t)(((uint32_t)a.uw[i] * b.uw[i]) >> 16))
RECOMP_MMX_BINOP(MMX_PCMPEQB, 8, b, (int8_t)(a.b[i] == b.b[i] ? -1 : 0))
RECOMP_MMX_BINOP(MMX_PCMPEQW, 4, w, (int16_t)(a.w[i] == b.w[i] ? -1 : 0))
RECOMP_MMX_BINOP(MMX_PCMPEQD, 2, d, (int32_t)(a.d[i] == b.d[i] ? -1 : 0))
RECOMP_MMX_BINOP(MMX_PCMPGTB, 8, b, (int8_t)(a.b[i] > b.b[i] ? -1 : 0))
RECOMP_MMX_BINOP(MMX_PCMPGTW, 4, w, (int16_t)(a.w[i] > b.w[i] ? -1 : 0))
RECOMP_MMX_BINOP(MMX_PCMPGTD, 2, d, (int32_t)(a.d[i] > b.d[i] ? -1 : 0))

/* pmaddwd: multiply signed words, add adjacent pairs into dwords. */
static inline RecompMmx MMX_PMADDWD(RecompMmx a, RecompMmx b) {
    RecompMmx r;
    r.ud[0] = (uint32_t)((int64_t)a.w[0] * b.w[0] + (int64_t)a.w[1] * b.w[1]);
    r.ud[1] = (uint32_t)((int64_t)a.w[2] * b.w[2] + (int64_t)a.w[3] * b.w[3]);
    return r;
}

/* -- bitwise ---------------------------------------------------- */
static inline RecompMmx MMX_PAND(RecompMmx a, RecompMmx b)  { RecompMmx r; r.q = a.q & b.q; return r; }
static inline RecompMmx MMX_PANDN(RecompMmx a, RecompMmx b) { RecompMmx r; r.q = ~a.q & b.q; return r; }
static inline RecompMmx MMX_POR(RecompMmx a, RecompMmx b)   { RecompMmx r; r.q = a.q | b.q; return r; }
static inline RecompMmx MMX_PXOR(RecompMmx a, RecompMmx b)  { RecompMmx r; r.q = a.q ^ b.q; return r; }

/* -- shifts -----------------------------------------------------
 * A count at or past the lane width gives zero for the logical shifts and a
 * full sign fill for the arithmetic ones. The count is the whole 64-bit
 * register, not one lane, and it is unsigned -- a negative-looking count is a
 * huge one, which saturates the same way.
 */
#define RECOMP_MMX_SHIFT(NAME, LANES, FIELD, WIDTH, OP)                 \
    static inline RecompMmx NAME(RecompMmx a, uint64_t cnt) {           \
        RecompMmx r; int i;                                             \
        for (i = 0; i < (LANES); i++)                                   \
            r.FIELD[i] = (cnt >= (WIDTH)) ? 0 : (OP);                   \
        return r;                                                       \
    }
RECOMP_MMX_SHIFT(MMX_PSLLW, 4, uw, 16, (uint16_t)(a.uw[i] << cnt))
RECOMP_MMX_SHIFT(MMX_PSRLW, 4, uw, 16, (uint16_t)(a.uw[i] >> cnt))
RECOMP_MMX_SHIFT(MMX_PSLLD, 2, ud, 32, (uint32_t)(a.ud[i] << cnt))
RECOMP_MMX_SHIFT(MMX_PSRLD, 2, ud, 32, (uint32_t)(a.ud[i] >> cnt))

static inline RecompMmx MMX_PSLLQ(RecompMmx a, uint64_t cnt) {
    RecompMmx r; r.q = (cnt >= 64) ? 0 : (a.q << cnt); return r;
}
static inline RecompMmx MMX_PSRLQ(RecompMmx a, uint64_t cnt) {
    RecompMmx r; r.q = (cnt >= 64) ? 0 : (a.q >> cnt); return r;
}
static inline RecompMmx MMX_PSRAW(RecompMmx a, uint64_t cnt) {
    RecompMmx r; int i; uint64_t c = (cnt >= 16) ? 15 : cnt;
    for (i = 0; i < 4; i++) r.w[i] = (int16_t)(a.w[i] >> c);
    return r;
}
static inline RecompMmx MMX_PSRAD(RecompMmx a, uint64_t cnt) {
    RecompMmx r; int i; uint64_t c = (cnt >= 32) ? 31 : cnt;
    for (i = 0; i < 2; i++) r.d[i] = (int32_t)(a.d[i] >> c);
    return r;
}

/* -- unpack / pack ---------------------------------------------- */
static inline RecompMmx MMX_PUNPCKLBW(RecompMmx a, RecompMmx b) {
    RecompMmx r; int i;
    for (i = 0; i < 4; i++) { r.ub[i*2] = a.ub[i]; r.ub[i*2+1] = b.ub[i]; }
    return r;
}
static inline RecompMmx MMX_PUNPCKHBW(RecompMmx a, RecompMmx b) {
    RecompMmx r; int i;
    for (i = 0; i < 4; i++) { r.ub[i*2] = a.ub[i+4]; r.ub[i*2+1] = b.ub[i+4]; }
    return r;
}
static inline RecompMmx MMX_PUNPCKLWD(RecompMmx a, RecompMmx b) {
    RecompMmx r; int i;
    for (i = 0; i < 2; i++) { r.uw[i*2] = a.uw[i]; r.uw[i*2+1] = b.uw[i]; }
    return r;
}
static inline RecompMmx MMX_PUNPCKHWD(RecompMmx a, RecompMmx b) {
    RecompMmx r; int i;
    for (i = 0; i < 2; i++) { r.uw[i*2] = a.uw[i+2]; r.uw[i*2+1] = b.uw[i+2]; }
    return r;
}
static inline RecompMmx MMX_PUNPCKLDQ(RecompMmx a, RecompMmx b) {
    RecompMmx r; r.ud[0] = a.ud[0]; r.ud[1] = b.ud[0]; return r;
}
static inline RecompMmx MMX_PUNPCKHDQ(RecompMmx a, RecompMmx b) {
    RecompMmx r; r.ud[0] = a.ud[1]; r.ud[1] = b.ud[1]; return r;
}
static inline RecompMmx MMX_PACKSSWB(RecompMmx a, RecompMmx b) {
    RecompMmx r; int i;
    for (i = 0; i < 4; i++) r.b[i]     = recomp_sat_i8(a.w[i]);
    for (i = 0; i < 4; i++) r.b[i + 4] = recomp_sat_i8(b.w[i]);
    return r;
}
static inline RecompMmx MMX_PACKUSWB(RecompMmx a, RecompMmx b) {
    RecompMmx r; int i;
    for (i = 0; i < 4; i++) r.ub[i]     = recomp_sat_u8(a.w[i]);
    for (i = 0; i < 4; i++) r.ub[i + 4] = recomp_sat_u8(b.w[i]);
    return r;
}
static inline RecompMmx MMX_PACKSSDW(RecompMmx a, RecompMmx b) {
    RecompMmx r; int i;
    for (i = 0; i < 2; i++) r.w[i]     = recomp_sat_i16(a.d[i]);
    for (i = 0; i < 2; i++) r.w[i + 2] = recomp_sat_i16(b.d[i]);
    return r;
}

/* -- word insert / extract / shuffle ----------------------------- */
static inline RecompMmx MMX_PSHUFW(RecompMmx a, uint32_t imm) {
    RecompMmx r; int i;
    for (i = 0; i < 4; i++) r.uw[i] = a.uw[(imm >> (i * 2)) & 3];
    return r;
}
static inline RecompMmx MMX_PINSRW(RecompMmx a, uint32_t v, uint32_t imm) {
    RecompMmx r = a; r.uw[imm & 3] = (uint16_t)v; return r;
}
static inline uint32_t MMX_PEXTRW(RecompMmx a, uint32_t imm) {
    return (uint32_t)a.uw[imm & 3];
}
static inline uint32_t MMX_PMOVMSKB(RecompMmx a) {
    uint32_t m = 0; int i;
    for (i = 0; i < 8; i++) if (a.ub[i] & 0x80) m |= (1u << i);
    return m;
}
static inline RecompMmx MMX_PSADBW(RecompMmx a, RecompMmx b) {
    RecompMmx r; int i; uint32_t s = 0;
    for (i = 0; i < 8; i++)
        s += (uint32_t)(a.ub[i] > b.ub[i] ? a.ub[i] - b.ub[i] : b.ub[i] - a.ub[i]);
    r.q = 0; r.uw[0] = (uint16_t)s;
    return r;
}

#endif /* x86-64 MMX intrinsics */

#define xmm0 g_xmm0
#define xmm1 g_xmm1
#define xmm2 g_xmm2
#define xmm3 g_xmm3
#define xmm4 g_xmm4
#define xmm5 g_xmm5
#define xmm6 g_xmm6
#define xmm7 g_xmm7
#define mm0 g_mm0
#define mm1 g_mm1
#define mm2 g_mm2
#define mm3 g_mm3
#define mm4 g_mm4
#define mm5 g_mm5
#define mm6 g_mm6
#define mm7 g_mm7
/* ebp is NOT global - it's local in each function.
 * For __SEH_prolog/epilog, use g_seh_ebp to bridge. */
#endif

/* ================================================================
 * Forward declarations for translated functions
 *
 * These are generated by the recompiler and included per-file.
 * The recomp_funcs.h header (generated) declares all translated
 * function prototypes.
 * ================================================================ */

/* An instruction the lifter has no translation for.
 *
 * The lifter used to emit a bare "TODO: mnemonic" C comment at such a site,
 * and a comment is a no-op: the instruction vanished, the guest carried
 * on, and nothing at runtime could say the site had been reached. Wreckless
 * died inside RtlAllocateHeap because `bsf` was a comment; Half-Life 2 painted
 * its intro red because `cvtpi2ps` was. Each was found by working backwards
 * from a subsystem failure that had nothing to do with the cause.
 *
 * Now the site calls this, with the instruction text and its guest address.
 * The instruction is STILL a no-op -- this changes no behaviour -- but the run
 * says which untranslated sites it reached, how often, and with what register
 * state, and with RECOMP_UNIMPL_TRAP=1 it stops at the first one. The lifter
 * keeps the comment beside the call so `grep TODO:` over a gen tree still
 * enumerates every site whether or not it is ever reached. */
void recomp_unimpl(const char *text, uint32_t va);
#define RECOMP_UNIMPL(_text, _va) recomp_unimpl((_text), (_va))

#endif /* RECOMP_TYPES_H */
