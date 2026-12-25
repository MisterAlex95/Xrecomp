/* A finished frame from Vulkan to the window's OpenGL (host_vk_share.h). Nothing is linked: EGL, OpenGL and Android's
 * buffers are looked up at run time, as Vulkan is. */
#include "host_vk_share.h"

#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>

#if defined(__ANDROID__)
#include <android/hardware_buffer.h>
#include <vulkan/vulkan_android.h>
#define SHARES 1
const struct HostVkShareExts host_vk_share_exts = {
    { VK_ANDROID_EXTERNAL_MEMORY_ANDROID_HARDWARE_BUFFER_EXTENSION_NAME, VK_EXT_QUEUE_FAMILY_FOREIGN_EXTENSION_NAME }, 2
};
#define HANDLE_TYPE VK_EXTERNAL_MEMORY_HANDLE_TYPE_ANDROID_HARDWARE_BUFFER_BIT_ANDROID
#define OTHER_SIDE VK_QUEUE_FAMILY_FOREIGN_EXT
#elif defined(__linux__)
#include <unistd.h>
#define SHARES 1
const struct HostVkShareExts host_vk_share_exts = { { VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME, NULL }, 1 };
#define HANDLE_TYPE VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT
#define OTHER_SIDE VK_QUEUE_FAMILY_EXTERNAL
#else
#define SHARES 0
const struct HostVkShareExts host_vk_share_exts = { { NULL, NULL }, 0 };
#endif

#if SHARES

#define WAIT_NS 1000000000ull           /* the window waits for the GPU, and the renderer for the window */
#define FORMAT VK_FORMAT_R8G8B8A8_UNORM
#define USAGE (VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)

/* ---- the window's side --------------------------------------------------- */

typedef void *Handle;                   /* EGLDisplay, EGLSync, EGLImage, EGLContext */
#define EGL_FNS(F) \
    F(Handle, eglGetCurrentDisplay, (void)) \
    F(const char *, eglQueryString, (Handle, int)) \
    F(Handle, eglCreateSyncKHR, (Handle, unsigned, const int *)) \
    F(unsigned, eglDestroySyncKHR, (Handle, Handle)) \
    F(int, eglClientWaitSyncKHR, (Handle, Handle, int, uint64_t)) \
    F(const char *, glGetString, (unsigned)) \
    F(unsigned, glGetError, (void)) \
    F(void, glFlush, (void)) \
    F(void, glGenTextures, (int, unsigned *)) \
    F(void, glDeleteTextures, (int, const unsigned *)) \
    F(void, glGetIntegerv, (unsigned, int *)) \
    F(void, glBindTexture, (unsigned, unsigned)) \
    F(void, glTexParameteri, (unsigned, unsigned, int))
#if defined(__ANDROID__)
#define SIDE_FNS(F) \
    F(Handle, eglGetNativeClientBufferANDROID, (const AHardwareBuffer *)) \
    F(Handle, eglCreateImageKHR, (Handle, Handle, unsigned, Handle, const int *)) \
    F(unsigned, eglDestroyImageKHR, (Handle, Handle)) \
    F(void, glEGLImageTargetTexture2DOES, (unsigned, Handle))
#else
#define SIDE_FNS(F) \
    F(void, glGetUnsignedBytevEXT, (unsigned, unsigned char *)) \
    F(void, glGetUnsignedBytei_vEXT, (unsigned, unsigned, unsigned char *)) \
    F(void, glCreateMemoryObjectsEXT, (int, unsigned *)) \
    F(void, glDeleteMemoryObjectsEXT, (int, const unsigned *)) \
    F(void, glMemoryObjectParameterivEXT, (unsigned, unsigned, const int *)) \
    F(void, glImportMemoryFdEXT, (unsigned, uint64_t, unsigned, int)) \
    F(void, glTexStorageMem2DEXT, (unsigned, int, unsigned, int, int, unsigned, uint64_t))
#endif
static struct {
#define F(r, n, a) r (*n) a;
    EGL_FNS(F)
    SIDE_FNS(F)
#undef F
    Handle dpy;
#if !defined(__ANDROID__)
    unsigned char device[VK_UUID_SIZE], driver[VK_UUID_SIZE];
#endif
} w_gl;

