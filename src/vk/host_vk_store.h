/* What a Vulkan renderer keeps on disk from one run to the next, in the title's directory: a list of records it reads back in order at the start, and the driver's pipeline cache. */
#ifndef XRECOMP_HOST_VK_STORE_H
#define XRECOMP_HOST_VK_STORE_H

#include "host_vk_dev.h"

/* Opens the list and hands over its records. `kind`: what the records are, a list of another kind starts over. A broken
 * end (a run killed while it wrote) is cut off. 0: nothing is kept (RECOMP_GPU_SHADER_CACHE=0, or the directory cannot be written). */
int host_vk_store_open(const char *dir, uint64_t kind, void (*record)(uint32_t type, const uint8_t *p, size_t n));
/* Adds a record: a then b. Any thread, one at a time. */
void host_vk_store_put(uint32_t type, const void *a, size_t na, const void *b, size_t nb);

/* The driver's pipeline cache from the last run, for this very driver, into vk.cache (at the start). */
void host_vk_store_cache_load(void);
/* vk.cache to disk. */
void host_vk_store_cache_save(void);
void host_vk_store_close(void);

#endif
