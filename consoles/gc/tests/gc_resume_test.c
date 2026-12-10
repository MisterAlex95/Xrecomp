/* gc_resume_test -- the automatic slot waits for the first picture (XRECOMP-13), through gc_runtime headless on two
 * synthetic DOLs (no corpus):
 * - dark: a loop that never sets a framebuffer in the video interface. A numbered slot saves; the automatic slot is
 *   refused (RECOMP_STATE_EREFUSED), from the menu and when the window closes: no auto.st. An auto.st holding that
 *   picture-less start, resumed, is removed when the player leaves still without a picture (the next start is a cold
 *   boot); one that was not resumed is left alone.
 * - lit: the same loop after it writes the VI's top field address, line width and active lines: the automatic slot
 *   saves, from the menu and when the window closes, and resumes at the next start. */
#define _GNU_SOURCE
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <SDL.h>

#include "gc_runtime.h"
#include "recomp_states.h"

static int failures;

#define CHECK(cond)                                                                                                   \
    do {                                                                                                              \
        if (!(cond)) {                                                                                                \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                                    \
            failures++;                                                                                               \
        }                                                                                                             \
    } while (0)

static void be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

/* A DOL with one text section at 0x80003100. lit: first the VI's TFBL (0xCC00201C: an XFB at 0x00100000, its
 * address >> 5 with bit 28), picture configuration (0xCC002048: 40 words of 16 pixels, stride 40) and vertical timing
 * (0xCC002000: 240 active lines). Then a loop counting in r3, stored at 0x80004000. */
static int write_dol(const char *path, int lit)
{
    static uint8_t dol[0x100 + 128];
    memset(dol, 0, sizeof dol);
    static const uint32_t vi[] = {
        0x3CA0CC00u, /* lis r5, 0xCC00 */
        0x38C01000u, /* li r6, 0x1000      TFBL high: bit 28, address bits */
        0xB0C5201Cu, /* sth r6, 0x201C(r5) */
        0x38C00000u, /* li r6, 0 */
        0x60C68000u, /* ori r6, r6, 0x8000  TFBL low: 0x00100000 >> 5 */
        0xB0C5201Eu, /* sth r6, 0x201E(r5) */
        0x38C02828u, /* li r6, 0x2828      picture configuration: wpl 40, std 40 */
        0xB0C52048u, /* sth r6, 0x2048(r5) */
        0x38C00F06u, /* li r6, 0x0F06      vertical timing: 240 active lines */
        0xB0C52000u, /* sth r6, 0x2000(r5) */
    };
    static const uint32_t loop[] = {
        0x3C808000u, /* lis r4, 0x8000 */
        0x38630001u, /* addi r3, r3, 1 */
        0x90644000u, /* stw r3, 0x4000(r4) */
        0x4BFFFFF8u, /* b -8 */
    };
    unsigned n = 0;
    if (lit)
        for (unsigned i = 0; i < sizeof vi / sizeof vi[0]; i++)
            be32(dol + 0x100 + 4 * n++, vi[i]);
    for (unsigned i = 0; i < sizeof loop / sizeof loop[0]; i++)
        be32(dol + 0x100 + 4 * n++, loop[i]);
    while (n % 8)
        be32(dol + 0x100 + 4 * n++, 0x60000000u); /* nop */
    be32(dol + 0x00, 0x100);       /* text 0: file offset */
    be32(dol + 0x48, 0x80003100u); /* address */
    be32(dol + 0x90, 4 * n);       /* size */
    be32(dol + 0xE0, 0x80003100u); /* entry */
    FILE *f = fopen(path, "wb");
    if (!f)
        return -1;
    size_t w = fwrite(dol, 1, 0x100 + 4 * n, f);
    return fclose(f) == 0 && w == 0x100 + 4 * n ? 0 : -1;
}

static int file_size(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 ? (int)st.st_size : -1;
}

static void *run_thread(void *arg)
{
    static int rc;
    rc = gc_runtime_run((const gc_runtime_opts *)arg);
    return &rc;
}

static void start(pthread_t *th, gc_runtime_opts *o)
{
    CHECK(pthread_create(th, NULL, run_thread, o) == 0);
    for (int i = 0; i < 500 && !recomp_states_available(); i++)
        usleep(10 * 1000);
    CHECK(recomp_states_available());
    usleep(300 * 1000); /* some fields */
}

