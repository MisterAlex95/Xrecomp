/* The Vulkan device under the Vulkan render back end (vk/host_vk_dev.h). */
#include "host_vk_dev.h"
#include "host_vk_sets.h"
#include "host_vk_share.h"
#include "../../consoles/n64/runtime/n64_vk_driver.h"   /* a driver the player chose */

#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

HostVk vk;

static void *s_lib;
static int s_dead, s_validate, s_errors;
static VkDebugUtilsMessengerEXT s_messenger;
static PFN_vkDestroyDebugUtilsMessengerEXT s_messenger_free;

#define TIMEOUT_NS 5000000000ull        /* a GPU that takes longer is taken for lost */

/* ---- command buffers ----------------------------------------------------- */

typedef struct {
    VkBuffer buf;
    VkImage img;
    VkImageView view;
    VkFramebuffer fb;
    HostVkMem mem;
    VkSampler sampler;
    VkPipeline pipe;
} Trash;

#define POOL_SETS 512
#define MAX_POOLS 64

#define CHUNKS 16
#define CHUNK_MIN (4u << 20)
/* A command buffer and what it uses. Four in turn: the CPU runs at most that many submits ahead. */
#define SLOTS 4
typedef struct {
    VkCommandPool pool;
    VkCommandBuffer cmd, pre;
    VkFence fence;
    uint64_t serial;                    /* of its last submit; 0: never */
    int busy;                           /* submitted, not seen done */
    int timed;                          /* its submit wrote its times: 1, 2 with `pre` before `cmd` */
    Trash *trash;
    uint32_t ntrash, trash_cap;
    HostVkBuf chunk[CHUNKS];
    uint32_t nchunk, cur;
    size_t used;                        /* of chunk[cur] */
    VkDescriptorPool sets[MAX_POOLS];
    uint32_t npool, pool_cur, pool_used;
} Slot;
static Slot s_slot[SLOTS];
static uint32_t s_at;
static int s_recording, s_pre;           /* cmd, pre: begun */
static uint64_t s_serial;               /* the last submit's */

/* When the GPU began and ended each submit: three times a slot, the start of pre, the start of cmd, the end of cmd. */
static VkQueryPool s_clock;             /* none: the device has no timestamps */
static uint64_t s_time_mask, s_time_end, s_gpu_ns;      /* the bits that count; when the last submit ended; the total */

static void time_read(Slot *s)
{
    uint32_t q = (uint32_t)(s - s_slot) * 3 + (s->timed == 2 ? 0 : 1);
    uint64_t t[3], from, to;

    if (!s->timed)
        return;
    if (vk.GetQueryPoolResults(vk.device, s_clock, q, s->timed + 1, sizeof t, t, sizeof t[0],
                               VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
        from = t[0] & s_time_mask;
        to = t[s->timed] & s_time_mask;
        /* The GPU reads a submit's start while it still finishes the one before. */
        if (from < s_time_end && s_time_end <= to)
            from = s_time_end;
        if (to >= from)
            s_gpu_ns += (uint64_t)((double)(to - from) * vk.props.limits.timestampPeriod);
        s_time_end = to;
    }
    s->timed = 0;
}

uint64_t host_vk_gpu_ns(void) { return s_gpu_ns; }

static void lost(const char *what, VkResult r)
{
    if (!s_dead)
        fprintf(stderr, "  [GPUVK] %s failed (%d)\n", what, (int)r);
    s_dead = 1;
}

static void mem_free(const HostVkMem *m);

static void trash_run(Slot *s)
{
    uint32_t i;

    for (i = 0; i < s->ntrash; i++) {
        Trash *t = &s->trash[i];
        /* From here on the driver may give its name to another object. */
        host_vk_sets_forget((uint64_t)(uintptr_t)t->view);
        host_vk_sets_forget((uint64_t)(uintptr_t)t->sampler);
        if (t->fb) vk.DestroyFramebuffer(vk.device, t->fb, NULL);
        if (t->view) vk.DestroyImageView(vk.device, t->view, NULL);
        if (t->img) vk.DestroyImage(vk.device, t->img, NULL);
        if (t->buf) vk.DestroyBuffer(vk.device, t->buf, NULL);
        if (t->sampler) vk.DestroySampler(vk.device, t->sampler, NULL);
        if (t->pipe) vk.DestroyPipeline(vk.device, t->pipe, NULL);
        mem_free(&t->mem);
    }
    s->ntrash = 0;
}

static void trash_add(Trash t)
{
    Slot *s = &s_slot[s_at];

    if (s->ntrash == s->trash_cap) {
        uint32_t cap = s->trash_cap ? s->trash_cap * 2 : 64;
        Trash *p = (Trash *)realloc(s->trash, cap * sizeof *p);
        if (!p) {
            fprintf(stderr, "  [GPUVK] out of memory: an object is never freed\n");
            return;
        }
        s->trash = p;
        s->trash_cap = cap;
    }
    s->trash[s->ntrash++] = t;
}

static int slot_done(Slot *s, uint64_t timeout)
{
    VkResult r;

    if (!s->busy)
        return 1;
    r = vk.WaitForFences(vk.device, 1, &s->fence, VK_TRUE, timeout);
    if (r != VK_SUCCESS) {
        lost("waiting for the GPU", r);
        return 0;
    }
    s->busy = 0;
    time_read(s);
    return 1;
}

/* The slot's command buffers, ready to be begun. */
static void begin(VkCommandBuffer c, int *on)
{
    VkCommandBufferBeginInfo bi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, NULL,
                                    VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, NULL };

    if (!s_recording && !s_pre)
        vk.ResetCommandPool(vk.device, s_slot[s_at].pool, 0);
    vk.BeginCommandBuffer(c, &bi);
    if (s_clock) {
        uint32_t q = s_at * 3, pre = on == &s_pre;
        vk.CmdResetQueryPool(c, s_clock, pre ? q : q + 1, pre ? 1 : 2);
        vk.CmdWriteTimestamp(c, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, s_clock, pre ? q : q + 1);
    }
    *on = 1;
}