#define GL_TEXTURE_2D_ 0x0DE1u
#define GL_TEXTURE_BINDING_2D_ 0x8069u
#define GL_EXTENSIONS_ 0x1F03u
#define EGL_EXTENSIONS_ 0x3055
#define EGL_SYNC_FENCE_ 0x30F9u
#define EGL_CONDITION_SATISFIED_ 0x30F6

typedef struct {
    /* The renderer's: written while the window has no use for the slot. */
    VkImage img;
    VkDeviceMemory mem;
    VkFence fence;                      /* of the frame in it */
    int sent;                           /* the fence was submitted */
    uint32_t w, h;
    uint64_t id;                        /* another image, another id */
#if defined(__ANDROID__)
    AHardwareBuffer *ahb;
#else
    int fd;                             /* -1: OpenGL took it */
    uint64_t bytes;
#endif
    /* The window's. */
    unsigned tex;
    uint64_t tex_id;                    /* the image it shows */
    Handle drawn;                       /* the window's last draw; the renderer waits for it and deletes it */
} Shared;
static Shared s_shared[HOST_VK_SHARE_SLOTS];
static uint64_t s_ids;
static int s_window;                    /* host_vk_share_window said yes */
static const char *s_broken;            /* atomic: something failed, pixels from now on */
/* Between the window using the device (a fence) and the renderer closing it. */
static pthread_mutex_t s_mu = PTHREAD_MUTEX_INITIALIZER;

static void broken(const char *what)
{
    if (!__atomic_exchange_n(&s_broken, what, __ATOMIC_ACQ_REL))
        fprintf(stderr, "  [VK] frames stop going to the window as images: %s\n", what);
}

/* `name` in a list of extensions, whole words only. */
static int listed(const char *list, const char *name)
{
    size_t n = strlen(name);
    const char *p = list;

    while (p && (p = strstr(p, name)) != NULL) {
        if ((p == list || p[-1] == ' ') && (p[n] == ' ' || !p[n]))
            return 1;
        p += n;
    }
    return 0;
}

