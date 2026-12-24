/* See host_vk_maker.h. */
#include "host_vk_maker.h"
#include "host_vk_glsl.h"
#include "host_vk_store.h"
#include "platform/host_hash.h"
#include "platform/host_shader_progress.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* Tables, open addressing; what is in one stays in place until all of it goes (drop). Powers of two. */
#define MAX_CODE 4096
#define MAX_PIPES 4096

/* A shader by its text. The renderer puts it there; then the maker (the worker, or the renderer without one) has it. */
typedef struct {
    uint64_t hash;                      /* 0: empty */
    int fragment;
    char *text;                         /* until it is compiled */
    uint32_t *spv;                      /* from disk, until it is a module */
    size_t bytes;
    VkShaderModule mod;
    int state;                          /* 0 to do, 1 mod is there, -1 it cannot be made */
} Code;
static Code *s_code;
static uint32_t s_ncode;

enum { P_EMPTY, P_QUEUED, P_MAKING, P_READY, P_FAILED, P_FAILED_VS };
typedef struct {
    uint32_t fs, vs;                    /* in s_code */
    VkPipeline p;
    int state;                          /* P_*; atomic, the maker publishes the last three */
    int next[2];                        /* in the queues it is in */
    int known;                          /* the list on disk has it */
} Pipe;
static Pipe *s_pipe;
static uint8_t *s_key;                  /* s_pipe's keys */
static uint32_t s_npipe;
static const HostVkMaking *s_m;

static void *key_of(uint32_t i) { return s_key + (size_t)i * s_m->key_bytes; }

/* The worker and what it has to do: LIVE, for a batch that waits, goes before AHEAD, the last run's pipelines. */
enum { LIVE, AHEAD };
static pthread_t s_worker;
static pthread_mutex_t s_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_cv = PTHREAD_COND_INITIALIZER, s_idle = PTHREAD_COND_INITIALIZER;
static struct { int head, tail; } s_queue[2];
static int s_worker_on, s_quit, s_busy, s_save;

static int s_store;                     /* 0 not opened, 1 open, -1 nothing is kept */
static uint32_t s_unsaved, s_frames;    /* pipelines the driver's cache has and the disk has not; flips since */
static uint32_t s_wait_max_us, s_wait_left_us;
static HostVkMakerStats s_st;

enum { REC_FRAGMENT = 1, REC_VERTEX = 2, REC_PIPE = 3 };

static uint64_t now_us(void)
{
    struct timespec t;

    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u;
}

static VkShaderModule module(const uint32_t *code, size_t bytes)
{
    VkShaderModuleCreateInfo ci = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, NULL, 0, bytes, code };
    VkShaderModule m = VK_NULL_HANDLE;

    return vk.CreateShaderModule(vk.device, &ci, NULL, &m) == VK_SUCCESS ? m : VK_NULL_HANDLE;
}

/* ---- making (the worker, or the executor without one) -------------------- */

static int code_make(Code *c)
{
    char log[1024] = "";

    if (c->state)
        return c->state > 0;
    if (!c->spv) {
        c->spv = host_vk_glsl(c->text, c->fragment, &c->bytes, log, sizeof log);
        __atomic_add_fetch(&s_st.compiled, 1, __ATOMIC_RELAXED);
        if (c->spv)
            host_vk_store_put(c->fragment ? REC_FRAGMENT : REC_VERTEX, &c->hash, sizeof c->hash, c->spv, c->bytes);
    } else {
        __atomic_add_fetch(&s_st.loaded, 1, __ATOMIC_RELAXED);
    }
    if (c->spv)
        c->mod = module(c->spv, c->bytes);
    if (!c->mod)
        fprintf(stderr, "  [GPUVK] a %s shader does not compile: %s\n", c->fragment ? "fragment" : "vertex",
                c->spv ? "the driver refuses it" : log);
    free(c->text);
    free(c->spv);
    c->text = NULL;
    c->spv = NULL;
    c->state = c->mod ? 1 : -1;
    return c->mod != VK_NULL_HANDLE;
}

static void pipe_make(uint32_t i)
{
    Pipe *e = &s_pipe[i];
    int state = P_READY;

    if (e->vs != HOST_VK_NO_CODE && !code_make(&s_code[e->vs]))
        state = P_FAILED_VS;
    else if (!code_make(&s_code[e->fs])
             || !(e->p = s_m->make(key_of(i), e->vs != HOST_VK_NO_CODE ? s_code[e->vs].mod : VK_NULL_HANDLE,
                                   s_code[e->fs].mod)))
        state = P_FAILED;
    if (state == P_READY && !e->known)
        host_vk_store_put(REC_PIPE, key_of(i), s_m->key_bytes, NULL, 0);
    __atomic_store_n(&e->state, state, __ATOMIC_RELEASE);
}

