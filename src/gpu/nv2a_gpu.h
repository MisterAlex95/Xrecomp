/* Which render back end draws, from RECOMP_GPU: what the window calls instead of one back end's own functions. */
#ifndef XBOXRECOMP_NV2A_GPU_H
#define XBOXRECOMP_NV2A_GPU_H

#include <stdint.h>

/* RECOMP_GPU=vulkan: the Vulkan back end (experimental, nv2a_vk.c), or OpenGL when Vulkan cannot be used here or fails
 * later. Anything else: nv2a_gl_install_from_env. 1 when a back end was registered. */
int nv2a_gpu_install_from_env(void);
/* What draws now: "vulkan", "opengl" or "software". */
const char *nv2a_gpu_name(void);

/* As the nv2a_gl_ functions of the same names (nv2a_gl.h), for whichever back end draws. */
void nv2a_gpu_set_display_size(uint32_t w, uint32_t h);
int nv2a_gpu_present_share(int (*wanted)(void), const char *refuse);          /* XBOX_FB_GPU_RENDER | XBOX_FB_GPU_PUT, or 0 */
void nv2a_gpu_present_window_lost(void);

#endif