int host_vk_share_window(char *why, size_t n)
{
#if defined(__ANDROID__)
    static const char *const egl[] = { "EGL_KHR_fence_sync", "EGL_KHR_image_base", "EGL_ANDROID_image_native_buffer",
                                       "EGL_ANDROID_get_native_client_buffer" };
    static const char *const gl[] = { "GL_OES_EGL_image" };
    void *lib = dlopen("libEGL.so", RTLD_NOW);
#else
    static const char *const egl[] = { "EGL_KHR_fence_sync" };
    static const char *const gl[] = { "GL_EXT_memory_object", "GL_EXT_memory_object_fd" };
    void *lib = dlopen("libEGL.so.1", RTLD_NOW);
#endif
    void *(*get)(const char *) = lib ? (void *(*)(const char *))dlsym(lib, "eglGetProcAddress") : NULL;
    size_t i;

    s_window = 0;
    if (!get) {
        snprintf(why, n, "no EGL");
        return 0;
    }
#define F(r, f, a) \
    if (!(w_gl.f = (r (*) a)dlsym(lib, #f)) && !(w_gl.f = (r (*) a)get(#f))) { \
        snprintf(why, n, "the window has no " #f); \
        return 0; \
    }
    EGL_FNS(F)
    SIDE_FNS(F)
#undef F
    if (!(w_gl.dpy = w_gl.eglGetCurrentDisplay())) {
        snprintf(why, n, "the window's context is not EGL's");
        return 0;
    }
    for (i = 0; i < sizeof egl / sizeof egl[0]; i++)
        if (!listed(w_gl.eglQueryString(w_gl.dpy, EGL_EXTENSIONS_), egl[i])) {
            snprintf(why, n, "no %s", egl[i]);
            return 0;
        }
    for (i = 0; i < sizeof gl / sizeof gl[0]; i++)
        if (!listed(w_gl.glGetString(GL_EXTENSIONS_), gl[i])) {
            snprintf(why, n, "no %s", gl[i]);
            return 0;
        }
#if !defined(__ANDROID__)
    w_gl.glGetUnsignedBytei_vEXT(0x9597 /* GL_DEVICE_UUID_EXT */, 0, w_gl.device);
    w_gl.glGetUnsignedBytevEXT(0x9598 /* GL_DRIVER_UUID_EXT */, w_gl.driver);
#endif
    while (w_gl.glGetError())
        ;
    return s_window = 1;
}

/* Slot's image as the texture bound to GL_TEXTURE_2D. */
static int import(Shared *s)
{
#if defined(__ANDROID__)
    static const int at[] = { 0x30D2 /* EGL_IMAGE_PRESERVED_KHR */, 1, 0x3038 /* EGL_NONE */ };
    Handle buf = w_gl.eglGetNativeClientBufferANDROID(s->ahb), img;

    img = buf ? w_gl.eglCreateImageKHR(w_gl.dpy, NULL, 0x3140 /* EGL_NATIVE_BUFFER_ANDROID */, buf, at) : NULL;
    if (!img)
        return 0;
    w_gl.glEGLImageTargetTexture2DOES(GL_TEXTURE_2D_, img);
    w_gl.eglDestroyImageKHR(w_gl.dpy, img);     /* the texture holds on to the buffer */
#else
    const int one = 1;
    unsigned m = 0;

    if (s->fd < 0)
        return 0;
    w_gl.glCreateMemoryObjectsEXT(1, &m);
    w_gl.glMemoryObjectParameterivEXT(m, 0x9581 /* GL_DEDICATED_MEMORY_OBJECT_EXT */, &one);
    w_gl.glImportMemoryFdEXT(m, s->bytes, 0x9586 /* GL_HANDLE_TYPE_OPAQUE_FD_EXT */, s->fd);
    s->fd = -1;                         /* it is OpenGL's */
    w_gl.glTexParameteri(GL_TEXTURE_2D_, 0x9580 /* GL_TEXTURE_TILING_EXT */, 0x9584 /* GL_OPTIMAL_TILING_EXT */);
    w_gl.glTexStorageMem2DEXT(GL_TEXTURE_2D_, 1, 0x8058 /* GL_RGBA8 */, (int)s->w, (int)s->h, m, 0);
    w_gl.glDeleteMemoryObjectsEXT(1, &m);
#endif
    return !w_gl.glGetError();
}

unsigned host_vk_share_texture(int slot)
{
    Shared *s = &s_shared[slot];
    int bound = 0, ok;

    if (!s_window)
        return 0;
    pthread_mutex_lock(&s_mu);
    ok = 1;
    if (s->img && s->sent) {
        VkResult r = vk.WaitForFences(vk.device, 1, &s->fence, VK_TRUE, WAIT_NS);
        if (r == VK_TIMEOUT) {
            static int said;
            if (!said++)
                fprintf(stderr, "  [VK] a frame was not finished after a second\n");
        }
    }
    if (s->tex_id != s->id || !s->tex) {
        if (s->tex)
            w_gl.glDeleteTextures(1, &s->tex);
        s->tex = 0;
        if (!s->img)
            ok = 0;                     /* closed before the window saw it */
        else {
            while (w_gl.glGetError())
                ;
            w_gl.glGetIntegerv(GL_TEXTURE_BINDING_2D_, &bound);
            w_gl.glGenTextures(1, &s->tex);
            w_gl.glBindTexture(GL_TEXTURE_2D_, s->tex);
            ok = import(s);
            w_gl.glTexParameteri(GL_TEXTURE_2D_, 0x2802, 0x812F);   /* wrap: clamp to edge */
            w_gl.glTexParameteri(GL_TEXTURE_2D_, 0x2803, 0x812F);
            w_gl.glTexParameteri(GL_TEXTURE_2D_, 0x2801, 0x2600);   /* filter: nearest, no mipmap */
            w_gl.glTexParameteri(GL_TEXTURE_2D_, 0x2800, 0x2600);
            w_gl.glBindTexture(GL_TEXTURE_2D_, (unsigned)bound);
            if (ok)
                s->tex_id = s->id;
            else {
                w_gl.glDeleteTextures(1, &s->tex);
                s->tex = 0;
                broken("OpenGL does not take Vulkan's image");
            }
        }
    }
    pthread_mutex_unlock(&s_mu);
    return ok ? s->tex : 0;
}

void host_vk_share_drawn(int slot)
{
    Shared *s = &s_shared[slot];

    if (s->drawn)
        w_gl.eglDestroySyncKHR(w_gl.dpy, s->drawn);
    s->drawn = w_gl.eglCreateSyncKHR(w_gl.dpy, EGL_SYNC_FENCE_, NULL);
    w_gl.glFlush();
}

void host_vk_share_window_lost(void)
{
    int i;

    if (!s_window)
        return;
    pthread_mutex_lock(&s_mu);
    for (i = 0; i < HOST_VK_SHARE_SLOTS; i++)
        s_shared[i].tex = 0;
    pthread_mutex_unlock(&s_mu);
    broken("the window lost its OpenGL context");
}

/* ---- the renderer's side ------------------------------------------------- */

int host_vk_share_ok(const char **why)
{
    const char *no = __atomic_load_n(&s_broken, __ATOMIC_ACQUIRE);

    if (!no && !s_window)
        no = "the window cannot draw them";
    if (!no && !vk.share)
        no = "the Vulkan driver cannot share images";
#if !defined(__ANDROID__)
    if (!no) {
        VkPhysicalDeviceIDProperties id = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES };
        VkPhysicalDeviceProperties2 p = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &id };
        vk.GetPhysicalDeviceProperties2(vk.phys, &p);
        if (memcmp(id.deviceUUID, w_gl.device, VK_UUID_SIZE) || memcmp(id.driverUUID, w_gl.driver, VK_UUID_SIZE))
            no = "OpenGL and Vulkan do not run on the same driver";
    }
#endif
    if (why)
        *why = no;
    return !no;
}

/* The GPU and the window are done with it. */
static void image_drop(Shared *s)
{
    if (s->img)
        vk.DestroyImage(vk.device, s->img, NULL);
    if (s->mem)
        vk.FreeMemory(vk.device, s->mem, NULL);
    s->img = VK_NULL_HANDLE;
    s->mem = VK_NULL_HANDLE;
#if defined(__ANDROID__)
    if (s->ahb) {
        void (*release)(AHardwareBuffer *) =
            (void (*)(AHardwareBuffer *))dlsym(dlopen("libnativewindow.so", RTLD_NOW), "AHardwareBuffer_release");
        if (release)
            release(s->ahb);
        s->ahb = NULL;
    }
#else
    if (s->fd >= 0 && s->bytes)
        close(s->fd);
    s->fd = -1;
    s->bytes = 0;
#endif
}

static int memory_type(uint32_t bits)
{
    uint32_t i, any = VK_MAX_MEMORY_TYPES;

    for (i = 0; i < vk.memory.memoryTypeCount; i++)
        if (bits & 1u << i) {
            if (vk.memory.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)
                return (int)i;
            if (any == VK_MAX_MEMORY_TYPES)
                any = i;
        }
    return any == VK_MAX_MEMORY_TYPES ? -1 : (int)any;
}

/* The slot's image, its memory and what names it outside Vulkan. */
static int image_make(Shared *s, uint32_t w, uint32_t h)
{
    VkExternalMemoryImageCreateInfo xi = { VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO, NULL, HANDLE_TYPE };
    VkImageCreateInfo ci = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, &xi, 0, VK_IMAGE_TYPE_2D, FORMAT, { w, h, 1 }, 1, 1,
                             VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_TILING_OPTIMAL, USAGE, VK_SHARING_MODE_EXCLUSIVE, 0, NULL,
                             VK_IMAGE_LAYOUT_UNDEFINED };
    VkPhysicalDeviceExternalImageFormatInfo xq = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO, NULL,
                                                   HANDLE_TYPE };
    VkPhysicalDeviceImageFormatInfo2 q = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2, &xq, FORMAT,
                                           VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, USAGE, 0 };
    VkExternalImageFormatProperties xp = { .sType = VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES };
    VkImageFormatProperties2 p = { .sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2, .pNext = &xp };
    VkMemoryDedicatedAllocateInfo di = { VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, NULL, VK_NULL_HANDLE,
                                         VK_NULL_HANDLE };
    VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, 0, 0 };
    VkFenceCreateInfo fi = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, NULL, 0 };
    int type;

    image_drop(s);
    if (vk.GetPhysicalDeviceImageFormatProperties2(vk.phys, &q, &p) != VK_SUCCESS
        || w > p.imageFormatProperties.maxExtent.width || h > p.imageFormatProperties.maxExtent.height)
        return 0;
    if (!s->fence && vk.CreateFence(vk.device, &fi, NULL, &s->fence) != VK_SUCCESS)
        return 0;
    if (vk.CreateImage(vk.device, &ci, NULL, &s->img) != VK_SUCCESS)
        return 0;
    di.image = s->img;
