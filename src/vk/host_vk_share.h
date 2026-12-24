/* A finished frame from Vulkan to the window's OpenGL without the CPU: one image per slot that both see. On Android it
 * is an AHardwareBuffer (an EGLImage on the window's side); on Linux an opaque file descriptor (GL_EXT_memory_object_fd),
 * between drivers that say they are the same.
 *
 * The caller owns the slots and hands them round: the renderer writes one the window is not using, the window draws it,
 * then gives it back. Waits are the CPU's and bounded, so a device lost on one side never hangs the other. */
#ifndef XRECOMP_HOST_VK_SHARE_H
#define XRECOMP_HOST_VK_SHARE_H

#include "host_vk_dev.h"

#define HOST_VK_SHARE_SLOTS 3

/* The window's thread, its context current, before the renderer starts: can it draw such images? 0 with why. */
int host_vk_share_window(char *why, size_t n);
/* The renderer's thread: do both sides know how, and has nothing failed? 0 with why (it stays). */
int host_vk_share_ok(const char **why);

/* The renderer's thread, outside a render pass: sw x sh of src into `slot`, made w x h (smoothed when the sizes
 * differ), then submitted. Waits for the window's last draw from the slot and for the frame before this one, so the
 * CPU stays a frame ahead of the GPU at most. 0: not done. */
int host_vk_share_put(int slot, HostVkImg *src, uint32_t sw, uint32_t sh, uint32_t w, uint32_t h);

/* The window's thread, its context current: slot's picture as a GL_TEXTURE_2D once the GPU has finished it (0: none).
 * The texture belongs to this file; the window may set its filter. */
unsigned host_vk_share_texture(int slot);
/* After the draw from it. */
void host_vk_share_drawn(int slot);
/* The window's context is gone, and its textures with it. */
void host_vk_share_window_lost(void);

/* From host_vk_close, the device idle: the window keeps the textures it has. */
void host_vk_share_close(void);
/* From host_vk_open: the device's extensions this needs, into ext; returns how many. */
struct HostVkShareExts { const char *name[2]; int n; };
extern const struct HostVkShareExts host_vk_share_exts;

#endif