VkCommandBuffer host_vk_cmd(void)
{
    Slot *s = &s_slot[s_at];

    if (!s_recording)
        begin(s->cmd, &s_recording);
    return s->cmd;
}

static void (*s_pre_end)(void);
void host_vk_pre_pass_end(void (*end)(void)) { s_pre_end = end; }

VkCommandBuffer host_vk_pre(void)
{
    if (s_pre_end)
        s_pre_end();
    return host_vk_pre_pass();
}

VkCommandBuffer host_vk_pre_pass(void)
{
    Slot *s = &s_slot[s_at];

    if (!s_pre)
        begin(s->pre, &s_pre);
    return s->pre;
}

uint64_t host_vk_now(void) { return s_serial + 1; }

/* The next slot, its previous work done and its leftovers gone: objects freed between submits go there. */
static void slot_next(void)
{
    Slot *s;
    uint32_t i;

    s_at = (s_at + 1) % SLOTS;
    s = &s_slot[s_at];
    if (slot_done(s, TIMEOUT_NS))
        trash_run(s);
    s->cur = 0;
    s->used = 0;
    for (i = 0; i < s->npool && i <= s->pool_cur; i++)
        vk.ResetDescriptorPool(vk.device, s->sets[i], 0);
    s->pool_cur = s->pool_used = 0;
}

uint64_t host_vk_submit(void)
{
    Slot *s = &s_slot[s_at];
    VkCommandBuffer c[2];
    VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO, NULL, 0, NULL, NULL, 0, c, 0, NULL };
    VkResult r = VK_SUCCESS;

    if (!s_recording && !s_pre)
        return s_serial;
    if (s_pre_end)
        s_pre_end();
    if (s_clock && s_recording)
        vk.CmdWriteTimestamp(s->cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, s_clock, s_at * 3 + 2);
    s->timed = s_clock && s_recording ? 1 + s_pre : 0;
    if (s_pre)
        r = vk.EndCommandBuffer(c[si.commandBufferCount++] = s->pre);
    if (s_recording && r == VK_SUCCESS)
        r = vk.EndCommandBuffer(c[si.commandBufferCount++] = s->cmd);
    s_recording = s_pre = 0;
    if (r == VK_SUCCESS && !s_dead) {
        vk.ResetFences(vk.device, 1, &s->fence);
        r = vk.QueueSubmit(vk.queue, 1, &si, s->fence);
        s->busy = r == VK_SUCCESS;
    }
    if (!s->busy)
        s->timed = 0;
    if (r != VK_SUCCESS)
        lost("submitting to the GPU", r);
    s->serial = ++s_serial;
    slot_next();
    return s_serial;
}

int host_vk_wait(uint64_t serial)
{
    int i;

    for (i = 0; i < SLOTS; i++)
        if (s_slot[i].serial && s_slot[i].serial <= serial && !slot_done(&s_slot[i], TIMEOUT_NS))
            return 0;
    return !s_dead;
}

int host_vk_done(uint64_t serial)
{
    int i;

    for (i = 0; i < SLOTS; i++)
        if (s_slot[i].busy && s_slot[i].serial <= serial && vk.GetFenceStatus(vk.device, s_slot[i].fence) == VK_NOT_READY)
            return 0;
    return serial <= s_serial;
}

int host_vk_dead(void) { return s_dead; }

void host_vk_settle(void)
{
    int i;

    for (i = 0; i < SLOTS && !s_dead; i++) {      /* a slot's leftovers go when its turn comes again */
        (void)host_vk_cmd();
        (void)host_vk_submit();
    }
}

static int s_short, s_fail;

int host_vk_short(void)
{
    int r = s_short;
    s_short = 0;
    return r;
}

void host_vk_fail_memory(int n) { s_fail = n; }

/* vkAllocateMemory's last word: 0 is remembered for host_vk_short. */
static int mem_got(int ok)
{
    s_short |= !ok;
    return ok;
}

static int mem_refused(void) { return s_fail > 0 && s_fail-- ? !mem_got(0) : 0; }
int host_vk_errors(void) { return s_validate ? s_errors : -1; }

/* ---- memory -------------------------------------------------------------- */

/* The first memory type of `bits` with every flag of `want`, best with `like` too. -1: none. */
static int memory_type(uint32_t bits, VkMemoryPropertyFlags want, VkMemoryPropertyFlags like)
{
    int pass;
    uint32_t i;

    for (pass = 0; pass < 2; pass++)
        for (i = 0; i < vk.memory.memoryTypeCount; i++) {
            VkMemoryPropertyFlags f = vk.memory.memoryTypes[i].propertyFlags, w = pass ? want : want | like;
            if ((bits & 1u << i) && (f & w) == w)
                return (int)i;
        }
    return -1;
}

/* Images share blocks: a driver allows few allocations (4096 is common), and each costs a system call. */
#define BLOCK ((VkDeviceSize)16 << 20)
#define BLOCK_MAX_PIECE ((VkDeviceSize)4 << 20)     /* a bigger one gets memory of its own */
#define MAX_BLOCKS 128
#define VERTICES (-1)
typedef struct { VkDeviceSize off, size; } Range;
static struct {
    VkDeviceMemory mem;
    int type;
    Range *free;                        /* in order, never touching */
    uint32_t n, cap;
    HostVkBuf buf;                        /* a block of vertices is one buffer (type VERTICES) */
} s_block[MAX_BLOCKS];

static int range_insert(int b, uint32_t at, Range r)
{
    if (s_block[b].n == s_block[b].cap) {
        uint32_t cap = s_block[b].cap ? s_block[b].cap * 2 : 16;
        Range *p = (Range *)realloc(s_block[b].free, cap * sizeof *p);
        if (!p)
            return 0;
        s_block[b].free = p;
        s_block[b].cap = cap;
    }
    memmove(&s_block[b].free[at + 1], &s_block[b].free[at], (s_block[b].n - at) * sizeof(Range));
    s_block[b].free[at] = r;
    s_block[b].n++;
    return 1;
}

static void range_remove(int b, uint32_t at)
{
    s_block[b].n--;
    memmove(&s_block[b].free[at], &s_block[b].free[at + 1], (s_block[b].n - at) * sizeof(Range));
}