#if defined(__ANDROID__)
    {
        PFN_vkGetAndroidHardwareBufferPropertiesANDROID props = (PFN_vkGetAndroidHardwareBufferPropertiesANDROID)
            vk.GetDeviceProcAddr(vk.device, "vkGetAndroidHardwareBufferPropertiesANDROID");
        int (*allocate)(const AHardwareBuffer_Desc *, AHardwareBuffer **) =
            (int (*)(const AHardwareBuffer_Desc *, AHardwareBuffer **))
                dlsym(dlopen("libnativewindow.so", RTLD_NOW), "AHardwareBuffer_allocate");
        AHardwareBuffer_Desc d = { .width = w, .height = h, .layers = 1,
                                   .format = AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM,
                                   .usage = AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE
                                          | AHARDWAREBUFFER_USAGE_GPU_COLOR_OUTPUT };
        VkAndroidHardwareBufferPropertiesANDROID bp =
            { .sType = VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_PROPERTIES_ANDROID };
        VkImportAndroidHardwareBufferInfoANDROID in =
            { VK_STRUCTURE_TYPE_IMPORT_ANDROID_HARDWARE_BUFFER_INFO_ANDROID, NULL, NULL };

        if (!props || !allocate || allocate(&d, &s->ahb) != 0 || !s->ahb
            || props(vk.device, s->ahb, &bp) != VK_SUCCESS || (type = memory_type(bp.memoryTypeBits)) < 0)
            return 0;
        in.buffer = s->ahb;
        di.pNext = &in;
        ai.pNext = &di;
        ai.allocationSize = bp.allocationSize;
        ai.memoryTypeIndex = (uint32_t)type;
        if (vk.AllocateMemory(vk.device, &ai, NULL, &s->mem) != VK_SUCCESS)
            return 0;
    }
