# Guest stack switching

> Part of the [Documentation Index](../INDEX.md)

Fibers, coroutines and job schedulers that switch stacks by hand, carried with no title code (XBA-101).

## The problem

Lifted code keeps its return path on the host stack: a guest `call` is a C call, a guest `ret` a C return (see
[register-model.md](register-model.md)). A title that switches stacks by hand breaks that. Fable's loader and scripts
run as fibers through this function:

```asm
cli
push ebx / push ebp / push esi / push edi / push dword fs:[0]
xchg esp, [0x00990A8C]          ; store this side's esp, load the other side's
pop dword fs:[0] / pop edi / pop esi / pop ebp / pop ebx
sti
ret                             ; continues on the other stack
```

Lifted, that `ret` is a C return to the caller on the *old* stack, with the other side's registers: the resumer came
straight back and the fiber never ran. Fable needed a hand-written replacement of this function
(`profiles/titles/4d5300d1/overrides.c`, by address) to boot past its first load. Many engines of the era have a job or
script scheduler built the same way, and XAPI's own `SwitchToFiber` has the same shape (`mov [cur], esp` /
`mov esp, [next]` / `ret 4`).

## One host stack per guest stack

**Lifter** (`tools/recomp/lifter.py`, `stack_switch_sites`). An instruction that loads esp from memory is a switch:

