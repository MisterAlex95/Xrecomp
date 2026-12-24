/* What the Vulkan back end keeps on disk from one run to the next, in the title's shader directory
 * (nv2a_shader_dir.h): a list of records it reads back in order at the start, and the driver's pipeline cache. */
#ifndef XBOXRECOMP_NV2A_VK_STORE_H
#define XBOXRECOMP_NV2A_VK_STORE_H

#include "nv2a_vk_dev.h"

/* Opens the list and hands over its records. `kind`: what the records are, a list of another kind starts over. A broken
 * end (a run killed while it wrote) is cut off. 0: nothing is kept (no save directory, RECOMP_GPU_SHADER_CACHE=0). */
int nv_vk_store_open(uint64_t kind, void (*record)(uint32_t type, const uint8_t *p, size_t n));
/* Adds a record: a then b. Any thread, one at a time. */
void nv_vk_store_put(uint32_t type, const void *a, size_t na, const void *b, size_t nb);

/* The driver's pipeline cache from the last run, for this very driver, into vk.cache (at the start). */
void nv_vk_store_cache_load(void);
/* vk.cache to disk. */
void nv_vk_store_cache_save(void);
void nv_vk_store_close(void);

#endif
