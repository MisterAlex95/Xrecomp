/* The Vulkan render back end for the pushbuffer executor (nv2a_vk.c), chosen by RECOMP_GPU=vulkan (nv2a_gpu.c). */
#ifndef XBOXRECOMP_NV2A_VK_H
#define XBOXRECOMP_NV2A_VK_H

#include <stdint.h>

/* Opens Vulkan, tries it, and registers the back end: 1. 0: it cannot be used here (why is logged) and nothing is
 * registered. on_lost is called on the executor thread, at the end of a frame, when the device fails later on: the back
 * end is out of the way by then, the caller registers another one. */
int nv2a_vk_install(void (*on_lost)(void));
void nv2a_vk_uninstall(void);
/* As nv2a_gl_rest: the device stays open for the next nv2a_vk_install, on the executor thread too then. */
void nv2a_vk_rest(void);
void nv2a_vk_set_after_flip(void (*f)(void));

/* The window's drawable size, as nv2a_gl_set_display_size. */
void nv2a_vk_set_display_size(uint32_t w, uint32_t h);
/* The window's thread, its GL context current, before the executor starts: with wanted (as nv2a_gl_present_share), the
 * window draws frames as images both APIs see (vk/host_vk_share.h): 1. NULL, or where the drivers cannot: 0, pixels. */
int nv2a_vk_present_share(int (*wanted)(void));
void nv2a_vk_present_window_lost(void);

#endif