/* A piece of block b, cut from its first free range that holds it. */
static int block_take(int b, const VkMemoryRequirements *req, HostVkMem *m)
{
    uint32_t i;

    for (i = 0; i < s_block[b].n; i++) {
        Range r = s_block[b].free[i];
        VkDeviceSize off = (r.off + req->alignment - 1) / req->alignment * req->alignment;
        VkDeviceSize end = r.off + r.size;
        if (off + req->size > end)
            continue;
        if (off > r.off && off + req->size < end) {     /* a range on both sides */
            Range after = { off + req->size, end - off - req->size };
            if (!range_insert(b, i + 1, after))
                return 0;
            s_block[b].free[i].size = off - r.off;
        } else if (off > r.off) {
            s_block[b].free[i].size = off - r.off;
        } else if (off + req->size < end) {
            s_block[b].free[i].off = off + req->size;
            s_block[b].free[i].size = end - off - req->size;
        } else {
            range_remove(b, i);
        }
        m->mem = s_block[b].mem;
        m->block = b;
        m->off = off;
        m->size = req->size;
        return 1;
    }
    return 0;
}

static int mem_alloc(const VkMemoryRequirements *req, HostVkMem *m)
{
    int t = memory_type(req->memoryTypeBits, 0, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT), b, spare = -1;
    VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, req->size, (uint32_t)t };
    Range all = { 0, BLOCK };

    memset(m, 0, sizeof *m);
    m->block = -1;
    if (t < 0 || mem_refused())
        return 0;
    for (b = 0; req->size <= BLOCK_MAX_PIECE && b < MAX_BLOCKS; b++) {
        if (!s_block[b].mem) {
            if (spare < 0)
                spare = b;
        } else if (s_block[b].type == t && block_take(b, req, m)) {
            return 1;
        }
    }
    if (spare >= 0) {
        ai.allocationSize = BLOCK;
        s_block[spare].n = 0;
        if (range_insert(spare, 0, all)
            && vk.AllocateMemory(vk.device, &ai, NULL, &s_block[spare].mem) == VK_SUCCESS) {
            s_block[spare].type = t;
            return block_take(spare, req, m);
        }
        s_block[spare].mem = VK_NULL_HANDLE;
        ai.allocationSize = req->size;
    }
    return mem_got(vk.AllocateMemory(vk.device, &ai, NULL, &m->mem) == VK_SUCCESS);
}

static void mem_free(const HostVkMem *m)
{
    int b = m->block;
    uint32_t i;
    Range r = { m->off, m->size };

    if (!m->mem)
        return;
    if (b < 0) {
        vk.FreeMemory(vk.device, m->mem, NULL);
        return;
    }
    for (i = 0; i < s_block[b].n && s_block[b].free[i].off < r.off; i++)
        ;
    if (i && s_block[b].free[i - 1].off + s_block[b].free[i - 1].size == r.off) {
        i--;
        r.off = s_block[b].free[i].off;
        r.size += s_block[b].free[i].size;
        range_remove(b, i);
    }
    if (i < s_block[b].n && r.off + r.size == s_block[b].free[i].off) {
        r.size += s_block[b].free[i].size;
        range_remove(b, i);
    }
    if (r.size == BLOCK) {
        if (s_block[b].buf.buf)
            vk.DestroyBuffer(vk.device, s_block[b].buf.buf, NULL);
        memset(&s_block[b].buf, 0, sizeof s_block[b].buf);
        vk.FreeMemory(vk.device, s_block[b].mem, NULL);
        s_block[b].mem = VK_NULL_HANDLE;
        s_block[b].n = 0;
    } else if (!range_insert(b, i, r)) {
        fprintf(stderr, "  [GPUVK] out of memory: a piece of GPU memory is lost\n");
    }
}

static int buf_make(HostVkBuf *b, size_t size, VkBufferUsageFlags usage, VkMemoryPropertyFlags like)
{
    VkBufferCreateInfo ci = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, NULL, 0, size, usage,
                              VK_SHARING_MODE_EXCLUSIVE, 0, NULL };
    VkMemoryAllocateInfo ai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, 0, 0 };
    VkMemoryRequirements req;
    void *map = NULL;
    int t;

    memset(b, 0, sizeof *b);
    if (vk.CreateBuffer(vk.device, &ci, NULL, &b->buf) != VK_SUCCESS)
        return 0;
    vk.GetBufferMemoryRequirements(vk.device, b->buf, &req);
    /* Coherent when asked for: nothing is flushed then. */
    t = memory_type(req.memoryTypeBits,
                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | (like & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT), like);
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = (uint32_t)t;
    if (t < 0 || mem_refused() || !mem_got(vk.AllocateMemory(vk.device, &ai, NULL, &b->mem) == VK_SUCCESS)
        || vk.BindBufferMemory(vk.device, b->buf, b->mem, 0) != VK_SUCCESS
        || vk.MapMemory(vk.device, b->mem, 0, VK_WHOLE_SIZE, 0, &map) != VK_SUCCESS) {
        vk.DestroyBuffer(vk.device, b->buf, NULL);
        if (b->mem)
            vk.FreeMemory(vk.device, b->mem, NULL);
        memset(b, 0, sizeof *b);
        fprintf(stderr, "  [GPUVK] no memory for a buffer of %zu KB\n", size >> 10);
        return 0;
    }
    b->map = (uint8_t *)map;
    b->size = size;
    b->coherent = (vk.memory.memoryTypes[t].propertyFlags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0;
    return 1;
}

void host_vk_buf_free(HostVkBuf *b)
{
    Trash t = { .buf = b->buf, .mem = { b->mem, -1, 0, 0 } };

    if (b->buf)
        trash_add(t);                   /* freeing the memory unmaps it */
    memset(b, 0, sizeof *b);
}

