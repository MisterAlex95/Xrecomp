/* The Vulkan device under a console's Vulkan renderer (the Xbox's, src/gpu/nv2a_vk.c): loading, device choice, command buffers, memory,
 * images. Vulkan 1.1 and nothing else is required; libvulkan is opened at run time, so a build links nothing and a
 * host without Vulkan just says no (host_vk_open), and the caller falls back to OpenGL.
 *
 * One queue, one thread at a time: host_vk_open runs on the main thread before the guest starts, everything after on the
 * renderer's thread. Commands go into one open command buffer (host_vk_cmd); host_vk_submit hands it to the GPU without
 * waiting and returns its serial. What a submitted buffer still uses (staging memory, freed objects) is kept until its
 * fence is signalled. */
#ifndef XRECOMP_HOST_VK_DEV_H
#define XRECOMP_HOST_VK_DEV_H

#include <stddef.h>
#include <stdint.h>
#ifndef VK_NO_PROTOTYPES
#define VK_NO_PROTOTYPES 1
#endif
#include <vulkan/vulkan_core.h>

/* Entry points: the instance's, then the device's. vk.CmdDraw is vkCmdDraw. */
#define HOST_VK_INSTANCE_FNS(F) \
    F(DestroyInstance) F(EnumeratePhysicalDevices) F(GetPhysicalDeviceProperties) F(GetPhysicalDeviceFeatures) \
    F(GetPhysicalDeviceMemoryProperties) F(GetPhysicalDeviceQueueFamilyProperties) \
    F(GetPhysicalDeviceFormatProperties) F(GetPhysicalDeviceFeatures2) F(EnumerateDeviceExtensionProperties) \
    F(CreateDevice) F(GetDeviceProcAddr) F(GetPhysicalDeviceProperties2) F(GetPhysicalDeviceImageFormatProperties2)
#define HOST_VK_DEVICE_FNS(F) \
    F(DestroyDevice) F(GetDeviceQueue) F(QueueSubmit) F(DeviceWaitIdle) \
    F(CreateCommandPool) F(DestroyCommandPool) F(ResetCommandPool) F(AllocateCommandBuffers) \
    F(BeginCommandBuffer) F(EndCommandBuffer) \
    F(CreateFence) F(DestroyFence) F(ResetFences) F(WaitForFences) F(GetFenceStatus) \
    F(AllocateMemory) F(FreeMemory) F(MapMemory) F(UnmapMemory) F(InvalidateMappedMemoryRanges) \
    F(CreateBuffer) F(DestroyBuffer) F(GetBufferMemoryRequirements) F(BindBufferMemory) \
    F(CreateImage) F(DestroyImage) F(GetImageMemoryRequirements) F(BindImageMemory) \
    F(CreateImageView) F(DestroyImageView) \
    F(CreateRenderPass) F(DestroyRenderPass) F(CreateFramebuffer) F(DestroyFramebuffer) \
    F(CreateShaderModule) F(DestroyShaderModule) F(CreatePipelineLayout) F(DestroyPipelineLayout) \
    F(CreatePipelineCache) F(DestroyPipelineCache) F(GetPipelineCacheData) \
    F(CreateGraphicsPipelines) F(DestroyPipeline) \
    F(CmdPipelineBarrier) F(CmdCopyBufferToImage) F(CmdCopyImageToBuffer) F(CmdCopyImage) F(CmdBlitImage) \
    F(CmdClearColorImage) F(CmdClearDepthStencilImage) F(CmdBeginRenderPass) F(CmdEndRenderPass) \
    F(CmdClearAttachments) F(CmdBindPipeline) F(CmdSetViewport) F(CmdSetScissor) F(CmdPushConstants) F(CmdDraw) \
    F(CreateSampler) F(DestroySampler) F(CreateDescriptorSetLayout) F(DestroyDescriptorSetLayout) \
    F(CreateDescriptorPool) F(DestroyDescriptorPool) F(ResetDescriptorPool) F(AllocateDescriptorSets) \
    F(UpdateDescriptorSets) F(CmdBindDescriptorSets) F(CmdBindVertexBuffers) F(CmdSetBlendConstants) \
    F(CmdSetDepthBias) F(CmdSetStencilCompareMask) F(CmdSetStencilWriteMask) F(CmdSetStencilReference) \
    F(CmdSetLineWidth) F(CmdDrawIndexed) F(CmdBindIndexBuffer) \
    F(CreateQueryPool) F(DestroyQueryPool) F(CmdResetQueryPool) F(CmdBeginQuery) F(CmdEndQuery) \
    F(GetQueryPoolResults) F(CmdWriteTimestamp)

