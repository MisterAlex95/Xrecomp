/* Which render back end draws (nv2a_gpu.h). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nv2a_gpu.h"
#include "nv2a_gl.h"
#include "nv2a_vk.h"
#include "platform/host_measure.h"
#include "video/fb_gpu_frame.h"

#ifndef XBR_NV2A_VULKAN                 /* a build without C++ */
int nv2a_vk_install(void (*on_lost)(void))
{
    (void)on_lost;
    fprintf(stderr, "  [GPUVK] this build has no Vulkan renderer\n");
    return 0;
}
void nv2a_vk_rest(void) {}
void nv2a_vk_set_after_flip(void (*f)(void)) { (void)f; }
void nv2a_vk_set_display_size(uint32_t w, uint32_t h) { (void)w; (void)h; }
int nv2a_vk_present_share(int (*wanted)(void)) { (void)wanted; return 0; }
void nv2a_vk_present_window_lost(void) {}
#endif

static int s_vulkan;                    /* the Vulkan back end is the one registered, else OpenGL's */
static int s_chosen;                    /* the one RECOMP_GPU asks for is */
static int s_gpu;                       /* one is */

/* Later readers of RECOMP_GPU (the frame pacing, a title layer) see what draws. */
static int use_gl(void)
{
    s_vulkan = s_chosen = 0;
    host_opt_offer_as(HOST_OPT_RENDERER, NULL);
    setenv("RECOMP_GPU", "1", 1);
    fprintf(stderr, "  [GPUVK] OpenGL draws instead\n");
    return s_gpu = nv2a_gl_install_from_env();
}

static void on_lost(void)
{
    (void)use_gl();
}

/* Compare (host_measure.h): at the end of a frame, the renderer it wants for the next one. Both stay open once used;
 * the surfaces go over through guest memory, depth does not (a new frame clears it, a loaded state has none). */
static void after_flip(void)
{
    int want = s_chosen ^ !host_opt_on(HOST_OPT_RENDERER);

    if (want == s_vulkan)
        return;
    if (want) {
        nv2a_gl_rest();
        if (nv2a_vk_install(on_lost))
            s_vulkan = 1;
        else
            (void)use_gl();
    } else {
        nv2a_vk_rest();
        s_vulkan = 0;
        (void)nv2a_gl_install_from_env();
    }
    fprintf(stderr, "  [GPU] %s draws from this frame on\n", s_vulkan ? "Vulkan" : "OpenGL");
}

int nv2a_gpu_install_from_env(void)
{
    const char *e = getenv("RECOMP_GPU");

    nv2a_gl_set_after_flip(after_flip);
    nv2a_vk_set_after_flip(after_flip);
    s_vulkan = s_chosen = 0;
    if (e && strcmp(e, "vulkan") == 0) {
        if (!nv2a_vk_install(on_lost))
            return use_gl();
        s_vulkan = s_chosen = s_gpu = 1;
    } else {
        s_gpu = nv2a_gl_install_from_env();
    }
#ifdef XBR_NV2A_VULKAN
    if (s_gpu)
        host_opt_offer_as(HOST_OPT_RENDERER, s_chosen ? "opengl" : "vulkan");
#endif
    return s_gpu;
}

const char *nv2a_gpu_name(void) { return !s_gpu ? "software" : s_vulkan ? "vulkan" : "opengl"; }

void nv2a_gpu_set_display_size(uint32_t w, uint32_t h)
{
    nv2a_vk_set_display_size(w, h);
    nv2a_gl_set_display_size(w, h);
}

int nv2a_gpu_present_share(int (*wanted)(void), const char *refuse)
{
    /* Both, whichever draws: the other may take over. Each has its own way, and does without the other's. */
    const char *e = getenv("RECOMP_GPU_ZERO_COPY");
    int gl = nv2a_gl_present_share(wanted, refuse);

    return (gl ? XBOX_FB_GPU_RENDER : 0)
         | (nv2a_vk_present_share(refuse || (e && strcmp(e, "0") == 0) ? NULL : wanted) ? XBOX_FB_GPU_PUT : 0);
}

void nv2a_gpu_present_window_lost(void)
{
    nv2a_gl_present_window_lost();
    nv2a_vk_present_window_lost();
}
