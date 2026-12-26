/* The length to protect so that a trapped register block faults.
 *
 * VirtualProtect (win32_compat.c) leaves alone a host page the range does not
 * fill when it takes access away: a title that asks for 4 KB must not have its
 * neighbours fault. A register block the runtime traps is the other case. Its
 * page must fault whole, or the title talks to plain memory; the block's
 * handler answers for the rest of the page. Pages are 16 KB on Apple Silicon
 * and on some Android devices. */
#ifndef HOST_TRAP_H
#define HOST_TRAP_H

#include <stddef.h>
#if !defined(_WIN32)
#include <unistd.h>
#endif

static inline size_t host_trap_bytes(size_t bytes)
{
#if defined(_WIN32)
    const size_t page = 4096u;
#else
    long pg = sysconf(_SC_PAGESIZE);
    const size_t page = pg > 0 ? (size_t)pg : 4096u;
#endif
    return (bytes + page - 1u) & ~(page - 1u);
}

#endif
