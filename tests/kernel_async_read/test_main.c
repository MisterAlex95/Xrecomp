/*
 * What NtReadFile answers on an asynchronous handle.
 *
 * Driven as a title drives it: through the thunk table, with a buffer standing
 * in for guest memory (as tests/kernel_io_apc).
 *
 *   - a handle opened without FILE_SYNCHRONOUS_IO_* and with
 *     FILE_NO_INTERMEDIATE_BUFFERING: a read that works answers
 *     STATUS_PENDING, the end of the file inside it included, with the data,
 *     the status block and the event there; a wait on the handle ends;
 *   - on the same handle, a read that starts at the end of the file answers
 *     STATUS_END_OF_FILE itself. Burnout 2 needs both: a short read known at
 *     once is a damaged disc to it, and so is an end of file learned later.
 *     The status block stays as the caller set it, so XAPI's
 *     GetOverlappedResult says 0 bytes, no error (Forza's archives);
 *   - a read leaves an asynchronous handle's position alone, and moves a
 *     synchronous one's (Burnout 2 seeks from the current position itself);
 *   - an asynchronous handle with buffering, and a synchronous one without:
 *     the final status.
 * RECOMP_ASYNC_IO=0: nothing pends, every position moves. RECOMP_ASYNC_IO=1: both asynchronous
 * handles do.
 */
#include "kernel.h"
#include "xbox_memory_layout.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef void (*recomp_func_t)(void);

extern recomp_func_t recomp_lookup_kernel(uint32_t xbox_va);
extern ptrdiff_t g_xbox_mem_offset;

recomp_func_t recomp_lookup(uint32_t xbox_va);
recomp_func_t recomp_lookup(uint32_t xbox_va) { (void)xbox_va; return NULL; }
recomp_func_t recomp_lookup_manual(uint32_t xbox_va);
recomp_func_t recomp_lookup_manual(uint32_t xbox_va) { (void)xbox_va; return NULL; }

#define FILE_BYTES 3000u               /* a sector and a part of one */
#define PENDING    0x00000103u
#define END_OF_FILE 0xC0000011u

enum {
    THUNK_VA = 0x10000, STACK_VA = 0x20000, NAME_VA = 0x30000, ANSI_VA = 0x30100,
    OA_VA = 0x30200, IOSB_VA = 0x30300, HANDLE_VA = 0x30400, EVENT_VA = 0x30408,
    OFFSET_VA = 0x30420, TIMEOUT_VA = 0x30430, INFO_VA = 0x30440, BUF_VA = 0x31000,
};

enum { S_CREATE, S_READ, S_WAIT, S_EVENT, S_CLOSE, S_QUERY, S_COUNT };
static const uint32_t ordinals[S_COUNT] = {
    190, /* NtCreateFile */
    219, /* NtReadFile */
    233, /* NtWaitForSingleObject */
    189, /* NtCreateEvent */
    187, /* NtClose */
    211, /* NtQueryInformationFile */
};

static uint8_t *mem;
static int failures;

static void call(int slot, const uint32_t *args, int n)
{
    int i;

    g_esp = STACK_VA - 4u * (uint32_t)n;
    for (i = 0; i < n; i++)
        *(uint32_t *)(mem + g_esp + 4u * (uint32_t)i) = args[i];
    g_esp -= 4;
    *(uint32_t *)(mem + g_esp) = 0xBEEF0000u | (uint32_t)slot;
    g_eax = 0xDEADBEEFu;
    recomp_lookup_kernel(*(uint32_t *)(mem + THUNK_VA + 4 * slot))();
}

static uint32_t open_file(uint32_t options)
{
    const char *path = "\\Device\\CdRom0\\read.bin";
    uint32_t args[9] = { HANDLE_VA, 0x80100000u, OA_VA, IOSB_VA, 0, 0, 1 /* share read */,
                         1 /* FILE_OPEN */, options };

    strcpy((char *)mem + NAME_VA, path);
    *(uint16_t *)(mem + ANSI_VA)     = (uint16_t)strlen(path);
    *(uint16_t *)(mem + ANSI_VA + 2) = (uint16_t)strlen(path) + 1;
    *(uint32_t *)(mem + ANSI_VA + 4) = NAME_VA;
    *(uint32_t *)(mem + OA_VA)     = 0;
    *(uint32_t *)(mem + OA_VA + 4) = ANSI_VA;
    *(uint32_t *)(mem + OA_VA + 8) = 0x40;
    call(S_CREATE, args, 9);
    return g_eax == 0 ? *(uint32_t *)(mem + HANDLE_VA) : 0;
}

static uint32_t wait0(uint32_t h)
{
    uint32_t args[3] = { h, 0, TIMEOUT_VA };
    call(S_WAIT, args, 3);
    return g_eax;
}

static void check(int ok, const char *what, uint32_t got)
{
    printf("  %-66s %s", what, ok ? "PASS" : "FAIL");
    if (!ok) { printf(" -- 0x%08X", got); failures++; }
    putchar('\n');
}

