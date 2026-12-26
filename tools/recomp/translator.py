"""
Function-level x86 → C translator.

For each function:
1. Read raw bytes from XBE
2. Disassemble with Capstone
3. Build basic blocks
4. Lift each block to C statements
5. Generate a complete C function

Produces compilable C code using recomp_types.h macros.
"""

import bisect
import json
import glob
import os
import re
import struct
import sys
import zlib

# Import the functions, not the VA constants: configure_from_xbe() rebinds those
# at startup, so a by-value import would freeze the fallback layout.
from .config import va_to_file_offset, is_code_address
from . import config as _config
from .disasm import Disassembler
from .seh_frames import analyze_seh_frame
from . import stack_fast
from .lifter import (Lifter, lift_basic_block, block_flag_out_state,
                     detect_seh_helpers,
                     _RESULT_SNAPSHOT_SETTERS, _as_addr_set,
                     detect_setjmp_helpers, _func_ident, _operand_width,
                     publish_flags, stack_switch_sites, stack_entry_sites, ret_cleanup, _rotate_sets_of,
                     _is_rep_compare)


# Float compares snapshot at the compare as well, and their conditions read
# nothing else: comiss/ucomiss/comisd/ucomisd store both operands into the
# doubles _fca/_fcb (a float widens to double exactly, and the ordered and
# unordered forms set identical flags), and the fcomi family stores the
# ordering into g_fp_cmp. So a join of any two members of one family is the
# same state whatever the operands were.
_SSE_COMPARES = frozenset({"comiss", "ucomiss", "comisd", "ucomisd"})
_FPU_COMPARES = frozenset({"fcomi", "fcomip", "fcompi", "fucomi", "fucomip", "fucompi"})
# String compares set every flag; behind a rep prefix (another mnemonic) a
# zero count sets none.
_STRING_COMPARES = frozenset({"cmpsb", "cmpsw", "cmpsd", "scasb", "scasw", "scasd"})


def _merge_flag_states(states):
    """Merge comparable snapshots without requiring identical source operands.

    CMP/TEST save their operands into function-local _fa/_fb/_fas/_fbs at
    runtime. A shared consumer can use whichever predecessor executed. Keep
    operation and width equal because sign/parity handling depends on them;
    arithmetic states still reconstruct operands and cannot use this merge.

    Float compares join the same way (see _SSE_COMPARES). Without that, a jbe
    after "comiss xmm3, xmm0" on one edge and "comiss xmm0, xmm3" on the other
    -- MSVC's shape for a clamp whose direction depends on a sign -- fell back
    to the never-assigned _flags, and the clamp always fired. T()NY zeroed its driven wheels' torque that way; the car crawled.
    """
    if not states or any(not state or not state[0] for state in states):
        return None
    first = states[0]
    if all(state == first for state in states[1:]):
        return first
    for family in (_SSE_COMPARES, _FPU_COMPARES):
        if all(state[0] in family for state in states):
            return first
    if first[0] in ("cmp", "test") and len(first[1]) == 2:
        width = _operand_width(first[1][0]) or _operand_width(first[1][1])
        for kind, ops in states[1:]:
            if kind != first[0] or len(ops) != 2:
                return None
            if (_operand_width(ops[0]) or _operand_width(ops[1])) != width:
                return None
        return first
    return _merge_zero_flag(states)


def _merge_zero_flag(states):
    """Predecessors that disagree on the operation but not on the zero flag.

    `sub eax, ecx` reaching a loop head by fall-through and `dec eax` reaching
    it by the back edge are different setters, so the state cannot be
    inherited as itself -- yet both leave ZF as (eax == 0), which is the whole
    of what a je or jne there is asking.

    Every setter in ZF_FROM_DEST publishes its result into _fa at the
    destination's width, and the consumer (_make_condition) answers ZF as
    (_fa == 0) -- never by reading the register again, which the join is free
    to reload before the branch (KOTOR's `x % 2` parity test did). The merge
    still requires every predecessor to name the same destination register:
    the name carries the width, so `dec al` and `sub eax, ecx` do not merge,
    and _fa then has one meaning whichever edge ran.

    The marker is deliberately narrow: only ZF is answerable from it, and
    _make_condition refuses everything else.
    """
    from .lifter import ZF_FROM_DEST
    dests = set()
    for setter, ops in states:
        if setter not in ZF_FROM_DEST or not ops:
            return None
        op = ops[0]
        # disasm.Operand, not a capstone operand: .type is the string "reg".
        if getattr(op, "type", None) != "reg" or not op.reg:
            return None
        dests.add(op.reg)
    if len(dests) != 1:
        return None
    return ("__zf_from_dest", [states[0][1][0]])


def _incoming_flag_state(sources, known, is_entry, caller_flags=False, join=None):
    """The flag state a block inherits, or None when it cannot be known.

    A predecessor with no computed state yet makes the result unknown rather
    than guessed: that costs a fallback condition and never a wrong one.
    An entry that reads its caller's flags (caller_flags) starts from
    g_eflags, which the caller published.

    Predecessors whose states are all known but do not merge make a join
    image when `join` (the block's address) is given: ("__join", [join,
    partial]). Each predecessor then stores the flags the block reads into
    the join's _jC_/_jZ_/_jS_/_jO_/_jP_ locals before it transfers control
    (FunctionTranslator._join_image_lines), and every consumer downstream
    answers from them -- a second setcc after the join, a lahf, a pushfd, a
    rotate's untouched ZF (XBA-317). `partial` is what the predecessors
    still agree on (_merge_zero_flag's ZF), answered first.
    """
    if is_entry and caller_flags:
        return _merge_flag_states([("eflags", []),
                                  *(known[p] for p in sources if p in known)])
    if is_entry or not sources:
        return None
    if not all(p in known for p in sources):
        return None
    merged = _merge_flag_states([known[p] for p in sources])
    if join is None or (merged and merged[0] != "__zf_from_dest"):
        return merged
    if not all(known[p] for p in sources):
        return merged
    return ("__join", [join, merged])


_REG_TOKEN = None


def _edge_flag_plan(bb, sources, known):
    """Evaluate a join's flag condition on each incoming edge instead.

    When the predecessors reach a join with states that do not merge -- a
    `test eax, eax` on one edge and a `cmp eax, 1` on the other -- no single
    condition at the join is right, and the jcc there lifted to the _flags
    fallback, which nothing assigns: the branch was never taken. But each
    predecessor knows its own state, so each can compute the join's
    condition itself just before it transfers control, into a variable the
    join then tests.

    Returns (consumer mnemonic, {predecessor: condition}) or None. Only the
    first flag reader of the join counts, and only when every predecessor's
    condition is known. Instructions between the join's label and that reader
    must leave the flags alone, and when there are any, a condition that reads
    a live register (rather than a compare snapshot) is refused, because those
    instructions may have changed it.
    """
    import re
    from .lifter import (_EFLAGS_PRESERVE, _make_condition, _make_setcc_value,
                         _make_cmovcc_cond)
    global _REG_TOKEN
    if _REG_TOKEN is None:
        _REG_TOKEN = re.compile(
            r"\b(e?[abcd]x|[abcd][lh]|e?[sd]il?|e?[sb]pl?|xmm\d|MEM\w*|LO8|HI8)\b")
    if not sources or not all(known.get(p) for p in sources):
        return None
    consumer, before = None, 0
    for insn in bb.instructions:
        m = insn.mnemonic
        if insn.is_cond_jump:
            if m in ("jecxz", "jcxz", "loop", "loope", "loopne", "loopz", "loopnz"):
                return None
            consumer = insn
            break
        if m.startswith("set") or m.startswith("cmov"):
            consumer = insn
            break
        if (m in _EFLAGS_PRESERVE and not insn.is_branch and not insn.is_call
                and not insn.is_ret):
            before += 1
            continue
        return None
    if consumer is None:
        return None
    m = consumer.mnemonic
    conds = {}
    for p in sources:
        setter, ops = known[p]
        if consumer.is_cond_jump:
            r = _make_condition(m, setter, ops)
            c = r[0] if r else None
        elif m.startswith("set"):
            c = _make_setcc_value(m, setter, ops)
        else:
            c = _make_cmovcc_cond(m, setter, ops)
        if not c or (before and _REG_TOKEN.search(c)):
            return None
        conds[p] = c
    return m, conds


def write_if_changed(path, text):
    """Write text to path only when it differs from what is already there.

    Every regen rewrites all 54 chunks of generated C. If the bytes are
    identical the mtime bump still forces the compiler to redo the whole
    365 MB at /O2, which is minutes of a saturated box for a one-function
    change. Comparing first makes an unchanged chunk free.

    Returns True if the file was written.
    """
    try:
        with open(path, "r", encoding="utf-8") as f:
            if f.read() == text:
                return False
    except OSError:
        pass
    with open(path, "w", encoding="utf-8") as f:
        f.write(text)
    return True


# Hooked starts are protected before boundary repair by the CLI.
ENTRY_HOOKS = set()


def _is_safe_icall(line):
    return any(name + "(" in line for name in (
        "RECOMP_ICALL_SAFE", "RECOMP_ICALL_SAFE_AT",
        "RECOMP_ICALL_SAFE_CC", "RECOMP_ICALL_SAFE_AT_CC"))


def _fixup_icall_esp_save(lines):
    """
    Post-process generated C lines to insert _icall_esp save points.

    When RECOMP_ICALL_SAFE is used, we need to save g_esp BEFORE any
    args are pushed so the macro can restore it on lookup failure.

    Scans backwards from each RECOMP_ICALL_SAFE line to find consecutive
    PUSH32 lines (the arg pushes), then inserts a save before the first.

    A push of a callee-saved register can be either the function saving it or
    an argument that happens to live in it, and the two need telling apart:
    absorbing a save makes the failure path rewind g_esp over the function's
    own frame, and the epilogue then pops its registers from too high -- silent
    caller corruption. Leaving an argument behind is the mirror image, and
    shifts the epilogue the other way.

    Push and pop counts separate them. A register popped at least as often as
    it is pushed is restored on every path out, so a push of it is a save and
    the argument run ends there -- "at least", not "exactly", because a
    function with several epilogues pops once per return path. A register
    pushed more often than it is popped has a push nobody restores -- an
    argument -- and the run absorbs it as before.

    Where that is still ambiguous, stopping early is the safer error: it
    under-rewinds, which surfaces as the detectable "epilogue never ran" leak,
    rather than as a caller silently carrying a wrong register.
    """
    import re
    saves = tuple(
        "PUSH32(esp, %s)" % reg
        for reg in ("ebx", "esi", "edi", "ebp")
        if 0 < sum("PUSH32(esp, %s)" % reg in line for line in lines)
        <= sum("POP32(esp, %s)" % reg in line for line in lines)
    )
    result = []
    # Find indices of all ICALL_SAFE lines
    icall_indices = []
    for i, line in enumerate(lines):
        if _is_safe_icall(line):
            icall_indices.append(i)

    if not icall_indices:
        return lines  # nothing to do

    # For each ICALL, determine where to insert the save
    insert_before = set()  # map: line_index → True (insert save before this line)
    for icall_idx in icall_indices:
        # The ICALL line itself is "PUSH32(esp, <retva>); RECOMP_ICALL_SAFE(...)"
        # Look backwards for consecutive lines containing PUSH32(esp,
        first_push_idx = icall_idx
        j = icall_idx - 1
        while j >= 0:
            stripped = lines[j].strip()
            # Skip blank lines
            if not stripped:
                j -= 1
                continue
            # A completed direct call ends the argument run, and must be tested
            # before the generic PUSH32 check below: a direct call is emitted as
            # "PUSH32(esp, <retva>); name();" on one line, so it also looks like
            # an argument push. Treating it as one put the _icall_esp save
            # *before* the direct call, and an ICALL that then failed rewound
            # g_esp over a call that had already returned.
            if '/* call 0x' in stripped:
                break
            # A saved callee-saved register belongs to this function's frame,
            # not to the call's arguments; the run ends here.
            if any(stripped.startswith(save) for save in saves):
                break
            # Check if this is a PUSH32 line (arg push)
            if stripped.startswith('PUSH32(esp,'):
                first_push_idx = j
                j -= 1
                continue
            # Check if this is a non-push instruction that could be part of
            # arg evaluation (e.g., "eax = MEM32(...);") - these are interleaved
            # with pushes in the x86 code. We need to look past them.
            # Stop at labels, gotos, other control flow, or other ICALL lines.
            if (re.match(r'^loc_[0-9A-Fa-f]+:', stripped) or
                'goto ' in stripped or
                'RECOMP_ICALL' in stripped or
                'return;' in stripped or
                stripped.startswith('if (') or
                stripped.startswith('POP32(')):
                break
            # It's an interleaved computation - skip past it
            j -= 1
            continue

        insert_before.add(first_push_idx)

    # Build result with saves inserted
    for i, line in enumerate(lines):
        if i in insert_before:
            # Determine indentation from the current line
            indent = line[:len(line) - len(line.lstrip())]
            result.append(f"{indent}{{ uint32_t _icall_esp = g_esp;")
        result.append(line)
        if _is_safe_icall(line):
            indent = line[:len(line) - len(line.lstrip())]
            result.append(f"{indent}}}")

    return result


# The x87 stack accessors the lifter's output is written against. Module-level
# so tools/conformance emits byte-identical macros: a harness with its own copy
# would still pass after these changed, which is the dangerous direction.
FP_STACK_MACROS = [
    "    #define fp_push(v) do { double _fp_value = (v); \\",
    "        g_fp_top = (g_fp_top + 7u) & 7u; \\",
    "        g_fp_stack[g_fp_top] = _fp_value; } while (0)",
    "    #define fp_pop() (g_fp_top = (g_fp_top + 1u) & 7u)",
    "    #define fp_top() g_fp_stack[g_fp_top]",
    "    #define fp_st(i) g_fp_stack[(g_fp_top + (i)) & 7u]",
    "    #define fp_st1() fp_st(1)",
    "    #define fp_abstop() (g_fp_top & 7u)",
    # The same accessors on C locals (FP_STACK_LOCALS), for a run of x87
    # instructions inside one basic block (lifter.py _x87_local_regions,
    # XBA-238). fpl_load copies the eight slots in, relative to TOP (_fs[k] is
    # st(k) at the load); at the end of the run fpl_store writes back each
    # slot the run wrote and fpl_settop TOP, when it moved. _ft starts at 0 at
    # every load and only moves by constants in straight-line code, so every
    # index folds to a constant and the compiler keeps the slots in host
    # registers; the loads nobody reads are dead.
    "    #define fpl_load() do { _fT = (unsigned)g_fp_top & 7u; _ft = 0u; \\",
    "        _fs[0] = g_fp_stack[_fT]; _fs[1] = g_fp_stack[(_fT + 1u) & 7u]; \\",
    "        _fs[2] = g_fp_stack[(_fT + 2u) & 7u]; _fs[3] = g_fp_stack[(_fT + 3u) & 7u]; \\",
    "        _fs[4] = g_fp_stack[(_fT + 4u) & 7u]; _fs[5] = g_fp_stack[(_fT + 5u) & 7u]; \\",
    "        _fs[6] = g_fp_stack[(_fT + 6u) & 7u]; _fs[7] = g_fp_stack[(_fT + 7u) & 7u]; } while (0)",
    "    #define fpl_store(k) (g_fp_stack[(_fT + (k)) & 7u] = _fs[k])",
    "    #define fpl_settop() (g_fp_top = (int)((_fT + _ft) & 7u))",
    "    #define fpl_push(v) do { double _fp_value = (v); \\",
    "        _ft = (_ft + 7u) & 7u; _fs[_ft] = _fp_value; } while (0)",
    "    #define fpl_pop() (_ft = (_ft + 1u) & 7u)",
    "    #define fpl_top() _fs[_ft]",
    "    #define fpl_st(i) _fs[(_ft + (i)) & 7u]",
    "    #define fpl_st1() fpl_st(1)",
    "    #define fpl_abstop() ((_fT + _ft) & 7u)",
]

# The locals the fpl_* accessors work on: declared in the function, after
# FP_STACK_MACROS.
FP_STACK_LOCALS = [
    "    double _fs[8]; unsigned _fT = 0u, _ft = 0u; /* x87 region slots */",
    "    (void)_fs; (void)_fT; (void)_ft;",
]

FP_STACK_UNDEFS = [
    "    #undef fp_push",
    "    #undef fp_pop",
    "    #undef fp_top",
    "    #undef fp_st",
    "    #undef fp_st1",
    "    #undef fp_abstop",
    "    #undef fpl_load",
    "    #undef fpl_store",
    "    #undef fpl_settop",
    "    #undef fpl_push",
    "    #undef fpl_pop",
    "    #undef fpl_top",
    "    #undef fpl_st",
    "    #undef fpl_st1",
    "    #undef fpl_abstop",
]



def xbe_title(xbe_data, xbe_path):
    """Human-readable title for generated-file banners.

    Read from the XBE certificate so the output names the game it came from.
    These banners used to be hardcoded to "Burnout 3: Takedown" -- the toolkit
    grew out of that title -- so every other game's generated C claimed to be
    Burnout 3. Falls back to the file's basename if the certificate cannot be
    read; a banner is cosmetic and must never fail a build.
    """
    try:
        base = struct.unpack_from("<I", xbe_data, 0x104)[0]
        cert_va = struct.unpack_from("<I", xbe_data, 0x118)[0]
        off = cert_va - base + 0x0C
        name = xbe_data[off:off + 80].decode("utf-16-le").partition(chr(0))[0].strip()
        if name:
            return name
    except Exception:
        pass
    return os.path.splitext(os.path.basename(xbe_path))[0]


def seh_anchor_lines(func_va, frame):
    """C that takes a frame's resume anchor (src/kernel/xbox_seh.c).

    A native setjmp, keyed by the registration record just written to fs:[0]
    and by this function's frame pointer. A handler's jump to one of the
    frame's resume targets longjmps back here with 1 + the target's index,
    and the function goes to that label: the C frames between the raise and
    here are left for real, as the guest's own jump leaves its frames. ebp is
    read back from g_seh_ebp, where the handler's jump published it -- the
    local itself is indeterminate after a longjmp."""
    targets = ", ".join(f"0x{t:08X}u" for t in frame.resume)
    lines = [
        f"{{ static const uint32_t _seh_resume[] = {{ {targets} }};"
        f" static const recomp_seh_desc _seh_desc = {{ 0x{func_va:08X}u,"
        f" {len(frame.resume)}u, _seh_resume }}; /* {frame.kind} frame,"
        f" table 0x{frame.table:08X} */",
        "switch (RECOMP_SETJMP(*recomp_seh_anchor(MEM32(XBOX_FS_BASE), ebp,"
        " &_seh_desc))) {",
        "case 0: break;",
    ]
    for k, t in enumerate(frame.resume, 1):
        lines.append(f"case {k}: ebp = g_seh_ebp; goto loc_{t:08X};")
    lines.append("default: break; } }")
    return lines


def _seh_prologs_of(lifter):
    """Every __SEH_prolog address a lifter knows about, as a set.

    Reads SEH_PROLOGS when present and falls back to the scalar SEH_PROLOG,
    so a lifter stub that only sets the old attribute still works -- the test
    suite builds exactly such a stub, and so may callers outside this repo.
    """
    prologs = getattr(lifter, "SEH_PROLOGS", None)
    if prologs:
        return set(prologs)
    one = getattr(lifter, "SEH_PROLOG", None)
    return {one} if one is not None else set()


def load_coalescences(path):
    """Read explicit, title-local owner bounds; never guess omitted starts."""
    with open(path, encoding="utf-8") as stream:
        entries = json.load(stream)
    fields = {"start", "end", "coalesce_starts"}

    def address(value):
        if not isinstance(value, str) or not value.startswith("0x"):
            raise ValueError(f"{path}: expected a hexadecimal address string")
        number = int(value, 16)
        if not 0 <= number <= 0xFFFFFFFF:
            raise ValueError(f"{path}: address is outside the 32-bit range")
        return number

    if not isinstance(entries, list):
        raise ValueError(f"{path}: expected an array of coalescence entries")
    parsed = []
    for entry in entries:
        if (not isinstance(entry, dict) or set(entry) != fields
                or not isinstance(entry["coalesce_starts"], list)):
            raise ValueError(f"{path}: expected start, end and coalesce_starts")
        parsed.append({
            "start": address(entry["start"]),
            "end": address(entry["end"]),
            "coalesce_starts": [address(item) for item in entry["coalesce_starts"]],
        })
    return parsed


# Instructions that read or define EFLAGS, for checking what a recovered
# entry expects from its caller. Anything unlisted is treated as neither.
_FLAG_READERS = frozenset({
    "adc", "sbb", "rcl", "rcr", "pushf", "pushfd", "lahf", "into", "salc",
})
_FLAG_WRITERS = frozenset({
    "add", "sub", "cmp", "test", "and", "or", "xor", "inc", "dec", "neg",
    "shl", "sal", "shr", "sar", "mul", "imul", "bsf", "bsr", "bt", "bts",
    "btr", "btc", "cmpxchg", "xadd", "popf", "popfd", "sahf", "comiss",
    "ucomiss", "comisd", "ucomisd", "fcomi", "fcomip", "fucomi", "fucomip",
})

# The flags a call boundary hands over, in two parts: CF, which stc and clc
# set alone, and the rest, which inc and dec set without touching CF.
_CARRY = frozenset({"cf"})
_OTHER_FLAGS = frozenset({"zf"})
_ALL_FLAGS = _CARRY | _OTHER_FLAGS
_CARRY_CONDITIONS = {
    "b": _CARRY, "nae": _CARRY, "c": _CARRY,
    "ae": _CARRY, "nb": _CARRY, "nc": _CARRY,
    "be": _ALL_FLAGS, "na": _ALL_FLAGS, "a": _ALL_FLAGS, "nbe": _ALL_FLAGS,
}


def _flags_read(insn):
    """The parts of _ALL_FLAGS an instruction reads."""
    m = insn.mnemonic
    if m in ("adc", "sbb", "rcl", "rcr", "cmc", "salc"):
        return _CARRY
    if m in ("pushf", "pushfd", "lahf"):
        return _ALL_FLAGS
    if m == "into":
        return _OTHER_FLAGS
    if insn.is_cond_jump:
        if m in ("loop", "jecxz", "jcxz"):
            return frozenset()
        cc = m[4:] if m.startswith("loop") else m[1:]
    elif m.startswith("fcmov"):
        cc = m[5:]
    elif m.startswith("cmov"):
        cc = m[4:]
    elif m.startswith("set"):
        cc = m[3:]
    else:
        return frozenset()
    return _CARRY_CONDITIONS.get(cc, _OTHER_FLAGS)



def load_label_db(labels_json_path):
    """addr -> name from labels.json, for naming call targets and functions.

    String-reference labels are left out. They name data (str_<text>), the
    same text at two addresses gets the same name, and a function recovered
    at such an address -- data that decodes and ends in a ret -- was emitted
    twice under one name: Steel Battalion's two "MAIN_L" strings gave two
    `void str_MAIN_L(void)` bodies and the build stopped at C2084. Such a
    target falls back to sub_XXXXXXXX, which is unique by construction.
    """
    label_db = {}
    if labels_json_path and os.path.exists(labels_json_path):
        with open(labels_json_path, "r") as f:
            labels = json.load(f)
        for lbl in labels:
            if lbl.get("type") == "string_ref":
                continue
            label_db[int(lbl["address"], 16)] = lbl["name"]
    return label_db

_BACK_EDGE_GOTO_RE = re.compile(r"goto loc_([0-9A-Fa-f]{8});")


def _mark_back_edges(bb, stmts):
    """The block's statements with every jump back to the block's start or
    earlier -- a loop's back edge -- calling RECOMP_BACK_EDGE first, the guest
    CPU's quantum check (templates/runtime/recomp_types.h): with the lock on,
    a thread that has run its quantum with another waiting hands over there,
    as the console's timer tick preempted it; otherwise it is one relaxed
    load and a branch not taken. Blocks have one entry, so a target at or
    before the block's start is the only backward target a jump at its end
    can have."""
    va = bb.instructions[-1].address if bb.instructions else bb.start

    def mark(m):
        target = int(m.group(1), 16)
        if target > bb.start:
            return m.group(0)
        return "{ RECOMP_BACK_EDGE(0x%08Xu); goto loc_%08X; }" % (va, target)

    out = None
    for i, stmt in enumerate(stmts):
        if "goto loc_" not in stmt:
            continue
        new = _BACK_EDGE_GOTO_RE.sub(mark, stmt)
        if new != stmt:
            if out is None:
                out = list(stmts)
            out[i] = new
    return stmts if out is None else out


def _mark_poll_loops(bb, stmts):
    """A block that is nothing but `test dword [mem], imm ; jne/je <itself>`
    polls one memory word until another thread (or the hardware) changes it:
    XDK D3D's KickOff sets the PFB flush bit and spins on it until the GPU
    clears it. Nothing in such a loop tells the runtime the thread is waiting,
    so it burnt a host core and the thread it waited for had to be polled for
    in turn. The back edge calls RECOMP_POLL_WAIT (templates/runtime/
    recomp_types.h) with the word, the mask and which way the loop waits; the
    runtime may block there until the word can have changed, and the loop
    then tests it again, so the flags are the instruction's own."""
    insns = bb.instructions
    if len(insns) != 2:
        return stmts
    test, jcc = insns
    if test.mnemonic != "test" or jcc.mnemonic not in ("jne", "jnz", "je", "jz"):
        return stmts
    if jcc.jump_target != bb.start or len(test.operands) != 2:
        return stmts
    mem, imm = test.operands
    if (mem.type != "mem" or imm.type != "imm" or mem.mem_size != 4
            or getattr(mem, "mem_seg", None)):
        return stmts
    from .lifter import _fmt_mem
    hook = "RECOMP_POLL_WAIT(%s, 0x%Xu, %d, 0x%08Xu); " % (
        _fmt_mem(mem), imm.imm & 0xFFFFFFFF,
        1 if jcc.mnemonic in ("jne", "jnz") else 0, jcc.address)
    goto = "goto loc_%08X;" % bb.start
    out = list(stmts)
    for i, stmt in enumerate(out):
        if goto in stmt:
            out[i] = stmt.replace(goto, "{ " + hook + goto + " }", 1)
            return out
    return stmts


# A register of the APU at a constant address: _fmt_mem writes it as the signed
# number, or in hex when the operand is an address of the image's or a moffs. Up to 0xFE82FFFF the runtime traps the accesses (a host fault each,
# microseconds); above lie the DSPs' memories, plain RAM.
_APU_REG = re.compile(r"(?<![A-Za-z0-9_&])MEM(8|16|32)\((-\d+|0xFE8[0-2][0-9A-F]{4}u?)\)")
_APU_REG_WRITE = re.compile(r"MEM(8|16|32)\((-\d+|0xFE8[0-2][0-9A-F]{4}u?)\) = ([^;]*);")
# A store through a pointer, in a function that holds an APU register's address.
_APU_PTR_WRITE = re.compile(r"MEM32\((e(?:ax|bx|cx|dx|si|di)(?: \+ -?(?:0x)?[0-9A-Fa-f]+)?)\) = ([^;]*);(\s*(?:/\*.*\*/)?)$")


def _apu_va(text):
    return int(text.rstrip("u"), 0) & 0xFFFFFFFF


def _holds_apu_address(instructions):
    """Whether the function has a register of the APU's address as a value (a
    pointer it walks: DirectSound writes a voice's fifteen filter words so)."""
    return any(op.type == "imm" and 0xFE800000 <= op.imm & 0xFFFFFFFF < 0xFE830000
               for insn in instructions if insn.mnemonic in ("mov", "push", "add", "lea")
               for op in insn.operands)


def _apu_pointer(stmt):
    """A 32-bit store through a register, checked for an APU register first."""
    m = _APU_PTR_WRITE.match(stmt)
    return f"RECOMP_APU_ST32({m[1]}, {m[2]});{m[3]}" if m else stmt


def _direct_apu(stmt):
    """`stmt` with its accesses to APU registers at constant addresses made calls
    of the runtime (recomp_apu_read / recomp_apu_write) instead of loads and
    stores that fault. DirectSound's register code is all of this shape. A
    statement of any other shape is left as it is: the trap serves it."""
    code, sep, note = stmt.partition("/*")
    if "MEM" not in code or not any(0xFE800000 <= _apu_va(a) < 0xFE830000
                                    for _, a in _APU_REG.findall(code)):
        return stmt

    def read(m):
        va = _apu_va(m[2])
        if not 0xFE800000 <= va < 0xFE830000:
            return m[0]
        return f"recomp_apu_read(0x{va:08X}u, {int(m[1]) // 8})"

    head = ""
    w = _APU_REG_WRITE.match(code)
    if w:
        va = _apu_va(w[2])
        value = _APU_REG.sub(read, w[3])
        if 0xFE800000 <= va < 0xFE830000:
            head = f"recomp_apu_write(0x{va:08X}u, (uint32_t)({value}), {int(w[1]) // 8});"
        else:
            head = f"MEM{w[1]}({w[2]}) = {value};"
        code = code[w.end():]
    if re.search(r"MEM(?:8|16|32)\((?:-\d+|0xFE8[0-2][0-9A-F]{4}u?)\)\s*(?:=(?!=)|\+\+|--|[-+*/&|^]=|<<=|>>=)|(?:\+\+|--)MEM", code):
        return stmt
    return head + _APU_REG.sub(read, code) + sep + note


