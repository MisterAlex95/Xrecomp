/* GLSL to SPIR-V for the Vulkan renderers, with the vendored glslang (third_party/glslang). */
#ifndef XRECOMP_HOST_VK_GLSL_H
#define XRECOMP_HOST_VK_GLSL_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The SPIR-V of a whole vertex or fragment shader for Vulkan 1.1, to free(); *bytes its size. NULL: it does not
 * compile, with the compiler's words in log. Any thread. */
uint32_t *host_vk_glsl(const char *text, int fragment, size_t *bytes, char *log, size_t n);

#ifdef __cplusplus
}
#endif
#endif