int host_vk_piece_make(HostVkPiece *p, size_t n)
{
    VkMemoryRequirements req = { (n + 15) & ~(size_t)15, 16, 0 };
    Range all = { 0, BLOCK };
    int b, spare = -1;

    memset(p, 0, sizeof *p);
    if (req.size > BLOCK_MAX_PIECE)
        return 0;
    for (b = 0; b < MAX_BLOCKS; b++) {
        if (!s_block[b].mem) {
            if (spare < 0)
                spare = b;
        } else if (s_block[b].type == VERTICES && block_take(b, &req, &p->mem)) {
            break;
        }
    }
    if (b == MAX_BLOCKS) {
        if ((b = spare) < 0
            || !buf_make(&s_block[b].buf, BLOCK, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, VK_MEMORY_PROPERTY_HOST_COHERENT_BIT
                                                                             | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT))
            return 0;
        s_block[b].mem = s_block[b].buf.mem;
        s_block[b].type = VERTICES;
        s_block[b].n = 0;
        if (!range_insert(b, 0, all) || !block_take(b, &req, &p->mem))
            return 0;
    }
    p->buf = s_block[b].buf.buf;
    p->map = s_block[b].buf.map + p->mem.off;
    return 1;
}

void host_vk_piece_free(HostVkPiece *p)
{
    Trash t = { .mem = p->mem };

    if (p->buf)
        trash_add(t);
    memset(p, 0, sizeof *p);
}

int host_vk_readback_buf(HostVkBuf *b, size_t size)
{
    if (b->buf && b->size >= size)
        return 1;
    host_vk_buf_free(b);
    return buf_make(b, size, VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
}

void host_vk_buf_invalidate(HostVkBuf *b)
{
    VkMappedMemoryRange r = { VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE, NULL, b->mem, 0, VK_WHOLE_SIZE };

    if (b->buf && !b->coherent)
        vk.InvalidateMappedMemoryRanges(vk.device, 1, &r);
}

void *host_vk_stream(size_t n, size_t align, VkBuffer *buf, VkDeviceSize *off)
{
    Slot *s = &s_slot[s_at];
    size_t at = (s->used + align - 1) / align * align;

    while (s->cur < s->nchunk && at + n > s->chunk[s->cur].size) {
        s->cur++;
        at = 0;
    }
    if (s->cur == s->nchunk) {
        /* A HOST_COHERENT type that is HOST_VISIBLE always exists (the specification), so nothing is flushed. */
        if (s->nchunk == CHUNKS) {
            /* The last one, still in use by this very command buffer, makes room for a bigger one. */
            host_vk_buf_free(&s->chunk[--s->nchunk]);
            s->cur = s->nchunk;
        }
        if (!buf_make(&s->chunk[s->nchunk], (n > CHUNK_MIN ? n : CHUNK_MIN) + HOST_VK_PAST,
                      VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT
                          | VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                      VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) {
            s->used = 0;
            return NULL;
        }
        s->chunk[s->nchunk++].size -= HOST_VK_PAST;
    }
    *buf = s->chunk[s->cur].buf;
    *off = at;
    s->used = at + n;
    return s->chunk[s->cur].map + at;
}

void *host_vk_staging(size_t n, VkBuffer *buf, VkDeviceSize *off)
{
    return host_vk_stream(n, 16, buf, off);
}

/* ---- descriptor sets ----------------------------------------------------- */

VkDescriptorSet host_vk_set(VkDescriptorSetLayout layout)
{
    Slot *s = &s_slot[s_at];
    static const VkDescriptorPoolSize size[2] = {
        { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, POOL_SETS * 4 },
        { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, POOL_SETS } };
    VkDescriptorPoolCreateInfo ci = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, NULL, 0, POOL_SETS, 2, size };
    VkDescriptorSetAllocateInfo ai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, NULL, VK_NULL_HANDLE, 1,
                                       &layout };
    VkDescriptorSet set;

    if (s->pool_used == POOL_SETS && s->pool_cur < MAX_POOLS - 1) {
        s->pool_cur++;
        s->pool_used = 0;
    }
    if (s->pool_cur == s->npool) {
        if (vk.CreateDescriptorPool(vk.device, &ci, NULL, &s->sets[s->npool]) != VK_SUCCESS)
            return VK_NULL_HANDLE;
        s->npool++;
    }
    ai.descriptorPool = s->sets[s->pool_cur];
    if (s->pool_used == POOL_SETS || vk.AllocateDescriptorSets(vk.device, &ai, &set) != VK_SUCCESS)
        return VK_NULL_HANDLE;
    s->pool_used++;
    return set;
}

/* ---- images -------------------------------------------------------------- */

VkImageView host_vk_view(const HostVkImg *i, VkImageAspectFlags aspect, VkComponentSwizzle alpha)
{
    VkImageViewCreateInfo vi = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, NULL, 0, i->img,
                                 i->d ? VK_IMAGE_VIEW_TYPE_3D
                                 : i->layers == 6 ? VK_IMAGE_VIEW_TYPE_CUBE : VK_IMAGE_VIEW_TYPE_2D, i->format,
                                 { VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY,
                                   VK_COMPONENT_SWIZZLE_IDENTITY, alpha },
                                 { aspect, 0, i->levels, 0, i->layers } };
    VkImageView v = VK_NULL_HANDLE;

    return vk.CreateImageView(vk.device, &vi, NULL, &v) == VK_SUCCESS ? v : VK_NULL_HANDLE;
}

static int image_make(HostVkImg *i, VkImageUsageFlags usage)
{
    VkImageCreateInfo ci = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, NULL,
                             i->layers == 6 ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0u,
                             i->d ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D, i->format, { i->w, i->h, i->d ? i->d : 1 },
                             i->levels, i->layers, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_TILING_OPTIMAL, usage,
                             VK_SHARING_MODE_EXCLUSIVE, 0, NULL, VK_IMAGE_LAYOUT_UNDEFINED };
    VkMemoryRequirements req;

    i->aspect = i->format == vk.depth_format ? VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT
                                             : VK_IMAGE_ASPECT_COLOR_BIT;
    if (vk.CreateImage(vk.device, &ci, NULL, &i->img) != VK_SUCCESS)
        goto fail;
    vk.GetImageMemoryRequirements(vk.device, i->img, &req);
    if (!mem_alloc(&req, &i->mem) || vk.BindImageMemory(vk.device, i->img, i->mem.mem, i->mem.off) != VK_SUCCESS
        || !(i->view = host_vk_view(i, i->aspect, VK_COMPONENT_SWIZZLE_IDENTITY)))
        goto fail;
    return 1;
