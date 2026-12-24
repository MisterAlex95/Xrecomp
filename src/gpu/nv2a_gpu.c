/* Which render back end draws (nv2a_gpu.h). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nv2a_gpu.h"
#include "nv2a_gl.h"
#include "nv2a_vk.h"

#ifndef XBR_NV2A_VULKAN                 /* a build without C++ */
int nv2a_vk_install(void (*on_lost)(void))
{
    (void)on_lost;
    fprintf(stderr, "  [GPUVK] this build has no Vulkan renderer\n");
    return 0;
}
void nv2a_vk_set_display_size(uint32_t w, uint32_t h) { (void)w; (void)h; }
#endif

static int s_vulkan;                    /* the Vulkan back end is the one registered */

/* Later readers of RECOMP_GPU (the frame pacing, a title layer) see what draws. */
static int use_gl(void)
{
    s_vulkan = 0;
    setenv("RECOMP_GPU", "1", 1);
    fprintf(stderr, "  [GPUVK] OpenGL draws instead\n");
    return nv2a_gl_install_from_env();
}

static void on_lost(void)
{
    (void)use_gl();
}

int nv2a_gpu_install_from_env(void)
{
    const char *e = getenv("RECOMP_GPU");

    s_vulkan = 0;
    if (!e || strcmp(e, "vulkan") != 0)
        return nv2a_gl_install_from_env();
    if (!nv2a_vk_install(on_lost))
        return use_gl();
    s_vulkan = 1;
    return 1;
}

void nv2a_gpu_set_display_size(uint32_t w, uint32_t h)
{
    nv2a_vk_set_display_size(w, h);
    nv2a_gl_set_display_size(w, h);
}

int nv2a_gpu_present_share(int (*wanted)(void), const char *refuse)
{
    /* Vulkan hands the window pixels; its GL context has nothing to share. */
    return nv2a_gl_present_share(wanted, s_vulkan ? "Vulkan draws" : refuse);
}

void nv2a_gpu_present_window_lost(void)
{
    nv2a_gl_present_window_lost();
}