/* ---- the worker ---------------------------------------------------------- */

static void queue_put(int q, uint32_t i)        /* s_mu held */
{
    s_pipe[i].next[q] = -1;
    if (s_queue[q].tail >= 0)
        s_pipe[s_queue[q].tail].next[q] = (int)i;
    else
        s_queue[q].head = (int)i;
    s_queue[q].tail = (int)i;
}

static int queue_take(int q)
{
    int i = s_queue[q].head;

    if (i >= 0 && (s_queue[q].head = s_pipe[i].next[q]) < 0)
        s_queue[q].tail = -1;
    return i;
}

static void *worker(void *arg)
{
    (void)arg;
    if (s_m->thread)
        s_m->thread(1);
    pthread_mutex_lock(&s_mu);
    for (;;) {
        int ahead = s_queue[LIVE].head < 0, i = queue_take(ahead ? AHEAD : LIVE), todo;
        if (i < 0 && !s_save) {
            s_busy = 0;
            pthread_cond_broadcast(&s_idle);
            if (s_quit)
                break;
            pthread_cond_wait(&s_cv, &s_mu);
            continue;
        }
        s_busy = 1;
        if (i < 0) {
            s_save = 0;
            pthread_mutex_unlock(&s_mu);
            host_vk_store_cache_save();
        } else {
            todo = s_pipe[i].state == P_QUEUED;         /* a batch may have asked for one that was AHEAD */
            if (todo)
                __atomic_store_n(&s_pipe[i].state, P_MAKING, __ATOMIC_RELAXED);
            pthread_mutex_unlock(&s_mu);
            if (todo)
                pipe_make((uint32_t)i);
            if (todo)
                __atomic_add_fetch(ahead ? &s_st.ahead : &s_st.made, 1, __ATOMIC_RELAXED);
            if (ahead)
                host_shader_progress_done(1);
        }
        pthread_mutex_lock(&s_mu);
    }
    pthread_mutex_unlock(&s_mu);
    if (s_m->thread)
        s_m->thread(0);
    return NULL;
}

/* Nothing queued and nothing in the making, for as long as the caller queues nothing. */
static void quiet(void)
{
    int i;

    if (!s_worker_on)
        return;
    pthread_mutex_lock(&s_mu);
    while (queue_take(LIVE) >= 0)
        ;
    while ((i = queue_take(AHEAD)) >= 0)
        host_shader_progress_done(1);
    while (s_busy)
        pthread_cond_wait(&s_idle, &s_mu);
    pthread_mutex_unlock(&s_mu);
}

/* ---- the tables ---------------------------------------------------------- */

/* All of them start over. What the GPU still uses is freed once it is done. */
void host_vk_maker_drop(void)
{
    uint32_t i;

    quiet();
    for (i = 0; s_pipe && i < MAX_PIPES; i++)
        if (s_pipe[i].p)
            host_vk_pipeline_free(s_pipe[i].p);
    for (i = 0; s_code && i < MAX_CODE; i++) {
        if (s_code[i].mod)
            vk.DestroyShaderModule(vk.device, s_code[i].mod, NULL);     /* a pipeline does not need it any more */
        free(s_code[i].text);
        free(s_code[i].spv);
    }
    if (s_pipe) memset(s_pipe, 0, MAX_PIPES * sizeof *s_pipe);
    if (s_code) memset(s_code, 0, MAX_CODE * sizeof *s_code);
    s_npipe = s_ncode = 0;
}

int host_vk_maker_full(void) { return s_ncode >= MAX_CODE / 4 * 3 || s_npipe >= MAX_PIPES / 4 * 3; }

/* Where the code of this hash is, or goes. */
static uint32_t code_at(uint64_t h)
{
    uint32_t at = (uint32_t)(h ^ h >> 32) & (MAX_CODE - 1);

    while (s_code[at].hash && s_code[at].hash != h)
        at = (at + 1) & (MAX_CODE - 1);
    return at;
}

uint32_t host_vk_code(const char *text, int fragment)
{
    uint64_t h = (host_hash4((const uint8_t *)text, strlen(text)) & ~1ull) | 2u | (uint64_t)!!fragment;
    uint32_t at = code_at(h);

    if (!s_code[at].hash) {
        s_code[at].fragment = !!fragment;
        s_code[at].text = strdup(text);
        s_code[at].state = s_code[at].text ? 0 : -1;
        s_code[at].hash = h;
        s_ncode++;
    }
    return at;
}