fail:
    if (i->img)
        vk.DestroyImage(vk.device, i->img, NULL);
    mem_free(&i->mem);
    fprintf(stderr, "  [GPUVK] no memory for a %ux%u image\n", i->w, i->h);
    memset(i, 0, sizeof *i);
    return 0;
}

int host_vk_img_make(HostVkImg *i, uint32_t w, uint32_t h, VkFormat format, VkImageUsageFlags usage)
{
    memset(i, 0, sizeof *i);
    i->format = format;
    i->w = w;
    i->h = h;
    i->levels = i->layers = 1;
    return image_make(i, usage);
}

int host_vk_tex_make(HostVkImg *i, uint32_t w, uint32_t h, uint32_t d, int cube, uint32_t levels, VkFormat format)
{
    memset(i, 0, sizeof *i);
    i->format = format;
    i->w = w;
    i->h = h;
    i->d = d;
    i->levels = levels;
    i->layers = cube ? 6 : 1;
    return image_make(i, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
}

void host_vk_img_free(HostVkImg *i)
{
    Trash t = { .img = i->img, .view = i->view, .mem = i->mem };

    if (i->img)
        trash_add(t);
    memset(i, 0, sizeof *i);
}

void host_vk_view_free(VkImageView v)
{
    Trash t = { .view = v };

    if (v)
        trash_add(t);
}

void host_vk_fb_free(VkFramebuffer fb)
{
    Trash t = { .fb = fb };

    trash_add(t);
}

void host_vk_sampler_free(VkSampler s)
{
    Trash t = { .sampler = s };

    trash_add(t);
}

void host_vk_pipeline_free(VkPipeline p)
{
    Trash t = { .pipe = p };

    trash_add(t);
}

/* What reads and writes an image in a layout. */
static void layout_use(VkImageLayout l, VkPipelineStageFlags *stage, VkAccessFlags *access)
{
    switch (l) {
    case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:
        *stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        *access = VK_ACCESS_TRANSFER_WRITE_BIT;
        break;
    case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:
        *stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        *access = VK_ACCESS_TRANSFER_READ_BIT;
        break;
    case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:
        *stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        *access = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        break;
    case VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:
        *stage = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        *access = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        break;
    case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:
        *stage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        *access = VK_ACCESS_SHADER_READ_BIT;
        break;
    default:                            /* UNDEFINED: nothing before */
        *stage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
        *access = 0;
        break;
    }
}

static void img_to(VkCommandBuffer c, HostVkImg *i, VkImageLayout layout)
{
    VkImageMemoryBarrier b = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, NULL, 0, 0, i->layout, layout,
                               VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, i->img,
                               { i->aspect, 0, i->levels, 0, i->layers } };
    VkPipelineStageFlags from, to;

    layout_use(i->layout, &from, &b.srcAccessMask);
    layout_use(layout, &to, &b.dstAccessMask);
    vk.CmdPipelineBarrier(c, from, to, 0, 0, NULL, 0, NULL, 1, &b);
    i->layout = layout;
}

void host_vk_img_to(HostVkImg *i, VkImageLayout layout)
{
    if (layout == i->layout && (layout == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL
                                || layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)) {
        i->read_in = host_vk_now();
        return;                         /* reads do not wait for reads */
    }
    i->put_in = host_vk_now();
    img_to(host_vk_cmd(), i, layout);
}

void host_vk_img_pre(HostVkImg *i, VkImageLayout layout)
{
    img_to(host_vk_pre(), i, layout);
}

/* ---- start --------------------------------------------------------------- */

static VKAPI_ATTR VkBool32 VKAPI_CALL on_message(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                                 VkDebugUtilsMessageTypeFlagsEXT type,
                                                 const VkDebugUtilsMessengerCallbackDataEXT *data, void *user)
{
    (void)type;
    (void)user;
    if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT)
        s_errors++;
    if (s_errors <= 20)
        fprintf(stderr, "  [GPUVK] validation: %s\n", data->pMessage);
    return VK_FALSE;
}

static int has_ext(const VkExtensionProperties *e, uint32_t n, const char *name)
{
    uint32_t i;

    for (i = 0; i < n; i++)
        if (strcmp(e[i].extensionName, name) == 0)
            return 1;
    return 0;
}