| Switch | Not a switch |
|---|---|
| `xchg esp, [mem]`, `xchg [mem], esp` | `mov esp, ebp`, `lea esp, [ebp-N]` (epilogues) |
| `mov esp, [mem]` with any base but ebp | `mov esp, [ebp-18h]` (the `__except` block restoring its own frame's esp) |
| `mov reg, [mem]` then `mov esp, reg` (no branch between) | arithmetic on esp (`_chkstk`, `_alloca_probe`) |
| | `pop esp` (compilers only emit it to undo their own `push esp`), `xchg esp, reg` |

A function with a switch notes, around the load, the esp it leaves (`_ss_save`), the esp it lands on (`_ss_load`) and
where (`_ss_site`); at entry, the return address it was called with (`_ss_entry`). Its `ret` then calls
`recomp_stack_switch_ret(...)` before the usual `esp += 4; return;`. The prepare log names each one:
`stack switch: sub_0004B440 loads esp from memory at 0x0004B44C (carried at its ret)`.

**Runtime** (`src/kernel/recomp_stack_switch.c`). Each host thread that switches keeps a table of contexts: its own
stack is context 0, every other one owns a host stack (`mmap`, 8 MB by default, committed as it is used, a guard page
below). At the ret of a switching function:

- the side being left is **suspended** inside that call, keyed by the esp it left and the return address it was called
  with, plus a copy of its guest stack (« Twins »);
- the guest esp it loaded and the address the ret pops pick the side to run: a suspended context with that esp and that
  return address is **resumed** -- it comes back out of the call it was suspended in, and its own function pops its
  return address as usual;
- otherwise a **new** context starts on a fresh host stack at the address the ret pops (a fiber's entry), with esp past
  it. When that function returns, the context continues where its ret went (the return address it was entered with),
  as the guest would: a coroutine whose body returns into an exit routine that switches away ends that way.

Guest registers need nothing: they are per host thread (`g_cpu`) and the switch stays on the thread, so what the
switching function popped is what the other side sees. ebp, a C local, travels through `g_ebp` / `g_seh_ebp` like at
any ret.

**Twins.** An engine that copies each fiber's stack bytes into one shared area (Fable) parks every fiber at the same
esp, returning to the same yield: both keys match several contexts. The one whose saved stack bytes are the guest
stack now is resumed -- the engine copied that fiber's bytes back before switching to it. Two rules keep that
comparison honest:

- It starts **past what the switching function popped** before its ret (the registers it restores). Those bytes are
  dead by then and can have been written over: Fable's switch ends `pop ... / sti / ret`, the `sti` lets in a posted
  interrupt (XBA-111), and its handler runs on that stack, below the return address. Compared, they made every
  candidate score 0, the context parked last was resumed for whichever fiber the engine meant, and it returned into
  another fiber's callers (wild indirect calls and a divide error some seconds into Fable's AutoSave load).
- On a thread whose contexts share a stack area (a new stack starts where another one started or inside a parked one,
  or two contexts are parked under the same keys) the copy is the context's **whole** stack, from the esp it left up
  to the esp it started with (up to 1 MB); elsewhere it is the first 64 bytes. Fibers that run the same job park
  under the same frames and can differ only further up; two that agree on every byte are interchangeable.
  `RECOMP_STACK_SWITCH_WHOLE=0` compares the first 64 bytes only.

The log says when the first 64 bytes would not have been enough (`[STACK] K of N contexts parked at esp ... agree on
their first 64 bytes; the whole stack (B bytes) names the one to resume`, four times), and a resume that is not an
exact match (`[STACK] N contexts parked at esp ... resuming the closest`): that one means a context is about to run
on bytes that are not its own.

**What cannot be carried** is the old behaviour (the plain C return), said once in the log and recorded in the
discovery file as a `stack_switch` entry, so the compatibility matrix and the app name the blocker:

| `why` | When |
|---|---|
| `resumes where no context is parked and no function starts` | the ret goes into the middle of a function and no context is parked there (also recorded as an `icall` entry: if it is in fact a function the next prepare seeds it) |
| `no ret after the esp load in the function` | the function leaves by a jump after the switch (lifter: `recomp_stack_switch_unhandled`) |
| `a new stack returned into code with no function` | a new context's chain of returns reached an address with no function (the process stops: there is nothing to return to) |
| `this host has no stack switch` | Windows and 32-bit hosts (no host switch written for them yet) |
| `no host stack for a new context` | `mmap` failed |

Log lines: `[STACK] context N: new guest stack at esp ..., starts at ... (switch at ...; K started)` for the first four
and then every power of two.

## Coroutines made of setjmp / longjmp

Psychonauts runs each Lua script on a stack of its own, with no switching function and no `ret` to switch at:

```c
resume(co): copy = co->buf;                 // what the coroutine left there
            if (setjmp(co->buf) == 0) {     // the way back
                if (co is new) { back = co->buf; esp = co->top; run(co); longjmp(back); }
                longjmp(copy); }
yield(co):  copy = co->buf;  if (setjmp(co->buf) == 0) longjmp(copy);
```

**Starting one.** The esp load is from the function's own frame (`mov esp, [ebp-0Ch]`), like the `__except` block's
`mov esp, [ebp-18h]`. `stack_entry_sites` (lifter) takes it for another stack only in a function that calls the CRT's
setjmp, and only when something other than esp is stored in that slot and esp never is. The rest of the function has
to run on a host stack of its own while this frame stays for the longjmp back, so after the load the function calls
`recomp_stack_switch_here`: it starts a context that **enters the same function again**, whose entry
(`recomp_stack_switch_entered`) jumps to the label after the load with the same ebp. If the function returns on the new
stack instead of jumping, the frame that started it returns. An esp inside the function's own frame is no other stack:
it goes on in place. A context that starts at the top of a stack where another one started takes its place: the guest
is about to write over that one.

**Going back and forth.** A guest `longjmp` is a native one, to the buffer taken at the guest `setjmp`
(`recomp_setjmp_slot`, `recomp_guest_longjmp` in `xbox_memory_layout.c`). The guest jumps through *copies* of its
buffers, and one buffer is armed by both sides in turn, so a slot is found by what the buffer holds (esp and ebp), then
by its address. Each slot names the context it was armed on: when that is another one, `recomp_stack_switch_jump` parks
the running side, runs that context, and the native jump is made there, on its own stack. A slot dies when its frame
does: a setjmp or a landing at an esp above it on the same guest stack.

The prepare log says `stack switch: sub_... goes on on another stack at 0x... (setjmp coroutine)`.

## Limits

- **setjmp / longjmp** across guest stacks works as long as the context that armed the buffer is parked (above). When
  it was dropped, or the host has no stack switch, the guest's own longjmp runs instead, as for a buffer with no native
  counterpart: it moves esp but leaves the C frames.
- **SEH resumption must not cross host stacks either.** Resuming into a lifted function after an exception (XBA-112:
  a `_setjmp` anchor per EH frame, `longjmp` to it) is the same native longjmp and has the same limit: an exception
  raised on one guest stack whose handler frame lives on another (a handler registered by the fiber's creator, reached
  through a chain that spans stacks) cannot be resumed natively. Every switch therefore hands the dispatcher the
  context id as its host stack token (`xbox_SehSetHostStack`) and the guest stack's bounds (`xbox_SehSetGuestStack`:
  the side left keeps its own, a new stack in a heap block gets its top, any other is unknown). Each anchor records
  the token it was taken under, and a resume under another one is refused and reported (`[SEH] resume at ... refused:
  its anchor is on another host stack`), the exception then being unhandled. Within one guest stack nothing changes.
  [seh-handling.md « Other stacks »](seh-handling.md).