#else
    {
        PFN_vkGetMemoryFdKHR get = (PFN_vkGetMemoryFdKHR)vk.GetDeviceProcAddr(vk.device, "vkGetMemoryFdKHR");
        VkExportMemoryAllocateInfo ei = { VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO, &di, HANDLE_TYPE };
        VkMemoryGetFdInfoKHR gi = { VK_STRUCTURE_TYPE_MEMORY_GET_FD_INFO_KHR, NULL, VK_NULL_HANDLE, HANDLE_TYPE };
        VkMemoryRequirements req;

        vk.GetImageMemoryRequirements(vk.device, s->img, &req);
        if (!get || !(xp.externalMemoryProperties.externalMemoryFeatures & VK_EXTERNAL_MEMORY_FEATURE_EXPORTABLE_BIT)
            || (type = memory_type(req.memoryTypeBits)) < 0)
            return 0;
        ai.pNext = &ei;
        ai.allocationSize = req.size;
        ai.memoryTypeIndex = (uint32_t)type;
        if (vk.AllocateMemory(vk.device, &ai, NULL, &s->mem) != VK_SUCCESS)
            return 0;
        gi.memory = s->mem;
        if (get(vk.device, &gi, &s->fd) != VK_SUCCESS) {
            s->fd = -1;
            return 0;
        }
        s->bytes = req.size;
    }
#endif
    if (vk.BindImageMemory(vk.device, s->img, s->mem, 0) != VK_SUCCESS)
        return 0;
    s->w = w;
    s->h = h;
    s->id = ++s_ids;
    return 1;
}

