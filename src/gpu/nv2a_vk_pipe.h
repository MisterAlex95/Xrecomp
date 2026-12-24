/* The pipelines of the Vulkan back end: the title's pixel state as a fragment shader (nv2a_gl_shader.c's text), and
 * its render state. */
#ifndef XBOXRECOMP_NV2A_VK_PIPE_H
#define XBOXRECOMP_NV2A_VK_PIPE_H

#include "nv2a_backend.h"
#include "nv2a_gl_shader.h"
#include "nv2a_gl_vsh.h"
#include "vk/host_vk_maker.h"

/* What a pass draws into: a colour target, a depth surface or both. */
enum { NV_VK_COLOR = 1, NV_VK_DEPTH = 2 };

/* The vertex shaders' push constants: vk_shaders/tri.vert reads the first two, a program's (nv2a_gl_vsh.h) all. */
typedef struct { float vp[4], psize, pad[3], xf[4], fog[4]; } NvVkPush;

/* Where a vertex shader made from a program finds its inputs. */
typedef struct {
    uint32_t vsh;                       /* nv_vk_vsh's */
    uint32_t inputs;                    /* the locations below that hold something */
    uint8_t bind[16], format[16];       /* a VkFormat */
    uint16_t off[16];
    uint16_t stride[16];                /* by binding */
    uint32_t nbind;
    uint32_t imm;                       /* the last binding is not per vertex: the inputs without an array */
} NvVkInputs;

extern VkPipelineLayout nv_vk_layout;
extern VkDescriptorSetLayout nv_vk_set_layout[3];   /* the four textures; Nv2aVkUniforms; a program's constants */

/* pass[kind]: a render pass of each NV_VK_* mix, for as long as this runs. 0: the device refuses the first shaders. */
int nv_vk_pipe_start(const VkRenderPass pass[4]);
void nv_vk_pipe_stop(void);             /* with the device idle */
/* The vertex shader for a program or the fixed-function unit, its inputs in `formats` (nv2a_vk_vsh_attr): a number for
 * NvVkInputs.vsh, 0 when it cannot be made. *info: what it reads. */
uint32_t nv_vk_vsh(const Nv2aProgramBatch *pb, uint64_t formats, Nv2aGlVshInfo *info);

/* The pipeline for a batch into passes compatible with pass[kind] (bpp: of the colour target). Dynamic: the viewport,
 * the scissor, the line width, the depth bias, the blend colour, the stencil masks and reference.
 * in: a program's batch, clipped at both ends of the viewport's depths; NULL: vertices the CPU transformed, not clipped.
 * HOST_VK_* (host_vk_maker.h): a batch whose pipeline is not there in time is left out, as nv2a_gl.c does and for its
 * reasons; HOST_VK_NO_VS: the CPU runs its program. */
int nv_vk_pipe(const Nv2aGlShaderKey *key, const Nv2aRenderState *rs, uint32_t prim, uint32_t bpp, int kind,
               const NvVkInputs *in, VkPipeline *p);

#endif
