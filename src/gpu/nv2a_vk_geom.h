/* The title's vertices for the Vulkan back end, as they lie in guest memory (Nv2aProgramBatch.raw). */
#ifndef XBOXRECOMP_NV2A_VK_GEOM_H
#define XBOXRECOMP_NV2A_VK_GEOM_H

#include "vk/host_vk_dev.h"

/* Guest bytes [va, va + len) in a buffer for the open command buffer, at a multiple of 16 in *buf; up to 4 bytes may be
 * read past them. A range that stays the same from one frame to the next is kept there, checked once a frame
 * (nv2a_gl.c's rule); one that changes is copied into the frame's own memory. 0: out of memory. */
int nv_vk_geom_get(const uint8_t *guest, uint32_t va, uint32_t len, uint32_t frame, VkBuffer *buf, VkDeviceSize *off);
void nv_vk_geom_drop(void);             /* all of them */
/* Since the last call: ranges copied, their KB, KB hashed. Held now: ranges and KB. */
void nv_vk_geom_stats(uint32_t *sent, uint32_t *kb, uint32_t *hashed, uint32_t *held, uint32_t *held_kb);

#endif