static void quit_run(pthread_t th)
{
    SDL_Event quit;
    void *ret = NULL;
    memset(&quit, 0, sizeof quit);
    quit.type = SDL_QUIT;
    CHECK(SDL_PushEvent(&quit) == 1);
    CHECK(pthread_join(th, &ret) == 0 && ret && *(int *)ret == 0);
    CHECK(!recomp_states_available());
}

int main(void)
{
    char dir[] = "/tmp/gc_resume_XXXXXX";
    if (!mkdtemp(dir)) {
        printf("FAIL no temp dir\n");
        return 1;
    }
    setenv("SDL_VIDEODRIVER", "dummy", 1);
    setenv("SDL_AUDIODRIVER", "dummy", 1);
    setenv("RECOMP_STATE_RESUME", "1", 1);
    setenv("RECOMP_REWIND", "0", 1);
    char dark[300], lit[300], autost[400], slot1[400], cmd[1000];
    snprintf(dark, sizeof dark, "%s/dark.dol", dir);
    snprintf(lit, sizeof lit, "%s/lit.dol", dir);
    CHECK(write_dol(dark, 0) == 0 && write_dol(lit, 1) == 0);

    gc_runtime_opts o;
    pthread_t th;
    recomp_state_event ev0, ev;

    /* dark: no picture, no automatic slot */
    gc_runtime_opts_init(&o);
    o.dol = dark;
    o.title_key = "DARK-00000001";
    o.save_dir = dir;
    o.headless = 1;
    snprintf(autost, sizeof autost, "%s/gc-DARK-00000001/auto.st", dir);
    snprintf(slot1, sizeof slot1, "%s/gc-DARK-00000001/state1.st", dir);
    start(&th, &o);
    CHECK(recomp_states_save(1) == RECOMP_STATE_OK);
    CHECK(recomp_states_save(RECOMP_STATE_AUTO) == RECOMP_STATE_EREFUSED);
    quit_run(th);
    CHECK(file_size(slot1) > 0);
    CHECK(file_size(autost) < 0);

    /* an auto.st of that start (slot 1's copy), resumed: gone once the player leaves still in the dark */
    snprintf(cmd, sizeof cmd, "cp '%s' '%s'", slot1, autost);
    CHECK(system(cmd) == 0);
    recomp_states_last_event(&ev0);
    start(&th, &o);
    recomp_states_last_event(&ev);
    CHECK(ev.seq != ev0.seq && ev.kind == RECOMP_STATE_EV_RESUMED && ev.rc == RECOMP_STATE_OK);
    quit_run(th);
    CHECK(file_size(autost) < 0);

    /* not resumed (Resume off): an auto.st there is left alone */
    CHECK(system(cmd) == 0);
    unsetenv("RECOMP_STATE_RESUME");
    start(&th, &o);
    CHECK(recomp_states_save(RECOMP_STATE_AUTO) == RECOMP_STATE_EREFUSED);
    quit_run(th);
    CHECK(file_size(autost) > 0);
    setenv("RECOMP_STATE_RESUME", "1", 1);

    /* lit: the automatic slot saves, and resumes */
    gc_runtime_opts_init(&o);
    o.dol = lit;
    o.title_key = "LITE-00000002";
    o.save_dir = dir;
    o.headless = 1;
    snprintf(autost, sizeof autost, "%s/gc-LITE-00000002/auto.st", dir);
    start(&th, &o);
    CHECK(recomp_states_save(RECOMP_STATE_AUTO) == RECOMP_STATE_OK);
    CHECK(remove(autost) == 0);
    quit_run(th);
    CHECK(file_size(autost) > 0);
    recomp_states_last_event(&ev0);
    start(&th, &o);
    recomp_states_last_event(&ev);
    CHECK(ev.seq != ev0.seq && ev.kind == RECOMP_STATE_EV_RESUMED && ev.rc == RECOMP_STATE_OK);
    quit_run(th);
    CHECK(file_size(autost) > 0);

    snprintf(cmd, sizeof cmd, "rm -rf '%s'", dir);
    if (system(cmd) != 0)
        printf("note: %s left behind\n", dir);
    if (failures) {
        printf("%d failure(s)\n", failures);
        return 1;
    }
    printf("gc_resume: all passed\n");
    return 0;
}