/* Where the pipeline of this key is, or goes. */
static uint32_t pipe_at(const void *k)
{
    uint64_t h = host_hash4((const uint8_t *)k, s_m->key_bytes);
    uint32_t at = (uint32_t)(h ^ h >> 32) & (MAX_PIPES - 1);

    while (__atomic_load_n(&s_pipe[at].state, __ATOMIC_RELAXED) != P_EMPTY
           && memcmp(key_of(at), k, s_m->key_bytes) != 0)
        at = (at + 1) & (MAX_PIPES - 1);
    return at;
}

/* ---- what the title keeps on disk ---------------------------------------- */

static void record(uint32_t type, const uint8_t *p, size_t n)
{
    if (type == REC_PIPE && n == s_m->key_bytes && s_npipe < MAX_PIPES / 2) {
        HostVkKey k;
        uint32_t at, fs, vs;
        memcpy(&k, p, sizeof k);
        fs = code_at(k.fs);
        vs = k.vs ? code_at(k.vs) : HOST_VK_NO_CODE;
        at = pipe_at(p);
        if (s_pipe[at].state != P_EMPTY || !s_code[fs].hash || (k.vs && !s_code[vs].hash))
            return;
        memcpy(key_of(at), p, n);
        if (!s_m->valid(key_of(at)))
            return;
        s_pipe[at].fs = fs;
        s_pipe[at].vs = vs;
        s_pipe[at].known = 1;
        s_pipe[at].state = P_QUEUED;
        s_npipe++;
        if (s_worker_on) {
            queue_put(AHEAD, at);       /* the worker is not told yet */
            host_shader_progress_expect(1);
        }
    } else if ((type == REC_FRAGMENT || type == REC_VERTEX) && n > sizeof(uint64_t) && n % 4 == 0
               && s_ncode < MAX_CODE / 2) {
        uint64_t h;
        uint32_t at;
        memcpy(&h, p, sizeof h);
        at = code_at(h);
        if (!h || s_code[at].hash || !(s_code[at].spv = (uint32_t *)malloc(n - sizeof h)))
            return;
        s_code[at].bytes = n - sizeof h;
        memcpy(s_code[at].spv, p + sizeof h, s_code[at].bytes);
        s_code[at].fragment = type == REC_FRAGMENT;
        s_code[at].hash = h;
        s_ncode++;
    }
}

/* The first time something is drawn: the title is in memory then, and its directory known. */
void host_vk_maker_open(void)
{
    char dir[900];

    if (s_store)
        return;
    host_shader_progress_reset();
    pthread_mutex_lock(&s_mu);
    s_store = s_m->dir(dir, sizeof dir)
              && host_vk_store_open(dir, (uint64_t)s_m->version << 32 | s_m->key_bytes, record) ? 1 : -1;
    if (s_store > 0)
        host_vk_store_cache_load();
    pthread_cond_signal(&s_cv);
    pthread_mutex_unlock(&s_mu);
    if (s_store > 0)
        fprintf(stderr, "  [GPUVK] %u shaders and %u pipelines from the last runs\n", s_ncode, s_npipe);
}

void host_vk_maker_frame(void)
{
    uint32_t made = __atomic_load_n(&s_st.ahead, __ATOMIC_RELAXED) + __atomic_load_n(&s_st.made, __ATOMIC_RELAXED);

    host_vk_maker_open();
    s_wait_left_us = s_wait_max_us * 2u;
    /* A title is ended by killing it: the driver's cache is written while it runs, when it has something new. */
    if (++s_frames >= 600 && made != s_unsaved && s_store > 0 && s_worker_on) {
        s_frames = 0;
        s_unsaved = made;
        pthread_mutex_lock(&s_mu);
        s_save = 1;
        pthread_cond_signal(&s_cv);
        pthread_mutex_unlock(&s_mu);
    }
}

/* ---- the renderer's side ------------------------------------------------- */

