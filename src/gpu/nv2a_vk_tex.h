/* The textures of the Vulkan back end: guest textures as images, kept until guest memory changes, and samplers. */
#ifndef XBOXRECOMP_NV2A_VK_TEX_H
#define XBOXRECOMP_NV2A_VK_TEX_H

#include "nv2a_backend.h"
#include "vk/host_vk_dev.h"

typedef struct NvVkTex NvVkTex;

/* The texture for t, current with guest memory (nv2a_gl.c's tex_get: the same rules for when its bytes are hashed
 * again), on texture unit `unit` in frame `frame`. *view, *levels: what to sample. 0: not a texture that can be. */
int nv_vk_tex_get(const Nv2aTexture *t, uint32_t cube, int unit, uint32_t frame, VkImageView *view, uint32_t *levels);
/* Unit `unit` samples something else than a texture. */
void nv_vk_tex_unbound(int unit);

/* The sampler a stage reads through. levels: of the image. compare: SET_SHADOW_DEPTH_FUNC for a shadow map, else -1.
 * NULL: out of memory. */
VkSampler nv_vk_sampler(const Nv2aTexture *t, uint32_t shade, uint32_t levels, int compare);
VkSampler nv_vk_sampler_none(void);     /* a stage's that reads nothing: most of a batch's four */

/* A white texel, for the units a shader does not read. */
VkImageView nv_vk_tex_white(void);

void nv_vk_tex_start(void);             /* reads the RECOMP_* choices */
void nv_vk_tex_drop(void);              /* every texture and sampler, once the GPU is done with them */

/* The render targets' side (nv2a_vk.c). gpu_overlap: whether [va, va + bytes) is under a depth surface (2) or a colour
 * target (1, *serial its newest write) used in the last two frames. */
int nv_vk_gpu_overlap(uint32_t va, uint32_t bytes, uint32_t *serial);
void nv_vk_readback_overlapping(uint32_t va, uint32_t bytes);
uint32_t nv_vk_write_serial(void);      /* the last colour write of all */
/* The faces of cube map t, `stride` bytes apart, that targets were drawn into since `serial`, copied into img by the
 * GPU (nv2a_gl.c's tex_copy_faces). 0: something else than whole faces was drawn there, nothing is copied. */
int nv_vk_copy_faces(HostVkImg *img, const Nv2aTexture *t, uint32_t stride, uint32_t serial);

/* Uploads since the last call: textures, kilobytes. */
void nv_vk_tex_stats(uint32_t *uploads, uint32_t *kb);

#endif