class FunctionTranslator:
    """Translates individual x86 functions to C source code."""

    STRONG_ENTRY_METHODS = frozenset({
        "entry_point", "call_target", "indirect_call_slot",
        "seed_vtable_thunk", "static_indirect_table",
        "prologue", "prologue_alt",
        "tail_jump_target", "tail_jump_alias",
        "imm_ref_target", "data_ptr_target",
        "external_coalescence",
    })

    def __init__(self, xbe_data, func_db, label_db=None, classification_db=None,
                 abi_db=None, seh_prolog=None, seh_epilog=None,
                 setjmp_fn=None, longjmp_fn=None,
                 trace_functions=None, force_returns=None, icall_sites=None):
        """
        xbe_data: bytes - raw XBE file contents
        icall_sites: dict - call-site VA -> [target VAs] a recorded run saw
                     that site reach (tools.recomp.icall_feedback merge)
        func_db: dict - addr → function info from functions.json
        label_db: dict - addr → name from labels.json
        classification_db: dict - addr → classification from identified_functions.json
        abi_db: dict - addr → ABI info from abi_functions.json
        seh_prolog/seh_epilog: override the detected SEH helper addresses
        """
        self.xbe_data = xbe_data
        self.func_db = func_db
        self._force_cf = set()      # functions lifted again with the carry (translate_function)
        self.icall_sites = dict(icall_sites or {})
        self.label_db = label_db or {}
        self.classification_db = classification_db or {}
        self.abi_db = abi_db or {}
        self.trace_functions = set(trace_functions or ())
        self.force_returns = dict(force_returns or {})
        self.disasm = Disassembler()
        self.lifter = Lifter(func_db=func_db, label_db=label_db, abi_db=abi_db,
                             xbe_data=xbe_data, seh_prolog=seh_prolog,
                             setjmp_fn=setjmp_fn, longjmp_fn=longjmp_fn,
                             seh_epilog=seh_epilog)
        self.owned_function_starts = set()
        self.recovered_function_starts = set()
        self.coalesced_function_starts = set()
        self.protected_function_starts = set()
        self.jump_table_entry_starts = set()
        self._recovered_cfg = {}
        # Callbacks accepted on an immediate alone, whose own edges stay weak.
        self._weak_function_starts = set()
        self._reach_memo = {}
        self._ownership_ready = False
        # (start, end) bodies already reported as ending past their code
        # section's readable bytes, so each is named once.
        self._unreadable_reported = set()
        # (end, last instruction) of cut bodies already warned about: the
        # tail_jump_aliases that share a cut parent's end would repeat it.
        self._teardown_reported = set()
        # Bodies that run off their end with nowhere to go, by start: the
        # address of their last instruction. Each ends in a
        # recomp_cut_body trap (WP2); translate_batch_split counts them.
        self.cut_bodies = {}
        self.stack_fast_functions = set()     # XBA-307
        self.stack_fast_skipped = {}          # va -> why not
        # Exception frames whose handler targets no function enters, by the
        # frame's function: the targets (_seh_frame_of, XBA-139).
        self.seh_lost = {}
        # _flag_boundaries, computed once the function list is final.
        self._flag_plan = None
        # _park_plan (XBA-247), the same way.
        self._park_plan_cache = None
        # The guest CPU's quantum check at every loop back edge
        # (RECOMP_BACK_EDGE), with --back-edge-yield; off, edges stay bare.
        self.back_edge_yield = False
        # XBA-112: a function whose exception frame has resume targets takes
        # a native setjmp anchor after registering it (see seh_anchor_lines).
        # --no-seh-anchors turns that off: a resume is then refused at run
        # time instead of costing every call of such a function a setjmp.
        self.seh_anchors = True
        self._seh_frame = None
        self._seh_reported = set()

    def discover_static_indirect_targets(self, *, coalescing=False):
        """Recover callbacks and the gap entries their bodies reference."""
        self._flag_plan = None
        self._park_plan_cache = None
        # _recover_cfg reads only the image, so one run can share results.
        self._reach_memo = {}
        callers = None
        while True:
            before = set(self.func_db)
            self._discover_static_indirect_targets(coalescing, callers)
            callers = set(self.func_db) - before
            if not callers:
                self._reach_memo = {}
                return self.recovered_function_starts

    def _reach(self, start, end):
        """Return the table-aware CFG of [start, end), once per discovery run."""
        if (start, end) not in self._reach_memo:
            self._reach_memo[start, end] = self._recover_cfg(
                start, end, set(), set(), coalescing=True)
        return self._reach_memo[start, end]

    _NUMBER = re.compile(r"(-?)\b(0x[0-9a-fA-F]+|[0-9]+)\b")

    def _may_name_code(self, raw_bytes, start, end):
        """Whether the static-indirect pass can learn anything from this
        body's linear decode (XBA-209): it has an indirect call (a callback
        table needs one), or a push or mov carries a number that is a code
        address not yet a function (a stored callback). Decided on the lite
        decode (mnemonics and operand text, the same instruction stream),
        conservatively: every number in the operand text counts, so a body
        this refuses is one the full decode finds nothing in either, and the
        pass skips the detailed decode of most functions."""
        func_db = self.func_db
        for insn in self.disasm.scan_function(raw_bytes, start, end):
            m = insn.mnemonic
            if m == "call":
                if insn.call_target is None:
                    return True
            elif m == "push" or m == "mov":
                for neg, num in self._NUMBER.findall(insn.op_str):
                    v = int(num, 16) if num[:2] in ("0x", "0X") else int(num)
                    for imm in ((v & 0xFFFFFFFF, (-v) & 0xFFFFFFFF) if neg
                                else (v & 0xFFFFFFFF,)):
                        if imm not in func_db and is_code_address(imm):
                            return True
        return False

    @staticmethod
    def _stored_immediate(insn):
        """Return the immediate a push or memory store passes, if any."""
        operands = insn.operands
        if insn.mnemonic == "push" and operands:
            source = operands[0]
        elif (insn.mnemonic == "mov" and len(operands) >= 2
                and operands[0].type == "mem"):
            source = operands[1]
        else:
            return None
        return source.imm if source.type == "imm" else None

    @classmethod
    def _stored_immediates(cls, instructions):
        """Return every immediate the instructions push or store.

        Also one loaded into a register that the next instruction pushes:
        Fable registers the factory 0x005BC9A2 with `mov edi, imm; push edi`.
        """
        found = []
        by_address = {insn.address: insn for insn in instructions}
        for insn in instructions:
            imm = cls._stored_immediate(insn)
            operands = insn.operands
            if (imm is None and insn.mnemonic == "mov" and len(operands) >= 2
                    and operands[0].type == "reg" and operands[1].type == "imm"):
                pushed = by_address.get(insn.end_address)
                if (pushed is not None and pushed.mnemonic == "push"
                        and pushed.operands
                        and pushed.operands[0].type == "reg"
                        and pushed.operands[0].reg == operands[0].reg):
                    imm = operands[1].imm
            if imm is not None:
                found.append(imm)
        return found

    def _follows_code_end(self, gap_start, target):
        """Return whether target starts right after a return, jump or padding.

        Decode linearly from the end of the known code before target, skipping
        any byte that does not decode. A constant inside unlisted code lands
        mid-instruction or after an ordinary instruction; a real function
        follows a ret, a jmp, int3 or nop padding.
        """
        if gap_start == target:
            return True
        # ponytail: x86 linear decoding resynchronizes within a few
        # instructions, so 64 bytes give the same boundaries as a whole gap.
        position, last = max(gap_start, target - 64), None
        while position < target:
            decoded = self.disasm.disassemble_function(
                self._read_func_bytes(position, target) or b"", position, target)
            if not decoded:
                position += 1
                continue
            last = decoded[-1]
            position = last.end_address
            if position < target:
                position, last = position + 1, None
        return last is not None and (
            last.is_ret or last.mnemonic in ("jmp", "int3", "nop")
            or self._is_multi_byte_nop(last))

    def _discover_static_indirect_targets(self, coalescing, callers):
        """Scan each newly recovered body once, keeping existing owners intact."""
        original_starts = sorted(self.func_db)
        # An alias's end is borrowed from the body it enters or, in a gap, runs
        # to the next known start, so it says nothing about the bytes after the
        # alias's own code. Dead or Alive 3 has 17 _initterm initializers in a
        # 100 KB gap that only gap aliases claim; letting an alias range hide
        # them left the CRT calling addresses with no body.
        owner_starts = [
            start for start in original_starts
            if self.func_db[start].get("detection_method") != "tail_jump_alias"]
        recovered_callers = {}
        # Targets named by a callback table or a direct branch. Everything
        # else came only from an immediate, which may be a plain constant.
        strong = set()

        for caller, func_info in list(self.func_db.items()):
            if callers is not None and caller not in callers:
                continue
            end = func_info.get("end", caller)
            recovered = self._recovered_cfg.get(caller)
            if recovered and recovered.get("instructions"):
                end = recovered.get("end", end)
                instructions = recovered["instructions"]
            else:
                raw_bytes = self._read_func_bytes(caller, end)
                if not raw_bytes:
                    continue
                if (caller not in self.recovered_function_starts
                        and not self._may_name_code(raw_bytes, caller, end)):
                    continue        # no table, no stored code address
                instructions = self.disasm.disassemble_function(
                    raw_bytes, caller, end)
            # Linear decoding runs on through inline data and past exits;
            # only reachable code names constants, and a callback accepted for
            # its linear ret also takes its tables and callees from it.
            # Most functions store no code address, so skip their CFG.
            reachable = instructions
            if not (recovered and recovered.get("instructions")):
                reachable = []
                if caller in self.recovered_function_starts or any(
                        imm is not None and imm not in self.func_db
                        and is_code_address(imm)
                        for imm in self._stored_immediates(instructions)):
                    reachable = (self._reach(caller, end) or [[]])[0]
            if caller in self.recovered_function_starts:
                instructions = reachable
            # Evidence from a body accepted on a weak immediate stays weak.
            trusted = caller not in self._weak_function_starts
            for lower, upper in self._find_static_indirect_ranges(instructions):
                targets = self._read_static_callback_table(
                    lower, upper, original_starts)
                if targets is None:
                    continue
                for target in targets:
                    if target in self.func_db:
                        if coalescing:
                            self._add_caller(target, caller)
                        continue
                    if coalescing:
                        index = bisect.bisect_right(original_starts, target)
                        if index:
                            owner = original_starts[index - 1]
                            if (owner in self.coalesced_function_starts
                                    and target < self.func_db[owner]["end"]):
                                raise ValueError(
                                    f"Static callback 0x{target:08X} lies inside "
                                    f"coalesced function 0x{owner:08X}")
                    recovered_callers.setdefault(target, set()).add(caller)
                    if trusted:
                        strong.add(target)
            if caller in self.recovered_function_starts:
                for insn in instructions:
                    # The lifter emits a jmp or jcc that leaves the body as a
                    # tail call. A branch inside it is not entry evidence.
                    target = insn.call_target if insn.is_call else insn.jump_target
                    if target is None or (
                            not insn.is_call and caller <= target < end):
                        continue
                    if target in self.func_db:
                        # A recovered callback is new to the function list,
                        # so its decoded edges are not in called_by yet.
                        if not caller <= target < end:
                            self._add_caller(target, caller)
                        continue
                    recovered_callers.setdefault(target, set()).add(caller)
                    if trusted:
                        strong.add(target)
            # A callback can also be passed or stored as an immediate:
            # DOA3 registers 0x0016C0B0 with `push imm; call eax`. Sizes and
            # flags look the same, so the checks below hold an immediate to its
            # own section, keep it out of every existing range, require it to
            # follow a return, jump or padding, and require its reachable code
            # to close.
            for imm in self._stored_immediates(reachable):
                if imm not in self.func_db:
                    recovered_callers.setdefault(imm, set()).add(caller)

        # End of the code claimed by entries accepted earlier in this pass;
        # original_starts does not list them yet.
        claimed_end = 0
        for target, callers in sorted(recovered_callers.items()):
            next_index = bisect.bisect_right(original_starts, target)
            # Before the first start, only a table or branch names code.
            if next_index == 0 and target not in strong:
                continue
            # Past the last start, the section end alone bounds the candidate.
            next_start = (original_starts[next_index]
                          if next_index < len(original_starts) else None)
            next_func = self.func_db[next_start] if next_start is not None else {}
            # Decode no further than the target's own section: the next start
            # can sit in another section, and the bytes between are not
            # contiguous in the file.
            home = next((s for s in _config._SECTIONS
                         if s.va <= target < s.va + s.va_size), None)
            if home is None:
                continue
            # readable_end: a callback whose last instruction crosses the
            # raw end into the loader's zero fill keeps that instruction.
            bound = min(home.va + home.va_size, _config.readable_end(home))
            if next_start is not None:
                bound = min(bound, next_start)
            if bound <= target:
                continue
            weak = target not in strong
            previous = self.func_db[original_starts[next_index - 1]] if next_index else {}
            # Ends of the known code before target, for the padding check.
            code_ends = [claimed_end, previous.get("_addr", 0),
                         previous.get("end", 0)]
            if weak:
                if target < claimed_end or not is_code_address(target):
                    continue
                # An alias's range runs on to the next start, past its own
                # code. A constant inside the code the alias reaches is part
                # of that body; past it, the bytes can be a separate function.
                if (previous.get("detection_method") == "tail_jump_alias"
                        and previous.get("end", previous["_addr"]) > target):
                    body = self._reach(previous["_addr"], previous["end"])
                    if not body or any(insn.address <= target < insn.end_address
                                       for insn in body[0]):
                        continue
                    code_ends += [insn.end_address for insn in body[0]]
            owner_index = bisect.bisect_right(owner_starts, target)
            overlapping_owner = None
            owner = None
            if owner_index:
                owner = self.func_db[owner_starts[owner_index - 1]]
                code_ends.append(owner.get("end", 0))
                if owner.get("end", owner["_addr"]) > target:
                    if owner["_addr"] in self.coalesced_function_starts:
                        continue
                    # Linear decoding can run through a trailing switch table
                    # into a separate callback. Only trim that overlap after
                    # proving the owner's table-aware CFG ends before it. A
                    # callback recovered here may leave a hole in its range
                    # for a later helper, without a table.
                    guessed = owner["_addr"] in self.recovered_function_starts
                    recovered_owner = self._reach(owner["_addr"], owner["end"])
                    if not recovered_owner:
                        continue
                    owned, tables, _ = recovered_owner
                    if (not owned or (not tables and not guessed)
                            or any(insn.end_address > target for insn in owned)
                            # Tables in .rdata live elsewhere; only embedded
                            # storage can overlap the callback.
                            or any(hi > target
                                   for lo, hi in (self._table_storage(table, arms)
                                                  for table, arms in tables.items())
                                   if owner["_addr"] <= lo < owner["end"])
                            or any(insn.is_jump and insn.jump_target is None
                                   and not (insn.operands
                                            and insn.operands[0].type == "mem"
                                            and insn.operands[0].mem_disp in tables)
                                   and not (guessed and self._is_pointer_tail_jump(
                                       insn, tables))
                                   for insn in owned)):
                        continue
                    overlapping_owner = owner, owned, tables
                    code_ends += [insn.end_address for insn in owned]
                    code_ends += [hi for lo, hi in (
                        self._table_storage(table, arms)
                        for table, arms in tables.items())
                        if owner["_addr"] <= lo < owner["end"]]
            section = home.name
            if not home.is_code:
                continue
            if weak and not self._follows_code_end(
                    max(e for e in code_ends if e <= target), target):
                continue
            # A function cut at its inline tables owns the arms after them;
            # discovery runs before that extension is applied.
            if owner is not None:
                key = ("extent", owner["_addr"], owner.get("end"),
                       owner_starts[owner_index] if owner_index < len(owner_starts)
                       else None)
                if key not in self._reach_memo:
                    self._reach_memo[key] = self._trailing_table_extent(
                        owner["_addr"], owner_starts)
                extent = self._reach_memo[key]
                if extent and any(insn.end_address > target for insn in extent[0]):
                    continue

            raw_bytes = self._read_func_bytes(target, bound)
            if not raw_bytes:
                continue
            instructions = self.disasm.disassemble_function(
                raw_bytes, target, bound)
            # A callback that decodes straight into an alias start continues in
            # that alias's body, and translation bridges the fallthrough to it.
            # DOA3's initializer 0x0019EC10 has two aliases inside it before
            # its ret.
            falls_into_alias = bool(instructions) and (
                next_func.get("detection_method") == "tail_jump_alias"
                and instructions[-1].address + instructions[-1].size
                == next_start)
            # A linear decode can reach a ret through data, so an immediate
            # must also pass the reachable-CFG check.
            if weak or not instructions or not (
                    falls_into_alias
                    or any(insn.is_ret for insn in instructions)):
                # Fiber/task callbacks may loop forever. Accept only a closed
                # bounded CFG that exits or loops: every edge must reach a
                # decoded instruction, including indexed table arms. A jmp, or
                # the taken edge of a jcc, may leave as a tail call to an
                # existing function or to code past this range (the next pass
                # recovers it as a dependency); a jmp may also leave through a
                # register or plain memory pointer.
                recovered = self._reach(target, bound)
                if not recovered:
                    continue
                decoded, tables, _ = recovered
                starts = {insn.address for insn in decoded}
                # MSVC pads a no-return call (ExitThread) with int3.
                call_ends = {insn.end_address for insn in decoded if insn.is_call}
                closed = bool(decoded)
                backward = False
                exits = False
                for insn in decoded:
                    if insn.mnemonic == "int3" and insn.address in call_ends:
                        exits = True
                        continue
                    if insn.is_ret:
                        exits = True
                        continue
                    if insn.mnemonic in ("int3", "ud2", "hlt", "iret", "iretd"):
                        closed = False
                    if self._is_pointer_tail_jump(insn, tables):
                        exits = True
                        continue
                    edges = []
                    if insn.is_jump or insn.jump_target is not None:
                        edges = ([insn.jump_target] if insn.jump_target is not None
                                 else tables.get(insn.operands[0].mem_disp, [])
                                 if insn.operands and insn.operands[0].type == "mem"
                                 else [])
                        if not edges:
                            closed = False
                    if insn.mnemonic != "jmp":
                        edges = [*edges, insn.end_address]
                    for edge in edges:
                        if edge in starts:
                            continue
                        # The body can run straight into an alias start, as
                        # a table target does above: a stray data word made
                        # an alias of a later instruction of this same
                        # function, and the alias's body carries on to the
                        # ret. Fable's factories are stored as immediates
                        # (0x002214F9, with the alias 0x00221500 on its third
                        # instruction) and tail jump to their constructors
                        # (0x002206B9, alias at 0x00220745); left out, a
                        # factory returned null or raw memory as an object.
                        if (edge == insn.end_address and edge == next_start
                                and next_func.get("detection_method")
                                == "tail_jump_alias"):
                            exits = True
                            continue
                        if (insn.mnemonic == "jmp" or edge == insn.jump_target) and (
                                edge in self.func_db
                                or (not target <= edge < bound
                                    and is_code_address(edge))):
                            exits = True
                            continue
                        closed = False
                    backward |= any(edge <= insn.address for edge in edges)
                if not closed or not (backward or exits):
                    continue
                instructions = decoded
                self._recovered_cfg[target] = {
                    "instructions": decoded, "jump_tables": tables,
                }

            # Claim only what the callback reaches: a linear decode accepted
            # for its ret runs on to the bound. Its range ends there too, so
            # callbacks recovered in one gap do not overlap.
            claimed = instructions
            tables = (self._recovered_cfg.get(target) or {}).get("jump_tables", {})
            if target not in self._recovered_cfg:
                reach = self._reach(target, bound)
                if reach and reach[0]:
                    claimed, tables = reach[0], reach[1]
            storage = [self._table_storage(table, arms) for table, arms in tables.items()]
            extent = max([insn.end_address for insn in claimed]
                         + [hi for lo, hi in storage if target <= lo < bound])
            claimed_end = max(claimed_end, extent)
            if target in self._recovered_cfg:
                self._recovered_cfg[target]["end"] = extent
            if overlapping_owner is not None:
                owner, owned, tables = overlapping_owner
                owner["end"] = target
                owner["size"] = target - owner["_addr"]
                owner["num_instructions"] = len(owned)
                self._recovered_cfg[owner["_addr"]] = {
                    "end": target, "instructions": owned, "jump_tables": tables,
                }
            self.func_db[target] = {
                "_addr": target,
                "start": f"0x{target:08X}",
                "end": extent,
                "size": extent - target,
                "name": self.label_db.get(target, f"sub_{target:08X}"),
                "section": section,
                "confidence": 0.9,
                "detection_method": "static_indirect_table",
                "num_instructions": len(instructions),
                "has_prologue": self._func_has_prologue(instructions),
                "calls_to": [],
                "called_by": sorted(callers),
            }
            self.recovered_function_starts.add(target)
            if weak:
                self._weak_function_starts.add(target)

        return self.recovered_function_starts

    def _table_storage(self, table_va, arms):
        """Return the [start, end) bytes that hold a recovered table's arms.

        _read_local_jump_table can scan backward from the base or start at
        slot one, so the base and entry count alone do not give the span.
        Find the arms in the image; if they are not there, assume the widest
        span the reader could have used.
        """
        size = 4 * len(arms)
        starts = [table_va - 4 * back for back in range(len(arms) + 1)]
        for start in starts + [table_va + 4]:
            offset = va_to_file_offset(start)
            if offset is None or offset + size > len(self.xbe_data):
                continue
            if list(struct.unpack_from(f"<{len(arms)}I", self.xbe_data, offset)) == list(arms):
                return start, start + size
        return table_va - size, table_va + size + 4

    @staticmethod
    def _is_pointer_tail_jump(insn, tables):
        """Return whether insn tail-calls through a register or plain pointer."""
        operand = insn.operands[0] if insn.operands else None
        return (insn.mnemonic == "jmp" and insn.jump_target is None
                and operand is not None
                and (operand.type == "reg"
                     or (operand.type == "mem" and not operand.mem_index
                         and operand.mem_disp not in tables)))

    def _add_caller(self, target, caller):
        """Record caller as independent entry evidence for target."""
        known = {
            int(value, 16) if isinstance(value, str) else value
            for value in self.func_db[target].get("called_by") or []}
        known.add(caller)
        self.func_db[target]["called_by"] = [
            f"0x{value:08X}" for value in sorted(known)]

    def coalesce_function(self, target, end, expected_starts):
        """Merge an explicitly named set of false interior function starts.

        A false split can lose flags or turn a back-edge into host recursion.
        Require the exact interior-start census, no independent entry evidence,
        and a decoded CFG covering the requested extent without gaps. Reject
        mismatches before changing any function metadata.
        """
        self._flag_plan = None
        self._park_plan_cache = None

        def reject(reason):
            raise ValueError(
                f"Invalid recovery coalescence "
                f"0x{target:08X}->0x{end:08X}: {reason}")

        if self._ownership_ready:
            reject("coalesce before discovering CFG ownership")
        if target not in self.func_db:
            reject("start is not a detected function")
        if end <= target:
            reject("end does not follow start")

        if self.func_db[target].get("end", target) > end:
            reject("requested end shrinks the existing owner")
        if any(start < target and info.get("end", start) > target
               for start, info in self.func_db.items()):
            reject("preceding function overlaps the requested owner")
        sections = [section for section in _config._SECTIONS
                    if section.is_code and section.va <= target
                    and end <= section.va + section.va_size
                    and end <= _config.readable_end(section)]
        if not sections:
            reject("extent is not backed by one code section")

        expected = list(expected_starts)
        if (not expected or expected != sorted(set(expected))
                or any(start <= target or start >= end
                       for start in expected)):
            reject("coalesce_starts must be sorted unique interior starts")
        actual = sorted(
            start for start in self.func_db if target < start < end)
        if actual != expected:
            formatted = ", ".join(f"0x{start:08X}" for start in actual)
            reject(f"current interior starts are [{formatted}]")
        protected = [start for start in actual
                     if start in self.protected_function_starts]
        if protected:
            reject(
                f"interior start 0x{protected[0]:08X} is protected by manual code")
        strong = [start for start in actual
                  if self._is_strong_entry(self.func_db[start], start)]
        if strong:
            reject(
                f"interior start 0x{strong[0]:08X} has independent evidence")
        overruns = [
            start for start in actual
            if self.func_db[start].get("end", start) > end
        ]
        if overruns:
            reject(f"interior function 0x{overruns[0]:08X} crosses end")

        # Decode through the gap before the next detected function. A local
        # jump table may begin exactly at ``end``; its entries are analysis
        # input, not bytes owned by the coalesced function. The exact tiling
        # checks below still fail closed if decoded code reaches past ``end``.
        current_starts = sorted(self.func_db)
        next_index = bisect.bisect_left(current_starts, end)
        analysis_end = min(_config.readable_end(sections[0]),
                           sections[0].va + sections[0].va_size)
        if next_index < len(current_starts):
            analysis_end = min(analysis_end, current_starts[next_index])
        recovered = self._recover_cfg(
            target, analysis_end, set(), set(), coalescing=True)
        if recovered is None:
            reject("could not decode CFG")
        instructions, jump_tables, _ = recovered
        # Padding can close coverage gaps, but must not become an executable
        # predecessor that discards flags at the following real block.
        padding = self._alignment_padding_gaps(target, end, instructions)
        for lower, upper in self._find_static_indirect_ranges(instructions):
            callbacks = self._read_static_callback_table(
                lower, upper, current_starts)
            if callbacks and any(target < callback < end for callback in callbacks):
                reject("interior start is a callback from the requested owner")
        if any(instruction.is_call and instruction.call_target in actual
               for instruction in instructions):
            reject("interior start is called from the requested owner")
        if any(instruction.mnemonic == "jmp" and not instruction.jump_target
               and instruction.operands
               and instruction.operands[0].type == "mem"
               and instruction.operands[0].mem_seg == "fs"
               for instruction in instructions):
            reject("segmented indirect jump cannot prove local ownership")
        computed_jump_edges = self._computed_jump_edges(
            instructions, target, end, jump_table_targets=jump_tables)
        _, indirect_calls = self._indirect_code_refs(
            instructions, target, end, proof_mode=True,
            return_call_refs=True, computed_jump_edges=computed_jump_edges)
        if indirect_calls.intersection(actual):
            reject("interior start is called from the requested owner")
        if not instructions or instructions[0].address != target:
            reject("CFG does not start at the requested start")
        covered_end = target
        for instruction in instructions:
            if covered_end in padding and instruction.address > covered_end:
                covered_end = instruction.address
            if instruction.address > covered_end:
                gap = self._read_func_bytes(covered_end, instruction.address)
                for table_va, targets in jump_tables.items():
                    table = b"".join(struct.pack("<I", t) for t in targets)
                    offset = gap.find(table) if gap is not None else -1
                    while offset >= 0:
                        table_start = covered_end + offset
                        table_end = table_start + len(table)
                        before = (table_start == covered_end
                                  or self._is_alignment_padding_range(
                                      covered_end, table_start))
                        after = (table_end == instruction.address
                                 or self._is_alignment_padding_range(
                                     table_end, instruction.address))
                        if (table_start <= table_va < table_end
                                and (table_va - table_start) % 4 == 0
                                and before and after):
                            covered_end = instruction.address
                            break
                        offset = gap.find(table, offset + 1)
                    if covered_end == instruction.address:
                        break
            if instruction.address != covered_end:
                reject(f"CFG gap at 0x{covered_end:08X}")
            if instruction.end_address > end:
                reject(
                    f"CFG reaches 0x{instruction.end_address:08X}, "
                    "past the requested end")
            covered_end = instruction.end_address
        if covered_end != end:
            reject(
                f"CFG covers through 0x{covered_end:08X}, not the requested "
                "end")

        existing = self.func_db[target]
        original_end = existing.get("end", target)
        for start in actual:
            del self.func_db[start]
            self._recovered_cfg.pop(start, None)
            self.owned_function_starts.discard(start)
            self.recovered_function_starts.discard(start)
        existing["end"] = end
        existing["size"] = end - target
        existing["num_instructions"] = len(instructions)
        existing["detection_method"] = "external_coalescence"
        existing["calls_to"] = sorted({
            f"0x{instruction.call_target:08X}"
            for instruction in instructions
            if instruction.is_call and instruction.call_target is not None
        })
        self._recovered_cfg[target] = {
            "end": end,
            "instructions": instructions,
            "jump_tables": jump_tables,
        }
        self.coalesced_function_starts.add(target)
        print(
            f"Coalesced detected function 0x{target:08X} from "
            f"0x{original_end:08X} to 0x{end:08X}, removing "
            f"{len(actual)} false interior starts "
            f"({len(instructions)} instructions)",
            file=sys.stderr)

    @staticmethod
    def _is_multi_byte_nop(instruction):
        """Return whether one instruction is wide alignment padding.

        An assembler aligns the next branch target with a single wide
        instruction that has no effect: an explicit multi-byte ``nop``, the
        classic ``lea reg, [reg]`` form, which reloads a register with its
        own address, or a register self-move such as MSVC's two-byte
        ``mov edi, edi``.
        """
        if instruction.size < 2:
            return False
        if instruction.mnemonic == "nop":
            return True
        if instruction.mnemonic == "mov" and len(instruction.operands) == 2:
            destination, source = instruction.operands
            return (destination.type == "reg" and source.type == "reg"
                    and destination.reg == source.reg)
        if instruction.mnemonic != "lea" or len(instruction.operands) != 2:
            return False
        destination, source = instruction.operands
        return (destination.type == "reg" and source.type == "mem"
                and source.mem_base == destination.reg
                and not source.mem_index and source.mem_disp == 0)

    def _alignment_padding_gaps(self, target, end, instructions):
        """Return gap starts that hold a wide alignment no-op sequence.

        A decode gap is only treated as padding when the bytes at the coverage
        stop must start with a multi-byte no-op, contain only no-ops, and end
        precisely where the decode picks up again. Real unreached code fails
        that test, so this cannot invent a body: it only identifies padding
        the assembler inserted before an already reachable branch target.
        """
        covered = {}
        for instruction in instructions:
            covered[instruction.address] = instruction.end_address
        addresses = sorted(covered)
        resume = set(addresses)
        gaps = set()
        cursor = target
        for address in addresses:
            if address > cursor:
                if cursor >= end:
                    break
                raw_gap = self._read_func_bytes(cursor, end)
                decoded = (
                    self.disasm.disassemble_function(raw_gap, cursor, end)
                    if raw_gap else None)
                if decoded and self._is_multi_byte_nop(decoded[0]):
                    padding_end = cursor
                    for instruction in decoded:
                        if (instruction.address != padding_end
                                or instruction.end_address > address
                                or (instruction.mnemonic != "nop"
                                    and not self._is_multi_byte_nop(
                                        instruction))):
                            break
                        padding_end = instruction.end_address
                        if padding_end == address:
                            if address in resume:
                                gaps.add(cursor)
                            break
            cursor = max(cursor, covered[address])
        return gaps

    def _is_alignment_padding_range(self, start, end):
        """Return whether an exact byte range is proven alignment padding."""
        raw = self._read_func_bytes(start, end)
        if not raw:
            return False
        decoded = self.disasm.disassemble_function(raw, start, end)
        if not decoded or not self._is_multi_byte_nop(decoded[0]):
            return False
        cursor = start
        for instruction in decoded:
            if (instruction.address != cursor or instruction.end_address > end
                    or (instruction.mnemonic != "nop"
                        and not self._is_multi_byte_nop(instruction))):
                return False
            cursor = instruction.end_address
        return cursor == end

    @staticmethod
    def _find_static_indirect_ranges(instructions, max_bytes=0x10000):
        """Find immediate-backed ranges in functions that call a register."""
        constants = {}
        ranges = set()
        has_indirect_call = False

        for insn in instructions:
            operands = insn.operands
            if (insn.mnemonic == "mov" and len(operands) >= 2
                    and operands[0].type == "reg"):
                destination = operands[0].reg
                source = operands[1]
                if source.type == "imm":
                    constants[destination] = source.imm
                elif source.type == "reg" and source.reg in constants:
                    constants[destination] = constants[source.reg]
                else:
                    constants.pop(destination, None)
            elif (insn.mnemonic == "cmp" and len(operands) >= 2
                    and operands[0].type == "reg"
                    and operands[1].type == "reg"):
                lower = constants.get(operands[0].reg)
                upper = constants.get(operands[1].reg)
                if (lower is not None and upper is not None
                        and lower < upper and lower % 4 == 0
                        and upper % 4 == 0 and upper - lower <= max_bytes):
                    ranges.add((lower, upper))
            elif (insn.is_call and insn.call_target is None
                    and operands and operands[0].type in ("reg", "mem")):
                has_indirect_call = True

        return sorted(ranges) if has_indirect_call else []

    def _read_static_callback_table(self, lower, upper, original_starts):
        """Validate and return a bounded table of static code pointers."""
        targets = []
        for entry_va in range(lower, upper, 4):
            offset = va_to_file_offset(entry_va)
            if offset is None or offset + 4 > len(self.xbe_data):
                return None
            target = struct.unpack_from('<I', self.xbe_data, offset)[0]
            if target in (0, 0xFFFFFFFF):
                continue

            index = bisect.bisect_right(original_starts, target)
            if index and self.func_db[original_starts[index - 1]].get(
                    "end", original_starts[index - 1]) > target:
                targets.append(target)
                continue
            if index == 0 or index >= len(original_starts):
                return None
            previous = self.func_db[original_starts[index - 1]]
            following = self.func_db[original_starts[index]]
            if (previous.get("section") != following.get("section")
                    or following.get("section") in (".rdata", ".data")
                    or va_to_file_offset(target) is None):
                return None
            targets.append(target)

        return targets if targets else None

    def _is_strong_entry(self, func_info, addr=None):
        """Return whether an entry has evidence independent of seed recovery."""
        if addr is None:
            addr = func_info.get("_addr")
        return bool(
            func_info.get("has_prologue")
            or func_info.get("called_by")
            or func_info.get("external_entry")
            or func_info.get("detection_method") in self.STRONG_ENTRY_METHODS
            or addr in self.coalesced_function_starts
        )

    def discover_cfg_ownership(self):
        """Reassign weak seeds reached through a split computed-jump CFG."""
        if self._ownership_ready:
            return
        self._ownership_ready = True
        self._flag_plan = None

        by_section = {}
        weak_by_section = {}
        for addr, info in self.func_db.items():
            section = info.get("section", "")
            if self._is_strong_entry(info, addr):
                by_section.setdefault(section, []).append(addr)
            else:
                weak_by_section.setdefault(section, []).append(addr)

        for section, strong_starts in by_section.items():
            strong_starts.sort()
            weak_starts = sorted(weak_by_section.get(section, []))
            for index, start in enumerate(strong_starts[:-1]):
                # Explicit coalescence already established this owner's exact
                # extent. Keep it as a strong boundary for neighboring owners,
                # but never use it as a seed for heuristic re-expansion.
                if start in self.coalesced_function_starts:
                    continue
                original_end = self.func_db[start].get("end", start)
                upper = strong_starts[index + 1]
                if original_end >= upper:
                    continue

                weak_index = bisect.bisect_left(weak_starts, original_end)
                if (weak_index >= len(weak_starts)
                        or weak_starts[weak_index] >= upper):
                    continue

                raw_prefix = self._read_func_bytes(start, original_end)
                if not raw_prefix:
                    continue
                prefix = self.disasm.disassemble_function(
                    raw_prefix, start, original_end)
                bridges = {
                    insn.jump_target
                    for insn in prefix
                    if (insn.is_cond_jump and insn.jump_target is not None
                        and original_end <= insn.jump_target < upper)
                }
                has_indexed_jump = any(
                    insn.is_jump and insn.jump_target is None
                    and insn.operands and insn.operands[0].type == "mem"
                    and insn.operands[0].mem_index
                    for insn in prefix)
                if not bridges or not has_indexed_jump:
                    continue

                stop_addresses = {
                    addr for addr in self.func_db if start < addr < upper
                }
                recovered = self._recover_cfg(
                    start, upper, bridges, stop_addresses)
                if recovered is None:
                    continue
                instructions, jump_tables, cfg_targets = recovered
                owned = {
                    addr for addr in weak_starts[weak_index:]
                    if addr < upper and addr in cfg_targets
                }
                # Every path into a hand-written entry must reach it, so an
                # owner whose CFG branches or falls through to one stays split.
                falls_into = {insn.end_address for insn in instructions
                              if not insn.is_terminator}
                if not owned or (owned | falls_into) & self.protected_function_starts:
                    continue

                self.owned_function_starts.update(owned)
                self._recovered_cfg[start] = {
                    "end": max(insn.end_address for insn in instructions),
                    "instructions": instructions,
                    "jump_tables": jump_tables,
                }

    def discover_jump_table_entries(self):
        """Give a callable entry to each switch arm the lifter cannot inline.

        A function list can cut one function at its own switch, so some arms
        land past the dispatching entry's end. The lifter then emits the
        indexed jump as an indirect tail call and the runtime dispatches the
        selected arm by address. An arm at a known function start resolves;
        any other arm has no generated body. Recover each such arm's
        reachable code, up to its table, as a function of its own. Existing
        bodies are unchanged.

        Run after discover_cfg_ownership, which settles translated bounds.
        """
        self._flag_plan = None
        self._extend_over_trailing_tables()
        sites = []
        for start, info in self.func_db.items():
            if start in self.owned_function_starts:
                continue
            recovered = self._recovered_cfg.get(start)
            if recovered:
                end = recovered["end"]
                instructions = recovered["instructions"]
                known = recovered["jump_tables"]
            else:
                end = info.get("end", start)
                raw_bytes = self._read_func_bytes(start, end)
                # Only an indirect jmp through memory is a site: a function
                # without one (the lite decode says) needs no operand detail.
                instructions = (
                    self.disasm.disassemble_function(raw_bytes, start, end)
                    if raw_bytes and any(
                        insn.mnemonic == "jmp" and "[" in insn.op_str
                        for insn in self.disasm.scan_function(raw_bytes, start, end))
                    else [])
                known = {}
            for insn in instructions:
                if (insn.mnemonic != "jmp" or insn.jump_target
                        or not insn.operands
                        or insn.operands[0].type != "mem"):
                    continue
                operand = insn.operands[0]
                if operand.mem_disp in known:
                    continue  # recovered as an in-function switch
                if operand.mem_index and not operand.mem_base:
                    sites.append((start, end, operand.mem_disp))

        # A table ends where the next indexed jump's table begins.
        tables = sorted({table for _, _, table in sites})
        arms = {}
        for start, end, table in sites:
            following = bisect.bisect_right(tables, table)
            limit = table + 4 * 256
            if following < len(tables):
                limit = min(limit, tables[following])
            # MSVC places a switch table after the code it indexes.
            targets = self._read_bounded_jump_table(table, start, limit)
            if all(start <= target < end for target in targets):
                continue  # lifted as in-function gotos
            for target in targets:
                if target not in self.func_db:
                    callers, upper = arms.get(target, (set(), table))
                    callers.add(start)
                    arms[target] = (callers, min(upper, table))

        for target, (callers, upper) in sorted(arms.items()):
            recovered = self._recover_cfg(target, upper, set(), set())
            if recovered is None or not recovered[0]:
                continue
            instructions, jump_tables, _ = recovered
            end = max(insn.end_address for insn in instructions)
            if not self._arm_is_whole(target, instructions):
                # A partial arm would misbehave silently; an unresolved
                # dispatch at least stops.
                continue
            enclosing = self.func_db[max(
                start for start in callers)]
            self.func_db[target] = {
                "_addr": target,
                "start": f"0x{target:08X}",
                "end": end,
                "size": end - target,
                "name": self.label_db.get(target, f"sub_{target:08X}"),
                "section": enclosing.get("section", ""),
                "confidence": 0.9,
                "detection_method": "jump_table_arm",
                "num_instructions": len(instructions),
                "has_prologue": False,
                "calls_to": [],
                "called_by": sorted(callers),
            }
            self._recovered_cfg[target] = {
                "end": end,
                "instructions": instructions,
                "jump_tables": jump_tables,
            }
            self.jump_table_entry_starts.add(target)

        return self.jump_table_entry_starts

    def _extend_over_trailing_tables(self):
        """Extend a function cut at its own inline jump tables.

        Hand-written CRT routines (MSVC's memcpy) interleave dword tables with
        the arms they index, tables first. The function list ends such a
        function where decoding meets its first table, leaving the arms in an
        unowned gap. The arms branch back into the body, so they cannot run as
        functions of their own. Recover the CFG through the gap, up to the next
        function start, and keep it when every path stays inside it.

        A tail_jump_alias entry is a second entry into another body, so it
        does not bound the gap.
        """
        bounds = sorted(
            addr for addr, info in self.func_db.items()
            if info.get("detection_method") != "tail_jump_alias")
        for start in bounds:
            if (start in self.owned_function_starts
                    or start in self._recovered_cfg):
                continue
            extent = self._trailing_table_extent(start, bounds)
            if extent is None:
                continue
            instructions, jump_tables = extent
            info = self.func_db[start]
            end = info.get("end", start)
            new_end = max(insn.end_address for insn in instructions)
            info["end"] = new_end
            info["size"] = new_end - start
            info["num_instructions"] = len(instructions)
            self._recovered_cfg[start] = {
                "end": new_end,
                "instructions": instructions,
                "jump_tables": jump_tables,
            }
            print(f"Extended 0x{start:08X} from 0x{end:08X} to "
                  f"0x{new_end:08X} over its inline jump tables",
                  file=sys.stderr)

    def _trailing_table_extent(self, start, bounds):
        """Return the CFG through start's trailing tables and arms, or None.

        bounds lists the sorted non-alias starts that limit the gap.
        """
        end = self.func_db[start].get("end", start)
        following = bisect.bisect_right(bounds, start)
        if following >= len(bounds) or bounds[following] <= end:
            return None
        upper = bounds[following]
        # The next start can be in the next section (Spartan's last D3D
        # function before D3DX); the arms and tables never are.
        section = _config.section_at(start)
        if section is not None and section.is_code:
            upper = min(upper, _config.readable_end(section))
        raw_bytes = self._read_func_bytes(start, end)
        # The operand-free decode first (the same instruction stream, several
        # times faster): most bodies have no jmp through memory at all.
        if not raw_bytes or not any(
                insn.mnemonic == "jmp" and "[" in insn.op_str
                for insn in self.disasm.scan_function(raw_bytes, start, end)):
            return None
        if not any(
                insn.mnemonic == "jmp" and insn.jump_target is None
                and insn.operands and insn.operands[0].type == "mem"
                and insn.operands[0].mem_index
                and not insn.operands[0].mem_base
                and start <= insn.operands[0].mem_disp < upper
                for insn in self.disasm.disassemble_function(
                    raw_bytes, start, end)):
            return None
        recovered = self._recover_cfg(start, upper, set(), set())
        if recovered is None or not recovered[1]:
            return None
        instructions, jump_tables, _ = recovered
        new_end = max(insn.end_address for insn in instructions)
        if new_end <= end or not self._arm_is_whole(start, instructions):
            return None
        return instructions, jump_tables

    def _arm_is_whole(self, target, instructions):
        """Return whether a recovered arm can run as a function of its own.

        Every path must end in a return or jump, reach only decoded code or
        generated bodies, and the entry must not read flags the dispatcher
        set: a new C function starts with its flags cleared.
        """
        by_address = {insn.address: insn for insn in instructions}

        def has_body(address):
            info = self.func_db.get(address)
            return (info is not None
                    and address not in self.owned_function_starts
                    and info.get("end", address) > address)

        for insn in instructions:
            destination = (insn.call_target if insn.is_call
                           else insn.jump_target)
            if destination is not None and not (
                    (insn.is_branch and destination in by_address)
                    or has_body(destination)):
                return False
            if not insn.is_terminator and insn.end_address not in by_address:
                return False

        insn = by_address.get(target)
        while insn is not None:
            reads = (insn.mnemonic in _FLAG_READERS
                     or insn.mnemonic.startswith(("set", "cmov", "fcmov"))
                     or (insn.is_cond_jump and insn.mnemonic not in (
                         "loop", "jecxz", "jcxz")))
            if reads:
                return False
            if (insn.mnemonic in _FLAG_WRITERS or insn.is_call
                    or insn.is_branch or insn.is_ret):
                break
            insn = by_address.get(insn.end_address)
        return True

    def _read_bounded_jump_table(self, table_va, lower, limit):
        """Read table entries in [table_va, limit) that point into
        [lower, table_va). Slot zero may be an unreachable biased slot."""
        targets = []
        for entry_va in range(table_va, limit, 4):
            offset = va_to_file_offset(entry_va)
            if offset is None or offset + 4 > len(self.xbe_data):
                break
            target = struct.unpack_from('<I', self.xbe_data, offset)[0]
            if not (lower <= target < table_va):
                if entry_va == table_va:
                    continue
                break
            targets.append(target)
        return targets

    def _recover_cfg(self, start, upper, bridge_targets, stop_addresses,
                     *, coalescing=False):
        """Decode direct CFG edges and local indexed-table destinations."""
        raw_bytes = self._read_func_bytes(start, upper)
        if not raw_bytes:
            return None

        entry_points = {start, *bridge_targets}
        jump_tables = {}
        while True:
            stop_mnemonics = (("int3", "ud2", "hlt", "iret", "iretd")
                              if coalescing else ("iret", "iretd"))
            instructions = self.disasm.disassemble_cfg(
                raw_bytes, start, upper, entry_points,
                stop_addresses=stop_addresses,
                stop_mnemonics=stop_mnemonics)
            changed = False
            if coalescing:
                computed_jump_edges = self._computed_jump_edges(
                    instructions, start, upper,
                    jump_table_targets=jump_tables)
                refs = self._indirect_code_refs(
                    instructions, start, upper, proof_mode=coalescing,
                    computed_jump_edges=computed_jump_edges)
                if refs - entry_points:
                    entry_points.update(refs)
                    changed = True
                debug_slides = self._debug_slide_int3s(
                    instructions, include_direct_targets=True)
                slide_continuations = {
                    insn.end_address for insn in instructions
                    if (insn.address in debug_slides
                        and insn.end_address < upper)
                }
                if slide_continuations - entry_points:
                    entry_points.update(slide_continuations)
                    changed = True
            for insn in instructions:
                if not insn.is_jump or insn.jump_target is not None:
                    continue
                if not insn.operands or insn.operands[0].type != "mem":
                    continue
                operand = insn.operands[0]
                if operand.mem_seg == "fs":
                    # Segment-relative memory does not use mem_disp as a linear
                    # Xbox VA because fs: adds XBOX_FS_BASE at runtime. Never
                    # use the raw displacement as destructive table evidence.
                    continue
                if not (operand.mem_index or operand.mem_base):
                    continue
                if operand.mem_index and operand.mem_base:
                    continue
                if operand.mem_base and not coalescing:
                    continue
                if operand.mem_index and operand.mem_scale != 4:
                    # Destructive ownership proof only understands a dword
                    # pointer table indexed by entry number. Other SIB scales
                    # can skip/interleave dwords, so scanning every 4 bytes
                    # would invent case targets that runtime cannot select.
                    continue
                table_va = operand.mem_disp
                if va_to_file_offset(table_va) is None:
                    continue
                embedded = start <= table_va < upper
                if not embedded:
                    table_section = next((
                        section for section in _config._SECTIONS
                        if (section.va <= table_va
                            and table_va + 4 <= section.va + section.raw_size)
                    ), None)
                    # Outside the owner's analysis extent, only accept a
                    # mapped data-section table. Arbitrary bytes in another
                    # code region are not strong enough deletion evidence.
                    if table_section is None or table_section.is_code:
                        continue
                # Embedded tables must not absorb the jump's own displacement
                # (or other decoded code) when scanning backward from the base.
                minimum = (max((i.end_address for i in instructions
                                if i.end_address <= table_va), default=start)
                           if embedded else table_va)
                targets = self._read_local_jump_table(
                    table_va, start, upper,
                    min_entry_va=minimum if coalescing else None)
                if not targets:
                    continue
                jump_tables[table_va] = targets
                for target in targets:
                    if target not in entry_points:
                        entry_points.add(target)
                        changed = True
            if not changed:
                cfg_targets = {
                    insn.jump_target
                    for insn in instructions
                    if insn.jump_target is not None
                    and start <= insn.jump_target < upper
                }
                for targets in jump_tables.values():
                    cfg_targets.update(targets)
                return instructions, jump_tables, cfg_targets

    def _stub_ret_bytes(self, addr, max_insns=48):
        """Bytes the code at `addr` would have popped beyond the return address.

        Returns the immediate of the first `ret N` reachable by walking
        straight-line from addr, or 0 if the walk finds a plain `ret`, runs into
        a call or an unconditional jump, or finds nothing at all.

        Conditional branches are walked through rather than followed: the block
        this is used on is a switch arm whose arms all share one epilogue, so
        the not-taken path reaches the same ret. A call or a jmp means control
        genuinely leaves, and guessing past that is how you get a wrong answer
        that looks right.
        """
        offset = va_to_file_offset(addr)
        if offset is None or not self.xbe_data:
            return 0
        window = self.xbe_data[offset:offset + max_insns * 8]
        if not window:
            return 0
        try:
            decoded = self.disasm._cs.disasm(window, addr)
        except Exception:
            return 0
        for count, insn in enumerate(decoded):
            if count >= max_insns:
                break
            mnemonic = insn.mnemonic.lower()
            if mnemonic in ("call", "jmp"):
                return 0
            if mnemonic in ("ret", "retn"):
                try:
                    return int(insn.op_str, 0) if insn.op_str else 0
                except ValueError:
                    return 0
        return 0

    def _stub_epilogue(self, addr, max_insns=8):
        """The registers popped, then the `ret N` immediate, when the code at
        `addr` is nothing but a function epilogue (`pop r32`* then `ret`).

        Such an address is a branch target into another function's shared
        exit -- `jne <epilogue>` from a switch arm that was split off as its
        own function. A stub that only moves esp leaves every popped
        callee-saved register holding the jumper's value, so its caller
        carries on with the wrong esi/edi/ebx; SSX 3's Options menu crashed
        that way. Returns None for anything else.
        """
        offset = va_to_file_offset(addr)
        if offset is None or not self.xbe_data:
            return None
        window = self.xbe_data[offset:offset + max_insns * 3]
        regs = []
        try:
            for insn in self.disasm._cs.disasm(window, addr):
                mnemonic = insn.mnemonic.lower()
                if mnemonic == "pop" and insn.op_str in (
                        "eax", "ebx", "ecx", "edx", "esi", "edi", "ebp"):
                    regs.append(insn.op_str)
                    continue
                if mnemonic in ("ret", "retn"):
                    return regs, (int(insn.op_str, 0) if insn.op_str else 0)
                return None
        except Exception:
            return None
        return None

    def _read_local_jump_table(self, table_va, lower, upper,
                               max_entries=256, min_entry_va=None):
        """Read the contiguous pointer cluster around an indexed-jump base."""
        def scan(step, first):
            targets = []
            for index in range(first, max_entries + first):
                entry_va = table_va + step * index * 4
                if min_entry_va is not None and entry_va < min_entry_va:
                    break
                offset = va_to_file_offset(entry_va)
                if offset is None or offset + 4 > len(self.xbe_data):
                    break
                target = struct.unpack_from('<I', self.xbe_data, offset)[0]
                if not (lower <= target < upper):
                    break
                targets.append(target)
            return targets

        backward = scan(-1, 1)
        forward = scan(1, 0)
        if not forward and len(backward) < 2:
            # Slot 0 is not an arm when the index can never be 0: MSVC's CRT
            # memcpy does `and eax, 3` on a path where eax is 1..3 and jumps
            # through [eax*4 + LeadUpVec - 4], so the displacement points at
            # the jmp's own bytes. See lifter._analyze_switch_table.
            forward = scan(1, 1)
            backward = []
        if len(backward) + len(forward) < 2:
            return []
        backward.reverse()
        return backward + forward

    def _read_func_bytes(self, start_va, end_va):
        """Read raw bytes for a function from the XBE.

        Past raw_size the loader zero-fills every section, and the file bytes
        there belong to whatever follows the section on disk, so the read is
        zero-filled; the disassembler decodes the same zeros (a FORCE_DATA
        *Xlate section is flagged executable and gets the fill too). A code
        section is readable for one instruction past raw_size
        (config.readable_end); a body ending further comes from a bad seed
        or coalesce request, not from the detector, so it is refused.
        """
        offset = va_to_file_offset(start_va)
        if offset is None:
            return None
        section = _config.section_at(start_va)
        raw_end = section.va + section.raw_size if section else end_va
        if section is not None and end_va > raw_end:
            readable = _config.readable_end(section)
            if section.is_code and end_va > readable:
                key = (start_va, end_va)
                if key not in self._unreadable_reported:
                    self._unreadable_reported.add(key)
                    print(f"  WARN: sub_{start_va:08X} ends at 0x{end_va:08X}, "
                          f"past {section.name}'s readable end "
                          f"0x{readable:08X}; not read", file=sys.stderr)
                return None
            file_end = section.raw_addr + section.raw_size
            if file_end > len(self.xbe_data):
                return None
            return self.xbe_data[offset:file_end] + bytes(end_va - raw_end)
        size = end_va - start_va
        if offset + size > len(self.xbe_data):
            return None
        return self.xbe_data[offset:offset + size]

    def _determine_calling_convention(self, func_info):
        """Guess calling convention from function properties."""
        name = func_info.get("name", "")
        # thiscall methods have ecx = this
        if "thiscall" in name or func_info.get("calling_convention") == "thiscall":
            return "thiscall"
        return "cdecl"

    _CARRY_CC = frozenset({
        "b", "nae", "c", "ae", "nb", "nc", "be", "na", "a", "nbe",
    })
    # shl's OF is the result's sign XOR the carry out, so these read _cf too.
    _OF_CC = frozenset({
        "o", "no", "l", "nge", "ge", "nl", "le", "ng", "g", "nle",
    })

    @staticmethod
    def _function_needs_snapshot(instructions):
        """Whether the lifted C uses _fa/_fb/_fas/_fbs."""
        return any(insn.mnemonic.removeprefix("lock ") in (
                       "cmp", "test", "bsf", "bsr", "cmpxchg", "cmpxchg8b", "inc", "dec",
                       "imul", "mul", "sahf", "fcomi", "fcomip", "fcompi", "fucomi",
                       "fucomip", "fucompi")
                   or insn.mnemonic.removeprefix("lock ") in _RESULT_SNAPSHOT_SETTERS
                   or "cmps" in insn.mnemonic or "scas" in insn.mnemonic
                   for insn in instructions)

    @staticmethod
    def _function_needs_cf(instructions):
        """True when something in the function reads CF."""
        from .lifter import (FLAG_SETTERS, CF_TRACKED, BT_FAMILY,
                             _EFLAGS_SETTERS, _FLAGS_UNDEFINED,
                             _is_rep_compare)

        # These keep their carry in _cf alone (the 2/3-operand imul's jc
        # reads _fa, but an adc after it reads _cf, and adc already counts).
        _CF_IN_CARRY = ("rol", "ror", "shld", "shrd", "xadd", "cmpxchg")
        last_setter = None
        # The walk is in address order, not along the edges: a carry test
        # placed before the bt it reads (a loop whose bt sits at the bottom)
        # would see some other setter. The bt family answers only from _cf,
        # which must then be declared, so any bt plus any carry test anywhere
        # in the function counts.
        saw_bt = saw_carry_test = False
        for insn in instructions:
            m = insn.mnemonic
            # A lock-prefixed form sets the flags of its bare instruction
            # (lift_basic_block tracks it so, XBA-71): `lock bts [x], 0 / jc`
            # reads _cf, which has to be declared.
            if m.startswith("lock "):
                m = m[5:]
            if m in ("adc", "sbb", "stc", "clc", "cmc", "rcl", "rcr"):
                return True
            cc = None
            if m.startswith("j") and len(m) > 1:
                cc = m[1:]
            elif m.startswith("set"):
                cc = m[3:]
            elif m.startswith("cmov") and len(m) > 4:
                cc = m[4:]
            elif m in ("pushfd", "lahf"):
                # Both copy CF out of the tracked setter, through _cf when
                # that setter keeps its carry there.
                cc = "b"
            if cc in FunctionTranslator._CARRY_CC:
                saw_carry_test = True
            if m in BT_FAMILY:
                saw_bt = True
            if (cc in FunctionTranslator._CARRY_CC
                    and (last_setter in CF_TRACKED
                         or last_setter in ("inc", "dec")
                         or last_setter in BT_FAMILY
                         or last_setter in _CF_IN_CARRY
                         or last_setter == "rep-compare")):
                return True
            if cc in FunctionTranslator._OF_CC and last_setter in ("shl", "sal", "shld"):
                return True
            if m in FLAG_SETTERS or m in _EFLAGS_SETTERS:
                last_setter = m
            elif _is_rep_compare(insn):
                # A REPE/REPNE CMPS/SCAS produces CF into _cf, so a jb/ja
                # after one needs it declared. Anything else starting "rep"
                # (movs/stos) leaves the flags and the setter alone.
                last_setter = "rep-compare"
            elif m in _FLAGS_UNDEFINED or m == "popfd":
                # A carry test after popfd reads g_eflags, not _cf.
                last_setter = None
        return saw_bt and saw_carry_test

    def _flag_boundaries(self):
        """Which calls, rets and tail jumps must carry the flags in g_eflags.

        A boundary carries them only when its far side reads them before
        setting its own: a jcc after a call to a helper that answers in ZF
        or CF, or an entry that reads its caller's flags. Compiled code has
        a handful of such sites, and publishing at every boundary made
        Wreckless's source a third larger, so one pass over every function
        finds them and translation publishes only there.

        Returns (reads_in, passes_in, ret_live, live_after): the functions
        whose caller's flags reach a reader, those whose caller's flags may
        reach their ret unchanged, those whose flags at ret are read (None
        when an indirect call or jump makes that all of them), and the call
        sites whose returned flags are read.
        """
        if self._flag_plan is not None:
            return self._flag_plan
        facts = []
        for start, info in self.func_db.items():
            recovered = self._recovered_cfg.get(start)
            end = (recovered["end"] if recovered
                   else info.get("end") or start + info.get("size", 0))
            if end <= start:
                continue
            if recovered:
                instructions = recovered["instructions"]
            else:
                raw = self._read_func_bytes(start, end)
                instructions = (self.disasm.scan_function(raw, start, end)
                                if raw else [])
            if not instructions:
                continue
            by_address = {insn.address: insn for insn in instructions}
            calls = [(insn.address, insn.call_target,
                      self._flag_uses(by_address, insn.end_address, start, end))
                     for insn in instructions if insn.is_call]
            # Where this function's ret obligation goes: a tail jump's target
            # returns to this function's caller.
            tails = set()
            for insn in instructions:
                if insn.is_branch and insn.jump_target is None:
                    if not self._is_switch_jump(insn):
                        tails.add(None)
                elif insn.is_branch and not start <= insn.jump_target < end:
                    tails.add(insn.jump_target)
            last = instructions[-1]
            if (end in self.func_db and not last.is_terminator
                    and last.mnemonic not in ("int3", "ud2", "hlt", "iret", "iretd")):
                tails.add(end)
            facts.append((start, self._flag_uses(by_address, start, start, end),
                          calls, tails))

        # First what each entry and each call's return point does with the
        # flags it holds, whoever called: they reach a reader, or they may
        # reach the function's ret unchanged. A callee or tail target that
        # passes them on hands them to the point after it.
        reads_in, passes_in, reads_after, passes_after = set(), set(), set(), set()

        def reaches(uses):
            reads = passes = False
            for use in uses:
                if use == "read":
                    reads = True
                elif use == "ret":
                    passes = True
                elif use[0] == "call" and use[1] is not None:
                    _, target, site = use
                    reads |= target in reads_in or (
                        target in passes_in and site in reads_after)
                    passes |= target in passes_in and site in passes_after
                elif use[0] == "tail" and use[1] is not None:
                    reads |= use[1] in reads_in
                    passes |= use[1] in passes_in
            return reads, passes

        points = [(start, entry, reads_in, passes_in)
                  for start, entry, _, _ in facts]
        points += [(site, uses, reads_after, passes_after)
                   for _, _, calls, _ in facts for site, _, uses in calls]
        changed = True
        while changed:
            changed = False
            for key, uses, read_set, pass_set in points:
                reads, passes = reaches(uses)
                if reads and key not in read_set:
                    read_set.add(key)
                    changed = True
                if passes and key not in pass_set:
                    pass_set.add(key)
                    changed = True

        # Then which rets are read: a call's returned flags are when they
        # reach a reader, or pass to a ret that is read itself, and a tail
        # jump's target returns to the jumping function's caller.
        ret_live, live_after, every_ret = set(), set(reads_after), False
        changed = True
        while changed:
            changed = False
            for start, _, calls, tails in facts:
                returns = every_ret or start in ret_live
                for site, target, _ in calls:
                    if returns and site in passes_after and site not in live_after:
                        live_after.add(site)
                        changed = True
                    if site in live_after and target not in ret_live:
                        ret_live.add(target)
                        every_ret = every_ret or target is None
                        changed = True
                if returns:
                    for target in tails - ret_live:
                        ret_live.add(target)
                        every_ret = every_ret or target is None
                        changed = True
        self._flag_plan = (frozenset(reads_in), frozenset(passes_in),
                           None if every_ret else frozenset(ret_live),
                           frozenset(live_after))
        return self._flag_plan

    def _park_plan(self):
        """The functions that can never reach a park point (XBA-247).

        A guest thread parks at a kernel call or at a host wait inside lifted
        code (kernel_park.h), and only then is its chain read. A call whose
        callee cannot get there, whatever it calls, never has a park point
        below it, so it needs no frame on the shadow stack: the lifter frames
        only the other calls (Lifter.quiet_functions), which takes the cost
        off the calls to leaf helpers and to whole subtrees of plain code.

        A function may park when it makes an indirect call or an indirect
        jump that is not a switch (a kernel thunk is reached that way), calls
        or jumps to a function the project replaces by hand, or into the
        middle of a function that may park, has a hlt, a poll loop (the
        _mark_poll_loops shape) or, with --back-edge-yield, a backward jump;
        or when it calls, jumps or falls through to a function that may.
        What cannot be decoded may park. Returns the others, a frozenset.
        """
        if self._park_plan_cache is not None:
            return self._park_plan_cache
        manual = getattr(self.lifter, "manual_functions", set()) or set()
        may, deps = set(), {}
        import bisect as _bisect
        spans = sorted((s, info.get("end") or s + info.get("size", 0))
                       for s, info in self.func_db.items())
        starts = [s for s, _ in spans]

        def holder(va):
            i = _bisect.bisect_right(starts, va) - 1
            return spans[i][0] if i >= 0 and spans[i][0] < va < spans[i][1] else None
        for start, info in self.func_db.items():
            recovered = self._recovered_cfg.get(start)
            end = (recovered["end"] if recovered
                   else info.get("end") or start + info.get("size", 0))
            instructions = []
            if end > start:
                if recovered:
                    instructions = recovered["instructions"]
                else:
                    raw = self._read_func_bytes(start, end)
                    instructions = (self.disasm.scan_function(raw, start, end)
                                    if raw else [])
            if not instructions or start in manual:
                may.add(start)
                continue
            out = set()
            prev = None
            for insn in instructions:
                m = insn.mnemonic
                if m == "hlt":
                    may.add(start)
                if insn.is_call:
                    out.add(insn.call_target)
                elif insn.is_branch:
                    target = insn.jump_target
                    if target is None:
                        if not self._is_switch_jump(insn):
                            out.add(None)
                    elif not start <= target < end:
                        out.add(target)
                    elif (target <= insn.address and self.back_edge_yield):
                        may.add(start)
                    elif (prev is not None and target == prev.address
                          and prev.mnemonic == "test"
                          and insn.mnemonic in ("jne", "jnz", "je", "jz")
                          and "[" in prev.op_str):
                        may.add(start)      # a poll loop: RECOMP_POLL_WAIT
                prev = insn
            last = instructions[-1]
            if (end in self.func_db and not last.is_terminator
                    and last.mnemonic not in ("int3", "ud2", "hlt", "iret", "iretd")):
                out.add(end)
            # An address that is no function start is either inside a
            # function (an entry stub runs that function's code from there:
            # it may park when the function may) or nowhere (a stub that only
            # returns: it cannot park).
            for target in out:
                if target is None or target in manual:
                    may.add(start)
                    continue
                if target not in self.func_db:
                    target = holder(target)
                    if target is None:
                        continue
                deps.setdefault(target, set()).add(start)
        work = list(may)
        while work:
            for caller in deps.get(work.pop(), ()):
                if caller not in may:
                    may.add(caller)
                    work.append(caller)
        self._park_plan_cache = frozenset(set(self.func_db) - may)
        return self._park_plan_cache

    @staticmethod
    def _is_switch_jump(insn):
        """jmp [table + reg*4]: an indexed jump that stays in its function."""
        return "[" in insn.op_str and "*" in insn.op_str

    def _flag_uses(self, by_address, address, start, end):
        """What sees the flags at address before something sets them.

        A set of "read", "ret", ("call", target, site) and ("tail", target).
        CF is followed apart from the rest, since stc and clc set only CF and
        inc and dec everything but; a shift whose count may be zero sets
        nothing. A switch's arms are not followed, so its jump is a read.
        """
        from .lifter import FLAG_SETTERS, _EFLAGS_SETTERS, _FLAGS_UNDEFINED

        def sets(insn):
            m = insn.mnemonic
            if m.startswith("lock "):
                m = m[5:]             # the bare instruction's flags (XBA-71)
            if m in ("inc", "dec"):
                return _OTHER_FLAGS
            if m in ("stc", "clc", "cmc"):
                return _CARRY
            if m in ("shl", "sal", "shr", "sar", "shld", "shrd",
                     "rol", "ror", "rcl", "rcr"):
                try:
                    count = int(insn.op_str.rsplit(",", 1)[-1], 0)
                except ValueError:  # by cl: may be zero
                    return frozenset()
                if not count & 31:
                    return frozenset()
                return _CARRY if m in ("rol", "ror", "rcl", "rcr") else _ALL_FLAGS
            if (m in FLAG_SETTERS or m in _EFLAGS_SETTERS
                    or m in _FLAGS_UNDEFINED or m in _FLAG_WRITERS
                    or m in _FPU_COMPARES or m in _STRING_COMPARES):
                return _ALL_FLAGS
            return frozenset()

        uses, pending, seen = set(), [(address, _ALL_FLAGS)], set()
        while pending:
            at, unset = pending.pop()
            while (at, unset) not in seen:
                seen.add((at, unset))
                insn = by_address.get(at)
                if insn is None:
                    if at == end and end in self.func_db:
                        uses.add(("tail", end))
                    break
                m = insn.mnemonic
                if _flags_read(insn) & unset:
                    uses.add("read")
                    break
                if insn.is_call:
                    uses.add(("call", insn.call_target, insn.address))
                    break
                if insn.is_ret:
                    uses.add("ret")
                    break
                unset -= sets(insn)
                if not unset or m in ("int3", "ud2", "hlt", "iret", "iretd"):
                    break
                if insn.is_branch:
                    target = insn.jump_target
                    if target is None:
                        uses.add("read" if self._is_switch_jump(insn) else ("tail", None))
                        break
                    if start <= target < end:
                        pending.append((target, unset))
                    else:
                        uses.add(("tail", target))
                    if insn.is_jump:
                        break
                at = insn.end_address
        return uses

    def _flag_sites(self, start, instructions, fallthrough_target):
        """The addresses in this function that publish the flags, and
        whether falling off its end into the next function must too."""
        reads_in, passes_in, ret_live, live_after = self._flag_boundaries()
        returns = ret_live is None or start in ret_live
        sites = set()
        for insn in instructions:
            if insn.is_call:
                # An indirect call's target is unknown here, and no compiler
                # passes flags into or through a call, so it never publishes.
                target = insn.call_target
                carry = target in reads_in or (
                    target in passes_in and insn.address in live_after)
            elif insn.is_ret:
                carry = returns
            elif insn.is_branch and insn.jump_target is None:
                carry = returns and not self._is_switch_jump(insn)
            elif insn.is_branch:
                target = insn.jump_target
                carry = self.lifter._is_external_target(target) and (
                    target in reads_in or (returns and target in passes_in))
            else:
                carry = False
            if carry:
                sites.add(insn.address)
        falls = fallthrough_target in reads_in or (
            returns and fallthrough_target in passes_in)
        return frozenset(sites), falls

    def _func_has_prologue(self, instructions):
        """Check if function starts with push ebp; mov ebp, esp."""
        if len(instructions) < 2:
            return False
        return (instructions[0].mnemonic == "push" and
                instructions[0].op_str == "ebp" and
                instructions[1].mnemonic == "mov" and
                instructions[1].op_str == "ebp, esp")

    def _func_has_offset_frame(self, instructions):
        """Check for MSVC's offset frame: push ebp; lea ebp, [esp +/- N].

        MSVC biases ebp into a large frame so more locals fit in a signed
        8-bit displacement: "push ebp; lea ebp, [esp-0x70]; sub esp, 0x274;
        ... add ebp, 0x70; leave". The frame is as real as a classic one, and
        it has to be published across calls for the same reasons -- most
        sharply for setjmp, which saves g_seh_ebp into the jmp_buf. Left
        unpublished, that slot held the caller's frame, so the longjmp resumed
        with the wrong ebp and the "add ebp, N; leave" epilogue returned with
        esp moved. One case is libjpeg's error recovery in D3DX's JPEG
        loader: a texture that is not a JPEG longjmps out, the loader returns
        0x90 bytes high, and the caller pops ebx = 0xFFFFFFFF and spins
        forever counting a mip chain that never meets it.
        """
        if len(instructions) < 2:
            return False
        return (instructions[0].mnemonic == "push" and
                instructions[0].op_str == "ebp" and
                instructions[1].mnemonic == "lea" and
                instructions[1].op_str.replace(" ", "").startswith(
                    ("ebp,[esp+", "ebp,[esp-")))

    def _func_owns_a_frame(self, instructions):
        """True when the function has a frame, however it got one.

        __SEH_prolog builds its caller's frame for it -- "lea ebp, [esp+0x10]"
        inside the helper, after stashing the old ebp in the new frame -- so a
        function that calls it owns a real frame without ever writing ebp
        itself. Judging only on "push ebp; mov ebp, esp" calls those frameless,
        and then the frame is never re-published across their calls: any
        callee with a frame overwrites g_seh_ebp on entry and nothing puts it
        back, so the next frameless callee inherits a dead frame.

        Half-Life 2 hits this on its __finally funclets, which are ordinary
        calls into a shared tail that reads the parent's locals through
        g_seh_ebp. One of them leaves a critical section via
        [[ebp-0x2c]+0x580]; with a stale frame that read a KeyValues string as
        a pointer.
        """
        if self._func_has_prologue(instructions):
            return True
        if self._func_has_offset_frame(instructions):
            return True
        seh_prologs = _seh_prologs_of(self.lifter)
        if not seh_prologs:
            return False
        return any(getattr(insn, "call_target", None) in seh_prologs
                   for insn in instructions)

    def _indirect_code_refs(self, instructions, start, end, proof_mode=False,
                            return_call_refs=False, return_jump_edges=False,
                            computed_jump_edges=None):
        """Immediate continuations used by register-jump dispatch.

        Track constants along reachable CFG paths in both modes. Normal
        translation conservatively unions targets proven on incoming edges so
        unreachable bytes cannot erase a real local label. ``proof_mode`` is
        stricter: a jump target must survive the merged incoming state before
        it can justify deleting an interior function entry.
        """
        refs = set()
        call_refs = set()
        jump_edges = {}
        computed_jump_edges = computed_jump_edges or {}

        # Ordinary translation is non-destructive and historically kept every
        # local immediate loaded into a GPR when the function contained a
        # register-indirect jump. Keep that conservative candidate census in
        # addition to the path-sensitive proof below. It preserves local labels
        # across spill/reload sequences that this register-only dataflow cannot
        # prove, while coalescence proof mode remains strict.
        if not proof_mode:
            has_register_jump = any(
                insn.mnemonic == "jmp" and not insn.jump_target
                and insn.operands and insn.operands[0].type == "reg"
                for insn in instructions)
            if has_register_jump:
                full_gprs = {"eax", "ebx", "ecx", "edx",
                             "esi", "edi", "ebp", "esp"}
                for insn in instructions:
                    operands = insn.operands
                    candidate = None
                    if (insn.mnemonic == "mov" and len(operands) >= 2
                            and operands[0].type == "reg"
                            and operands[0].reg in full_gprs
                            and operands[1].type == "imm"):
                        candidate = operands[1].imm
                    elif (insn.mnemonic == "lea" and len(operands) >= 2
                          and operands[0].type == "reg"
                          and operands[0].reg in full_gprs
                          and operands[1].type == "mem"
                          and not operands[1].mem_base
                          and not operands[1].mem_index):
                        candidate = operands[1].mem_disp & 0xFFFFFFFF
                    if candidate is not None and start <= candidate < end:
                        refs.add(candidate)

        def pack_result():
            if return_call_refs and return_jump_edges:
                return refs, call_refs, jump_edges
            if return_call_refs:
                return refs, call_refs
            if return_jump_edges:
                return refs, jump_edges
            return refs
        aliases = {
            "eax": "eax", "ax": "eax", "al": "eax", "ah": "eax",
            "ebx": "ebx", "bx": "ebx", "bl": "ebx", "bh": "ebx",
            "ecx": "ecx", "cx": "ecx", "cl": "ecx", "ch": "ecx",
            "edx": "edx", "dx": "edx", "dl": "edx", "dh": "edx",
            "esi": "esi", "si": "esi", "edi": "edi", "di": "edi",
            "ebp": "ebp", "bp": "ebp", "esp": "esp", "sp": "esp",
        }
        full_registers = {"eax", "ebx", "ecx", "edx", "esi", "edi", "ebp", "esp"}
        non_writers = {
            "cmp", "test", "push", "jmp", "bt",
            "prefetchnta", "prefetcht0", "prefetcht1", "prefetcht2",
        }
        implicit_clobbers = {
            "cbw": {"eax"}, "cwde": {"eax"}, "cdq": {"edx"},
            "cwd": {"edx"}, "cpuid": {"eax", "ebx", "ecx", "edx"},
            "rdtsc": {"eax", "edx"}, "lahf": {"eax"},
            "lodsb": {"eax", "esi"}, "lodsw": {"eax", "esi"},
            "lodsd": {"eax", "esi"},
            "movsb": {"esi", "edi"}, "movsw": {"esi", "edi"},
            "stosb": {"edi"}, "stosw": {"edi"}, "stosd": {"edi"},
            "scasb": {"edi"}, "scasw": {"edi"}, "scasd": {"edi"},
            "cmpsb": {"esi", "edi"}, "cmpsw": {"esi", "edi"},
            "loop": {"ecx"}, "loope": {"ecx"}, "loopne": {"ecx"},
            "leave": {"esp", "ebp"}, "enter": {"esp", "ebp"},
            "popad": set(full_registers),
            "popal": set(full_registers), "pushal": {"esp"}, "pushad": {"esp"},
            "xlat": {"eax"}, "xlatb": {"eax"},
        }

        def memory_key(operand):
            if operand.type != "mem":
                return None
            return ("mem", operand.mem_seg, operand.mem_base,
                    operand.mem_index, operand.mem_scale,
                    operand.mem_disp, operand.mem_size)

        def memory_keys(constants):
            return [key for key in constants
                    if isinstance(key, tuple) and key[:1] == ("mem",)]

        def clear_memory(constants):
            for key in memory_keys(constants):
                constants.pop(key, None)

        def clear_memory_using_register(constants, register):
            for key in memory_keys(constants):
                if register in key[2:4]:
                    constants.pop(key, None)

        def pushed_value_from(operands, constants):
            if not operands:
                return None
            source = operands[0]
            if source.type == "imm":
                return source.imm
            if source.type == "reg" and source.reg in full_registers:
                return constants.get(source.reg)
            if source.type == "mem" and source.mem_size == 4:
                return constants.get(memory_key(source))
            return None

        def transfer(insn, incoming):
            constants = dict(incoming)
            operands = insn.operands
            preserved_writes = set()
            pushed_value = (pushed_value_from(operands, constants)
                            if insn.mnemonic == "push" else None)
            popped_value = None
            pop_destination = None
            if (insn.mnemonic == "pop" and operands
                    and operands[0].type == "reg"
                    and operands[0].reg in full_registers):
                pop_destination = aliases.get(
                    operands[0].reg, operands[0].reg)
                popped_value = constants.get(
                    ("mem", None, "esp", None, 1, 0, 4))
            if (insn.mnemonic == "mov" and len(operands) >= 2
                    and operands[0].type == "reg"):
                raw_destination = operands[0].reg
                destination = aliases.get(raw_destination, raw_destination)
                source = operands[1]
                if raw_destination not in full_registers:
                    constants.pop(destination, None)
                elif source.type == "imm":
                    constants[destination] = source.imm
                    preserved_writes.add(destination)
                elif (source.type == "reg" and source.reg in full_registers
                      and source.reg in constants):
                    constants[destination] = constants[source.reg]
                    preserved_writes.add(destination)
                elif (source.type == "mem" and source.mem_size == 4
                      and memory_key(source) in constants):
                    constants[destination] = constants[memory_key(source)]
                    preserved_writes.add(destination)
                else:
                    constants.pop(destination, None)
            elif (insn.mnemonic == "mov" and len(operands) >= 2
                  and operands[0].type == "mem"):
                # Exact spill slots are useful independent-entry evidence for
                # memory-indirect calls. Treat every other memory write as a
                # possible alias, then remember only the value written by this
                # instruction when it is itself provable.
                destination = memory_key(operands[0])
                source = operands[1]
                clear_memory(constants)
                if destination is not None:
                    if source.type == "imm":
                        constants[destination] = source.imm
                    elif source.type == "reg" and source.reg in constants:
                        constants[destination] = constants[source.reg]
            elif (insn.mnemonic == "lea" and len(operands) >= 2
                  and operands[0].type == "reg"
                  and operands[1].type == "mem"):
                raw_destination = operands[0].reg
                destination = aliases.get(raw_destination, raw_destination)
                source = operands[1]
                if (raw_destination in full_registers
                        and not source.mem_base and not source.mem_index):
                    constants[destination] = source.mem_disp & 0xFFFFFFFF
                    preserved_writes.add(destination)
                else:
                    constants.pop(destination, None)

            for written in getattr(insn, "regs_written", ()):
                register = aliases.get(written, written)
                if register in full_registers:
                    # A tracked symbolic slot [reg+...] names a different
                    # address after *any* assignment to that register, even
                    # when the new register value itself remains provable.
                    clear_memory_using_register(constants, register)
                if register in full_registers and register not in preserved_writes:
                    constants.pop(register, None)

            if insn.mnemonic == "push":
                # PUSH writes the guest stack through the newly decremented ESP.
                # Without concrete alias analysis, conservatively forget every
                # prior spill fact, then model only the new dword at [esp].
                clear_memory(constants)
                if pushed_value is not None:
                    constants[("mem", None, "esp", None, 1, 0, 4)] = pushed_value

            if pop_destination is not None and popped_value is not None:
                constants[pop_destination] = popped_value

            if (operands and operands[0].type == "mem"
                    and insn.mnemonic not in non_writers
                    and insn.mnemonic not in ("mov", "lea", "call")):
                clear_memory(constants)

            mnemonic = insn.mnemonic.removeprefix("lock ")
            if mnemonic in ("cmpxchg", "cmpxchg8b"):
                constants.pop("eax", None)
                if mnemonic == "cmpxchg8b":
                    constants.pop("edx", None)

            if insn.is_call:
                # Generated callees execute their actual guest register writes;
                # the translator does not enforce a host ABI that restores
                # ebx/esi/edi/ebp. Unless preservation is proven, no tracked
                # register or spill value is valid across a call.
                constants.clear()
            elif insn.mnemonic == "xchg":
                for operand in operands[:2]:
                    if operand.type == "reg":
                        constants.pop(aliases.get(operand.reg, operand.reg), None)
            elif (insn.mnemonic in ("mul", "div", "idiv")
                  or (insn.mnemonic == "imul" and len(operands) == 1)):
                constants.pop("eax", None)
                constants.pop("edx", None)

            clobbers = implicit_clobbers.get(insn.mnemonic, ())
            if insn.mnemonic in ("movsd", "cmpsd"):
                mem_bases = {operand.mem_base for operand in operands
                             if operand.type == "mem"}
                if {"esi", "edi"}.issubset(mem_bases):
                    clobbers = {"esi", "edi"}
            for register in clobbers:
                constants.pop(register, None)
            return constants

        def jump_target_from(insn, constants):
            operands = insn.operands
            if (insn.mnemonic == "jmp" and not insn.jump_target and operands
                    and operands[0].type == "reg"):
                target = constants.get(aliases.get(
                    operands[0].reg, operands[0].reg))
                if target is not None and start <= target < end:
                    return target
            return None

        def call_target_from(insn, constants):
            operands = insn.operands
            if (insn.is_call and not getattr(insn, "call_target", None)
                    and operands):
                if operands[0].type == "reg":
                    target = constants.get(aliases.get(
                        operands[0].reg, operands[0].reg))
                elif operands[0].type == "mem":
                    target = constants.get(memory_key(operands[0]))
                else:
                    target = None
                if target is not None and start <= target < end:
                    return target
            return None

        def retained_memory_jump_target_from(insn, constants):
            operands = insn.operands
            if (insn.mnemonic == "jmp" and not insn.jump_target and operands
                    and operands[0].type == "mem"):
                target = constants.get(memory_key(operands[0]))
                if target is not None and start <= target < end:
                    return target
            return None

        # Track constants along actual CFG edges. Destructive coalescence keeps
        # a jump target only when every incoming path agrees; ordinary
        # translation may keep the union of per-edge targets for dispatch labels.
        ordered = sorted(instructions, key=lambda insn: insn.address)
        if not ordered or ordered[0].address != start:
            return pack_result()
        by_address = {insn.address: insn for insn in ordered}
        fallthrough = {}
        for current, following in zip(ordered, ordered[1:]):
            if current.end_address == following.address:
                fallthrough[current.address] = following.address
        debug_slides = FunctionTranslator._debug_slide_int3s(ordered)

        def static_successors(insn):
            if (insn.is_ret or insn.mnemonic in ("ud2", "hlt", "iret", "iretd")
                    or (insn.mnemonic == "int3"
                        and insn.address not in debug_slides)):
                return ()
            if insn.is_jump:
                out = []
                if insn.jump_target in by_address:
                    out.append(insn.jump_target)
                out.extend(
                    target for target in computed_jump_edges.get(insn.address, ())
                    if target in by_address)
                return tuple(dict.fromkeys(out))

            out = []
            if insn.is_cond_jump and insn.jump_target in by_address:
                out.append(insn.jump_target)
            next_address = fallthrough.get(insn.address)
            if next_address is not None:
                out.append(next_address)
            return tuple(dict.fromkeys(out))

        def merge_contributions(contributions):
            states = list(contributions.values())
            if not states:
                return None
            first = states[0]
            return {
                register: value
                for register, value in first.items()
                if all(state.get(register) == value for state in states[1:])
            }

        incoming_states = {start: {None: {}}}
        entry_states = {start: {}}
        dynamic_edges = {}
        observed_entry_refs = set()
        worklist = [start]
        while worklist:
            address = worklist.pop()
            if address not in entry_states:
                continue
            insn = by_address[address]
            incoming = entry_states[address]
            if return_call_refs:
                # Entry-retention evidence is monotonic. A later loop join can
                # weaken a contribution, but it must not erase a call/jump path
                # that was proven on an earlier iteration.
                for contribution in incoming_states.get(address, {}).values():
                    target = call_target_from(insn, contribution)
                    if target is None:
                        target = retained_memory_jump_target_from(
                            insn, contribution)
                    if target is not None:
                        observed_entry_refs.add(target)
            outgoing = transfer(insn, incoming)
            static = set(static_successors(insn))
            dynamic_target = jump_target_from(insn, incoming)
            observed = dynamic_edges.setdefault(address, set())
            if dynamic_target in by_address:
                observed.add(dynamic_target)

            # Dynamic edges are monotonic. Once a register jump has been proven
            # to reach a local block, a later loop/join may weaken the register
            # state so that exact target is no longer known. Removing the edge
            # in that situation can make the worklist alternate forever between
            # "edge present" and "edge absent". Keep the edge as a possible
            # predecessor instead, but feed it unknown state unless it is still
            # proven on this iteration. That can only discard constants and the
            # finite dataflow therefore converges conservatively.
            successors = static | observed
            for successor in successors:
                contributions = incoming_states.setdefault(successor, {})
                if successor in static or successor == dynamic_target:
                    contribution = dict(outgoing)
                else:
                    contribution = {}
                if contributions.get(address) == contribution:
                    continue
                contributions[address] = contribution
                merged = merge_contributions(contributions)
                previous = entry_states.get(successor)
                if previous != merged:
                    entry_states[successor] = merged
                    worklist.append(successor)

        for address, incoming in entry_states.items():
            insn = by_address[address]
            if proof_mode:
                target = jump_target_from(insn, incoming)
                if target is not None:
                    refs.add(target)
                    jump_edges.setdefault(address, set()).add(target)
            else:
                # Translation only needs a conservative target census. Keep
                # every target proven on an incoming CFG edge so unreachable
                # bytes in address order cannot erase a real continuation.
                for contribution in incoming_states.get(address, {}).values():
                    target = jump_target_from(insn, contribution)
                    if target is not None:
                        refs.add(target)
                        jump_edges.setdefault(address, set()).add(target)

            if return_call_refs:
                # A single proven path to an indirect call, or an exact
                # memory-held indirect jump that the current lifter would emit
                # as RECOMP_ITAIL, requires retaining a standalone entry.
                for contribution in incoming_states.get(address, {}).values():
                    target = call_target_from(insn, contribution)
                    if target is None:
                        target = retained_memory_jump_target_from(
                            insn, contribution)
                    if target is not None:
                        call_refs.add(target)

        if return_call_refs:
            call_refs.update(observed_entry_refs)

        return pack_result()

    @staticmethod
    def _debug_slide_int3s(instructions, include_direct_targets=False,
                           extra_entry_targets=()):
        """Return INT3 bytes that are unambiguous Xbox INT 2D slide bytes."""
        slides = set()
        direct_targets = set(extra_entry_targets)
        direct_targets.update({
            insn.jump_target for insn in instructions
            if insn.jump_target is not None
        })
        previous = None
        for instruction in instructions:
            if (instruction.mnemonic == "int3" and previous is not None
                    and previous.end_address == instruction.address
                    and previous.mnemonic == "int" and previous.operands
                    and previous.operands[0].type == "imm"
                    and previous.operands[0].imm == 0x2D
                    and (include_direct_targets
                         or instruction.address not in direct_targets)):
                slides.add(instruction.address)
            previous = instruction
        return slides

    @staticmethod
    def _debug_slide_bypasses(instructions, extra_entry_targets=()):
        """Map INT 2D instructions to post-INT3 targets when INT3 has another entry."""
        direct_targets = set(extra_entry_targets)
        direct_targets.update({
            insn.jump_target for insn in instructions
            if insn.jump_target is not None
        })
        bypasses = {}
        previous = None
        for instruction in instructions:
            if (instruction.mnemonic == "int3" and previous is not None
                    and instruction.address in direct_targets
                    and previous.end_address == instruction.address
                    and previous.mnemonic == "int" and previous.operands
                    and previous.operands[0].type == "imm"
                    and previous.operands[0].imm == 0x2D):
                bypasses[previous.address] = instruction.end_address
            previous = instruction
        return bypasses

    def _computed_jump_edges(self, instructions, start, end,
                             jump_table_targets=None):
        """Return validated local targets for memory-indirect jumps.

        ``jump_table_targets`` is an optional table census already validated by
        CFG recovery. When supplied, only those tables are trusted. Otherwise
        the normal lifter switch-table analysis is used.
        """
        edges = {}
        for insn in instructions:
            if (insn.mnemonic != "jmp" or insn.jump_target is not None
                    or not insn.operands or insn.operands[0].type != "mem"):
                continue
            operand = insn.operands[0]
            if jump_table_targets is None:
                targets = self.lifter._analyze_switch_table(insn.operands)
            else:
                targets = jump_table_targets.get(operand.mem_disp, ())
            local = {target for target in targets if start <= target < end}
            if local:
                edges[insn.address] = local
        return edges

    @staticmethod
    def _authoritative_jump_tables(instructions, jump_table_targets):
        """Keep a recovered jump-table decision authoritative during lifting.

        The lifter normally falls back to reading a table when its address is
        absent from ``jump_table_targets``. For recovered CFGs, absence means
        the recovery deliberately did not validate that memory-indirect jump as
        a local switch. Record an explicit empty entry so later emission cannot
        silently rediscover targets that the CFG census rejected.
        """
        if jump_table_targets is None:
            return None
        census = {table: list(targets)
                  for table, targets in jump_table_targets.items()}
        for insn in instructions:
            if (insn.mnemonic != "jmp" or insn.jump_target is not None
                    or not insn.operands or insn.operands[0].type != "mem"):
                continue
            table_va = insn.operands[0].mem_disp
            if table_va:
                census.setdefault(table_va, [])
        return census

    def _control_flow_census(self, instructions, start, end, coalesced=False,
                             jump_table_targets=None):
        """Build the shared census of computed CFG edges and entry leaders.

        decode_function takes it of its final instruction list, and
        translate_function again of the reachable instructions decode
        returns -- usually the same instructions, and then the same answer
        (it was a sixth of tools.recomp). The last census is kept and reused
        when the instruction objects, bounds and table census are the same;
        callers only read the result.
        """
        key = (start, end, coalesced, tuple(map(id, instructions)))
        memo = self.__dict__.get("_census_memo")
        if (memo is not None and memo[0] == key
                and memo[1] is jump_table_targets):
            return memo[2]
        table_edges = self._computed_jump_edges(
            instructions, start, end, jump_table_targets=jump_table_targets)
        imm_refs, register_edges = self._indirect_code_refs(
            instructions, start, end, return_jump_edges=True,
            computed_jump_edges=table_edges)

        computed_jump_edges = {
            address: set(targets) for address, targets in table_edges.items()
        }
        for address, targets in register_edges.items():
            computed_jump_edges.setdefault(address, set()).update(targets)

        computed_entries = set(imm_refs)
        for targets in computed_jump_edges.values():
            computed_entries.update(targets)

        extra_entries = computed_entries if coalesced else ()
        debug_slide_int3s = self._debug_slide_int3s(
            instructions, extra_entry_targets=extra_entries)
        debug_slide_bypasses = (
            self._debug_slide_bypasses(
                instructions, extra_entry_targets=extra_entries)
            if coalesced else {})

        switch_leaders = set(computed_entries)
        switch_leaders.update(debug_slide_bypasses.values())
        if coalesced:
            instruction_starts = {insn.address for insn in instructions}
            switch_leaders.update(
                insn.end_address for insn in instructions
                if (insn.mnemonic == "int3"
                    and insn.end_address in instruction_starts))

        result = (imm_refs, computed_jump_edges, debug_slide_int3s,
                  debug_slide_bypasses, switch_leaders)
        # The instructions are pinned with it, so their ids in the key
        # cannot be reused by other objects while it is kept.
        self._census_memo = (key, jump_table_targets, result,
                             tuple(instructions))
        return result

    def _read_u32(self, va):
        """A guest dword from the image, or None outside it."""
        offset = va_to_file_offset(va)
        if offset is None or not self.xbe_data or offset + 4 > len(self.xbe_data):
            return None
        return int.from_bytes(self.xbe_data[offset:offset + 4], "little")

    def _seh_frame_of(self, instructions, start, end):
        """The exception frame [start, end) registers (seh_frames.py)."""
        prologs = _seh_prologs_of(self.lifter)
        if start in prologs:
            return None
        frame = analyze_seh_frame(instructions, start, end, self._read_u32,
                                  prologs, is_code=is_code_address)
        if frame and frame.outside:
            # A funclet the function finder split off is a function of its
            # own and dispatches as one; anything else is unreachable.
            lost = sorted(t for t in frame.outside if t not in self.func_db)
            seh_lost = self.__dict__.setdefault("seh_lost", {})
            if lost and start not in seh_lost:
                seh_lost[start] = lost
                import sys
                print(f"  SEH: 0x{start:08X} ({frame.kind}) has handler "
                      f"targets outside it that no function enters: "
                      + ", ".join(f"0x{t:08X} ({self._holder_of(t)})"
                                  for t in lost), file=sys.stderr)
        return frame

    def _holder_of(self, va):
        """Which function body holds `va`, for a report: "in sub_X" or
        "in no function" (a gap the function finder left)."""
        starts = self.__dict__.get("_holder_starts")
        if starts is None or len(starts) != len(self.func_db):
            starts = sorted(self.func_db)
            self._holder_starts = starts
        k = bisect.bisect_right(starts, va) - 1
        alias = None
        while k >= 0 and va - starts[k] <= 0x10000:
            info = self.func_db[starts[k]]
            end = info.get("end") or starts[k] + info.get("size", 0)
            name = info.get("name", f"sub_{starts[k]:08X}")
            if va < end:
                # An alias entry shares its parent's end: name the parent.
                if info.get("detection_method") != "tail_jump_alias":
                    return "in " + name
                alias = alias or name
            k -= 1
        return "in " + alias if alias else "in no function"

    def decode_function(self, start, end):
        """Recover instructions and blocks, including indirect-entry leaders."""
        recovered = self._recovered_cfg.get(start)
        if recovered:
            end = recovered["end"]
        if end <= start:
            return [], []

        # Read bytes from XBE
        raw_bytes = self._read_func_bytes(start, end)
        if not raw_bytes:
            return [], []

        # Set function bounds for the lifter
        self.lifter.func_start = start
        self.lifter.func_end = end
        validated_jump_tables = recovered["jump_tables"] if recovered else None
        self.lifter.icall_site_targets = self.icall_sites

        # Disassemble
        instructions = (recovered["instructions"] if recovered else
                        self.disasm.disassemble_function(raw_bytes, start, end))
        if not instructions:
            return [], []
        authoritative_jump_tables = self._authoritative_jump_tables(
            instructions, validated_jump_tables)
        self.lifter.jump_table_targets = (
            authoritative_jump_tables
            if authoritative_jump_tables is not None else {})
        coalesced = start in self.coalesced_function_starts
        (imm_refs, computed_jump_edges, debug_slide_int3s,
         debug_slide_bypasses, switch_leaders) = self._control_flow_census(
             instructions, start, end, coalesced,
             jump_table_targets=authoritative_jump_tables)

        # Exception-frame entries (seh_frames.py): the funclets a handler
        # calls and the blocks it resumes at are reached only through the
        # compiler's tables, so the walk below would drop them as dead code.
        # They are leaders and reachable like a switch arm.
        self._seh_frame = self._seh_frame_of(instructions, start, end)
        seh_targets = self._seh_frame.targets if self._seh_frame else set()
        switch_leaders = set(switch_leaders) | seh_targets

        # A switch target the decode never produced an instruction for cannot
        # become a block leader, so it gets no label and its `goto` is dropped
        # as dead code. Re-decode at every newly discovered leader and refresh
        # the computed-edge census until both describe the same instruction set.
        if recovered is None:
            resync = set()
            while True:
                missing = switch_leaders - {
                    insn.address for insn in instructions}
                new_missing = missing - resync
                if not new_missing:
                    break
                resync.update(new_missing)
                instructions = self.disasm.disassemble_function(
                    raw_bytes, start, end, resync=resync)
                if not instructions:
                    return [], []
                (imm_refs, computed_jump_edges, debug_slide_int3s,
                 debug_slide_bypasses,
                 switch_leaders) = self._control_flow_census(
                     instructions, start, end, coalesced)
                switch_leaders = set(switch_leaders) | seh_targets

        self.lifter.imm_code_refs = imm_refs

        # Build basic blocks
        forced = getattr(self, "_forced_leaders", None)
        if forced:
            switch_leaders = set(switch_leaders or ()) | {
                a for a in forced if start < a < end}
        blocks = self.disasm.build_basic_blocks(
            instructions, start, end,
            extra_leaders=switch_leaders if switch_leaders else None,
            stop_mnemonics=("ud2", "hlt", "iret", "iretd")
            if coalesced else ("iret", "iretd"))
        block_starts = {block.start for block in blocks}
        for block in blocks:
            last = block.last_insn
            if last is None:
                continue
            for target in computed_jump_edges.get(last.address, ()):
                if target in block_starts and target not in block.successors:
                    block.successors.append(target)
        if coalesced:
            for block in blocks:
                bypass = (debug_slide_bypasses.get(block.last_insn.address)
                          if block.last_insn is not None else None)
                if bypass is not None:
                    slide = block.last_insn.end_address
                    block.successors = [
                        bypass if successor == slide else successor
                        for successor in block.successors
                    ]
                    if bypass not in block.successors:
                        block.successors.append(bypass)
                if (block.last_insn is not None
                        and block.last_insn.mnemonic == "int3"
                        and block.last_insn.address not in debug_slide_int3s):
                    block.successors = []
        # Linear decoding also sees inline tables and padding after returns.
        # Only executable CFG edges (including the computed-edge census) can
        # make those blocks part of this function. Immediate code addresses
        # stay too: an intra-function register jmp may reach them by a goto
        # the CFG could not prove (_lift_jmp).
        by_start = {block.start: block for block in blocks}
        reachable = set()
        pending = [start, *imm_refs, *seh_targets]
        while pending:
            address = pending.pop()
            if address in reachable or address not in by_start:
                continue
            reachable.add(address)
            pending.extend(by_start[address].successors)
        blocks = [block for block in blocks if block.start in reachable]
        instructions = [insn for block in blocks for insn in block.instructions]
        return instructions, blocks

    def seh_funclet_entries(self, func_va, name, code, frame):
        """Dispatchable entries for a function's exception funclets (XBA-112).

        A handler calls an __except filter, a __finally block, a catch block
        or a destructor action through a pointer in the compiler's tables, and
        the function's own normal path calls its __finally directly. Each is a
        stretch of the function's code that ends in its own `ret` and runs on
        the function's frame (ebp as the caller set it). So: the function
        translated once more as `<name>__seh(target)`, entered with a goto at
        the funclet, and one `void sub_<funclet>(void)` per funclet that calls
        it -- dispatchable, and the name a direct call already uses.

        Returns [(funclet_va, entry_name, code)]; the first carries the copy.
        """
        if not frame or not frame.funclets or not code:
            return []
        head = f"void {name}(void)"
        first = code.find("\nloc_")
        if head not in code or first < 0:
            return []
        funclets = sorted(t for t in frame.funclets if f"loc_{t:08X}:" in code)
        if not funclets:
            return []
        copy_name = f"{name}__seh"
        proto = f"void {copy_name}(uint32_t _seh_target);"
        frame_line = ("    ebp = g_seh_ebp; /* the funclet runs on its parent's frame */\n"
                      if "uint32_t ebp" in code[:first] else "")
        arms = "".join(f"    case 0x{t:08X}u: goto loc_{t:08X};\n" for t in funclets)
        leave = ("RECOMP_FRAME_LEAVE(); " if "RECOMP_FRAME_ENTRY" in code[:first]
                 else "")   # XBA-247: the copy recorded its frame on entry
        entry = (f"\n    /* entered at an exception funclet of 0x{func_va:08X} */\n"
                 f"{frame_line}"
                 f"    switch (_seh_target) {{\n{arms}"
                 f"    default: g_esp += 4; {leave}return; /* not a funclet: pop and return */\n"
                 f"    }}\n")
        copy = code[:first] + entry + code[first:]
        copy = copy.replace(head, f"void {copy_name}(uint32_t _seh_target)", 1)
        copy = f"/* 0x{func_va:08X} entered at its exception funclets */\n{proto}\n" + copy
        out = []
        for k, t in enumerate(funclets):
            entry_name = self.lifter._call_target_name(t)
            body = (f"{proto}\nvoid {entry_name}(void) {{ {copy_name}(0x{t:08X}u); }}"
                    f" /* {frame.kind} funclet of 0x{func_va:08X} */\n")
            out.append((t, entry_name, (copy + "\n" + body) if k == 0 else body))
        return out

    def entry_stub(self, addr, name):
        """C for a call/jump target in the middle of another function.

        tools.disasm sometimes splits one function in two (a switch arm, a
        shared epilogue), so a jump between the halves becomes a call to an
        address that is no function start. A stub that only returns skips that
        code silently -- SSX 3's Options menu crashed on one, Equip Gear went
        wrong on others. Instead: the containing function translated again
        with `addr` forced to a block leader, renamed, entered with a goto.
        Registers are the globals; ebp is the jumper's frame (g_seh_ebp, set
        before every tail jump), exactly the state a guest jump arrives with.
        Returns None when addr is not an instruction of a known function.
        """
        if not hasattr(self, "_entry_index"):
            self._entry_index = sorted(
                (a, info) for a, info in self.func_db.items())
            self._entry_starts = [a for a, _ in self._entry_index]
        import bisect as _bisect
        i = _bisect.bisect_right(self._entry_starts, addr) - 1
        if i < 0:
            return None
        fstart, finfo = self._entry_index[i]
        fend = finfo.get("end") or fstart + finfo.get("size", 0)
        recovered = self._recovered_cfg.get(fstart)
        if recovered:
            fend = recovered["end"]
        if not (fstart < addr < fend):
            return None
        self._forced_leaders = {addr}
        try:
            code = self.translate_function(fstart, finfo)
        except Exception:
            code = None
        finally:
            self._forced_leaders = None
        label = f"loc_{addr:08X}:"
        if not code or label not in code:
            return None
        fname = _func_ident(fstart, finfo.get("name", f"sub_{fstart:08X}"))
        head = f"void {fname}(void)"
        if head not in code:
            return None
        code = code.replace(head, f"void {name}(void)", 1)
        first = code.find("\nloc_")
        if first < 0:
            return None
        frame = "    ebp = g_seh_ebp;\n" if "uint32_t ebp" in code[:first] else ""
        entry = (f"\n    /* entered at 0x{addr:08X}, inside 0x{fstart:08X} */\n"
                 f"{frame}    goto loc_{addr:08X};\n")
        return code[:first] + entry + code[first:]

    _CF_USE = re.compile(r"\b_cf\b")

    def translate_function(self, func_addr, func_info):
        """
        Translate a single function to C code.
        Returns a string of C source code, or None on failure.

        _function_needs_cf predicts, in address order, whether anything reads
        the carry; when the lifted body reads _cf all the same (a carry
        condition reached through a join, a composed condition, XBA-317), the
        function is lifted again with the carry produced and declared, rather
        than shipped with a _cf it never declared (which does not build).
        """
        unimpl = {k: len(v) for k, v in self.lifter.unimplemented.items()}
        c = self._translate_function(func_addr, func_info)
        if (c is not None and not self.lifter.needs_cf and func_addr not in self._force_cf
                and self._CF_USE.search(c)):
            self._force_cf.add(func_addr)
            for k in list(self.lifter.unimplemented):
                if k not in unimpl:
                    del self.lifter.unimplemented[k]
                else:
                    del self.lifter.unimplemented[k][unimpl[k]:]
            c = self._translate_function(func_addr, func_info)
        return c

    def _translate_function(self, func_addr, func_info):
        start = func_addr
        recovered = self._recovered_cfg.get(start)
        end = recovered["end"] if recovered else func_info.get("end")
        if not end:
            end = start + func_info.get("size", 0)
        if end <= start:
            return None

        name = _func_ident(start, func_info.get("name", f"sub_{start:08X}"))
        size = end - start
        instructions, blocks = self.decode_function(start, end)
        # Classify the actual immediately following guest instruction;
        # generated ADD snapshots must not hide caller cleanup.
        self.lifter.caller_cleanup_sites = {
            call.address for call, following in zip(instructions, instructions[1:])
            if call.is_call and call.end_address == following.address
            and following.mnemonic == "add" and len(following.operands) == 2
            and following.operands[0].type == "reg"
            and following.operands[0].reg == "esp"
            and following.operands[1].type == "imm"
            and following.operands[1].imm > 0
        }
        # Esp loads that leave for another stack, a fiber or coroutine switch
        # (XBA-101). Set before anything lifts, so no other function inherits
        # them; their locals are declared with the others below.
        apu_pointer = _holds_apu_address(instructions)
        switch_sites = stack_switch_sites(instructions)
        self.lifter.stack_switch_sites = frozenset(switch_sites)
        self.lifter.stack_switch_carried = any(i.is_ret for i in instructions)
        entry_sites = stack_entry_sites(instructions, self.lifter.SETJMP_FN)
        self.lifter.stack_entry_sites = frozenset(entry_sites)
        self.lifter.ret_cleanup = ret_cleanup(instructions)
        if not blocks:
            return None

        # Get classification and ABI info
        cls_info = self.classification_db.get(start, {})
        category = cls_info.get("category", "unknown")
        module = cls_info.get("module", "")
        source_file = cls_info.get("source_file", "")
        abi_info = self.abi_db.get(start, {})

        # ABI-derived info (kept for comments)
        cc = abi_info.get("calling_convention", "cdecl")
        num_params = abi_info.get("estimated_params", 0)
        return_hint = abi_info.get("return_hint", "int_or_void")
        frame_type = abi_info.get("frame_type", "fpo_leaf")
        stack_frame_size = abi_info.get("stack_frame_size", 0)

        # Determine which registers are used
        used_regs = self._find_used_registers(instructions)
        used_xmm = self._find_used_xmm(instructions)
        has_prologue = self._func_has_prologue(instructions)
        has_fpu = any(insn.mnemonic.startswith("f") for insn in instructions)

        # Volatile registers (eax, ecx, edx, esp) are globals - don't declare
        # them as locals. The RECOMP_GENERATED_CODE #define maps register names
        # to the global variables via preprocessor macros.
        volatile_regs = {"eax", "ecx", "edx", "esp"}

        # Ensure ebp tracked if function uses 'leave' or 'enter' (implicit
        # ebp, no register operand). enter's lift pushes and writes ebp; a
        # function whose only ebp is an enter (Fable's sub_002EE2CE, bytes
        # the sweep decoded as `mov edi, edi; enter 0x2EE2, 0; ret`) emitted
        # C that named an undeclared ebp and did not compile.
        # Far transfers (ljmp/lcall) publish ebp to the SEH helper the same
        # way (g_seh_ebp = ebp); KOTOR's 0x0001A7?? block was only an ljmp.
        if any(insn.mnemonic in ("leave", "enter", "ljmp", "lcall")
               for insn in instructions):
            used_regs.add("ebp")

        # PUSHAD/POPAD implicitly read or restore every register.
        if any(i.mnemonic in ("pushal", "pushad", "popal", "popad")
               for i in instructions):
            used_regs.update(("ebx", "esi", "edi", "ebp"))

        # Guest control leaves the bottom of this function when its last
        # instruction neither returns, jumps, nor traps. A function the lifter
        # split into consecutive pieces continues into the next piece exactly
        # as an unconditional tail jump would, so bridge to it the same way.
        # Only an address that is itself a translated function start is a
        # usable target; anything else is an analysis boundary gap with no
        # callable symbol.
        last_insn = instructions[-1]
        coalesced = start in self.coalesced_function_starts
        (_, _, debug_slide_int3s,
         debug_slide_bypasses, switch_leaders) = self._control_flow_census(
             instructions, start, end, coalesced,
             jump_table_targets=(self.lifter.jump_table_targets
                                 if coalesced and start in self._recovered_cfg
                                 else None))
        last_is_debug_slide = (coalesced
                               and last_insn.address in debug_slide_int3s)
        continues_past_end = last_is_debug_slide or not (
            last_insn.is_terminator
            or last_insn.mnemonic in ("int3", "ud2", "hlt", "iret", "iretd"))
        fallthrough_target = None
        bypasses_to_end = end in debug_slide_bypasses.values()
        if ((continues_past_end or bypasses_to_end) and end in self.func_db
                and end not in self.owned_function_starts):
            fallthrough_target = end
        # `leave` and `pop ebp` tear a frame down and in compiler output only
        # ever precede a ret, so a body that ends on one with nowhere to fall
        # is cut short, not data: Spartan's D3DXMatrixLookAtLH lost its
        # `ret 0x10` to a raw size one byte short, and its translation
        # returned without popping its arguments. Generation goes on, but say
        # so -- the caller's callee-saved registers come back as stack garbage.
        if (continues_past_end and fallthrough_target is None
                and (last_insn.mnemonic == "leave"
                     or (last_insn.mnemonic == "pop"
                         and last_insn.op_str.strip() == "ebp"))
                and (end, last_insn.address) not in self._teardown_reported):
            self._teardown_reported.add((end, last_insn.address))
            section = _config.section_at(start)
            raw_end = (f"0x{section.va + section.raw_size:08X}"
                       if section else "unknown")
            text = f"{last_insn.mnemonic} {last_insn.op_str}".strip()
            print(f"  WARN: sub_{start:08X} ends on `{text}` at "
                  f"0x{last_insn.address:08X} with no terminator "
                  f"(section raw end {raw_end})", file=sys.stderr)

        # A body that runs off its end with no function start there was cut
        # short by the analysis (Fable's sub_001C1190, cut at 0x001C120C by a
        # wild seed, returned without its pops and `ret 8`, leaving the guest
        # stack 20 bytes off). Returning from the C function is the worst
        # outcome: stop with a report instead (recomp_cut_body, WP2).
        # A call followed by int3 padding is a call that does not return
        # (Fable's `push 4; call [abort]; int3`): the trap stays, unreachable,
        # but the body is not counted as cut.
        cut_body = continues_past_end and fallthrough_target is None
        if (cut_body and not (last_insn.is_call
                              and self._read_func_bytes(end, end + 1) == b"\xcc")):
            self.cut_bodies[start] = last_insn.address

        # Ensure ebp tracked if function has tail jumps (lifter emits
        # g_seh_ebp = ebp before external jmp, external jcc, and indirect jmp,
        # and translate_function emits it before a fallthrough tail call).
        has_tail_jump = any(
            (insn.mnemonic == "jmp" and (
                (insn.jump_target and not (start <= insn.jump_target < end))
                or not insn.jump_target  # indirect jmp
            ))
            or (insn.is_cond_jump and insn.jump_target
                and not (start <= insn.jump_target < end))
            for insn in instructions
        )
        if (has_tail_jump or fallthrough_target is not None
                or any(insn.mnemonic == "call" for insn in instructions)):
            used_regs.add("ebp")


        # Ensure ebp is declared if the function talks to the SEH helpers: the
        # lifter emits a publish before and a read-back after those calls, both
        # of which name ebp even in a function that otherwise never touches it.
        #
        # These addresses are per-title and detected at startup. They used to be
        # hardcoded to one game's CRT here, so for every other title the forcing
        # silently never fired and the generated C failed to compile with
        # "'ebp': undeclared identifier".
        seh_funcs = _seh_prologs_of(self.lifter)
        epilog = getattr(self.lifter, "SEH_EPILOG", None)
        if epilog is not None:
            seh_funcs = seh_funcs | {epilog}
        if seh_funcs and any(insn.call_target in seh_funcs
                             for insn in instructions):
            used_regs.add("ebp")

        # Build call targets list
        call_targets = set()
        for insn in instructions:
            if insn.call_target and is_code_address(insn.call_target):
                call_targets.add(insn.call_target)

        # All translated functions are void(void).
        # Arguments pass via the global simulated stack (push instructions).
        # Return values pass via g_eax (the global eax register).
        ret_type = "void"
        param_str = "void"

        # Generate C code
        lines = []

        # Header comment
        lines.append(f"/**")
        lines.append(f" * {name}")
        lines.append(f" * Original: 0x{start:08X} - 0x{end:08X} ({size} bytes, {len(instructions)} insns)")
        if category != "unknown":
            lines.append(f" * Category: {category}")
        if source_file:
            lines.append(f" * Source: {source_file}")
        lines.append(f" * CC: {cc}, {num_params} params, returns {return_hint}")
        if frame_type == "ebp_frame":
            lines.append(f" * Frame: EBP-based ({stack_frame_size} bytes locals)")
        else:
            lines.append(f" * Frame: {frame_type}")
        lines.append(f" */")

        # Function signature
        lines.append(f"{ret_type} {name}({param_str})")
        lines.append(f"{{")
        frame_entry_at = len(lines)
        if func_addr in ENTRY_HOOKS:
            lines.append(f"    extern void sub_{func_addr:08X}_enter(void);")
            lines.append(f"    sub_{func_addr:08X}_enter();")

        # Optional entry trace. Bring-up is mostly "which of these ten init
        # calls does it not come back from", and answering that by overriding
        # a function loses the body you were trying to observe.
        if start in self.trace_functions:
            lines.append(
                f'    RECOMP_TRACE_ENTER("{name}", 0x{start:08X});')
        # Entry tracing shows what went in; it cannot show what came back, and
        # "this function returns with esi wrong" is exactly the question that
        # kept coming up. The lifter emits the matching exit trace at each ret.
        self.lifter.trace_exit_name = name if start in self.trace_functions else None

        # --force-return: hand this function's callers a constant.
        #
        # Bring-up keeps arriving at the same shape. A title waits on a
        # service the runtime does not implement yet; the function that
        # reports "is it finished" answers no for ever; everything past it is
        # unreachable and therefore untestable. Shin Megami Tensei: Nine does
        # exactly this -- its title screen asks whether the intro movie has
        # ended, and its XMV decoder never reaches end of stream.
        #
        # What people resort to instead is editing the generated C by hand,
        # which buries the shortcut in hundreds of megabytes of output where
        # nothing names it and nobody else can reproduce the run. As a
        # generation option it is on the command line, it lands in the
        # title's build script, and the emitted code is inert unless
        # RECOMP_FORCE_RETURN is set at run time.
        #
        # It is a probe, not a fix: the body still runs and its side effects
        # still happen, only the answer changes.
        self.lifter.force_return_value = self.force_returns.get(start)

        # ebp is the only callee-saved register declared as a local.
        # ebx, esi, edi are global via #define macros (g_ebx, g_esi, g_edi)
        # and must NOT be declared locally, otherwise the local shadows
        # the global and cross-function register passing breaks.
        # Volatile registers (eax, ecx, edx, esp) are also global via macros.
        reg_decls = []
        if "ebp" in used_regs:
            reg_decls.append("ebp")
        if reg_decls:
            # Initialised, not just declared. A function with a real
            # "push ebp; mov ebp, esp" prologue pushes ebp before it ever
            # assigns one, so its first statement reads this local while the
            # value is still indeterminate. At -O0 that is whatever the host
            # stack happened to hold; from -O1 up it is poison the compiler is
            # free to propagate, and the pushed word is a frame pointer the
            # epilogue pops back and callers may walk.
            decls = ", ".join(f"{r} = 0" for r in reg_decls)
            lines.append(f"    uint32_t {decls};")

        # A function with no `push ebp; mov ebp, esp` prologue that still reads
        # ebp is addressing its *caller's* frame. MSVC emits these for shared
        # tails and helpers; Halo's CRT float formatting (sub_001DEC07) opens
        # with `cmp byte ptr [edx+0xe], 5` and goes straight to [ebp-0xa4].
        #
        # ebp is a per-function local, so without this it starts as garbage and
        # every [ebp-N] store lands wherever that points. In Halo that was the
        # fake TIB at Xbox VA 0: `mov [ebp-0xa2], bx` destroyed fs:[4], and the
        # next TLS lookup faulted, thousands of calls away from the cause.
        #
        # Inherit it instead. Frame-establishing functions publish g_ebp when
        # they execute `mov ebp, esp` (see the lifter), so the value is the
        # nearest enclosing frame -- which is exactly what the hardware ebp
        # would still hold. Deliberately not the same as making ebp global:
        # that also changes save/restore, and a callee that fails to restore
        # then corrupts its caller (tried; esp underflowed inside XapiStartup).
        if "ebp" in used_regs and self._func_has_prologue(instructions):
            # The prologue's first PUSH saves the incoming register before
            # MOV establishes this function's frame. It must not push an
            # uninitialized C local into the guest's saved-frame chain.
            lines.append("    ebp = g_ebp;  /* prologue saves caller's frame */")
        elif "ebp" in used_regs:
            lines.append("    ebp = g_ebp;  /* frameless: caller's frame */")

        # Add _flags variable if function has conditional instructions
        # String compares write _flags themselves (the rep forms, and since
        # they are lifted, the bare ones), with or without a jcc after them.
        has_conditionals = any(
            insn.is_cond_jump or insn.mnemonic.startswith("set")
            or insn.mnemonic.startswith("cmov")
            or "cmps" in insn.mnemonic or "scas" in insn.mnemonic
            for insn in instructions)
        if has_conditionals:
            lines.append(f"    int _flags = 0; /* fallback flag var */")

        # Flag snapshot temporaries: a cmp/test records its operands here,
        # zero- and sign-extended to the compare's own width, so the branch
        # tests what the compare actually saw. Declared whenever a cmp/test
        # exists - the consuming jcc can be in a later basic block, or absent.
        # bsf/bsr publish ZF through the same pair (the source, against 0), so
        # a function whose only flag-setter is a bit scan still needs them --
        # sub_000EEA10 in Wreckless is exactly `bsf eax, ecx; ret`.
        # cmpxchg belongs here too: it snapshots the compare it performed,
        # because eax may be replaced before the branch reads the result.
        # So does cmpxchg8b: Forza Motorsport's 64-bit interlocked exchange has
        # no other flag setter, and did not compile.
        if self._function_needs_snapshot(instructions):
            lines.append("    uint32_t _fa = 0, _fb = 0;")
            lines.append("    int32_t _fas = 0, _fbs = 0;")
            lines.append("    (void)_fa; (void)_fb; (void)_fas; (void)_fbs;")
        # A shift by a register count records whether that count was zero
        # (Lifter._shift_count_guard).
        # A rep compare records a zero count the same way (Lifter._rep_compare).
        if any((insn.mnemonic.removeprefix("lock ") in ("shl", "sal", "shr", "sar")
                and len(insn.operands) >= 2 and insn.operands[1].type != "imm")
               or _is_rep_compare(insn)
               for insn in instructions):
            lines.append("    int _shz = 0; (void)_shz;")
        # A rotate by 1 (or by a register) publishes its OF (Lifter._rotate_overflow).
        if any(insn.mnemonic in ("rol", "ror", "rcl", "rcr") and _rotate_sets_of(insn.operands)
               for insn in instructions):
            lines.append("    uint32_t _fo = 0; (void)_fo;")
            # Flag snapshot: a cmp/test that is not fused with its jcc records
            # its operands here, zero- and sign-extended to the compare's own
            # width, so the branch tests what the compare saw.


        # Float compare snapshot, same reasoning as the integer one above and
        # for a sharper reason: an SSE compare is routinely followed by a `lea`
        # that overwrites the very register the address was built from. MSVC
        # emits exactly that in Half-Life 2's displacement collision builder --
        #
        #   comiss xmm5, [esi + eax*4]     ; compare with the old eax
        #   lea    eax, [esi + eax*4]      ; then eax becomes the pointer
        #
        # -- so reconstructing the comparison at the jcc read `esi + eax*4`
        # with eax already holding a pointer. The address wrapped to guest
        # 0x651BCD20 and the level load died in CDispCollTree.
        if any(insn.mnemonic in ("comiss", "comisd", "ucomiss", "ucomisd")
               for insn in instructions):
            lines.append("    double _fca = 0.0, _fcb = 0.0;")
            lines.append("    (void)_fca; (void)_fcb;")

        # Add _cf for carry-dependent instructions.
        #
        # adc/sbb read CF directly, and so does a jb/jae whose flags came from
        # arithmetic rather than a cmp -- the bit-stream decoders in the Xbox
        # XCompress code are nothing but "add reg,reg" followed by jae, and a
        # cmovb/cmovae after an add reads the same carry. Which setter a branch
        # reads is the lifter's tracking rule, mirrored here so only the
        # functions that consume CF declare it: computing it beside every add
        # in the image would be a line per add in 48,000 functions.
        # A function that hands its flags across a call boundary produces CF
        # for the reader on the far side, and one that reads its caller's
        # flags starts from the carry the caller published.
        reads_in, _, _, live_after = self._flag_boundaries()
        # Calls into functions that can never park need no frame (XBA-247).
        self.lifter.quiet_functions = self._park_plan()
        caller_flags = start in reads_in
        publish_sites, publish_tail = self._flag_sites(
            start, instructions, fallthrough_target)
        self.lifter.flag_publish_sites = publish_sites
        self.lifter.flag_live_returns = live_after
        has_carry = (start in self._force_cf or self._function_needs_cf(instructions)
                     or bool(publish_sites) or publish_tail)
        if has_carry:
            carry_in = "g_eflags & 1u" if caller_flags else "0"
            lines.append(f"    int _cf = {carry_in}; /* carry flag */")
        # Only functions that consume CF pay for producing it: an adc/sbb
        # reading a never-written _cf silently drops every carry, which
        # corrupts multi-word arithmetic (add/adc pairs) and the shr/adc
        # idiom MSVC emits for odd trailing elements.
        self.lifter.needs_cf = has_carry
        # EBP is also a general register in frame-pointer-omitted code, so any
        # function that uses it or calls out publishes it, not only frame owners.
        self.lifter.publishes_ebp = "ebp" in used_regs
        # The C local ebp is declared exactly when used_regs has it (above):
        # its calls push and reload it through the frame shadow stack.
        self.lifter.has_ebp_local = "ebp" in reg_decls
        # The resume entries of this function's calls (XBA-250).
        self.lifter.resume_sites = {}

        # The exception frame's resume anchor (XBA-112), emitted by
        # lift_basic_block right after the instruction that makes the frame
        # live. Only frames with somewhere to resume pay for it.
        seh = getattr(self, "_seh_frame", None)
        self.lifter.seh_anchor_after = None
        self.lifter.seh_anchor_lines = None
        if (seh and seh.resume and getattr(self, "seh_anchors", True)
                and "ebp" in used_regs):
            self.lifter.seh_anchor_after = seh.anchor_after
            self.lifter.seh_anchor_lines = seh_anchor_lines(start, seh)

        # A stack switch: the esp it leaves and lands on, where, and the
        # return address the function was entered with, for the runtime at
        # the ret (Lifter._lift_stack_switch, recomp_stack_switch.h).
        if switch_sites:
            lines.append("    uint32_t _ss_save = 0, _ss_load = 0, _ss_site = 0,"
                         " _ss_entry = MEM32(esp); /* stack switch (XBA-101) */")
            lines.append("    (void)_ss_load; (void)_ss_site; (void)_ss_entry;")
            sites = ", ".join(f"0x{a:08X}" for a in switch_sites)
            how = ("carried at its ret" if self.lifter.stack_switch_carried
                   else "NOT carried: no ret, recorded at run time")
            print(f"  stack switch: {name} loads esp from memory at {sites} ({how})",
                  file=sys.stderr)

        # SSE and MMX are architectural state, declared globally by the
        # runtime exactly like the GPRs and the x87 stack. Declaring either
        # here would shadow the global with a fresh zeroed local, so a value
        # produced in one block and read in the next -- a return value in
        # xmm0, an mm register carried across a branch -- would be lost.
        #
        # MMX used to get `uint64_t mm0, mm1, ...` here, from before the
        # instructions were implemented and the registers were only ever
        # written. With mm0..mm7 now real globals, that declaration expands
        # through the `#define mm0 g_mm0` alias into a local named g_mm0 that
        # shadows the register it is meant to be.

        # The x87 stack is architectural state and survives guest calls. Some
        # detector boundaries also split one original CRT helper into several
        # generated C functions, so function-local storage loses live ST values.
        if has_fpu:
            lines.extend(FP_STACK_MACROS)
            lines.extend(FP_STACK_LOCALS)

        # For fpo_leaf functions that use ebp: initialize from g_seh_ebp.
        # In x86, these functions inherit EBP from their caller (typically
        # via a tail jump that shares the caller's frame). In our C translation,
        # ebp is a local variable that would start uninitialized, causing
        # crashes when the function reads MEM32(ebp + offset). The g_seh_ebp
        # global bridges ebp across function boundaries.
        if frame_type == "fpo_leaf" and "ebp" in used_regs and not has_prologue:
            lines.append(f"    ebp = g_seh_ebp; /* fpo_leaf: inherit caller's frame */")

        # A function that goes on on another stack after an esp load is
        # entered again there, on a host stack of its own, at that load
        # (Lifter._lift_stack_entry, recomp_stack_switch.h).
        if entry_sites:
            lines.append("    uint32_t _ss_from = 0, _ss_in = recomp_stack_switch_entered(0x%08Xu); "
                         "/* coroutines made of setjmp */" % start)
            lines.append("    (void)_ss_from;")
            lines.append("    if (_ss_in) ebp = g_ebp;")
            for a in entry_sites:
                lines.append(f"    if (_ss_in == 0x{a:08X}u) goto _ss_in_{a:08X};")
            sites = ", ".join(f"0x{a:08X}" for a in entry_sites)
            print(f"  stack switch: {name} goes on on another stack at {sites} (setjmp coroutine)",
                  file=sys.stderr)

        lines.append(f"")

        # Generate code for each basic block
        # Create a set of addresses that need labels
        label_addrs = set()
        for bb in blocks:
            for succ in bb.successors:
                label_addrs.add(succ)
        # Also add any jump targets within the function
        for insn in instructions:
            if insn.jump_target and start <= insn.jump_target < end:
                label_addrs.add(insn.jump_target)
        label_addrs |= self.lifter.imm_code_refs
        label_addrs.update(debug_slide_bypasses.values())
        label_addrs.update(switch_leaders)
        # Exception funclets and resume targets (XBA-112): entered from a
        # handler, by a funclet entry's or an anchor's goto.
        seh_frame = getattr(self, "_seh_frame", None)
        if seh_frame:
            label_addrs.update(seh_frame.targets)

        # Which blocks can reach each block. Flag state has to follow control
        # flow, not address order: an optimising compiler routinely lets a jcc
        # consume a `cmp` from a block that is not its immediate predecessor in
        # memory. Threading the state linearly then hands that jcc the flags of
        # whatever instruction happens to sit above it -- silently, and with a
        # perfectly plausible-looking condition.
        preds = {bb.start: set() for bb in blocks}
        for i, bb in enumerate(blocks):
            last = bb.instructions[-1] if bb.instructions else None
            if last is None:
                continue
            bypass = debug_slide_bypasses.get(last.address)
            if bypass in preds:
                preds[bypass].add(bb.start)
                continue
            for successor in bb.successors:
                if successor in preds:
                    preds[successor].add(bb.start)
            if last.jump_target in preds:
                preds[last.jump_target].add(bb.start)
            # A conditional jump also falls through; ret and an unconditional
            # jmp do not.
            leaves = (last.is_ret or last.mnemonic in (
                "jmp", "ud2", "hlt", "iret", "iretd")
                      or (last.mnemonic == "int3"
                          and last.address not in debug_slide_int3s))
            if not leaves and i + 1 < len(blocks):
                preds[blocks[i + 1].start].add(bb.start)

        # Settle the flag state before emitting anything.
        #
        # Blocks are walked in address order, so the predecessor on a back
        # edge sits *after* the block it reaches and has no out-state on a
        # first pass. The join then sees an unknown predecessor and gives up,
        # which is safe but costly: the jcc at the top of a counted loop is
        # exactly that shape, and it lifts to the `_flags` fallback -- a
        # variable nothing assigns, so the branch compiles as never taken and
        # the loop has no exit.
        #
        # Iterating to a fixed point fixes it. A block's out-state depends on
        # its own instructions unless it has no flag setter at all, in which
        # case it passes its incoming state through, so the pass converges;
        # three rounds is more than any real loop nest needs. Only the
        # out-states are wanted, so the probe walks the blocks with
        # block_flag_out_state, which applies lift_basic_block's state
        # transition without lifting (a full lift per probe was a fifth of
        # tools.recomp on a title-size image).
        # Without a back edge, address order already visits every predecessor
        # before the block it reaches, so the emit pass settles the state as
        # it goes and the probe would only repeat its work. Aliasing
        # settled_state onto the dict that pass fills is what makes the two
        # cases one loop: it then reads exactly the states it has computed
        # itself, which is what this function did before the probe existed.
        # Blocks entered from somewhere the edge list does not know -- a
        # switch table, a code address taken as an immediate, an exception
        # funclet or resume target -- get no join image: an unseen edge would
        # leave its locals holding another edge's flags.
        unseen_entries = set(self.lifter.imm_code_refs)
        for insn in instructions:
            if insn.mnemonic == "jmp" and not insn.jump_target and insn.operands:
                unseen_entries.update(self.lifter._analyze_switch_table(insn.operands))
        no_image = unseen_entries | set(switch_leaders or ()) | set(debug_slide_bypasses.values()) | {start}
        out_state = {}
        settled_state = out_state
        if any(p >= bb.start for bb in blocks for p in preds[bb.start]):
            for _ in range(3):
                changed = False
                for bb in blocks:
                    incoming = _incoming_flag_state(
                        preds[bb.start], out_state, bb.start == start,
                        caller_flags, None if bb.start in no_image else bb.start)
                    new_out = block_flag_out_state(bb, flag_state=incoming)
                    if out_state.get(bb.start) != new_out:
                        out_state[bb.start] = new_out
                        changed = True
                if not changed:
                    break
            settled_state = out_state
            out_state = {}

        edge_vars, edge_sets, block_lines, edge_inits = [], [], {}, {}

        for bb in blocks:
            # Emit label if this block is a branch target
            if bb.start in label_addrs or bb.start == start:
                # The trailing ';' is load-bearing: C requires a statement after
                # a label, and a block whose instructions all emit comments only
                # (a lone `cmp`, which just sets flags for the next jcc) would
                # otherwise produce `loc_X:` immediately before `}` and fail to
                # compile. The null statement costs nothing and is always valid.
                lines.append(f"loc_{bb.start:08X}: ;")

            # Inherit agreed state, including compatible CMP/TEST snapshots
            # whose source operands differ between predecessor paths. The
            # states come from the pre-pass above, so a back edge's
            # predecessor is known here even though it sits later in address
            # order.
            incoming = _incoming_flag_state(preds[bb.start], settled_state,
                                            bb.start == start, caller_flags,
                                            None if bb.start in no_image else bb.start)

            stmts, out_state[bb.start] = lift_basic_block(
                self.lifter, bb, flag_state=incoming)

            # A join whose predecessors disagree: let each edge evaluate the
            # condition (see _edge_flag_plan). Blocks that may be entered
            # from somewhere the edge list does not know -- a switch table or
            # a code address taken as an immediate -- keep the fallback, since
            # an unseen edge would leave the variable holding another edge's
            # answer. An entry that reads its caller's flags knows that edge
            # too: it arrives with g_eflags, so the variable starts with that
            # edge's answer.
            entry = bb.start == start
            if (incoming is None and bb.start not in unseen_entries
                    and (not entry or caller_flags)):
                plan = _edge_flag_plan(
                    bb, [*preds[bb.start], None] if entry else preds[bb.start],
                    {**settled_state, None: ("eflags", [])} if entry else settled_state)
                if plan:
                    m, conds = plan
                    var = f"_jf_{bb.start:08X}"
                    for k, stmt in enumerate(stmts):
                        if f"_flags /* {m}" in stmt:
                            stmts[k] = stmt.replace(f"_flags /* {m}", f"{var} /* {m}", 1)
                            edge_vars.append(var)
                            edge_sets.extend((p, var, c) for p, c in conds.items())
                            if entry:
                                edge_inits[var] = conds[None]
                            break

            stmts = _mark_poll_loops(bb, stmts)
            if self.back_edge_yield:
                stmts = _mark_back_edges(bb, stmts)

            first = len(lines)
            for stmt in stmts:
                stmt = _direct_apu(stmt)
                lines.append(f"    {_apu_pointer(stmt) if apu_pointer else stmt}")
            last = bb.instructions[-1] if bb.instructions else None
            block_lines[bb.start] = (first, len(lines),
                                     bool(last and (last.is_branch or last.is_ret)))
            bypass = debug_slide_bypasses.get(bb.last_insn.address)
            if bypass is not None:
                lines.append(
                    f"    goto loc_{bypass:08X}; /* int 0x2d skips slide int3 */")
            if (start in self.coalesced_function_starts
                    and (bb.last_insn.mnemonic in ("ud2", "hlt")
                         or (bb.last_insn.mnemonic == "int3"
                             and bb.last_insn.address not in debug_slide_int3s))):
                lines.append("    return; /* trap ends recovered control flow */")

            lines.append(f"")

        # Each predecessor of such a join sets the join's variable as its last
        # act before the jump (or at its end when it falls through). Inserted
        # back to front so the recorded line numbers stay valid.
        inserts = []
        for p, var, cond in edge_sets:
            first, stop, transfers = block_lines.get(p, (0, 0, False))
            if stop > first:
                inserts.append((stop - 1 if transfers else stop,
                                f"    {var} = ({cond}) ? 1 : 0; /* flags of this edge */"))
        join_vars = []
        for p, text in self._join_image_lines(lines, preds, settled_state, join_vars):
            first, stop, transfers = block_lines.get(p, (0, 0, False))
            if stop > first:
                inserts.append((stop - 1 if transfers else stop, text))
        for at, text in sorted(inserts, key=lambda t: -t[0]):
            lines.insert(at, text)
        if join_vars:
            lines.insert(frame_entry_at, "    int " + ", ".join(f"{v} = 0" for v in join_vars)
                         + "; /* flags of joins, set by each incoming edge */")
        if edge_vars:
            decl = next((k for k, ln in enumerate(lines) if "fallback flag var" in ln), None)
            if decl is not None:
                lines.insert(decl + 1, "    int " + ", ".join(
                    f"{v} = ({edge_inits[v]}) ? 1 : 0" if v in edge_inits else f"{v} = 0"
                    for v in edge_vars)
                             + "; /* per-edge flags of joins */")

        # Continue into the next function when control runs off the bottom.
        if fallthrough_target is not None:
            if publish_tail:
                for stmt in publish_flags(out_state.get(blocks[-1].start),
                                          "flags across call boundary"):
                    lines.append(f"    {stmt}")
            if fallthrough_target in debug_slide_bypasses.values():
                lines.append(f"loc_{fallthrough_target:08X}: ;")
            ft_name = self.lifter._call_target_name(fallthrough_target)
            lines.append(f"    g_seh_ebp = ebp; {ft_name}(); return;"
                         f" /* fallthrough 0x{fallthrough_target:08X} */")
            lines.append(f"")
        elif cut_body:
            lines.append(f"    recomp_cut_body(0x{last_insn.address:08X}u); return;"
                         f" /* body cut at 0x{end:08X}: no terminator, no function there */")
            lines.append(f"")

        # Insert _icall_esp save points before RECOMP_ICALL_SAFE arg pushes.
        # The pattern is: optional PUSH32 args, then
        # PUSH32(esp, <retva>); RECOMP_ICALL_SAFE(...).
        # We insert "uint32_t _icall_esp = g_esp;" before the first arg push.
        lines = _fixup_icall_esp_save(lines)

        # Validate: comment out goto targets that reference missing labels
        # (dead code after unconditional jumps may reference non-existent labels)
        import re
        defined_labels = set()
        goto_lines = []
        for idx, line in enumerate(lines):
            lbl_match = re.match(r'^(loc_[0-9A-Fa-f]+):', line)
            if lbl_match:
                defined_labels.add(lbl_match.group(1))
            goto_match = re.search(r'goto (loc_[0-9A-Fa-f]+);', line)
            if goto_match:
                goto_lines.append((idx, goto_match.group(1)))
        for idx, target in goto_lines:
            if target not in defined_labels:
                lines[idx] = lines[idx].replace(
                    f"goto {target};",
                    f"(void)0; /* goto {target} - dead code, label not in function */")

        # Ensure labels at end of function have a statement after them.
        # In C, a label must be followed by a statement; a comment alone is not
        # enough.  Walk backwards from the end and if the last real content is a
        # label (with only blank lines / comments after it), insert "(void)0;".
        _last_label_idx = None
        _has_stmt_after = False
        for _ri in range(len(lines) - 1, -1, -1):
            _s = lines[_ri].strip()
            if not _s:
                continue
            if _s.startswith("/*") and _s.endswith("*/"):
                continue
            if re.match(r'^loc_[0-9A-Fa-f]+:', _s):
                _last_label_idx = _ri
                break
            _has_stmt_after = True
            break
        if _last_label_idx is not None and not _has_stmt_after:
            lines.insert(_last_label_idx + 1, "    (void)0;")

        # Undefine FPU macros
        if has_fpu:
            lines.extend(FP_STACK_UNDEFS)

        lines.append(f"}}")
        lines.append(f"")

        # The frame shadow stack (XBA-247): a function that may park records
        # itself on entry and drops its frame at every way out. The ones that
        # can never park record nothing. Its ebp is published at a poll wait
        # and a hlt, as before a call, so a parked thread's innermost ebp is
        # known there too.
        if start not in self.lifter.quiet_functions:
            body = lines[frame_entry_at:]
            body = [line.replace("return;", "RECOMP_FRAME_LEAVE(); return;")
                    if "return;" in line and not line.lstrip().startswith(("/*", "*", "#"))
                    else line for line in body]
            if "ebp" in reg_decls:
                body = [line.replace("RECOMP_POLL_WAIT(", "g_ebp = ebp; RECOMP_POLL_WAIT(")
                        .replace("xbox_Halt(", "g_ebp = ebp; xbox_Halt(") for line in body]
            body = self._resume_dedupe(start, body)
            body, waits = self._resume_host_waits(start, body, "ebp" in reg_decls)
            close = len(body) - 1
            while close >= 0 and body[close].strip() != "}":
                close -= 1
            # Before the FPU macros' #undefs: the loop copies use them.
            while close > 0 and body[close - 1].lstrip().startswith("#undef "):
                close -= 1
            if close >= 0:
                main = body[:close]
                main, cases, copies = self._resume_loops(start, main, waits)
                body = (main + ["    RECOMP_FRAME_LEAVE(); /* falls off its end */"]
                        + self._resume_block(start, cases, "ebp" in reg_decls) + copies + body[close:])
            lines[frame_entry_at:] = (
                ["    RECOMP_FRAME_ENTRY_R(); /* may park: recorded (XBA-247), resume entry (XBA-250) */"]
                + body)

        # Stack slots without volatile and without the g_cpu barrier
        # (XBA-307, tools/recomp/stack_fast.py): last, once every pass that
        # reads PUSH32 / MEM32 text has run.
        if stack_fast.enabled():
            body = lines[frame_entry_at:]
            ok, ebp_frame, why = stack_fast.eligible(
                instructions, single_body=not coalesced and recovered is None)
            if ok and switch_sites:
                ok, why = False, "stack switch"
            # A frame built by the SEH helpers: its locals are [ebp-N] MEM
            # accesses next to esp-relative ones, and its __except restores
            # esp from the frame.
            if ok and seh_funcs and any(insn.call_target in seh_funcs for insn in instructions):
                ok, why = False, "SEH prolog helper"
            if ok:
                body, why = stack_fast.rewrite(body, ebp_frame)
            if why is None:
                self.stack_fast_functions.add(start)
            else:
                self.stack_fast_skipped[start] = why
            lines[frame_entry_at:] = ["    RECOMP_STK_FENCE(); /* XBA-307 */"] + stack_fast.fence(body)

        return "\n".join(lines)

    _HOST_WAIT_RE = re.compile(
        r"(?:RECOMP_POLL_WAIT\([^;]*?|RECOMP_BACK_EDGE\(|xbox_Halt\()0x([0-9A-F]{8})u\);")

    _JOIN_VAR = re.compile(r"\b_j([CZSOP])_([0-9A-F]{8})\b")

    @classmethod
    def _join_image_lines(cls, lines, preds, states, declared):
        """The stores of a join image (see _incoming_flag_state): for every
        _jF_<join> local the lifted body reads, each predecessor of the join
        stores flag F as its own state answers it. A predecessor's answer may
        read another join's image, whose stores are then needed in turn.
        Returns [(predecessor, line)] and appends the locals to `declared`."""
        from .lifter import _make_condition
        jcc = {"C": "jb", "Z": "je", "S": "js", "O": "jo", "P": "jp"}
        todo = sorted(set(cls._JOIN_VAR.findall("\n".join(lines))))
        seen, out = set(todo), []
        while todo:
            flag, join = todo.pop()
            var = f"_j{flag}_{join}"
            declared.append(var)
            for p in sorted(preds.get(int(join, 16), ())):
                state = states.get(p)
                r = _make_condition(jcc[flag], *state) if state else None
                # No rule: the flag is undefined after that setter (SF after
                # a mul), so any value is the CPU's.
                cond = r[0] if r else "0"
                out.append((p, f"    {var} = ({cond}) ? 1 : 0; /* flags of this edge */"))
                for k in cls._JOIN_VAR.findall(cond):
                    if k not in seen:
                        seen.add(k)
                        todo.append(k)
        return out

    def _resume_host_waits(self, start, body, has_ebp):
        """The host waits of a function that may park (XBA-251), each given a
        resume entry right after its helper (XBA-250): a thread parked there
        and re-entered from a save state of another run continues as if the
        helper had returned (calling it again is never needed: the poll loop
        tests its word again, a hlt or a preempt only waits). Noted in the
        call-site table under 0x80000000 | the site's VA (CALL_SITE_HOST_WAIT).
        A VA with more than one helper call it cannot tell apart (two back
        edges of one jcc, in two statements) gets no entry (NO_RESUME).
        With an ebp local, a back edge publishes it before preempting
        (RECOMP_BACK_EDGE_EBP), as a poll wait and a hlt already do, so the
        thread's ebp there is known. Returns (body, {VA: label})."""
        lifter = self.lifter
        where = {}
        for i, line in enumerate(body):
            for m in self._HOST_WAIT_RE.finditer(line):
                where.setdefault(int(m.group(1), 16), []).append(i)
        waits = {}
        base_flags = lifter.CALL_SITE_HOST_WAIT
        if not has_ebp:
            base_flags |= lifter.CALL_SITE_NO_EBP
        if lifter.stack_switch_sites or lifter.stack_entry_sites:
            base_flags |= lifter.CALL_SITE_STACK_SWITCH
        if getattr(lifter, "seh_anchor_after", None) is not None:
            base_flags |= lifter.CALL_SITE_SEH_ANCHOR
        for va, at in sorted(where.items()):
            flags = base_flags
            one = len(set(at)) == 1 and (len(at) == 1 or body[at[0]].count("goto ") <= 1)
            if one:
                label = f"_rh_{va:08X}"
                pat = re.compile(r"((?:RECOMP_POLL_WAIT\([^;]*?|RECOMP_BACK_EDGE\(|xbox_Halt\()0x%08Xu\);)" % va)
                m = None
                for m in pat.finditer(body[at[0]]):
                    pass      # the last helper call of that VA in the statement
                line = body[at[0]]
                body[at[0]] = line[:m.end()] + f" {label}: ;" + line[m.end():]
                waits[va] = label
            else:
                flags |= lifter.CALL_SITE_NO_RESUME
            key = (0x80000000 | va, start)
            lifter.call_site_table[key] = lifter.call_site_table.get(key, 0) | flags
        if has_ebp:
            body = [line.replace("RECOMP_BACK_EDGE(", "RECOMP_BACK_EDGE_EBP(ebp, ") for line in body]
        return body, waits

    def _resume_dedupe(self, start, body):
        """Each call's resume label exactly once in the function (XBA-250):
        the first one emitted stays, later copies of the same instruction
        lose theirs; a site whose label was never emitted (its lift was
        discarded) leaves the resume block and is flagged NO_RESUME."""
        lifter = self.lifter
        for ret_va, label in list(lifter.resume_sites.items()):
            tag = label + ": "
            seen = False
            for i, line in enumerate(body):
                if tag not in line:
                    continue
                head, rest = (line.split(tag, 1) if not seen else ("", line))
                if not seen:
                    seen = True
                    line, rest = head + tag, rest
                else:
                    line = ""
                # Later copies: an indirect entry goes whole, a direct label alone.
                rest = rest.replace(f"if (0) {{ {tag}_icall_target = eax; }} ", "")
                rest = rest.replace(tag, "")
                body[i] = line + rest
            if not seen:
                del lifter.resume_sites[ret_va]
                key = (ret_va, start)
                lifter.call_site_table[key] = lifter.call_site_table.get(key, 0) | lifter.CALL_SITE_NO_RESUME
        return body

    _BLOCK_RE = re.compile(r"^loc_([0-9A-F]{8}): ;")
    _GOTO_RE = re.compile(r"goto loc_([0-9A-F]{8});")
    _LABEL_DEF_RE = re.compile(r"\b((?:loc|_rs|_rh|_ss_in)_[0-9A-F]{8})(?=: )")

    def _resume_loops(self, start, body, waits):
        """Where each resume entry goes in (XBA-250), keeping every loop of the
        normal path a natural loop.

        A label inside a loop body, entered from the resume block, is a second
        entry into the loop: the loop becomes irreducible and the compiler
        stops treating it as a loop (no hoisting of its invariant loads: +5
        instructions per turn of a loop around an indirect call, measured).
        So an entry inside a loop is not entered in place. The resume block
        enters a copy of the outermost loop around it (the loop's blocks, the
        entry's label in it), placed after the resume block: the copy runs
        the rest of that one call of the function and leaves to the original
        code after the loop. The original loop has no extra entry, so normal
        calls cost nothing more. An entry outside any loop keeps its label in
        place; a host wait that ends with the jump back to its loop's header
        (a poll loop, a back edge) enters at that header when no other loop
        encloses it.

        body: the function's statements; waits: {VA: label} of its host waits.
        Returns (body without the labels moved to copies, [(case value, target
        label)], the copies' lines)."""
        blocks = []
        for i, line in enumerate(body):
            m = self._BLOCK_RE.match(line)
            if m:
                blocks.append((int(m.group(1), 16), i))
        if not blocks:
            entries = ([(r, l) for r, l in sorted(self.lifter.resume_sites.items())]
                       + [(0x80000000 | va, l) for va, l in sorted(waits.items())])
            return body, entries, []
        addrs = [a for a, _ in blocks]
        import bisect as _bisect

        def block_of(i):
            k = _bisect.bisect_right([bi for _, bi in blocks], i) - 1
            return addrs[k] if k >= 0 else start

        def block_end(a):
            k = _bisect.bisect_right(addrs, a)
            return addrs[k] - 1 if k < len(addrs) else 0xFFFFFFFF

        loops = set()
        for i, line in enumerate(body):
            if "goto loc_" not in line:
                continue
            b = block_of(i)
            for m in self._GOTO_RE.finditer(line):
                t = int(m.group(1), 16)
                if t <= b:
                    loops.add((t, block_end(b)))

        def region(pos, strict_header=None):
            """The union of the loops around pos (a block address), grown to
            every loop it overlaps; None when no loop is around it."""
            lo = hi = None
            for t, e in loops:
                inside = (t < pos <= e) if strict_header is not None else (t <= pos <= e)
                if inside:
                    lo = t if lo is None else min(lo, t)
                    hi = e if hi is None else max(hi, e)
            if lo is None:
                return None
            grown = True
            while grown:
                grown = False
                for t, e in loops:
                    if t <= hi and e >= lo and (t < lo or e > hi):
                        lo, hi = min(lo, t), max(hi, e)
                        grown = True
            return lo, hi

        def line_of(label):
            tag = label + ":"
            for i, line in enumerate(body):
                if tag in line:
                    return i
            return None

        entries, to_copy = [], {}      # to_copy: (lo, hi) -> [(case value, label)]
        for value, label in ([(r, l) for r, l in sorted(self.lifter.resume_sites.items())]
                             + [(0x80000000 | va, l) for va, l in sorted(waits.items())]):
            i = line_of(label)
            if i is None:
                continue
            after = body[i].split(label + ": ;", 1)[1] if label.startswith("_rh_") and label + ": ;" in body[i] else ""
            m = re.match(r"\s*goto loc_([0-9A-F]{8});", after)
            if m:                                   # a host wait closing its loop: enter at the header
                header = int(m.group(1), 16)
                r = region(header, strict_header=True)
                if r is None:
                    body[i] = body[i].replace(label + ": ; ", "").replace(label + ": ;", "")
                    entries.append((value, "loc_%08X" % header))
                    continue
            else:
                r = region(block_of(i))
                if r is None:
                    entries.append((value, label))
                    continue
            to_copy.setdefault(r, []).append((value, label))
        # Overlapping regions are one copy.
        merged = []
        for r in sorted(to_copy):
            if merged and r[0] <= merged[-1][0][1]:
                (lo, hi), items = merged[-1]
                merged[-1] = ((lo, max(hi, r[1])), items + to_copy[r])
            else:
                merged.append((r, list(to_copy[r])))
        copies = []
        moved = set()
        for k, ((lo, hi), items) in enumerate(merged):
            first = next((bi for a, bi in blocks if a == lo), None)
            if first is None:            # no label at the loop's start: cannot copy, flag the sites
                for value, label in items:
                    key = (value, start)
                    self.lifter.call_site_table[key] = (self.lifter.call_site_table.get(key, 0)
                                                        | self.lifter.CALL_SITE_NO_RESUME)
                continue
            last = next((bi for a, bi in blocks if a > hi), len(body))
            after_label = next((a for a in addrs if a > hi), None)
            region_lines = body[first:last]
            text = "\n".join(region_lines)
            if text.count("{") != text.count("}") or "#" in "".join(l.lstrip()[:1] for l in region_lines):
                # Not a whole run of statements (a brace or a directive across its ends): no copy, no entry.
                for value, label in items:
                    key = (value, start)
                    self.lifter.call_site_table[key] = (self.lifter.call_site_table.get(key, 0)
                                                        | self.lifter.CALL_SITE_NO_RESUME)
                continue
            defined = set()
            for line in region_lines:
                defined.update(self._LABEL_DEF_RE.findall(line))
            suffix = "_d%d" % k
            pat = re.compile(r"\b(" + "|".join(re.escape(d) for d in sorted(defined)) + r")\b") if defined else None
            copy = [pat.sub(lambda m: m.group(1) + suffix, line) if pat else line for line in region_lines]
            copies.append("    /* the loop 0x%08X..0x%08X again, entered by a resume (XBA-250) */" % (lo, hi))
            copies += copy
            copies.append(("    goto loc_%08X;" % after_label) if after_label is not None
                          else "    RECOMP_FRAME_LEAVE(); return;")
            for value, label in items:
                entries.append((value, label + suffix))
                moved.add(label)
        # The original keeps no entry of the sites its copies take.
        if moved:
            for i, line in enumerate(body):
                for label in moved:
                    if label + ":" in line:
                        line = line.replace("if (0) { %s: _icall_target = eax; } " % label, "")
                        line = line.replace(label + ": ; ", "").replace(label + ": ;", "").replace(label + ": ", "")
                body[i] = line
        return body, sorted(entries), copies

    def _resume_block(self, start, cases, has_ebp):
        """The resume block of a function that may park (XBA-250), after its
        last statement: RECOMP_FRAME_ENTRY_R jumps here when the thread is
        re-entering a saved chain. The runtime names the site (a call's
        return VA, or 0x80000000 | a host wait's VA) and the ebp the function
        held there; the block restores it and jumps to the site's entry
        (cases: [(site, label)], _resume_loops)."""
        lines = ["    return;",
                 "_recomp_resume: /* re-entered from a save state (XBA-250) */",
                 "    {",
                 "    uint32_t _rs_site = recomp_resume_site(RECOMP_OPAQUE32(0x%08Xu));" % start]
        if has_ebp:
            lines.append("    ebp = g_ebp;   /* recomp_resume_site left it there */")
        lines.append("    switch (_rs_site) {")
        for value, label in cases:
            lines.append(f"    case 0x{value:08X}u: goto {label};")
        lines += ["    default: break;",
                  "    }",
                  "    recomp_resume_lost(0x%08Xu, _rs_site);" % start,
                  "    }",
                  "    RECOMP_FRAME_LEAVE(); return;"]
        return lines

    def _find_used_registers(self, instructions):
        """Find which 32-bit registers are referenced by any instruction."""
        regs = set()
        reg_map = {
            "eax": "eax", "ax": "eax", "al": "eax", "ah": "eax",
            "ebx": "ebx", "bx": "ebx", "bl": "ebx", "bh": "ebx",
            "ecx": "ecx", "cx": "ecx", "cl": "ecx", "ch": "ecx",
            "edx": "edx", "dx": "edx", "dl": "edx", "dh": "edx",
            "esi": "esi", "si": "esi",
            "edi": "edi", "di": "edi",
            "ebp": "ebp", "bp": "ebp",
            "esp": "esp", "sp": "esp",
        }
        for insn in instructions:
            for op in insn.operands:
                if op.type == "reg" and op.reg in reg_map:
                    regs.add(reg_map[op.reg])
                elif op.type == "mem":
                    if op.mem_base and op.mem_base in reg_map:
                        regs.add(reg_map[op.mem_base])
                    if op.mem_index and op.mem_index in reg_map:
                        regs.add(reg_map[op.mem_index])
        return regs

    def _find_used_xmm(self, instructions):
        """Find which XMM and MMX registers are used."""
        regs = set()
        for insn in instructions:
            for op in insn.operands:
                if op.type == "reg" and op.reg:
                    if op.reg.startswith("xmm") or op.reg.startswith("mm"):
                        regs.add(op.reg)
        return regs