int host_vk_maker_start(const HostVkMaking *m)
{
    const char *async = getenv("RECOMP_GPU_ASYNC_SHADERS"), *wait = getenv("RECOMP_GPU_SHADER_WAIT_MS");
    double ms = wait && *wait ? atof(wait) : 4.0;

    s_m = m;
    s_wait_max_us = ms <= 0 ? 0 : ms >= 600000.0 ? 600000000u : (uint32_t)(ms * 1000.0);
    s_wait_left_us = s_wait_max_us * 2u;
    memset(&s_st, 0, sizeof s_st);
    s_store = 0;
    s_unsaved = s_frames = 0;
    s_code = (Code *)calloc(MAX_CODE, sizeof *s_code);
    s_pipe = (Pipe *)calloc(MAX_PIPES, sizeof *s_pipe);
    s_key = (uint8_t *)calloc(MAX_PIPES, m->key_bytes);
    if (!s_code || !s_pipe || !s_key)
        return 0;
    s_queue[0].head = s_queue[0].tail = s_queue[1].head = s_queue[1].tail = -1;
    s_quit = s_busy = s_save = 0;
    s_worker_on = !(async && strcmp(async, "0") == 0) && pthread_create(&s_worker, NULL, worker, NULL) == 0;
    return 1;
}

void host_vk_maker_stop(void)
{
    quiet();
    if (s_worker_on) {
        pthread_mutex_lock(&s_mu);
        s_quit = 1;
        pthread_cond_signal(&s_cv);
        pthread_mutex_unlock(&s_mu);
        pthread_join(s_worker, NULL);
        s_worker_on = 0;
    }
    if (s_store > 0 && !host_vk_dead() && s_st.made + s_st.ahead != s_unsaved)
        host_vk_store_cache_save();
    host_vk_store_close();
    s_store = 0;
    host_vk_maker_drop();
    free(s_code);
    free(s_pipe);
    free(s_key);
    s_code = NULL;
    s_pipe = NULL;
    s_key = NULL;
}

/* Is it made, now or within the batch's and the frame's waiting time? */
static int wait_for(Pipe *e)
{
    uint64_t t0 = now_us(), spent = 0;
    uint32_t budget = s_wait_max_us < s_wait_left_us ? s_wait_max_us : s_wait_left_us;

    while (budget && __atomic_load_n(&e->state, __ATOMIC_ACQUIRE) < P_READY) {
        struct timespec nap = { 0, 100000 };
        if ((spent = now_us() - t0) >= budget)
            break;
        nanosleep(&nap, NULL);
    }
    s_wait_left_us = spent < s_wait_left_us ? s_wait_left_us - (uint32_t)spent : 0;
    s_st.waited_us += (uint32_t)spent;
    return __atomic_load_n(&e->state, __ATOMIC_ACQUIRE) >= P_READY;
}

int host_vk_pipe(void *key, uint32_t fs, uint32_t vs, VkPipeline *p)
{
    HostVkKey k = { s_code[fs].hash, vs != HOST_VK_NO_CODE ? s_code[vs].hash : 0 };
    uint32_t at;
    Pipe *e;
    int state;

    memcpy(key, &k, sizeof k);
    at = pipe_at(key);
    e = &s_pipe[at];
    state = __atomic_load_n(&e->state, __ATOMIC_ACQUIRE);
    if (state < P_READY) {
        int fresh = state == P_EMPTY;
        if (fresh) {
            memcpy(key_of(at), key, s_m->key_bytes);
            e->fs = fs;
            e->vs = vs;
            s_npipe++;
            host_shader_progress_live();        /* the badge: "COMPILING... (n)" */
        }
        if (s_worker_on) {
            /* One that is AHEAD in the queue comes first now, once: it stays in both, and is made once. */
            pthread_mutex_lock(&s_mu);
            if (fresh || (__atomic_load_n(&e->state, __ATOMIC_RELAXED) == P_QUEUED && e->known == 1)) {
                __atomic_store_n(&e->state, P_QUEUED, __ATOMIC_RELAXED);
                e->known *= 2;
                queue_put(LIVE, at);
                pthread_cond_signal(&s_cv);
            }
            pthread_mutex_unlock(&s_mu);
            if (!wait_for(e))
                return HOST_VK_LATER;
        } else {
            pipe_make(at);
            s_st.made++;
        }
        state = e->state;
    }
    *p = e->p;
    return state == P_READY ? HOST_VK_READY : state == P_FAILED_VS ? HOST_VK_NO_VS : HOST_VK_NEVER;
}

HostVkMakerStats host_vk_maker_stats(void)
{
    HostVkMakerStats r;

    r.compiled = __atomic_load_n(&s_st.compiled, __ATOMIC_RELAXED);
    r.loaded = __atomic_load_n(&s_st.loaded, __ATOMIC_RELAXED);
    r.made = __atomic_load_n(&s_st.made, __ATOMIC_RELAXED);
    r.ahead = __atomic_load_n(&s_st.ahead, __ATOMIC_RELAXED);
    r.waited_us = s_st.waited_us;       /* the caller's thread writes it */
    return r;
}