static int instance_make(PFN_vkGetInstanceProcAddr gipa, char *why, size_t n)
{
    PFN_vkCreateInstance create = (PFN_vkCreateInstance)gipa(NULL, "vkCreateInstance");
    PFN_vkEnumerateInstanceVersion version = (PFN_vkEnumerateInstanceVersion)gipa(NULL, "vkEnumerateInstanceVersion");
    PFN_vkEnumerateInstanceExtensionProperties exts =
        (PFN_vkEnumerateInstanceExtensionProperties)gipa(NULL, "vkEnumerateInstanceExtensionProperties");
    PFN_vkEnumerateInstanceLayerProperties layers =
        (PFN_vkEnumerateInstanceLayerProperties)gipa(NULL, "vkEnumerateInstanceLayerProperties");
    VkApplicationInfo app = { VK_STRUCTURE_TYPE_APPLICATION_INFO, NULL, "XRecomp", 1, "XRecomp", 1,
                              VK_API_VERSION_1_1 };
    VkInstanceCreateInfo ci = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, NULL, 0, &app, 0, NULL, 0, NULL };
    VkValidationFeatureEnableEXT sync = VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT;
    VkValidationFeaturesEXT vf = { VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT, NULL, 1, &sync, 0, NULL };
    const char *layer = "VK_LAYER_KHRONOS_validation", *ext[3];
    const char *e = getenv("RECOMP_GPU_VK_VALIDATE");
    uint32_t v = VK_API_VERSION_1_0, count = 0;
    VkExtensionProperties *p;
    VkResult r;

    if (!create || !version || version(&v) != VK_SUCCESS || v < VK_API_VERSION_1_1) {
        snprintf(why, n, "Vulkan %u.%u, 1.1 needed", VK_VERSION_MAJOR(v), VK_VERSION_MINOR(v));
        return 0;
    }
    ci.ppEnabledExtensionNames = ext;
    if (exts && exts(NULL, &count, NULL) == VK_SUCCESS && count
        && (p = (VkExtensionProperties *)calloc(count, sizeof *p)) != NULL) {
        exts(NULL, &count, p);
        if (has_ext(p, count, VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME)) {   /* MoltenVK */
            ext[ci.enabledExtensionCount++] = VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME;
            ci.flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
        }
        free(p);
    }
    s_validate = 0;
    s_errors = 0;
    if (e && *e && strcmp(e, "0") != 0 && layers) {
        VkLayerProperties *l;
        uint32_t i, nl = 0;
        layers(&nl, NULL);
        l = (VkLayerProperties *)calloc(nl ? nl : 1, sizeof *l);
        if (l)
            layers(&nl, l);
        for (i = 0; l && i < nl; i++)
            s_validate |= strcmp(l[i].layerName, layer) == 0;
        free(l);
        if (!s_validate)
            fprintf(stderr, "  [GPUVK] RECOMP_GPU_VK_VALIDATE: no %s here\n", layer);
    }
    if (s_validate) {
        ci.enabledLayerCount = 1;
        ci.ppEnabledLayerNames = &layer;
        ext[ci.enabledExtensionCount++] = VK_EXT_DEBUG_UTILS_EXTENSION_NAME;
        ext[ci.enabledExtensionCount++] = VK_EXT_VALIDATION_FEATURES_EXTENSION_NAME;
        ci.pNext = &vf;
    }
    r = create(&ci, NULL, &vk.instance);
    if (r != VK_SUCCESS) {
        vk.instance = VK_NULL_HANDLE;
        snprintf(why, n, "vkCreateInstance failed (%d)", (int)r);
        return 0;
    }
#define F(n) vk.n = (PFN_vk##n)gipa(vk.instance, "vk" #n);
    HOST_VK_INSTANCE_FNS(F)
#undef F
    if (s_validate) {
        VkDebugUtilsMessengerCreateInfoEXT mi = {
            VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT, NULL, 0,
            VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT,
            VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT, on_message, NULL };
        PFN_vkCreateDebugUtilsMessengerEXT mk =
            (PFN_vkCreateDebugUtilsMessengerEXT)gipa(vk.instance, "vkCreateDebugUtilsMessengerEXT");
        s_messenger_free =
            (PFN_vkDestroyDebugUtilsMessengerEXT)gipa(vk.instance, "vkDestroyDebugUtilsMessengerEXT");
        if (mk)
            mk(vk.instance, &mi, NULL, &s_messenger);
        fprintf(stderr, "  [GPUVK] validation %s\n", s_messenger ? "on: silence means no fault found"
                                                              : "layer loaded, but it cannot report here");
    }
    return 1;
}

static int format_has(VkFormat f, VkFormatFeatureFlags want)
{
    VkFormatProperties p;

    vk.GetPhysicalDeviceFormatProperties(vk.phys, f, &p);
    return (p.optimalTilingFeatures & want) == want;
}

