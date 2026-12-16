/* x360_resume_test WORKDIR -- the automatic slot waits for the first swapped frame (XRECOMP-15, the GameCube's
 * XRECOMP-13 rule), through x360_runtime headless on two builds of the synthetic test title (run_resume.sh makes them
 * in WORKDIR: dark.xex / dark.so, which never swaps, and lit.xex / lit.so, make_hello.py --swap; both linger):
 * - dark: a numbered slot saves; the automatic slot is refused (RECOMP_STATE_EREFUSED), from the menu and when the
 *   window closes: no auto.st. An auto.st holding that picture-less start, resumed, is removed when the player leaves
 *   still without a frame (the next start is a cold boot); one that was not resumed is left alone.
 * - lit: once the title has swapped, the automatic slot saves, from the menu and when the window closes, resumes at
 *   the next start, and saves again from the resumed state (its swap count came with it). */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <SDL.h>

#include "recomp_states.h"
#include "x360_runtime.h"

static int failures;

#define CHECK(cond)                                                                                                   \
    do {                                                                                                              \
        if (!(cond)) {                                                                                                \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                                    \
            fflush(stdout);                                                                                           \
            failures++;                                                                                               \
        }                                                                                                             \
    } while (0)

static long file_size(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 ? (long)st.st_size : -1;
}

static void *run_thread(void *arg)
{
    static int rc;
    rc = x360_runtime_run((const x360_runtime_opts *)arg);
    return &rc;
}

static void start(pthread_t *th, x360_runtime_opts *o)
{
    CHECK(pthread_create(th, NULL, run_thread, o) == 0);
    for (int i = 0; i < 1000 && !recomp_states_available(); i++)
        usleep(10 * 1000);
    CHECK(recomp_states_available());
    usleep(500 * 1000); /* some frames: main is in its linger, past the swap of the lit title */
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

static void title(x360_runtime_opts *o, const char *work, const char *name, const char *key, char *xex, char *lib,
                  size_t n)
{
    snprintf(xex, n, "%s/%s.xex", work, name);
    snprintf(lib, n, "%s/%s.so", work, name);
    x360_runtime_opts_init(o);
    o->xex = xex;
    o->pack_lib = lib;
    o->title_key = key;
    o->save_dir = work;
    o->headless = 1;
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        fprintf(stderr, "usage: x360_resume_test WORKDIR\n");
        return 2;
    }
    const char *work = argv[1];
    setenv("SDL_VIDEODRIVER", "dummy", 1);
    setenv("SDL_AUDIODRIVER", "dummy", 1);
    setenv("RECOMP_STATE_RESUME", "1", 1);
    setenv("RECOMP_REWIND", "0", 1);
    char xex[1200], lib[1200], autost[1300], slot1[1300], cmd[3000];
    x360_runtime_opts o;
    pthread_t th;
    recomp_state_event ev0, ev;

    /* dark: no frame swapped, no automatic slot */
    title(&o, work, "dark", "X360-DA000001-00000001", xex, lib, sizeof xex);
    snprintf(autost, sizeof autost, "%s/x360-X360-DA000001-00000001/auto.st", work);
    snprintf(slot1, sizeof slot1, "%s/x360-X360-DA000001-00000001/state1.st", work);
    start(&th, &o);
    CHECK(recomp_states_save(1) == RECOMP_STATE_OK);
    CHECK(recomp_states_save(RECOMP_STATE_AUTO) == RECOMP_STATE_EREFUSED);
    quit_run(th);
    CHECK(file_size(slot1) > 0);
    CHECK(file_size(autost) < 0);

    /* an auto.st of that start (slot 1's copy), resumed: gone once the player leaves still without a frame */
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

    /* lit: the automatic slot saves once the title has swapped, and resumes */
    title(&o, work, "lit", "X360-11000002-00000002", xex, lib, sizeof xex);
    snprintf(autost, sizeof autost, "%s/x360-X360-11000002-00000002/auto.st", work);
    start(&th, &o);
    int rc = RECOMP_STATE_EREFUSED;
    for (int i = 0; i < 100 && rc == RECOMP_STATE_EREFUSED; i++) { /* the swap comes within the first frames */
        rc = recomp_states_save(RECOMP_STATE_AUTO);
        if (rc == RECOMP_STATE_EREFUSED)
            usleep(100 * 1000);
    }
    CHECK(rc == RECOMP_STATE_OK);
    CHECK(remove(autost) == 0);
    quit_run(th);
    CHECK(file_size(autost) > 0);
    recomp_states_last_event(&ev0);
    start(&th, &o);
    recomp_states_last_event(&ev);
    CHECK(ev.seq != ev0.seq && ev.kind == RECOMP_STATE_EV_RESUMED && ev.rc == RECOMP_STATE_OK);
    CHECK(remove(autost) == 0);
    quit_run(th); /* the resumed state's swap count came with it: written again when the window closes */
    CHECK(file_size(autost) > 0);

    if (failures) {
        printf("%d failure(s)\n", failures);
        return 1;
    }
    printf("x360_resume: all passed\n");
    return 0;
}