typedef struct {
#define F(n) PFN_vk##n n;
    HOST_VK_INSTANCE_FNS(F)
    HOST_VK_DEVICE_FNS(F)
#undef F
    VkInstance instance;
    VkPhysicalDevice phys;
    VkDevice device;
    VkQueue queue;
    uint32_t family;
    VkPhysicalDeviceProperties props;
    VkPhysicalDeviceMemoryProperties memory;
    VkPhysicalDeviceFeatures feat;      /* what the device has */
    VkPhysicalDeviceFeatures on;        /* of those, what is turned on; the back end does without the others */
    int border;                         /* VK_EXT_custom_border_color is on */
    int lines;                          /* VK_EXT_line_rasterization's Bresenham lines are on */
    int share;                          /* it can share an image with OpenGL (host_vk_share.h) */
    int depth_linear;                   /* depth_format can be filtered */
    VkFormat depth_format;              /* D24S8, else D32FS8 */
    VkPipelineCache cache;
} HostVk;
extern HostVk vk;

/* Opens Vulkan and proves it works: a small picture cleared on the GPU and read back. 1, or 0 with why (everything
 * undone). who: what the log calls the renderer, a string that stays. RECOMP_GPU_VK_VALIDATE=1 turns the validation layer on when it is installed (host_vk_errors). */
int host_vk_open(const char *who, char *why, size_t n);
void host_vk_close(void);
/* The device was lost, or a submit failed: nothing works any more. */
int host_vk_dead(void);
/* 1 when an allocation of GPU memory failed since the last call. */
int host_vk_short(void);
/* Everything freed so far is given back to the driver now: waits for the GPU. No pass may be open. */
void host_vk_settle(void);
/* Test aid: the next n allocations fail. */
void host_vk_fail_memory(int n);
/* Errors the validation layer reported (-1: it is not on). */
int host_vk_errors(void);

/* The open command buffer, begun when needed (outside a render pass unless the caller began one). */
VkCommandBuffer host_vk_cmd(void);
/* A second one the GPU runs before that one, whole: uploads go there and leave the render pass alone. */
VkCommandBuffer host_vk_pre(void);
/* A render pass may stay open in that second one between two batches: `end` closes it, called before host_vk_pre gives
 * the buffer to anybody else and before a submit. host_vk_pre_pass gives it to the one whose pass it is. */
void host_vk_pre_pass_end(void (*end)(void));
VkCommandBuffer host_vk_pre_pass(void);
/* The serial the open command buffer will have. */
uint64_t host_vk_now(void);
/* Submits both; returns its serial (the last one's when nothing was recorded). */
uint64_t host_vk_submit(void);
/* Waits until the commands of `serial` are done (0: the device is lost). */
int host_vk_wait(uint64_t serial);
/* Are they, without waiting? */
int host_vk_done(uint64_t serial);
/* Nanoseconds the GPU has worked since host_vk_open, of the submits seen done (idle time between them is not in it).
 * Stays 0 on a device without timestamps. */
uint64_t host_vk_gpu_ns(void);

/* A buffer of its own, mapped for as long as it lives. */
typedef struct {
    VkBuffer buf;
    VkDeviceMemory mem;
    uint8_t *map;
    size_t size;
    int coherent;
} HostVkBuf;
/* A buffer the CPU reads what the GPU wrote from, at least size bytes: *b kept when big enough. */
int host_vk_readback_buf(HostVkBuf *b, size_t size);
void host_vk_buf_free(HostVkBuf *b);        /* once the GPU is done with it */
/* Before the CPU reads what a finished submit wrote. */
void host_vk_buf_invalidate(HostVkBuf *b);

