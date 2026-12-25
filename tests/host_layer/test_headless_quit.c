/* host_window_pump_headless never drops a quit pushed from another thread while it empties the queue (the hang of
 * gc_resume, XBA-368: the runtimes looked for SDL_QUIT, then flushed the queue, and a quit pushed in between was lost).
 * One thread pushes quits one at a time, among other events; each must be seen before the next. No display. */
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include <SDL.h>

#include "host_window.h"

#define QUITS 20000

static atomic_int seen, done;

static double now_s(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + 1e-9 * (double)t.tv_nsec;
}

static void *pusher(void *arg)
{
    int *lost = arg;
    for (int i = 0; i < QUITS && !*lost; i++) {
        SDL_Event other = {.type = SDL_USEREVENT}, quit = {.type = SDL_QUIT};
        SDL_PushEvent(&other);
        if (SDL_PushEvent(&quit) != 1) {
            printf("FAIL quit %d not pushed: %s\n", i, SDL_GetError());
            *lost = 1;
            break;
        }
        for (double end = now_s() + 10; atomic_load(&seen) <= i;) {
            if (now_s() > end) {
                printf("FAIL quit %d was dropped\n", i);
                *lost = 1;
                break;
            }
        }
    }
    atomic_store(&done, 1);
    return NULL;
}

int main(void)
{
    int lost = 0;
    pthread_t th;

    setenv("SDL_VIDEODRIVER", "dummy", 1);
    if (SDL_Init(SDL_INIT_EVENTS) != 0) {
        printf("FAIL SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    if (pthread_create(&th, NULL, pusher, &lost) != 0)
        return 1;
    while (!atomic_load(&done))
        if (!host_window_pump_headless())
            atomic_fetch_add(&seen, 1);
    pthread_join(th, NULL);
    SDL_Quit();
    if (!lost)
        printf("headless_quit: %d quits seen\n", atomic_load(&seen));
    return lost;
}