/* A physical device the back end can draw on: 1, with vk.phys, props, family and depth_format set. */
static int device_usable(VkPhysicalDevice d, char *why, size_t n)
{
    VkQueueFamilyProperties q[16];
    uint32_t nq = 16, i;

    vk.phys = d;
    vk.GetPhysicalDeviceProperties(d, &vk.props);
    vk.GetPhysicalDeviceMemoryProperties(d, &vk.memory);
    vk.GetPhysicalDeviceFeatures(d, &vk.feat);
    vk.GetPhysicalDeviceQueueFamilyProperties(d, &nq, q);
    if (vk.props.apiVersion < VK_API_VERSION_1_1) {
        snprintf(why, n, "%s has Vulkan %u.%u, 1.1 needed", vk.props.deviceName,
                 VK_VERSION_MAJOR(vk.props.apiVersion), VK_VERSION_MINOR(vk.props.apiVersion));
        return 0;
    }
    if (vk.props.limits.maxImageDimension2D < 4096) {
        snprintf(why, n, "%s draws at most %u pixels wide", vk.props.deviceName, vk.props.limits.maxImageDimension2D);
        return 0;
    }
    vk.depth_format = VK_FORMAT_UNDEFINED;
    if (format_has(VK_FORMAT_D24_UNORM_S8_UINT, VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT
                                                | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT))
        vk.depth_format = VK_FORMAT_D24_UNORM_S8_UINT;
    else if (format_has(VK_FORMAT_D32_SFLOAT_S8_UINT, VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT
                                                      | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT))
        vk.depth_format = VK_FORMAT_D32_SFLOAT_S8_UINT;
    if (vk.depth_format == VK_FORMAT_UNDEFINED) {
        snprintf(why, n, "%s has no depth and stencil format", vk.props.deviceName);
        return 0;
    }
    for (i = 0; i < nq; i++)
        if (q[i].queueCount && (q[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)) {
            vk.family = i;
            s_time_mask = q[i].timestampValidBits >= 64 ? ~0ull : (1ull << q[i].timestampValidBits) - 1;
            return 1;
        }
    snprintf(why, n, "%s has no graphics queue", vk.props.deviceName);
    return 0;
}

static int device_make(char *why, size_t n)
{
    VkPhysicalDevice d[8];
    uint32_t nd = 8, i, count = 0;
    int pass;
    float prio = 1.0f;
    VkDeviceQueueCreateInfo qi = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, NULL, 0, 0, 1, &prio };
    VkDeviceCreateInfo ci = { VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, NULL, 0, 1, &qi, 0, NULL, 0, NULL, NULL };
    VkPhysicalDeviceCustomBorderColorFeaturesEXT bc = {
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_CUSTOM_BORDER_COLOR_FEATURES_EXT, NULL, VK_FALSE, VK_FALSE };
    VkPhysicalDeviceLineRasterizationFeaturesEXT lr = {
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_LINE_RASTERIZATION_FEATURES_EXT, NULL, VK_FALSE, VK_FALSE, VK_FALSE, VK_FALSE,
        VK_FALSE, VK_FALSE };
    VkPhysicalDeviceFeatures2 f2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, NULL, vk.feat };
    VkExtensionProperties *p;
    const char *ext[8];
    VkPipelineCacheCreateInfo pi = { VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO, NULL, 0, 0, NULL };
    VkResult r;

    r = vk.EnumeratePhysicalDevices(vk.instance, &nd, d);
    if ((r != VK_SUCCESS && r != VK_INCOMPLETE) || !nd) {
        snprintf(why, n, "no Vulkan device");
        return 0;
    }
    /* A GPU before a software driver. */
    for (pass = 0, i = nd; pass < 2 && i == nd; pass++)
        for (i = 0; i < nd; i++) {
            if (!device_usable(d[i], why, n))
                continue;
            if (pass || vk.props.deviceType != VK_PHYSICAL_DEVICE_TYPE_CPU)
                break;
        }
    if (i == nd)
        return 0;
    ci.ppEnabledExtensionNames = ext;
    vk.EnumerateDeviceExtensionProperties(vk.phys, NULL, &count, NULL);
    p = (VkExtensionProperties *)calloc(count ? count : 1, sizeof *p);
    if (p) {
        vk.EnumerateDeviceExtensionProperties(vk.phys, NULL, &count, p);
        if (has_ext(p, count, "VK_KHR_portability_subset"))      /* MoltenVK: must be turned on when it is there */
            ext[ci.enabledExtensionCount++] = "VK_KHR_portability_subset";
        if (has_ext(p, count, VK_EXT_CUSTOM_BORDER_COLOR_EXTENSION_NAME)) {
            f2.pNext = &bc;
            vk.GetPhysicalDeviceFeatures2(vk.phys, &f2);
            vk.border = bc.customBorderColors && bc.customBorderColorWithoutFormat;
        }
        if (vk.border) {
            ext[ci.enabledExtensionCount++] = VK_EXT_CUSTOM_BORDER_COLOR_EXTENSION_NAME;
            ci.pNext = &bc;
        }
        if (has_ext(p, count, VK_EXT_LINE_RASTERIZATION_EXTENSION_NAME)) {
            f2.pNext = &lr;
            vk.GetPhysicalDeviceFeatures2(vk.phys, &f2);
            vk.lines = lr.bresenhamLines != 0;
        }
        if (vk.lines) {
            memset(&lr, 0, sizeof lr);
            lr.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_LINE_RASTERIZATION_FEATURES_EXT;
            lr.bresenhamLines = VK_TRUE;
            lr.pNext = (void *)ci.pNext;
            ext[ci.enabledExtensionCount++] = VK_EXT_LINE_RASTERIZATION_EXTENSION_NAME;
            ci.pNext = &lr;
        }
        for (i = 0; (int)i < host_vk_share_exts.n && has_ext(p, count, host_vk_share_exts.name[i]); i++)
            ;
        vk.share = i && (int)i == host_vk_share_exts.n;
        for (i = 0; vk.share && (int)i < host_vk_share_exts.n; i++)
            ext[ci.enabledExtensionCount++] = host_vk_share_exts.name[i];
        free(p);
    }
    memset(&vk.on, 0, sizeof vk.on);
    vk.on.depthClamp = vk.feat.depthClamp;
    vk.on.largePoints = vk.feat.largePoints;
    vk.on.wideLines = vk.feat.wideLines;
    vk.on.occlusionQueryPrecise = vk.feat.occlusionQueryPrecise;
    vk.on.textureCompressionBC = vk.feat.textureCompressionBC;
    vk.depth_linear = format_has(vk.depth_format, VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT);
    ci.pEnabledFeatures = &vk.on;
    qi.queueFamilyIndex = vk.family;
    r = vk.CreateDevice(vk.phys, &ci, NULL, &vk.device);
    if (r != VK_SUCCESS) {
        vk.device = VK_NULL_HANDLE;
        snprintf(why, n, "vkCreateDevice failed on %s (%d)", vk.props.deviceName, (int)r);
        return 0;
    }
#define F(n) vk.n = (PFN_vk##n)vk.GetDeviceProcAddr(vk.device, "vk" #n);
    HOST_VK_DEVICE_FNS(F)
#undef F
#define F(f) if (!vk.f) { snprintf(why, n, "%s has no vk" #f, vk.props.deviceName); return 0; }
    HOST_VK_DEVICE_FNS(F)
#undef F
    vk.GetDeviceQueue(vk.device, vk.family, 0, &vk.queue);
    for (i = 0; i < SLOTS; i++) {
        Slot *s = &s_slot[i];
        VkCommandPoolCreateInfo pci = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, NULL,
                                        VK_COMMAND_POOL_CREATE_TRANSIENT_BIT, vk.family };
        VkCommandBufferAllocateInfo ai = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, NULL, VK_NULL_HANDLE,
                                           VK_COMMAND_BUFFER_LEVEL_PRIMARY, 2 };
        VkCommandBuffer cb[2];
        VkFenceCreateInfo fi = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, NULL, 0 };
        if (vk.CreateCommandPool(vk.device, &pci, NULL, &s->pool) != VK_SUCCESS
            || (ai.commandPool = s->pool, vk.AllocateCommandBuffers(vk.device, &ai, cb)) != VK_SUCCESS
            || vk.CreateFence(vk.device, &fi, NULL, &s->fence) != VK_SUCCESS) {
            snprintf(why, n, "no command buffers on %s", vk.props.deviceName);
            return 0;
        }
        s->cmd = cb[0];
        s->pre = cb[1];
    }
    if (s_time_mask) {
        VkQueryPoolCreateInfo ti = { VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, NULL, 0, VK_QUERY_TYPE_TIMESTAMP,
                                     SLOTS * 3, 0 };
        if (vk.CreateQueryPool(vk.device, &ti, NULL, &s_clock) != VK_SUCCESS)
            s_clock = VK_NULL_HANDLE;
    }
    if (vk.CreatePipelineCache(vk.device, &pi, NULL, &vk.cache) != VK_SUCCESS)
        vk.cache = VK_NULL_HANDLE;      /* pipelines compile without one */
    return 1;
}

