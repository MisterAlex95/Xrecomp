/* Shaders and pipelines for a console's Vulkan renderer: compiled from GLSL and made on a thread of their own, kept on
 * disk (host_vk_store.h) and made ahead at the title's next start. The console says what a pipeline is: a key of its
 * own, and the function that makes one from it.
 *
 * One maker per process, over host_vk_dev.h's device. Everything here is called on the renderer's thread; only
 * HostVkMaking's `make` runs on the worker. */
#ifndef XRECOMP_HOST_VK_MAKER_H
#define XRECOMP_HOST_VK_MAKER_H

#include "host_vk_dev.h"

/* What a pipeline key starts with, filled by host_vk_pipe: its shaders by their text, the same from one run to the
 * next. vs 0: a vertex shader of the console's own, which `make` knows. */
typedef struct { uint64_t fs, vs; } HostVkKey;

typedef struct {
    uint32_t version;                   /* of what is kept: other GLSL rules or another meaning of the key, one more */
    size_t key_bytes;                   /* HostVkKey and the console's state, without holes or cleared to 0 first */
    /* The worker's thread, or the caller's without one: into vk.cache. NULL handle: it cannot be made. */
    VkPipeline (*make)(const void *key, VkShaderModule vs, VkShaderModule fs);
    int (*valid)(const void *key);      /* a key read from disk may be given to `make` */
    int (*dir)(char *out, size_t n);    /* the title's directory, asked for at the first draw; 0: nothing is kept */
    void (*thread)(int starts);         /* the worker's first call (1) and last (0), or NULL */
} HostVkMaking;

/* RECOMP_GPU_ASYNC_SHADERS=0: no worker. RECOMP_GPU_SHADER_WAIT_MS: how long a batch waits. *m stays. 0: no memory. */
int host_vk_maker_start(const HostVkMaking *m);
void host_vk_maker_stop(void);          /* with the device idle */
/* Before a frame's first lookup, once the title is in memory: opens what it keeps on disk, the first time. */
void host_vk_maker_open(void);
/* At the flip: a new frame's waiting time, and the driver's cache written now and then. */
void host_vk_maker_frame(void);

/* The tables are getting full: host_vk_maker_drop, and every number host_vk_code gave is void. Not between a batch's
 * host_vk_code and its host_vk_pipe. */
int host_vk_maker_full(void);
void host_vk_maker_drop(void);

/* A shader by its text (GLSL for Vulkan 1.1), compiled when a pipeline needs it. "" never compiles. */
#define HOST_VK_NO_CODE 0xFFFFFFFFu
uint32_t host_vk_code(const char *text, int fragment);

/* The pipeline of `key` with these shaders (vs HOST_VK_NO_CODE: the console's own). One that is not there is waited for
 * a few milliseconds at most: LATER, and the batch is left out. NEVER: its fragment shader or the pipeline cannot be
 * made; NO_VS: its vertex shader cannot. */
enum { HOST_VK_READY, HOST_VK_LATER, HOST_VK_NEVER, HOST_VK_NO_VS };
int host_vk_pipe(void *key, uint32_t fs, uint32_t vs, VkPipeline *p);

/* Since the start: shaders compiled, shaders read from disk, pipelines made for a batch, pipelines made ahead from
 * the last run's list; microseconds batches waited. */
typedef struct { uint32_t compiled, loaded, made, ahead, waited_us; } HostVkMakerStats;
HostVkMakerStats host_vk_maker_stats(void);

#endif
