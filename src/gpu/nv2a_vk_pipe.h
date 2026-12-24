/* The pipelines of the Vulkan back end: the title's pixel state as a fragment shader (nv2a_gl_shader.c's text), and
 * its render state. */
#ifndef XBOXRECOMP_NV2A_VK_PIPE_H
#define XBOXRECOMP_NV2A_VK_PIPE_H

#include "nv2a_backend.h"
#include "nv2a_gl_shader.h"
#include "nv2a_vk_dev.h"

/* What a pass draws into: a colour target, a depth surface or both. */
enum { NV_VK_COLOR = 1, NV_VK_DEPTH = 2 };

/* The vertex shader's push constants (vk_shaders/tri.vert). */
typedef struct { float vp[4], psize; } NvVkPush;

extern VkPipelineLayout nv_vk_layout;
extern VkDescriptorSetLayout nv_vk_set_layout[2];   /* the four textures; Nv2aVkUniforms */

int nv_vk_pipe_start(void);             /* 0: the device refuses the first shaders */
void nv_vk_pipe_stop(void);             /* with the device idle */

/* The pipeline for a batch into passes compatible with rp (kind: NV_VK_*, bpp: of the colour target). Dynamic: the
 * viewport, the scissor, the line width, the depth bias, the blend colour, the stencil masks and reference.
 * VK_NULL_HANDLE: the batch is not drawn (said once a shader). */
VkPipeline nv_vk_pipe(const Nv2aGlShaderKey *key, const Nv2aRenderState *rs, uint32_t prim, uint32_t bpp, int kind,
                      VkRenderPass rp);

/* Made since the last call: shaders, pipelines, and the microseconds both took. */
void nv_vk_pipe_stats(uint32_t *shaders, uint32_t *pipes, uint32_t *us);

#endif