/* A 16x16 picture cleared by the GPU, read back: a driver that says yes to everything and draws nothing is found out
 * here, not in the game. */
static int self_test(char *why, size_t n)
{
    HostVkImg img;
    HostVkBuf b;
    VkClearColorValue c = { { 1.0f, 0.0f, 0.0f, 1.0f } };
    VkImageSubresourceRange all = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    VkBufferImageCopy cp = { 0, 0, 0, { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, { 0, 0, 0 }, { 16, 16, 1 } };
    int ok;

    memset(&b, 0, sizeof b);
    if (!host_vk_img_make(&img, 16, 16, VK_FORMAT_R8G8B8A8_UNORM,
                        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT
                            | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT)
        || !host_vk_readback_buf(&b, 16 * 16 * 4)) {
        host_vk_img_free(&img);
        snprintf(why, n, "%s: no memory for a test picture", vk.props.deviceName);
        return 0;
    }
    memset(b.map, 0, b.size);
    host_vk_img_to(&img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    vk.CmdClearColorImage(host_vk_cmd(), img.img, img.layout, &c, 1, &all);
    host_vk_img_to(&img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    vk.CmdCopyImageToBuffer(host_vk_cmd(), img.img, img.layout, b.buf, 1, &cp);
    {
        VkMemoryBarrier m = { VK_STRUCTURE_TYPE_MEMORY_BARRIER, NULL, VK_ACCESS_TRANSFER_WRITE_BIT,
                              VK_ACCESS_HOST_READ_BIT };
        vk.CmdPipelineBarrier(host_vk_cmd(), VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &m,
                              0, NULL, 0, NULL);
    }
    ok = host_vk_wait(host_vk_submit());
    if (ok) {
        host_vk_buf_invalidate(&b);
        ok = b.map[0] == 0xFF && b.map[1] == 0 && b.map[16 * 16 * 4 - 1] == 0xFF && b.map[16 * 16 * 4 - 2] == 0;
    }
    host_vk_buf_free(&b);
    host_vk_img_free(&img);
    if (!ok)
        snprintf(why, n, "%s: the test picture came back wrong", vk.props.deviceName);
    return ok;
}

static int start_with(PFN_vkGetInstanceProcAddr gipa, char *why, size_t n)
{
    s_dead = s_short = s_fail = 0;
    if (instance_make(gipa, why, n) && device_make(why, n) && self_test(why, n))
        return 1;
    host_vk_close();
    return 0;
}

static PFN_vkGetInstanceProcAddr system_driver(void)
{
    static const char *const names[] = {
#if defined(__APPLE__)
        "libvulkan.1.dylib", "libMoltenVK.dylib",
#else
        "libvulkan.so.1", "libvulkan.so",
#endif
    };
    size_t i;

    for (i = 0; !s_lib && i < sizeof names / sizeof names[0]; i++)
        s_lib = dlopen(names[i], RTLD_NOW | RTLD_LOCAL);
    return s_lib ? (PFN_vkGetInstanceProcAddr)dlsym(s_lib, "vkGetInstanceProcAddr") : NULL;
}

int host_vk_open(const char *who, char *why, size_t n)
{
    PFN_vkGetInstanceProcAddr gipa;
    void *own;

    n64_vk_driver_set_log(who);
    if ((own = n64_vk_driver_open()) != NULL) {
        if (start_with((PFN_vkGetInstanceProcAddr)own, why, n)) {
            n64_vk_driver_done("ok");
            fprintf(stderr, "  [GPUVK] driver %s, chosen by the player\n", n64_vk_driver_id());
            return 1;
        }
        n64_vk_driver_done("unsupported");
        fprintf(stderr, "  [GPUVK] driver %s: %s; the system's is tried\n", n64_vk_driver_id(), why);
    }
    gipa = system_driver();
    if (!gipa) {
        snprintf(why, n, "no Vulkan library");
        return 0;
    }
    return start_with(gipa, why, n);
}

void host_vk_close(void)
{
    int i;
    uint32_t c;

    if (vk.device) {
        if (vk.DeviceWaitIdle)
            vk.DeviceWaitIdle(vk.device);
        host_vk_share_close();
        host_vk_sets_close();
        for (i = 0; i < SLOTS; i++) {
            Slot *s = &s_slot[i];
            trash_run(s);
            free(s->trash);
            for (c = 0; c < s->nchunk; c++) {
                vk.DestroyBuffer(vk.device, s->chunk[c].buf, NULL);
                vk.FreeMemory(vk.device, s->chunk[c].mem, NULL);
            }
            for (c = 0; c < s->npool; c++)
                vk.DestroyDescriptorPool(vk.device, s->sets[c], NULL);
            if (s->fence) vk.DestroyFence(vk.device, s->fence, NULL);
            if (s->pool) vk.DestroyCommandPool(vk.device, s->pool, NULL);
        }
        for (i = 0; i < MAX_BLOCKS; i++) {
            if (s_block[i].buf.buf)
                vk.DestroyBuffer(vk.device, s_block[i].buf.buf, NULL);
            if (s_block[i].mem)
                vk.FreeMemory(vk.device, s_block[i].mem, NULL);
            free(s_block[i].free);
        }
        if (s_clock)
            vk.DestroyQueryPool(vk.device, s_clock, NULL);
        if (vk.cache)
            vk.DestroyPipelineCache(vk.device, vk.cache, NULL);
        if (vk.DestroyDevice)
            vk.DestroyDevice(vk.device, NULL);
    }
    if (vk.instance) {
        if (s_messenger && s_messenger_free)
            s_messenger_free(vk.instance, s_messenger, NULL);
        vk.DestroyInstance(vk.instance, NULL);
    }
    memset(s_slot, 0, sizeof s_slot);
    memset(s_block, 0, sizeof s_block);
    memset(&vk, 0, sizeof vk);
    s_messenger = VK_NULL_HANDLE;
    s_at = 0;
    s_recording = s_pre = 0;
    s_serial = 0;
    s_clock = VK_NULL_HANDLE;
    s_time_mask = s_time_end = s_gpu_ns = 0;
    /* s_lib stays open: drivers do not all survive being unloaded. */
}