def stable_chunks(translations, chunk_bytes):
    """Cut `translations` ((addr, name, code), in address order) into chunks
    of about `chunk_bytes` of C whose boundaries survive a lift that adds or
    drops a few functions (XBA-209).

    `--split N` cuts every N functions: one function found by a run's
    discovery shifts every chunk after it, so a re-prepare recompiles half of
    the title on average. Here a chunk ends after a function chosen by its
    address alone (content-defined chunking, as rsync does), once the chunk
    holds 3/4 of the target: a change moves the boundaries of its own chunk,
    and the ones after it fall back on the same addresses within a chunk or
    so. The chance to end after a function grows with its size, so chunks
    average `chunk_bytes` whatever the title's function sizes; none grows
    past 1.5 times the target unless one function alone is that large. Sizing by
    bytes, not by count, also keeps one huge chunk from compiling alone at
    the end of a parallel build."""
    lo = max(1, chunk_bytes * 3 // 4)
    hi = chunk_bytes * 3 // 2
    tail = max(1, chunk_bytes - lo)
    chunks, cur, size = [], [], 0
    for item in translations:
        cur.append(item)
        n = len(item[2]) + 1
        size += n
        if size >= hi:
            cut = True
        elif size >= lo:
            # P(cut) = n / tail: past the floor, a chunk runs on for
            # another `tail` bytes on average.
            h = zlib.crc32(struct.pack("<I", item[0] & 0xFFFFFFFF))
            cut = h * tail < n * 0x100000000
        else:
            cut = False
        if cut:
            chunks.append(cur)
            cur, size = [], 0
    if cur:
        chunks.append(cur)
    return chunks


_C_IDENT = re.compile(r"[A-Za-z_]\w*")


def chunk_declarations(chunk, declared):
    """The functions of `declared` (name -> declaration) that the chunk's
    code names, sorted: a self-contained chunk declares these instead of
    including recomp_funcs.h, so a lift that adds a function elsewhere leaves
    its text, and its object, unchanged (XBA-209)."""
    used = set()
    for _, _, code in chunk:
        used.update(_C_IDENT.findall(code))
    return [declared[n] for n in sorted(used & declared.keys())]


def place_funclet_entries(translations, funclet_entries, manual=()):
    """Add the exception funclet entries to `translations`, in place.

    funclet_entries: [(parent_va, parent_name, (va, name, code))]. An entry
    whose address or name something already defines (a detected function, a
    hand-written one) is dropped. The first entry of a function carries its
    `<name>__seh` copy, which every other entry calls: when that one is
    dropped, the copy goes with its parent's translation instead, or the
    other entries do not link (seen on a title's dashboard-update XBE).
    """
    taken = {a for a, _, _ in translations} | set(manual)
    taken_names = {n for _, n, _ in translations}
    parent_index = {a: k for k, (a, _, _) in enumerate(translations)}
    for parent_va, parent_name, entry in funclet_entries:
        if entry[0] not in taken and entry[1] not in taken_names:
            translations.append(entry)
            taken.add(entry[0])
            taken_names.add(entry[1])
            continue
        marker = (f"void {parent_name}__seh(uint32_t _seh_target);\n"
                  f"void {entry[1]}(void) {{")
        cut = entry[2].rfind(marker)
        if cut > 0 and parent_va in parent_index:
            k = parent_index[parent_va]
            a, n, c = translations[k]
            translations[k] = (a, n, c + "\n" + entry[2][:cut])


class ChunkStream:
    """The chunks of translate_batch_split(chunk_bytes=...) written while the
    translation goes on, so that tools.prepare compiles them beside the
    lift (tools/prepare/compile.py EarlyCompile) instead of after it.

    A forecast, never the result: the end of translate_batch_split still
    writes every file through write_if_changed, from the whole program, and
    whatever it writes is what the lift produced. A chunk forecast right
    (nearly all of them) is left as it is, same bytes, same stat; one that
    differs is written again, and its early object is not used. The forecast
    replays what the end does with what is known so far: the stable_chunks
    cuts in address order, the funclet entries placed as
    place_funclet_entries places them (an entry another function already
    owns adds its copy to the parent, which is the function just
    translated), and the declarations of the names the chunk uses among the
    functions to translate, the hand-written ones and the call targets met
    so far (all void(void), like _make_declaration's). The last chunk, and
    the funclet entries placed after every function, are only written by
    the end."""

    def __init__(self, batch, output_dir, prefix, chunk_bytes, func_list, manual):
        self.batch = batch
        self.output_dir = output_dir
        self.prefix = prefix
        self.lo = max(1, chunk_bytes * 3 // 4)
        self.hi = chunk_bytes * 3 // 2
        self.tail = max(1, chunk_bytes - self.lo)
        self.cur, self.size, self.index = [], 0, 0
        self.written = 0
        self.taken = {a for a, _ in func_list}
        self.names = set()
        self.known = set()
        for addr, info in func_list:
            name = _func_ident(addr, info.get("name", f"sub_{addr:08X}"))
            if addr not in manual:
                self.names.add(name)
            self.known.add(name)
            if info.get("wrapper_name"):
                self.known.add(info["wrapper_name"])
        self._types()

    def _types(self):
        """recomp_types.h first, as the end writes it: the chunks include it."""
        src = os.path.join(os.path.dirname(__file__), "..", "..", "templates", "runtime", "recomp_types.h")
        try:
            with open(src, "r", encoding="utf-8") as f:
                write_if_changed(os.path.join(self.output_dir, "recomp_types.h"), f.read())
        except OSError:
            pass                # the end says why

    def add(self, addr, name, code, funclets):
        """One translated function (in func_list order) and its funclet entries."""
        for _parent_va, parent_name, entry in funclets:
            if entry[0] not in self.taken and entry[1] not in self.names:
                self.taken.add(entry[0])
                self.names.add(entry[1])
                self.known.add(entry[1])
                continue
            marker = (f"void {parent_name}__seh(uint32_t _seh_target);\n"
                      f"void {entry[1]}(void) {{")
            cut = entry[2].rfind(marker)
            if cut > 0:
                code = code + "\n" + entry[2][:cut]
        self.cur.append((addr, name, code))
        n = len(code) + 1
        self.size += n
        if self.size >= self.hi:
            cut = True
        elif self.size >= self.lo:
            h = zlib.crc32(struct.pack("<I", addr & 0xFFFFFFFF))
            cut = h * self.tail < n * 0x100000000
        else:
            cut = False
        if cut:
            self._write()

    def _write(self):
        chunk, self.cur, self.size = self.cur, [], 0
        ci, self.index = self.index, self.index + 1
        known = self.known | set(self.batch.translator.lifter.referenced_calls.values())
        used = set()
        for _, _, code in chunk:
            used.update(_C_IDENT.findall(code))
        c_lines = [
            "/**",
            f" * {_config.banner_name(getattr(self.batch, 'title', None))}"
            f" - Recompiled code chunk {ci}",
            f" * Functions: {len(chunk)} "
            f"(0x{chunk[0][0]:08X} - 0x{chunk[-1][0]:08X})",
            " */",
            "",
            "#define RECOMP_GENERATED_CODE",
            '#include "recomp_types.h"', '#include <math.h>', "",
        ]
        c_lines += [f"void {n}(void);" for n in sorted(used & known)]
        c_lines.append("")
        for _, _, code in chunk:
            c_lines.append(code)
        write_if_changed(os.path.join(self.output_dir, f"{self.prefix}_{ci:04d}.c"), "\n".join(c_lines))
        self.written += 1


class BatchTranslator:
    """Translates multiple functions and writes C source files."""

    entry_stubs = False     # --entry-stubs; see translate_batch_split
    seh_anchors = True      # --no-seh-anchors turns it off (XBA-112)

    back_edge_yield = False     # --back-edge-yield

    def __init__(self, xbe_path, func_json_path, labels_json_path=None,
                 identified_json_path=None, abi_json_path=None,
                 output_dir=None, seh_prolog=None, seh_epilog=None,
                 trace_functions=None, force_returns=None,
                 coalesce_json_paths=None, protected_function_starts=None,
                 icall_sites_json_path=None, back_edge_yield=False,
                 entry_stubs=False, seh_anchors=True):
        """back_edge_yield: RECOMP_BACK_EDGE at every loop back edge
        (--back-edge-yield; off by default). entry_stubs: an unresolved
        target inside a function enters a copy of it (--entry-stubs).
        seh_anchors: resume anchors in functions with an __except or a catch
        (on by default; --no-seh-anchors)."""
        self.xbe_path = xbe_path
        self.back_edge_yield = back_edge_yield
        self.entry_stubs = entry_stubs
        self.seh_anchors = seh_anchors
        # Per-site indirect-call targets. A saturated site reached more
        # targets than the runtime records, so it is never guarded.
        self.icall_sites = {}
        if icall_sites_json_path and os.path.exists(icall_sites_json_path):
            with open(icall_sites_json_path, "r") as f:
                for key, rec in json.load(f).items():
                    if rec.get("saturated"):
                        continue
                    self.icall_sites[int(key, 16)] = [
                        int(t, 16) for t in rec.get("targets", [])]
        self.output_dir = output_dir or os.path.join(
            os.path.dirname(__file__), "output")

        # Load XBE
        with open(xbe_path, "rb") as f:
            self.xbe_data = f.read()

        self.title = xbe_title(self.xbe_data, xbe_path)

        # Load function database
        with open(func_json_path, "r") as f:
            func_list = json.load(f)

        self.func_db = {}
        for func in func_list:
            addr = int(func["start"], 16)
            func["_addr"] = addr
            if "end" in func:
                func["end"] = int(func["end"], 16)
            self.func_db[addr] = func

        # Load labels
        self.label_db = load_label_db(labels_json_path)

        # Load classifications
        self.classification_db = {}
        if identified_json_path and os.path.exists(identified_json_path):
            with open(identified_json_path, "r") as f:
                identified = json.load(f)
            for entry in identified:
                addr = int(entry["start"], 16)
                self.classification_db[addr] = entry

        # Load ABI data
        self.abi_db = {}
        if abi_json_path and os.path.exists(abi_json_path):
            with open(abi_json_path, "r") as f:
                abi_list = json.load(f)
            for entry in abi_list:
                addr = int(entry["address"], 16)
                self.abi_db[addr] = entry

        # Recover boundaries before identifying helpers from complete bodies.
        self.translator = FunctionTranslator(
            self.xbe_data, self.func_db, self.label_db,
            self.classification_db, self.abi_db,
            seh_prolog=0, seh_epilog=0,
            trace_functions=trace_functions,
            force_returns=force_returns, icall_sites=self.icall_sites)
        self.translator.back_edge_yield = self.back_edge_yield
        self.translator.seh_anchors = self.seh_anchors
        self.translator.protected_function_starts = set(
            protected_function_starts or ())
        for explicit_helper in (seh_prolog, seh_epilog):
            if explicit_helper not in (None, 0):
                self.translator.protected_function_starts.add(explicit_helper)
        if coalesce_json_paths:
            self.translator.discover_static_indirect_targets(coalescing=True)
            for path in coalesce_json_paths:
                for entry in load_coalescences(path):
                    self.translator.coalesce_function(
                        entry["start"], entry["end"], entry["coalesce_starts"])
                    self.translator.discover_static_indirect_targets(
                        coalescing=True)

        helper_func_db = {
            addr: info for addr, info in self.func_db.items()
            if info.get("detection_method") != "static_indirect_table"
        }

        # Detect once here so the result can be reported and overridden from
        # the command line without retaining an address of a removed fragment.
        if seh_prolog is None or seh_epilog is None:
            found_prologs, found_epilog = detect_seh_helpers(
                helper_func_db, self.xbe_data, verbose=True)
            seh_prolog = seh_prolog if seh_prolog is not None else found_prologs
            seh_epilog = seh_epilog if seh_epilog is not None else found_epilog
        seh_prologs = tuple(sorted(_as_addr_set(seh_prolog)))
        self.seh_prolog = (None if not seh_prologs else
                           seh_prologs[0] if len(seh_prologs) == 1 else
                           seh_prologs)
        self.seh_epilog = seh_epilog

        setjmp_fn, longjmp_fn = detect_setjmp_helpers(
            helper_func_db, self.xbe_data, verbose=True)

        seh_prologs = frozenset(seh_prologs)
        self.translator.lifter.SEH_PROLOGS = seh_prologs
        self.translator.lifter.SEH_PROLOG = min(seh_prologs) if seh_prologs else None
        self.translator.lifter.SEH_EPILOG = seh_epilog
        self.translator.lifter.SEH_HELPERS = seh_prologs | (
            {seh_epilog} if seh_epilog is not None else set())
        self.translator.lifter.SETJMP_FN = setjmp_fn
        self.translator.lifter.LONGJMP_FN = longjmp_fn
        if not coalesce_json_paths:
            self.translator.discover_static_indirect_targets()
        self.translator.discover_cfg_ownership()
        self.translator.discover_jump_table_entries()

    def get_functions_by_category(self, categories=None, exclude_categories=None):
        """
        Get function addresses filtered by category.
        Returns list of (addr, func_info) tuples.
        """
        result = []
        for addr, func_info in sorted(self.func_db.items()):
            if addr in self.translator.owned_function_starts:
                continue
            cls_info = self.classification_db.get(addr, {})
            cat = cls_info.get("category", "unknown")

            if categories and cat not in categories:
                continue
            if exclude_categories and cat in exclude_categories:
                continue

            result.append((addr, func_info))
        return result

    def _make_declaration(self, addr, name):
        """Generate a function declaration string.
        All translated functions are void(void) - args pass via stack,
        return values via g_eax."""
        return f"void {name}(void)"

    def translate_single(self, addr):
        """Translate a single function by address. Returns C code string."""
        func_info = self.func_db.get(addr)
        if not func_info:
            return None
        return self.translator.translate_function(addr, func_info)

    def translate_batch(self, func_list, output_file=None, max_funcs=None,
                        verbose=False):
        """
        Translate a batch of functions.

        func_list: list of (addr, func_info) tuples
        output_file: path to write combined C output
        max_funcs: limit number of functions
        verbose: print progress

        Returns dict with statistics.
        """
        os.makedirs(self.output_dir, exist_ok=True)

        func_list = [item for item in func_list
                     if item[0] not in self.translator.owned_function_starts]

        if max_funcs:
            func_list = func_list[:max_funcs]

        stats = {
            "total": len(func_list),
            "translated": 0,
            "failed": 0,
            "total_lines": 0,
            "total_insns": 0,
        }

        c_chunks = []
        c_chunks.append("/**")
        c_chunks.append(f" * {_config.banner_name(getattr(self, 'title', None))}"
                        f" - Mechanically Translated Game Code")
        c_chunks.append(f" * Generated by tools/recomp from original Xbox x86 code.")
        c_chunks.append(f" * Functions: {len(func_list)}")
        c_chunks.append(" */")
        c_chunks.append("")
        c_chunks.append('#define RECOMP_GENERATED_CODE')
        c_chunks.append('#include "recomp_types.h"')
        c_chunks.append('#include <math.h>')
        c_chunks.append("")
        c_chunks.append("/* Forward declarations */")

        # Forward declarations
        for addr, func_info in func_list:
            name = _func_ident(addr, func_info.get("name", f"sub_{addr:08X}"))
            decl = self._make_declaration(addr, name)
            c_chunks.append(f"{decl};")
        c_chunks.append("")
        c_chunks.append("/* ═══════════════════════════════════════════════════ */")
        c_chunks.append("")

        # Translate each function
        for i, (addr, func_info) in enumerate(func_list):
            name = _func_ident(addr, func_info.get("name", f"sub_{addr:08X}"))
            if verbose and (i % 100 == 0 or i == len(func_list) - 1):
                print(f"  [{i+1}/{len(func_list)}] Translating {name} at 0x{addr:08X}...")

            code = self.translator.translate_function(addr, func_info)
            if code:
                c_chunks.append(code)
                stats["translated"] += 1
                stats["total_lines"] += code.count("\n")

                # Count instructions
                num_insns = func_info.get("num_instructions", 0)
                stats["total_insns"] += num_insns
            else:
                c_chunks.append(f"/* FAILED to translate {name} at 0x{addr:08X} */")
                c_chunks.append(f"void {name}(void) {{ /* translation failed */ }}")
                c_chunks.append("")
                stats["failed"] += 1

        # Write output
        if output_file is None:
            output_file = os.path.join(self.output_dir, "recompiled.c")

        output_text = "\n".join(c_chunks)
        with open(output_file, "w", encoding="utf-8") as f:
            f.write(output_text)

        stats["output_file"] = output_file
        stats["output_size"] = len(output_text)

        return stats

    def translate_by_category(self, categories, output_prefix=None,
                              max_per_file=500, verbose=False):
        """
        Translate functions grouped by category, one file per category.
        Returns dict with per-category stats.
        """
        os.makedirs(self.output_dir, exist_ok=True)
        all_stats = {}

        for cat in categories:
            funcs = self.get_functions_by_category(categories={cat})
            if not funcs:
                continue

            prefix = output_prefix or cat
            out_file = os.path.join(self.output_dir, f"{prefix}.c")

            if verbose:
                print(f"\nCategory: {cat} ({len(funcs)} functions)")

            stats = self.translate_batch(
                funcs, output_file=out_file,
                max_funcs=max_per_file, verbose=verbose)
            all_stats[cat] = stats

        return all_stats

    def translate_batch_split(self, func_list, output_dir, chunk_size=1000,
                              header_name="recomp_funcs.h",
                              prefix="recomp", verbose=False, manual=None,
                              chunk_bytes=None):
        """
        Translate functions into multiple .c files + a shared header.

        Generates:
          output_dir/recomp_funcs.h       - forward declarations for all functions
          output_dir/recomp_0000.c        - chunk 0
          output_dir/recomp_0001.c        - chunk 1
          ...
          output_dir/recomp_dispatch.c    - address -> function pointer table

        manual: addresses the project implements by hand. Their bodies are not
        emitted, so the hand-written definition is the one that links, but they
        are still declared and still count as defined for stub purposes. This
        is how a game replaces a recompiled XDK routine (a D3D8 entry point,
        say) with one that drives the host runtime instead of the hardware.

        chunk_bytes: cut the chunks by size with stable boundaries
        (stable_chunks) instead of every chunk_size functions, and make each
        chunk self-contained: it includes recomp_types.h and declares the
        functions it names (chunk_declarations) instead of including the
        header, so a re-lift that changes the function list leaves the
        other chunks byte-identical (XBA-209).

        Returns dict with stats and list of generated files.
        """
        import sys

        os.makedirs(output_dir, exist_ok=True)

        func_list = [item for item in func_list
                     if item[0] not in self.translator.owned_function_starts]
        manual = set(manual or ())
        # Hand the set to the lifter so a *direct* call to a replaced
        # function routes through recomp_lookup_manual too. Without this
        # the override only took effect through a function pointer, and
        # every direct caller silently reached the generated body.
        self.translator.lifter.manual_functions = manual
        manual_decls = {}

        # Translate all functions first, collecting results
        translations = []
        funclet_entries = []
        stats = {
            "total": len(func_list),
            "translated": 0,
            "failed": 0,
            "total_lines": 0,
        }

        # --split-bytes: the chunks written as they fill up (ChunkStream),
        # checked again by the end below.
        stream = (ChunkStream(self, output_dir, prefix, chunk_bytes, func_list, manual)
                  if chunk_bytes else None)

        for i, (addr, func_info) in enumerate(func_list):
            name = _func_ident(addr, func_info.get("name", f"sub_{addr:08X}"))
            if verbose and (i % 500 == 0 or i == len(func_list) - 1):
                print(f"  [{i+1}/{len(func_list)}] Translating {name}...",
                      file=sys.stderr)

            if addr in manual:
                # Hand-written elsewhere: declare it, emit nothing.
                manual_decls[addr] = name
                continue

            code = self.translator.translate_function(addr, func_info)
            if code:
                translations.append((addr, name, code))
                stats["translated"] += 1
                stats["total_lines"] += code.count("\n")
                seh_entries = getattr(self.translator, "seh_funclet_entries", None)
                mine = []
                if seh_entries:
                    mine = [(addr, name, entry) for entry in seh_entries(
                            addr, name, code,
                            getattr(self.translator, "_seh_frame", None))]
                    funclet_entries.extend(mine)
                if stream:
                    stream.add(addr, name, code, mine)
            else:
                # Stub for failed translations
                stub = f"/* FAILED: {name} at 0x{addr:08X} */\n"
                stub += f"void {name}(void) {{ /* translation failed */ }}\n"
                translations.append((addr, name, stub))
                stats["failed"] += 1
                if stream:
                    stream.add(addr, name, stub, [])

        # Exception funclets (XBA-112): a handler calls them through the
        # dispatch table and their own function calls them directly, so they
        # are entries like any function -- unless something already is.
        place_funclet_entries(translations, funclet_entries, set(manual_decls))
        stats["seh_funclets"] = len(funclet_entries)

        # A wrapped function's body is sub_X_gen; the hand-written sub_X is
        # what callers and indirect dispatch must reach, so declare it like
        # any hand-written function.
        for addr, func_info in func_list:
            if func_info.get("wrapper_name"):
                manual_decls[addr] = func_info["wrapper_name"]

        # Any address called but never defined needs a stub, or the link fails.
        # These are almost all mid-function entry points the function detector
        # did not split out: a call lands a few bytes inside (or just past) a
        # function it already found. Emitting an empty stub keeps the build
        # linking; hitting one at runtime is a silent no-op, so they are
        # reported and written to their own file rather than hidden among the
        # translated chunks.
        defined = {name for _, name, _ in translations}
        defined |= set(manual_decls.values())   # hand-written, but defined
        unresolved = {
            addr: name
            for addr, name in self.translator.lifter.referenced_calls.items()
            if name not in defined
        }
        stats["unresolved_stubs"] = len(unresolved)
        # Bodies that end in the recomp_cut_body trap (WP2), by start.
        lifted = {a for a, _ in func_list} - manual
        stats["cut_bodies"] = {
            addr: last for addr, last
            in getattr(self.translator, "cut_bodies", {}).items()
            if addr in lifted}
        # What the title cannot reach at run time, by class (XBA-139): the
        # lift health line and the prepare summary count these.
        stats["seh_lost"] = {
            addr: list(targets) for addr, targets
            in getattr(self.translator, "seh_lost", {}).items()
            if addr in lifted}
        sites = getattr(self.translator.lifter, "call_sites", {})
        stats["unresolved_calls"] = {
            addr: sites.get(addr) for addr in sorted(unresolved)}
        stats["misdecoded"] = dict(
            getattr(self.translator.lifter, "misdecoded", {}))
        stats["manual_functions"] = len(manual_decls)
        # Functions whose stack slots went to the STK forms (XBA-307), and
        # why the others did not: the first words of each reason, counted.
        fast = getattr(self.translator, "stack_fast_functions", set()) & lifted
        skipped = {a: w for a, w in getattr(self.translator, "stack_fast_skipped", {}).items()
                   if a in lifted}
        why = {}
        for w in skipped.values():
            k = re.sub(r"\s*(?:at )?0x[0-9A-F]{8}.*$", "", w)
            why[k] = why.get(k, 0) + 1
        stats["stack_fast"] = {"fast": len(fast), "kept": len(skipped),
                               "why": dict(sorted(why.items(), key=lambda kv: -kv[1])[:12])}
        if fast or skipped:
            print(f"  stack slots (XBA-307): {len(fast)} of {len(fast) + len(skipped)} functions"
                  " in STK forms", file=sys.stderr)
        # Instructions the lifter has no translation for become a comment, and
        # a comment is a silent no-op. Surfacing the tally is the difference
        # between "bsf is unimplemented" being a line of build output and being
        # a week of heap debugging.
        stats["unimplemented"] = {
            m: list(addrs)
            for m, addrs in self.translator.lifter.unimplemented.items()
        }

        # Generate header with all forward declarations
        header_path = os.path.join(output_dir, header_name)
        header_lines = [
            "/**",
            f" * {_config.banner_name(getattr(self, 'title', None))}"
            f" - Recompiled Function Declarations",
            f" * {stats['translated']} functions, auto-generated by tools/recomp",
            " */",
            "",
            "#ifndef RECOMP_FUNCS_H",
            "#define RECOMP_FUNCS_H",
            "",
            '#include "recomp_types.h"',
            "",
        ]
        declared = {}       # name -> declaration, for self-contained chunks
        for addr, name, _ in translations:
            decl = self._make_declaration(addr, name)
            header_lines.append(f"{decl};")
            declared.setdefault(name, f"{decl};")

        if manual_decls:
            header_lines.append("")
            header_lines.append("/* Hand-written overrides (defined by the project) */")
            for addr in sorted(manual_decls):
                header_lines.append(
                    f"void {manual_decls[addr]}(void);  /* 0x{addr:08X} */")
                declared.setdefault(manual_decls[addr],
                                    f"void {manual_decls[addr]}(void);")

        if unresolved:
            header_lines.append("")
            header_lines.append("/* Unresolved call targets (stubbed) */")
            for addr in sorted(unresolved):
                header_lines.append(f"void {unresolved[addr]}(void);")
                declared.setdefault(unresolved[addr],
                                    f"void {unresolved[addr]}(void);")

        header_lines.extend(["", "#endif /* RECOMP_FUNCS_H */", ""])

        write_if_changed(header_path, "\n".join(header_lines))

        # recomp_types.h goes with it.
        #
        # recomp_funcs.h includes it, and a quoted include searches the
        # including file's own directory first, so putting it here is all it
        # takes for the generated code to compile. It used to live only in
        # templates/runtime/, which every new project discovered the same way:
        # `error C1083: Cannot open include file: 'recomp_types.h'`, then a hunt
        # through the tree. It is the runtime's register model, not something a
        # project writes, so the pipeline should hand it over like everything
        # else it generates.
        #
        # Refreshed every run, not written once.
        #
        # This first said "never overwritten, so a project's edits survive".
        # That was wrong, and the cost is a link error with no obvious cause:
        # the lifter and this header are two halves of one contract, so a
        # lifter that starts emitting RECOMP_ATOMIC_CAS32 against a header
        # from three weeks ago gives
        #
        #     LNK2019: unresolved external symbol RECOMP_ATOMIC_CAS32
        #
        # pointing at generated code that is perfectly correct. The Xbox
        # Dashboard hit exactly that. It is not hypothetical elsewhere either:
        # Bloodwake's and Burnout 3's copies had already drifted from the
        # template by 641 and 983 lines.
        #
        # So it tracks the template, like the .c files do. A project that
        # genuinely needs its own can put one earlier on the include path --
        # gen/ is only found because recomp_funcs.h sits beside it.
        types_dst = os.path.join(output_dir, "recomp_types.h")
        types_src = os.path.join(os.path.dirname(__file__), "..", "..",
                                 "templates", "runtime", "recomp_types.h")
        try:
            with open(types_src, "r", encoding="utf-8") as src:
                want = src.read()
            have = None
            if os.path.exists(types_dst):
                with open(types_dst, "r", encoding="utf-8") as dst:
                    have = dst.read()
            if have != want:
                with open(types_dst, "w", encoding="utf-8") as dst:
                    dst.write(want)
                print("  %s recomp_types.h (runtime register model)"
                      % ("refreshed" if have is not None else "wrote"),
                      file=sys.stderr)
        except OSError as e:
            print(f"  WARNING: could not write recomp_types.h ({e}); copy "
                  f"it from templates/runtime/ by hand or the build will "
                  f"not find it", file=sys.stderr)

        # Split translations into chunks and write .c files
        generated_files = [header_path]
        if chunk_bytes:
            chunks = stable_chunks(translations, chunk_bytes)
        else:
            chunks = [translations[i:i+chunk_size]
                      for i in range(0, len(translations), chunk_size)]

        # Remove chunk files a previous, larger run left behind. Projects glob
        # gen/*.c into their build, so a stale chunk keeps compiling: it still
        # defines the functions it held last time, and the build fails with a
        # wall of "redefinition; different basic types" pointing at generated
        # code that looks perfectly correct. Nothing else cleans them, and the
        # count only has to shrink once -- which it does the first time a
        # detector fix changes how many functions are found.
        for stale in sorted(glob.glob(os.path.join(output_dir,
                                                   f"{prefix}_[0-9][0-9][0-9][0-9].c"))):
            index = int(os.path.basename(stale)[len(prefix) + 1:-2])
            if index >= len(chunks):
                os.remove(stale)
                if verbose:
                    print(f"  removed stale chunk {os.path.basename(stale)}")

        for ci, chunk in enumerate(chunks):
            c_path = os.path.join(output_dir, f"{prefix}_{ci:04d}.c")
            c_lines = [
                "/**",
                f" * {_config.banner_name(getattr(self, 'title', None))}"
                f" - Recompiled code chunk {ci}",
                f" * Functions: {len(chunk)} "
                f"(0x{chunk[0][0]:08X} - 0x{chunk[-1][0]:08X})",
                " */",
                "",
                "#define RECOMP_GENERATED_CODE",
            ]
            if chunk_bytes:
                # What recomp_funcs.h would give this chunk: the register
                # model and the declarations it uses (all void(void)).
                c_lines += ['#include "recomp_types.h"', '#include <math.h>', ""]
                c_lines += chunk_declarations(chunk, declared)
                c_lines.append("")
            else:
                c_lines += [f'#include "{header_name}"', '#include <math.h>', ""]
            for addr, name, code in chunk:
                c_lines.append(code)

            write_if_changed(c_path, "\n".join(c_lines))
            generated_files.append(c_path)

            if verbose:
                print(f"  Wrote {c_path} ({len(chunk)} functions)",
                      file=sys.stderr)

        # Emit the stub bodies for call targets with no definition.
        if unresolved:
            stub_path = os.path.join(output_dir, f"{prefix}_stubs_unresolved.c")
            stub_lines = [
                "/**",
                " * Unresolved call target stubs",
                f" * {len(unresolved)} addresses called by translated code but not",
                " * detected as functions - typically mid-function entry points.",
                " * Auto-generated by tools/recomp.",
                " */",
                "",
                "#define RECOMP_GENERATED_CODE",
                f'#include "{header_name}"',
                '#include <math.h>',
                "",
            ]
            stub_lines.append(
                "/* A target inside another function is that function's code entered")
            stub_lines.append(
                " * at the target (entry_stub). The rest: each stub consumes the return address its caller pushed,")
            stub_lines.append(
                " * exactly as a real 'ret' would. An empty body leaves esp 4 bytes")
            stub_lines.append(
                " * low, and the caller then reads every subsequent stack slot off by")
            stub_lines.append(
                " * one - which surfaces far from here, as corrupted callee-saved")
            stub_lines.append(
                " * registers or a garbage local. Args are not popped: the callee's")
            stub_lines.append(
                " * stdcall byte count is read from the target's own bytes where")
            stub_lines.append(
                " * they end in a `ret N` -- guessing cdecl there silently walks")
            stub_lines.append(
                " * esp off by N on every call. With the interpreter (XBA-303) a stub")
            stub_lines.append(
                " * runs the code at its address instead (RECOMP_STUB_INTERP); the skip")
            stub_lines.append(
                " * is what is left with RECOMP_INTERP=0. */")
            stub_lines.append("")
            # A stub skips whatever code really lives at its address, so one
            # reached at runtime is a likely cause of a silent stall or a wrong
            # result far downstream. RECOMP_STUB_LOG=1 names each stub the
            # first time it runs, with the return address on the guest stack
            # (for a tail jump, that is the caller's caller). Off by default:
            # the check is one cached getenv per stub per process.
            stub_lines += [
                "#include <stdio.h>",
                "#include <stdlib.h>",
                "",
                "static int recomp_stub_log_on(void)",
                "{",
                "    static int on = -1;",
                "    if (on < 0) {",
                '        const char *e = getenv("RECOMP_STUB_LOG");',
                "        on = e && *e && *e != '0';",
                "    }",
                "    return on;",
                "}",
                "",
                "#define RECOMP_STUB_HIT(va) do { static int _seen; \\",
                "    if (!_seen && recomp_stub_log_on()) { _seen = 1; \\",
                '        fprintf(stderr, "[STUB] unresolved 0x%08X reached, " \\',
                '                "return 0x%08X esp 0x%08X\\n", (unsigned)(va), \\',
                "                (unsigned)MEM32(g_esp), (unsigned)g_esp); \\",
                "        fflush(stderr); } } while (0)",
                "",
            ]
            entry_n = 0
            for addr in sorted(unresolved):
                # --entry-stubs: re-emit the containing function from addr.
                # Opt-in: each target is a full copy of its function, so a
                # title with many targets in one function grows by that much.
                code = (self.translator.entry_stub(addr, unresolved[addr])
                        if self.entry_stubs else None)
                if code:
                    stub_lines.append(code)
                    entry_n += 1
                    continue
                epi = self.translator._stub_epilogue(addr)
                if epi and epi[0]:
                    # A shared epilogue: run it -- restore the registers it
                    # pops, then return (address + N bytes of arguments).
                    regs, n = epi
                    body = " ".join(f"g_{r} = MEM32(g_esp); g_esp += 4;"
                                    for r in regs)
                    note = "; ".join(f"pop {r}" for r in regs) + f"; ret {n}"
                    stub_lines.append(
                        f"void {unresolved[addr]}(void) {{ "
                        f"RECOMP_STUB_HIT(0x{addr:08X}u); RECOMP_STUB_INTERP(0x{addr:08X}u); "
                        f"{body} g_esp += {4 + n}; "
                        f"/* 0x{addr:08X}: {note} */ }}"
                    )
                    continue
                popped = self.translator._stub_ret_bytes(addr)
                note = (f"ret {popped}" if popped else "not detected")
                stub_lines.append(
                    f"void {unresolved[addr]}(void) {{ "
                    f"RECOMP_STUB_HIT(0x{addr:08X}u); RECOMP_STUB_INTERP(0x{addr:08X}u); "
                    f"g_esp += {4 + popped}; "
                    f"/* 0x{addr:08X}: {note} */ }}"
                )
            stub_lines.append("")

            write_if_changed(stub_path, "\n".join(stub_lines))
            generated_files.append(stub_path)

            if verbose:
                print(f"  Wrote {stub_path} ({len(unresolved)} stubs, "
                      f"{entry_n} entry)", file=sys.stderr)

        # Generate dispatch table.
        #
        # Hand-written functions belong in it too. They are declare-only here,
        # so they never reached `translations` and got no entry -- which means
        # a *direct* call to one linked fine by symbol while an *indirect* call
        # to the same address found nothing in recomp_lookup and was dropped.
        # That is a silent hole, and it grows with every function a project
        # implements natively: on Half-Life 2 it covered memcpy, memmove,
        # _initterm and atexit. The header already declares them.
        # Sorted by address: recomp_lookup binary-searches this array, so an
        # appended entry would silently break every lookup past it.
        dispatch_entries = sorted(
            [entry for entry in translations if entry[0] not in manual_decls]
            + [(addr, name, None) for addr, name in manual_decls.items()],
            key=lambda e: e[0])
        dispatch_path = os.path.join(output_dir, f"{prefix}_dispatch.c")
        # The call-site table (XBA-247): every guest call site of the bodies
        # emitted, by return VA, for the runtime's chain reader. Sites a
        # discarded lift attempt noted are left out.
        emitted = {addr for addr, _, code in translations if code}
        call_sites = sorted(
            (ret, func, flags) for (ret, func), flags
            in getattr(self.translator.lifter, "call_site_table", {}).items()
            if func in emitted)
        stats["call_sites"] = len(call_sites)
        self._write_dispatch_table(dispatch_entries, dispatch_path, header_name,
                                   call_sites)
        generated_files.append(dispatch_path)

        stats["files"] = generated_files
        stats["num_chunks"] = len(chunks)
        stats["chunk_size"] = chunk_size
        if chunk_bytes:
            stats["chunk_bytes"] = chunk_bytes
        return stats

    def _write_dispatch_table(self, translations, output_path, header_name,
                              call_sites=()):
        """
        Generate a dispatch table mapping Xbox VA -> function pointer.

        Uses a sorted array + binary search for O(log n) lookup.

        call_sites: (return VA, function VA, flags) of every guest call site,
        sorted (XBA-247); written as g_recomp_call_sites, which
        recomp_dispatch_init hands to the runtime.
        """
        lines = [
            "/**",
            # getattr: the dispatch writer is exercised directly by tests
            # that build no full translator, and a banner is not worth an
            # AttributeError.
            f" * {_config.banner_name(getattr(self, 'title', None))}"
            f" - Recompiled Function Dispatch Table",
            f" * Maps {len(translations)} Xbox VAs to translated function pointers.",
            " * Auto-generated by tools/recomp",
            " */",
            "",
            "#define RECOMP_DISPATCH_H",
            f'#include "{header_name}"',
            '#include <stddef.h>',
            '#include <stdlib.h>',
            "",
            "/* Generic function pointer type */",
            "typedef void (*recomp_func_t)(void);",
            "",
            "typedef struct {",
            "    uint32_t xbox_va;",
            "    recomp_func_t func;",
            "} recomp_entry_t;",
            "",
            f"static const recomp_entry_t g_recomp_table[] = {{",
        ]

        for addr, name, _ in translations:
            lines.append(f"    {{ 0x{addr:08X}u, (recomp_func_t){name} }},")

        addrs = [addr for addr, _, _ in translations]
        flat_base = min(addrs) if addrs else 0
        flat_span = (max(addrs) - flat_base + 1) if addrs else 0

        lines.extend([
            "};",
            "",
            f"static const size_t g_recomp_table_size = "
            f"{len(translations)};",
            "",
            "/* ----------------------------------------------------------------",
            " * Flat, directly-indexed dispatch.",
            " *",
            " * Microsoft's recompiler resolves an indirect branch with a single",
            " * `jmp qword ptr [r9 + r8*8]` -- one indexed load off a table keyed",
            " * by guest address, no compare and no miss path. This is that, in C.",
            " *",
            " * The binary search below is still here and still correct. It runs",
            " * ~log2(n) iterations per indirect call, which for this title is",
            f" * about {max(1, len(translations).bit_length())} branches every time the game calls through a",
            " * vtable. The flat table turns that into a bounds check and a load.",
            " *",
            " * Costs 8 bytes per byte of guest code span. Allocated with calloc so",
            " * the untouched middle stays uncommitted rather than resident.",
            " *",
            " * recomp_dispatch_init() is optional by design: if it is never called,",
            " * or the allocation fails, recomp_lookup silently keeps using the",
            " * binary search. Nothing else in the program has to know.",
            " *",
            " * The table is also exported as g_recomp_flat (recomp_types.h), which",
            " * the indirect-call macros index inline (XBA-38), clipped to the code",
            " * range (XBA-277, recomp_flat_window below). So that a hit there",
            " * is what the slow path (recomp_lookup_manual first) would return,",
            " * each slot holds the manual override of its VA when there is one:",
            " * recomp_lookup_manual is asked once per translated function here.",
            " * An override at a VA that is not a translated function leaves its",
            " * slot empty and is still found by the slow path. recomp_lookup keeps",
            " * answering with the generated function: when any slot holds an",
            " * override, a hit goes through the search to find it.",
            " * RECOMP_ICALL_TRACE=1 in the environment turns the indirect-call",
            " * trace ring (g_icall_trace, g_icall_count) on.",
            " *",
            " * Hits recorded (XBA-304): the window indexes g_hit_table, which",
            " * starts empty. The miss path resolves a target as it always did",
            " * and hands it to recomp_icall_install, which puts it in its slot",
            " * when it is a translated function (the slow path's answer, the",
            " * manual override included); from then on that target is a hit.",
            " * So the slots filled are the targets the run reached that the",
            " * analysis found, at the cost of one slow call per target and",
            " * nothing on a hit; recomp_dispatch_init hands the table to the",
            " * runtime (recomp_icall_hits_register), which dumps it for",
            " * tools.compat recall. RECOMP_ICALL_RECORD=0 in the environment",
            " * publishes the whole table instead (nothing recorded), the A/B",
            " * switch.",
            " * ---------------------------------------------------------------- */",
            "",
            "recomp_func_t recomp_lookup_manual(uint32_t xbox_va);",
            "",
            "#ifndef RECOMP_FLAT_DISPATCH_DEFINED   /* recomp_types.h has it too */",
            "#define RECOMP_FLAT_DISPATCH_DEFINED",
            "typedef struct recomp_flat_dispatch {",
            "    void (**table)(void);",
            "    uint32_t base;",
            "    uint32_t span;",
            "    uint32_t trace;",
            "} recomp_flat_dispatch_t;",
            "#endif",
            "",
            f"static const uint32_t g_flat_base = 0x{flat_base:08X}u;",
            f"static const uint32_t g_flat_span = 0x{flat_span:08X}u;",
            "static recomp_func_t *g_flat_table = NULL;",
            "static recomp_func_t *g_hit_table = NULL;   /* the slots reached (XBA-304); NULL: not recorded */",
            "static size_t g_flat_overrides = 0;   /* slots holding a manual override */",
            f"recomp_flat_dispatch_t g_recomp_flat = {{ NULL, 0x{flat_base:08X}u, 0u, 0u }};",
            "",
            *([
                "/* Lifted with --back-edge-yield: the runtime may run one guest",
                " * thread at a time (kernel_guest_cpu.c). */",
                "#if defined(__GNUC__)",
                "__attribute__((constructor)) static void recomp_say_yields(void)",
                "{",
                "    g_xbox_guest_cpu_yields = 1;",
                "}",
                "#endif",
                "",
            ] if self.back_edge_yield else []),
            "/* ----------------------------------------------------------------",
            " * Call sites (XBA-247): return VA, function VA, flags (Lifter",
            " * CALL_SITE_*, kernel_park.h XBOX_CALL_SITE_*), sorted by return",
            " * VA. The runtime walks a parked thread's frame shadow stack",
            " * against it to name and check its guest call chain (the chain",
            " * signature a save state carries). recomp_dispatch_init registers",
            " * it; a runtime without the hook (weak, absent) never sees it.",
            " * ---------------------------------------------------------------- */",
            f"static const uint32_t g_recomp_call_sites[] = {{",
        ])
        for ret, func, flags in call_sites:
            lines.append(f"    0x{ret:08X}u, 0x{func:08X}u, 0x{flags:02X}u,")
        if not call_sites:
            lines.append("    0u, 0u, 0u   /* none (an empty array is not C) */")
        lines.extend([
            "};",
            f"static const uint32_t g_recomp_call_site_count = {len(call_sites)}u;",
            "#if (defined(__GNUC__) || defined(__clang__)) && !defined(_WIN32)",
            "void recomp_call_sites_register(const uint32_t *sites, uint32_t count)",
            "    __attribute__((weak));",
            "void recomp_icall_hits_register(recomp_func_t const *table, uint32_t base, uint32_t span)",
            "    __attribute__((weak));",
            "#define RECOMP_CALL_SITES_HOOK 1",
            "#endif",
            "",
            "/* The window the indirect-call macros index inline (XBA-277,",
            " * recomp_types.h): the part of the table inside the title's code",
            " * range as it is now, so that a hit is a target RECOMP_ICALL_IS_CODE",
            " * lets through. Empty while the range is not set (code_hi 0), with",
            " * the trace on (the miss path writes it) or without a table. */",
            "extern uint32_t g_xbox_code_lo, g_xbox_code_hi;",
            "static void recomp_flat_window(void)",
            "{",
            "    uint64_t lo = g_flat_base, hi = (uint64_t)g_flat_base + g_flat_span;",
            "    g_recomp_flat.span = 0;              /* first: no hit while it moves */",
            "    if (!g_flat_table || g_recomp_flat.trace || !g_xbox_code_hi) return;",
            "    if (g_xbox_code_lo > lo) lo = g_xbox_code_lo;",
            "    if (g_xbox_code_hi < hi) hi = g_xbox_code_hi;",
            "    if (lo >= hi) return;",
            "    g_recomp_flat.table = (void (**)(void))((g_hit_table ? g_hit_table : g_flat_table)",
            "                                           + (lo - g_flat_base));",
            "    g_recomp_flat.base = (uint32_t)lo;",
            "    g_recomp_flat.span = (uint32_t)(hi - lo);   /* last: the inline lookup now hits */",
            "}",
            "",
            "int recomp_dispatch_init(void)",
            "{",
            "    size_t i;",
            "#ifdef RECOMP_CALL_SITES_HOOK",
            "    if (recomp_call_sites_register)",
            "        recomp_call_sites_register(g_recomp_call_sites, g_recomp_call_site_count);",
            "#endif",
            "    const char *trace = getenv(\"RECOMP_ICALL_TRACE\");",
            "    g_recomp_flat.trace = (trace && *trace && *trace != '0') ? 1u : 0u;",
            "    if (g_flat_table) {                  /* already built */",
            "        recomp_flat_window();",
            "        return 1;",
            "    }",
            "    g_recomp_flat.span = 0;",
            "    if (!g_flat_span) return 0;",
            "    g_flat_table = (recomp_func_t *)calloc(g_flat_span,",
            "                                           sizeof(recomp_func_t));",
            "    if (!g_flat_table) return 0;         /* keep the binary search */",
            "    for (i = 0; i < g_recomp_table_size; i++) {",
            "        recomp_func_t m = recomp_lookup_manual(g_recomp_table[i].xbox_va);",
            "        if (m) g_flat_overrides++;",
            "        g_flat_table[g_recomp_table[i].xbox_va - g_flat_base] =",
            "            m ? m : g_recomp_table[i].func;",
            "    }",
            "    {",
            "        const char *rec = getenv(\"RECOMP_ICALL_RECORD\");",
            "        if (!(rec && *rec == '0'))         /* calloc failing: not recorded */",
            "            g_hit_table = (recomp_func_t *)calloc(g_flat_span, sizeof(recomp_func_t));",
            "    }",
            "#ifdef RECOMP_CALL_SITES_HOOK",
            "    if (g_hit_table && recomp_icall_hits_register)",
            "        recomp_icall_hits_register(g_hit_table, g_flat_base, g_flat_span);",
            "#endif",
            "    recomp_flat_window();",
            "    return 1;",
            "}",
            "",
            "/* The miss path's resolved target (XBA-304): into its slot when it",
            " * is a translated function, so the next call hits. fn is what the",
            " * slow path answered (the manual override first), as the whole",
            " * table holds it. Returns fn: the macro calls what it returns, so",
            " * the miss and the hit end in the same call. */",
            "recomp_func_t recomp_icall_install(uint32_t xbox_va, recomp_func_t fn)",
            "{",
            "    uint32_t off = xbox_va - g_flat_base;",
            "    if (g_hit_table && off < g_flat_span && g_flat_table[off])",
            "        g_hit_table[off] = fn;",
            "    return fn;",
            "}",
            "",
            "size_t recomp_dispatch_flat_bytes(void)",
            "{",
            "    return g_flat_table ? (size_t)g_flat_span * sizeof(recomp_func_t) * (g_hit_table ? 2u : 1u) : 0;",
            "}",
            "",
            "/* Flat index when built, binary search otherwise (and for a slot that",
            " * may hold a manual override: this answers with the generated function). */",
            "recomp_func_t recomp_lookup(uint32_t xbox_va)",
            "{",
            "    size_t lo, hi;",
            "    if (g_flat_table) {",
            "        uint32_t off = xbox_va - g_flat_base;",
            "        /* Unsigned: a VA below the base wraps to a huge offset and is",
            "         * rejected by the same compare, so no separate lower bound. */",
            "        recomp_func_t fn = (off < g_flat_span) ? g_flat_table[off] : NULL;",
            "        if (!fn || !g_flat_overrides) return fn;",
            "    }",
            "    lo = 0; hi = g_recomp_table_size;",
            "    while (lo < hi) {",
            "        size_t mid = lo + (hi - lo) / 2;",
            "        if (g_recomp_table[mid].xbox_va < xbox_va)",
            "            lo = mid + 1;",
            "        else if (g_recomp_table[mid].xbox_va > xbox_va)",
            "            hi = mid;",
            "        else",
            "            return g_recomp_table[mid].func;",
            "    }",
            "    return NULL;",
            "}",
            "",
            "/* Get the number of registered functions */",
            "size_t recomp_get_count(void)",
            "{",
            "    return g_recomp_table_size;",
            "}",
            "",
            "/* Call all registered functions (for bulk testing) */",
            "size_t recomp_call_all(void)",
            "{",
            "    size_t i;",
            "    for (i = 0; i < g_recomp_table_size; i++) {",
            "        g_recomp_table[i].func();",
            "    }",
            "    return g_recomp_table_size;",
            "}",
            "",
        ])

        write_if_changed(output_path, "\n".join(lines))