/* Read `want` bytes at `offset`; the answer, the status block and the event. */
static void read_at(uint32_t file, uint32_t offset, uint32_t want, uint32_t answer,
                    uint32_t status, uint32_t bytes, const char *what)
{
    uint32_t evargs[4] = { EVENT_VA, 0, 0, 0 }, ev, eax;

    printf("%s\n", what);
    call(S_EVENT, evargs, 4);
    ev = *(uint32_t *)(mem + EVENT_VA);
    memset(mem + BUF_VA, 0, 8192);
    /* XAPI's ReadFile marks its OVERLAPPED pending before the call. */
    *(uint32_t *)(mem + IOSB_VA) = PENDING;
    *(uint32_t *)(mem + IOSB_VA + 4) = 0;
    *(int64_t *)(mem + OFFSET_VA) = offset;
    {
        uint32_t args[8] = { file, ev, 0, 0, IOSB_VA, BUF_VA, want, OFFSET_VA };
        call(S_READ, args, 8);
    }
    eax = g_eax;
    check(eax == answer, "the answer", eax);
    check(*(uint32_t *)(mem + IOSB_VA) == status, "the status block's status",
          *(uint32_t *)(mem + IOSB_VA));
    check(*(uint32_t *)(mem + IOSB_VA + 4) == bytes, "the status block's byte count",
          *(uint32_t *)(mem + IOSB_VA + 4));
    check(wait0(ev) == 0, "the event is set", g_eax);
    if (bytes) {
        check(wait0(file) == 0, "a wait on the file ends", g_eax);
        check(mem[BUF_VA] == (uint8_t)(offset % 251)
              && mem[BUF_VA + bytes - 1] == (uint8_t)((offset + bytes - 1) % 251),
              "the bytes", mem[BUF_VA]);
    }
    call(S_CLOSE, &ev, 1);
}

static void position_is(uint32_t file, uint32_t want, const char *what)
{
    uint32_t args[5] = { file, IOSB_VA, INFO_VA, 8, 14 /* FilePositionInformation */ };

    *(int64_t *)(mem + INFO_VA) = -1;
    call(S_QUERY, args, 5);
    check(g_eax == 0 && *(int64_t *)(mem + INFO_VA) == want, what, *(uint32_t *)(mem + INFO_VA));
}

int main(void)
{
    char dir[MAX_PATH], file[MAX_PATH];
    const char *mode = getenv("RECOMP_ASYNC_IO");
    int off = mode && !strcmp(mode, "0"), all = mode && !off;
    uint32_t h, i, raw = off ? 0 : PENDING;
    FILE *f;

    setvbuf(stdout, NULL, _IONBF, 0);
    mem = VirtualAlloc(NULL, 16 * 1024 * 1024, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!mem) {
        printf("guest memory stand-in not allocated\n");
        return 1;
    }
    g_xbox_mem_offset = (ptrdiff_t)mem;

    GetTempPathA(sizeof dir, dir);
    snprintf(dir + strlen(dir), sizeof dir - strlen(dir), "xr_async_read_%lu",
             (unsigned long)GetCurrentProcessId());
    CreateDirectoryA(dir, NULL);
    snprintf(file, sizeof file, "%s/read.bin", dir);
    f = fopen(file, "wb");
    if (!f) {
        printf("cannot create %s\n", file);
        return 1;
    }
    for (i = 0; i < FILE_BYTES; i++)
        fputc((int)(i % 251), f);
    fclose(f);

    for (i = 0; i < S_COUNT; i++)
        *(uint32_t *)(mem + THUNK_VA + 4 * i) = 0x80000000u | ordinals[i];
    memset(mem + TIMEOUT_VA, 0, 8);
    xbox_kernel_set_thunk_address(THUNK_VA, S_COUNT);
    xbox_kernel_init();
    xbox_path_init(dir, dir);
    xbox_kernel_bridge_init();

    h = open_file(0x48);               /* NO_INTERMEDIATE_BUFFERING | NON_DIRECTORY_FILE */
    check(h != 0, "open: asynchronous, not buffered", g_eax);
    read_at(h, 0, 2048, raw, 0, 2048, "asynchronous, not buffered: a whole sector");
    read_at(h, 2048, 2048, raw, 0, FILE_BYTES - 2048, "asynchronous, not buffered: the file ends in it");
    read_at(h, 4096, 2048, END_OF_FILE, off ? END_OF_FILE : PENDING, 0, "asynchronous, not buffered: past the end");
    position_is(h, off ? 4096 : 0, "its position has not moved (RECOMP_ASYNC_IO=0: it has)");
    call(S_CLOSE, &h, 1);

    h = open_file(0x40);
    check(h != 0, "open: asynchronous, buffered", g_eax);
    read_at(h, 2048, 2048, all ? PENDING : 0, 0, FILE_BYTES - 2048, "asynchronous, buffered");
    position_is(h, off ? FILE_BYTES : 0, "its position has not moved (RECOMP_ASYNC_IO=0: it has)");
    call(S_CLOSE, &h, 1);

    h = open_file(0x68);               /* and SYNCHRONOUS_IO_NONALERT */
    check(h != 0, "open: synchronous, not buffered", g_eax);
    read_at(h, 2048, 2048, 0, 0, FILE_BYTES - 2048, "synchronous, not buffered");
    position_is(h, FILE_BYTES, "its position is after the bytes read");
    call(S_CLOSE, &h, 1);

    DeleteFileA(file);
    RemoveDirectoryA(dir);
    printf("\n%d failure(s)\n", failures);
    return failures ? 1 : 0;
}