/* n bytes the CPU fills now and the open command buffers use (copies, vertices, uniforms), at a multiple of `align` in
 * *buf: gone once they are done. HOST_VK_PAST more bytes of *buf always follow. NULL: out of memory. */
#define HOST_VK_PAST 4096
void *host_vk_stream(size_t n, size_t align, VkBuffer *buf, VkDeviceSize *off);
/* The same, to copy from. */
void *host_vk_staging(size_t n, VkBuffer *buf, VkDeviceSize *off);

/* A descriptor set for the open command buffer, gone once it is done. NULL: out of memory. */
VkDescriptorSet host_vk_set(VkDescriptorSetLayout layout);
/* A set of n textures (bindings 0 to n - 1, combined image samplers, read in SHADER_READ_ONLY_OPTIMAL), for the open
 * command buffer: the one written the last time these were asked for, while they live. NULL: out of memory. */
#define HOST_VK_SET_TEXTURES 4
VkDescriptorSet host_vk_texture_set(VkDescriptorSetLayout layout, const VkImageView *view, const VkSampler *samp,
                                    uint32_t n);

/* Device memory: a piece of a block shared with others (block >= 0), or an allocation of its own. */
typedef struct {
    VkDeviceMemory mem;
    int block;
    VkDeviceSize off, size;
} HostVkMem;

/* Bytes for the GPU to read as vertices, written once by the CPU, that outlive the command buffer. */
typedef struct {
    HostVkMem mem;                        /* mem.off: where in buf, a multiple of 16 */
    VkBuffer buf;                       /* shared */
    uint8_t *map;
} HostVkPiece;
int host_vk_piece_make(HostVkPiece *p, size_t n);
void host_vk_piece_free(HostVkPiece *p);    /* once the GPU is done with it */

/* An image with the layout it is in once the open command buffer has run. */
typedef struct {
    VkImage img;
    VkImageView view;                   /* all of it */
    HostVkMem mem;
    VkFormat format;
    VkImageAspectFlags aspect;
    uint32_t w, h, d;                   /* d: slices of a volume, 0 for a 2D image or a cube map */
    uint32_t levels, layers;            /* layers: 6 for a cube map */
    VkImageLayout layout;
    uint64_t put_in, read_in;           /* host_vk_now of the last barrier in host_vk_cmd's buffer, of a read there without one */
} HostVkImg;
/* The open command buffer has not used it: what host_vk_pre's does to it comes in order. */
#define host_vk_img_unused(i) ((i)->put_in != host_vk_now() && (i)->read_in != host_vk_now())
/* A 2D image of one level. */
int host_vk_img_make(HostVkImg *i, uint32_t w, uint32_t h, VkFormat format, VkImageUsageFlags usage);
/* A texture: 2D, a volume (d) or a cube map (cube), with mip levels. */
int host_vk_tex_make(HostVkImg *i, uint32_t w, uint32_t h, uint32_t d, int cube, uint32_t levels, VkFormat format);
void host_vk_img_free(HostVkImg *i);        /* once the GPU is done with it */
/* Another view of an image: some aspects only, alpha read as `alpha`. */
VkImageView host_vk_view(const HostVkImg *i, VkImageAspectFlags aspect, VkComponentSwizzle alpha);
void host_vk_view_free(VkImageView v);    /* once the GPU is done with it */
/* A barrier that puts it in `layout` and orders what comes against what was done to it before. */
void host_vk_img_to(HostVkImg *i, VkImageLayout layout);
/* The same in host_vk_pre's command buffer: only for an image the open command buffer has not used. */
void host_vk_img_pre(HostVkImg *i, VkImageLayout layout);
/* The rest: freed once the GPU is done with them. */
void host_vk_fb_free(VkFramebuffer fb);
void host_vk_sampler_free(VkSampler s);
void host_vk_pipeline_free(VkPipeline p);

#endif