- **One host thread.** Contexts never leave the thread they were made on: lifted code caches the address of the
  thread's `g_cpu` across calls (one TLS lookup per function), so a frame resumed on another thread would run on the
  first thread's registers. An engine that resumes a fiber on another thread than the one that last ran it gets a new
  context there (and the parked one is never resumed); none of the Xbox titles we know does it.
- **Contexts are not freed while the thread lives.** The guest never says a fiber is dead; a context is parked until it
  is resumed. At `RECOMP_STACK_SWITCH_MAX` (default 1024) contexts the one parked longest is dropped and its host stack
  reused for the new one (`[STACK] ... dropping the one parked longest`); resuming a dropped one later is the
  « resumes where no context is parked » blocker. A thread that ends gives its stacks back. **Open issue:** the one
  parked longest is not known to be dead -- a live fiber that waits long (a loader parked for the whole of a level)
  would be dropped and its next resume would miss; an engine that makes and drops fibers without end will get there.
  Each context of a thread with a shared stack area also keeps its stack snapshot (up to 1 MB) while it lives.
- **Host stack size** is fixed per context (`RECOMP_STACK_SWITCH_STACK_MB`): deep recursion on a fiber overflows into
  the guard page (SIGSEGV), where on the thread's own stack it would have had `RECOMP_THREAD_STACK_MB`.

## Switches

| Variable | Default | What it does |
|---|---|---|
| `RECOMP_STACK_SWITCH=0` | on | The behaviour before XBA-101: the switch's ret is a plain C return. Read once. |
| `RECOMP_STACK_SWITCH_STACK_MB=N` | 8 | Host stack of each context, 1 to 256 MB, reserved and committed as used. |
| `RECOMP_STACK_SWITCH_MAX=N` | 1024 | Contexts per thread before the one parked longest is dropped (4 to 65536). |
| `RECOMP_STACK_SWITCH_WHOLE=0` | 1 | A/B: twins are told apart by their first 64 bytes only, as before. |

## Tests

- `tests/stack_switch`: the runtime against guest code in the shape the lifter emits -- two coroutines (10,000
  rounds), copy-stack twins (Fable's shape; then twins alike over their first 64 bytes), a body returning into an exit routine, a switch with nowhere to go
  (recorded), another host thread; `RECOMP_STACK_SWITCH=0`; and `RECOMP_STACK_SWITCH_WHOLE=0`, under which the
  twins alike over their first 64 bytes are mixed up (checked as such). x86-64 and arm64 (qemu).
- `tests/setjmp_coroutine`: 70 coroutines made of setjmp in turn, yielding from under several frames, ending and starting
  again on the same stacks; one that starts another; a return from the new stack; a jump through a copy of a buffer.
- `tools/recomp/test_stack_switch.py`: what is a switch and what is not, what the lifter emits.
- `tools/compat/test_e2e.py::test_two_coroutines_switch_stacks` (`XBA_E2E=1`): a synthetic XBE of ours with two
  coroutines, through the whole pipeline -- the prepare marks the switch, the runtime starts the second coroutine, the
  first sees it run between each of its 1,000 switches and leaves; with `RECOMP_STACK_SWITCH=0` it spins.