static void barrier(VkImage img, VkAccessFlags from, VkAccessFlags to, VkImageLayout was, VkImageLayout is,
                    uint32_t from_q, uint32_t to_q, VkPipelineStageFlags after, VkPipelineStageFlags before)
{
    VkImageMemoryBarrier b = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, NULL, from, to, was, is, from_q, to_q, img,
                               { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };

    vk.CmdPipelineBarrier(host_vk_cmd(), after, before, 0, 0, NULL, 0, NULL, 1, &b);
}

int host_vk_share_put(int slot, HostVkImg *src, uint32_t sw, uint32_t sh, uint32_t w, uint32_t h)
{
    static uint64_t before;             /* the last frame's submit */
    VkImageBlit b = { { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, { { 0, 0, 0 }, { (int32_t)sw, (int32_t)sh, 1 } },
                      { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, { { 0, 0, 0 }, { (int32_t)w, (int32_t)h, 1 } } };
    Shared *s = &s_shared[slot];
    uint64_t now;

    if (!host_vk_share_ok(NULL) || host_vk_dead())
        return 0;
    if (s->drawn) {
        /* The window drew from it: that must be over (another context's work, which only EGL can tell). */
        int r = w_gl.eglClientWaitSyncKHR(w_gl.dpy, s->drawn, 0, WAIT_NS);
        w_gl.eglDestroySyncKHR(w_gl.dpy, s->drawn);
        s->drawn = NULL;
        if (r != EGL_CONDITION_SATISFIED_) {
            static int said;
            if (!said++)
                fprintf(stderr, "  [VK] the window still draws from a slot after a second (0x%X)\n", (unsigned)r);
        }
    }
    if (s->sent) {                      /* a frame the window never took may still be on its way */
        if (vk.WaitForFences(vk.device, 1, &s->fence, VK_TRUE, WAIT_NS) != VK_SUCCESS)
            return 0;
        vk.ResetFences(vk.device, 1, &s->fence);
        s->sent = 0;
    }
    if ((s->w != w || s->h != h || !s->img) && !image_make(s, w, h)) {
        image_drop(s);
        broken("no memory both can use");
        return 0;
    }
    host_vk_img_to(src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    /* What was in it does not matter, so nothing has to be taken back from OpenGL. */
    barrier(s->img, 0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT);
    vk.CmdBlitImage(host_vk_cmd(), src->img, src->layout, s->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &b,
                    sw == w && sh == h ? VK_FILTER_NEAREST : VK_FILTER_LINEAR);
    barrier(s->img, VK_ACCESS_TRANSFER_WRITE_BIT, 0, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL,
            vk.family, OTHER_SIDE, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
    now = host_vk_submit();
    /* A fence of the slot's own, for the window's thread: it signals once all that was submitted is done. */
    if (host_vk_dead() || vk.QueueSubmit(vk.queue, 0, NULL, s->fence) != VK_SUCCESS)
        return 0;
    s->sent = 1;
    if (before && before < now && !host_vk_wait(before))
        return 0;
    before = now;
    return 1;
}

void host_vk_share_close(void)
{
    int i;

    pthread_mutex_lock(&s_mu);
    for (i = 0; i < HOST_VK_SHARE_SLOTS; i++) {
        Shared *s = &s_shared[i];
        image_drop(s);
        if (s->fence)
            vk.DestroyFence(vk.device, s->fence, NULL);
        s->fence = VK_NULL_HANDLE;
        s->sent = 0;
        s->w = s->h = 0;
    }
    pthread_mutex_unlock(&s_mu);
}

#else

int host_vk_share_window(char *why, size_t n) { snprintf(why, n, "not on this system"); return 0; }
int host_vk_share_ok(const char **why) { if (why) *why = "not on this system"; return 0; }
int host_vk_share_put(int slot, HostVkImg *src, uint32_t sw, uint32_t sh, uint32_t w, uint32_t h)
{ (void)slot; (void)src; (void)sw; (void)sh; (void)w; (void)h; return 0; }
unsigned host_vk_share_texture(int slot) { (void)slot; return 0; }
void host_vk_share_drawn(int slot) { (void)slot; }
void host_vk_share_window_lost(void) {}
void host_vk_share_close(void) {}

#endif
