/* The Vulkan render back end for the pushbuffer executor (RECOMP_GPU=vulkan; experimental, OpenGL is the default).
 *
 * The same contract as nv2a_gl.c (nv2a_backend.h): colour surfaces the title draws into live in GPU images, one per
 * guest address, seeded from guest memory when first needed, read back when something needs their bytes, and shown at
 * the flip. What it does differently is what a phone's tiled GPU pays for:
 *   - a render pass opens at the first command that draws and stays open until something needs its result; a clear that
 *     covers the surface is kept back and becomes the next pass's load operation, so the tiles are not loaded first;
 *   - nothing waits for the GPU except a read-back somebody needs now;
 *   - textures go up in a command buffer that runs before the one being recorded, so an upload ends no pass;
 *   - memory for uploads, vertices and constants comes from buffers that are reused.
 *
 * docs/technical/gpu-backend.md, "Vulkan", has the rest.
 *
 * Images hold guest row y in row y: Vulkan's window origin is the top left one, as the Xbox's. */
#include "nv2a_vk.h"
#include "vk/host_vk_dev.h"
#include "nv2a_vk_geom.h"
#include "nv2a_vk_pipe.h"
#include "nv2a_vk_tex.h"
#include "nv2a_vk_spv.h"
#include "nv2a_gl_scale.h"
#include "nv2a_rt.h"
#include "nv2a_backend.h"
#include "d3d/d3d8_swizzle.h"
#include "platform/host_measure.h"
#include "video/fb_gpu_frame.h"
#include "vk/host_vk_share.h"
#include "platform/host_shader_progress.h"
#ifdef XBOXRECOMP_LSFG
#include "framegen/framegen_policy.h"   /* frame generation forces sync present */
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

ptrdiff_t xbox_GetMemoryOffset(void);

#define COLOR_FORMAT VK_FORMAT_R8G8B8A8_UNORM
#define COLOR_USAGE (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT \
                     | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT)
#define DEPTH_USAGE (VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT \
                     | VK_IMAGE_USAGE_TRANSFER_DST_BIT)

/* A colour surface held on the GPU. img is round(gw * sc) x round(gh * sc); guest pixels (l) are at its top left. res:
 * the same at guest size, for a target drawn at a multiple of it (what read-back reads and seeding writes), current
 * when res_serial == serial. */
typedef struct {
    Nv2aRtLayout l;
    uint32_t gw, gh;                    /* the image in guest pixels, >= l.w x l.h */
    float sc;
    HostVkImg img, res, copy;             /* copy: what a batch that samples its own target reads */
    VkImageView alpha[2][2];            /* views of img and res that read alpha as 0, as 1 */
    int dirty;                          /* newer than guest memory */
    int seed;                           /* guest memory not uploaded yet */
    int cleared;                        /* a clear of the whole image is still to do, to color */
    float color[4];
    uint32_t serial, res_serial, shown_serial;   /* of the last colour write, resolve, host frame */
    uint32_t used;                      /* frame last drawn into */
    uint8_t *snap;                      /* guest bytes when guest memory and the image last agreed */
    uint32_t snap_len, cpu_frame;
} Rt;

/* The depth and stencil of a zeta surface, one per scale. cleared: aspects whose clear is still to do. */
typedef struct {
    uint32_t va, w, h, bytes;           /* guest pixels; of guest memory */
    float sc;
    HostVkImg img;
    uint32_t used;
    VkImageAspectFlags cleared;
    VkClearDepthStencilValue value;
    VkImageView sampled;                /* of its depth alone, for a shadow map */
} Depth;

#define MAX_RT    32
#define MAX_DEPTH 8
#define MAX_FB    64
static Rt s_rt[MAX_RT];
static Depth s_depth[MAX_DEPTH];
/* Framebuffers, by the views they join. */
static struct {
    VkImageView color, depth;
    VkFramebuffer fb;
    uint32_t w, h, used;
} s_fb[MAX_FB];

/* The pass being recorded: a colour target, a depth surface or both. */
static struct {
    int open;
    Rt *rt;
    Depth *d;
    uint32_t w, h;
} s_pass;

/* The side pass: a small target drawn while a pass is open, in the command buffer that runs before (side_ok). */
static struct {
    int open, on;                       /* on: not turned off */
    Rt *rt;
} s_side;
/* Images side passes left to batches that sample them (side_fresh), to be drawn into again once those are done. */
#define MAX_SPARE 64
static struct {
    HostVkImg img;
    VkImageView alpha[2];
    uint64_t serial;
} s_spare[MAX_SPARE];

/* Render passes by kind and load operations (0 load, 1 clear, 2 don't care); any two of a kind are compatible, so a
 * pipeline serves them all. */
static VkRenderPass s_rp[4][3][3][3];
static VkPipelineLayout s_clear_layout;
static VkPipeline s_clear_pipe[4][16];  /* kind, channel mask */
static VkShaderModule s_clear_vs, s_clear_fs;

static uint32_t s_serial, s_frame;
static uint32_t s_display_w, s_display_h;
static Nv2aGlScaleConfig s_scale;
static int s_cpu_writes, s_present_sync, s_readback_all, s_readback_present, s_verbose, s_rt_direct;
static void (*s_on_lost)(void);
static uint8_t *s_scratch;
static size_t s_scratch_cap;
static HostVkBuf s_read;                  /* rt_readback */

/* A flip's frame on its way back: read into one of two buffers at a flip, given out at the next. host: to the window,
 * else to guest memory (l: its layout then). */
static HostVkBuf s_back[2];
static int s_back_next;
static struct {
    int pending, host, buf, dropped;
    uint64_t serial;
    uint32_t w, h;
    Nv2aRtLayout l;
    Nv2aPresentSurface surf;
} s_pend;
static HostVkImg s_aa;                    /* an anti-aliased frame's samples averaged */

/* A texture stage of the batch being drawn. */
typedef struct {
    VkImageView view;
    VkSampler samp;
} Stage;
/* What the open command buffer (cmd) has bound: set again only when it changes. [1]: the one before it, for a
 * side pass. */
static struct {
    uint64_t cmd;
    VkPipeline pipe;
    VkDescriptorSet tex, uni;
    VkImageView view[4];
    VkSampler samp[4];
    VkBuffer uni_buf, idx_buf;
    uint32_t uni_off;                   /* of the constants last sent */
    struct { VkBuffer buf; VkDeviceSize off; } vtx[16];     /* by binding */
    /* A program's constants last sent: con_n of them from con_lo of con_from, as they were at con_serial. */
    const float (*con_from)[4];
    uint32_t con_lo, con_n;
    uint64_t con_serial;
    VkDescriptorSet con;
    VkBuffer con_buf;
    uint32_t con_off;
    /* The inputs without an array, last sent. */
    float imm[16][4];
    VkBuffer imm_buf;
    VkDeviceSize imm_off;
    int uni_ok, push_ok, dyn_ok;
    uint32_t sets;                      /* 1, 2, 4: tex, uni, con are still to be bound */
    Nv2aVkUniforms u;
    NvVkPush push;
    VkViewport view_port;
    VkRect2D scissor;
    float line, bias[2], blend[4];
    uint32_t st_mask, st_write, st_ref;
} s_ons[2], *s_onp = s_ons;
#define s_on (*s_onp)

static struct {
    uint32_t frames, clears, passes, submits, readbacks, seeds, seeds_skipped, merges, resolves, draws, tris, left_out,
             programs, later, rt_direct, rt_copies, shadows, shared, gpu_us, sides;
} s_st;

/* ---- helpers ------------------------------------------------------------- */

static uint8_t *guest(uint32_t va)
{
    return (uint8_t *)xbox_GetMemoryOffset() + va;
}

static int env_on(const char *name)
{
    const char *e = getenv(name);
    return e && *e && strcmp(e, "0") != 0;
}

static uint8_t *scratch(size_t n)
{
    if (n > s_scratch_cap) {
        uint8_t *p = (uint8_t *)realloc(s_scratch, n);
        if (!p)
            return NULL;
        s_scratch = p;
        s_scratch_cap = n;
    }
    return s_scratch;
}

static VkImageSubresourceRange whole(VkImageAspectFlags aspect)
{
    VkImageSubresourceRange r = { aspect, 0, 1, 0, 1 };
    return r;
}

static void pass_end(void);

/* The open command buffer, outside a render pass. */
static VkCommandBuffer cmd_out(void)
{
    pass_end();
    return host_vk_cmd();
}

static uint64_t submit(void)
{
    pass_end();
    s_st.submits++;
    return host_vk_submit();
}

/* sw x sh of src into dw x dh of dst, from corner to corner. */
static void blit(HostVkImg *src, uint32_t sx, uint32_t sy, uint32_t sw, uint32_t sh,
                 HostVkImg *dst, uint32_t dx, uint32_t dy, uint32_t dw, uint32_t dh, VkFilter filter)
{
    VkImageBlit b = { { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
                      { { (int32_t)sx, (int32_t)sy, 0 }, { (int32_t)(sx + sw), (int32_t)(sy + sh), 1 } },
                      { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
                      { { (int32_t)dx, (int32_t)dy, 0 }, { (int32_t)(dx + dw), (int32_t)(dy + dh), 1 } } };
    VkCommandBuffer c = cmd_out();

    host_vk_img_to(src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    host_vk_img_to(dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    vk.CmdBlitImage(c, src->img, src->layout, dst->img, dst->layout, 1, &b, filter);
}

/* w x h pixels of img into b, rows of w, and the CPU may read them once the submit is done. */
static void copy_out(HostVkImg *img, uint32_t w, uint32_t h, HostVkBuf *b)
{
    VkBufferImageCopy cp = { 0, 0, 0, { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, { 0, 0, 0 }, { w, h, 1 } };
    VkMemoryBarrier m = { VK_STRUCTURE_TYPE_MEMORY_BARRIER, NULL, VK_ACCESS_TRANSFER_WRITE_BIT,
                          VK_ACCESS_HOST_READ_BIT };
    VkCommandBuffer c = cmd_out();

    host_vk_img_to(img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    vk.CmdCopyImageToBuffer(c, img->img, img->layout, b->buf, 1, &cp);
    vk.CmdPipelineBarrier(c, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &m, 0, NULL, 0, NULL);
}

/* ---- render passes ------------------------------------------------------- */

static VkRenderPass render_pass(int kind, int lc, int ld, int ls)
{
    static const VkAttachmentLoadOp ops[3] = { VK_ATTACHMENT_LOAD_OP_LOAD, VK_ATTACHMENT_LOAD_OP_CLEAR,
                                               VK_ATTACHMENT_LOAD_OP_DONT_CARE };
    VkRenderPass *rp = &s_rp[kind][lc][ld][ls];
    VkAttachmentDescription a[2];
    VkAttachmentReference cr = { 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
    VkAttachmentReference dr = { 0, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };
    VkSubpassDescription sp;
    VkRenderPassCreateInfo ci = { VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, NULL, 0, 0, a, 1, &sp, 0, NULL };

    if (*rp)
        return *rp;
    memset(a, 0, sizeof a);
    memset(&sp, 0, sizeof sp);
    sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    if (kind & NV_VK_COLOR) {
        VkAttachmentDescription *t = &a[ci.attachmentCount++];
        t->format = COLOR_FORMAT;
        t->samples = VK_SAMPLE_COUNT_1_BIT;
        t->loadOp = ops[lc];
        t->storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        t->stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        t->stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        t->initialLayout = t->finalLayout = cr.layout;
        sp.colorAttachmentCount = 1;
        sp.pColorAttachments = &cr;
    }
    if (kind & NV_VK_DEPTH) {
        VkAttachmentDescription *t = &a[dr.attachment = ci.attachmentCount++];
        t->format = vk.depth_format;
        t->samples = VK_SAMPLE_COUNT_1_BIT;
        t->loadOp = ops[ld];
        t->storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        t->stencilLoadOp = ops[ls];
        t->stencilStoreOp = VK_ATTACHMENT_STORE_OP_STORE;
        t->initialLayout = t->finalLayout = dr.layout;
        sp.pDepthStencilAttachment = &dr;
    }
    /* No dependencies: host_vk_img_to orders each pass against what came before it on its images. */
    if (vk.CreateRenderPass(vk.device, &ci, NULL, rp) != VK_SUCCESS)
        *rp = VK_NULL_HANDLE;
    return *rp;
}

static VkFramebuffer framebuffer(VkRenderPass rp, Rt *rt, Depth *d, uint32_t w, uint32_t h)
{
    VkImageView v[2];
    VkFramebufferCreateInfo ci = { VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, NULL, 0, rp, 0, v, w, h, 1 };
    VkImageView cv = rt ? rt->img.view : VK_NULL_HANDLE, dv = d ? d->img.view : VK_NULL_HANDLE;
    int i, at = 0;

    for (i = 0; i < MAX_FB; i++) {
        if (s_fb[i].fb && s_fb[i].color == cv && s_fb[i].depth == dv && s_fb[i].w == w && s_fb[i].h == h) {
            s_fb[i].used = s_frame;
            return s_fb[i].fb;
        }
        if (s_fb[at].fb && (!s_fb[i].fb || s_fb[i].used < s_fb[at].used))
            at = i;
    }
    if (s_fb[at].fb)
        host_vk_fb_free(s_fb[at].fb);
    s_fb[at].fb = VK_NULL_HANDLE;
    if (cv)
        v[ci.attachmentCount++] = cv;
    if (dv)
        v[ci.attachmentCount++] = dv;
    if (vk.CreateFramebuffer(vk.device, &ci, NULL, &s_fb[at].fb) != VK_SUCCESS)
        return s_fb[at].fb = VK_NULL_HANDLE;
    s_fb[at].color = cv;
    s_fb[at].depth = dv;
    s_fb[at].w = w;
    s_fb[at].h = h;
    s_fb[at].used = s_frame;
    return s_fb[at].fb;
}

static void framebuffers_drop(VkImageView v)
{
    int i;

    for (i = 0; i < MAX_FB; i++)
        if (s_fb[i].fb && (s_fb[i].color == v || s_fb[i].depth == v)) {
            host_vk_fb_free(s_fb[i].fb);
            s_fb[i].fb = VK_NULL_HANDLE;
        }
}

/* ---- visibility counts --------------------------------------------------- */

/* A query covers the batches in a row that count, within a pass. In a ring: tickets resolve in the order they were
 * given. ticket 0: not given yet, at the tail. Past the ring a batch is not counted, as in nv2a_gl.c. */
#define MAX_QUERY 4096                  /* a power of two */
static struct {
    VkQueryPool pool;
    struct { uint64_t serial; uint32_t ticket; float sc; } q[MAX_QUERY];
    uint32_t head, n, fresh;            /* fresh: of n, those without a ticket */
    int open;                           /* the last one has begun and not ended */
    uint32_t ticket;
} s_vis;

static void vis_end(void)
{
    if (s_vis.open)
        vk.CmdEndQuery(host_vk_cmd(), s_vis.pool, (s_vis.head + s_vis.n - 1) & (MAX_QUERY - 1));
    s_vis.open = 0;
}

/* The next batch counts, or not: called within the pass. */
static void vis_batch(int counts, float sc)
{
    uint32_t i;

    if (!counts || (s_vis.open && s_vis.q[(s_vis.head + s_vis.n - 1) & (MAX_QUERY - 1)].sc != sc))
        vis_end();
    if (!counts || s_vis.open || s_vis.n == MAX_QUERY)
        return;
    if (!s_vis.pool) {
        VkQueryPoolCreateInfo ci = { VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, NULL, 0, VK_QUERY_TYPE_OCCLUSION,
                                     MAX_QUERY, 0 };
        if (vk.CreateQueryPool(vk.device, &ci, NULL, &s_vis.pool) != VK_SUCCESS) {
            s_vis.pool = VK_NULL_HANDLE;
            return;
        }
    }
    i = (s_vis.head + s_vis.n++) & (MAX_QUERY - 1);
    s_vis.fresh++;
    s_vis.q[i].serial = host_vk_now();
    s_vis.q[i].ticket = 0;
    s_vis.q[i].sc = sc;
    vk.CmdResetQueryPool(host_vk_pre(), s_vis.pool, i, 1);    /* before the pass */
    vk.CmdBeginQuery(host_vk_cmd(), s_vis.pool, i, vk.on.occlusionQueryPrecise ? VK_QUERY_CONTROL_PRECISE_BIT : 0);
    s_vis.open = 1;
}

/* The first n counts, off the ring; waits for them when they are not in (block), else 0. */
static int vis_take(uint32_t n, int block, uint32_t *sum)
{
    uint32_t i;
    uint64_t last;

    *sum = 0;
    if (!n)
        return 1;
    last = s_vis.q[(s_vis.head + n - 1) & (MAX_QUERY - 1)].serial;
    if (!host_vk_done(last)) {
        if (!block)
            return 0;
        if (last >= host_vk_now())
            (void)submit();
        (void)host_vk_wait(last);
    }
    for (i = 0; i < n; i++) {
        uint32_t v = 0;
        if (vk.GetQueryPoolResults(vk.device, s_vis.pool, s_vis.head, 1, sizeof v, &v, sizeof v, 0) == VK_SUCCESS)
            *sum += nv2a_gl_scale_count(v, s_vis.q[s_vis.head].sc);
        s_vis.head = (s_vis.head + 1) & (MAX_QUERY - 1);
        s_vis.n--;
    }
    return 1;
}

static uint32_t vk_zpass_read(void)
{
    uint32_t sum;

    vis_end();
    (void)vis_take(s_vis.n, 1, &sum);
    s_vis.fresh = 0;
    return sum;
}

static uint32_t vk_zpass_end(void)
{
    uint32_t i;

    vis_end();
    if (++s_vis.ticket == 0)
        s_vis.ticket = 1;
    for (i = s_vis.n - s_vis.fresh; i < s_vis.n; i++)
        s_vis.q[(s_vis.head + i) & (MAX_QUERY - 1)].ticket = s_vis.ticket;
    s_vis.fresh = 0;
    return s_vis.ticket;
}

static int vk_zpass_resolve(uint32_t ticket, int block, uint32_t *count)
{
    uint32_t n = 0;

    while (n < s_vis.n - s_vis.fresh && s_vis.q[(s_vis.head + n) & (MAX_QUERY - 1)].ticket == ticket)
        n++;
    return vis_take(n, block, count);
}

static void vk_zpass_flush(void)
{
    if (!host_vk_dead())
        (void)submit();
}

static void pass_end(void)
{
    vis_end();
    if (!s_pass.open)
        return;
    vk.CmdEndRenderPass(host_vk_cmd());
    s_pass.open = 0;
}

/* The clears a target was given and no pass has done yet, now. */
static void rt_settle(Rt *r)
{
    VkClearColorValue v;
    VkImageSubresourceRange all = whole(VK_IMAGE_ASPECT_COLOR_BIT);

    if (s_pass.open && s_pass.rt == r)
        pass_end();
    if (!r->cleared)
        return;
    r->cleared = 0;
    memcpy(v.float32, r->color, sizeof v.float32);
    if (s_side.on && s_pass.open && host_vk_img_unused(&r->img)) {      /* the open pass goes on */
        host_vk_img_pre(&r->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        vk.CmdClearColorImage(host_vk_pre(), r->img.img, r->img.layout, &v, 1, &all);
        return;
    }
    (void)cmd_out();
    host_vk_img_to(&r->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    vk.CmdClearColorImage(host_vk_cmd(), r->img.img, r->img.layout, &v, 1, &all);
}

static void depth_settle(Depth *d)
{
    VkImageSubresourceRange some = whole(d->cleared);

    if (!d->cleared)
        return;
    d->cleared = 0;
    (void)cmd_out();
    host_vk_img_to(&d->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    vk.CmdClearDepthStencilImage(host_vk_cmd(), d->img.img, d->img.layout, &d->value, 1, &some);
}

/* A pass into rt and d (either may be NULL) is open on return, with the clears kept back done by it. */
static int pass_begin(Rt *rt, Depth *d)
{
    int kind = (rt ? NV_VK_COLOR : 0) | (d ? NV_VK_DEPTH : 0), lc = 0, ld = 0, ls = 0;
    VkClearValue cv[2];
    VkRenderPassBeginInfo bi = { VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, NULL, VK_NULL_HANDLE, VK_NULL_HANDLE,
                                 { { 0, 0 }, { 0, 0 } }, 0, cv };

    if (s_pass.open && s_pass.rt == rt && s_pass.d == d)
        return 1;
    pass_end();
    if (host_vk_dead())
        return 0;
    s_pass.w = rt ? rt->img.w : d->img.w;
    s_pass.h = rt ? rt->img.h : d->img.h;
    if (d && d->cleared && (d->img.w > s_pass.w || d->img.h > s_pass.h))
        depth_settle(d);                /* a load operation clears the pass's area only */
    memset(cv, 0, sizeof cv);
    if (rt) {
        lc = rt->cleared ? 1 : rt->img.layout == VK_IMAGE_LAYOUT_UNDEFINED ? 2 : 0;
        memcpy(cv[bi.clearValueCount++].color.float32, rt->color, sizeof rt->color);
        rt->cleared = 0;
        host_vk_img_to(&rt->img, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    }
    if (d) {
        ld = d->cleared & VK_IMAGE_ASPECT_DEPTH_BIT ? 1 : 0;
        ls = d->cleared & VK_IMAGE_ASPECT_STENCIL_BIT ? 1 : 0;
        cv[bi.clearValueCount++].depthStencil = d->value;
        d->cleared = 0;
        host_vk_img_to(&d->img, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
    }
    bi.renderPass = render_pass(kind, lc, ld, ls);
    bi.framebuffer = bi.renderPass ? framebuffer(bi.renderPass, rt, d, s_pass.w, s_pass.h) : VK_NULL_HANDLE;
    if (!bi.framebuffer)
        return 0;
    bi.renderArea.extent.width = s_pass.w;
    bi.renderArea.extent.height = s_pass.h;
    vk.CmdBeginRenderPass(host_vk_cmd(), &bi, VK_SUBPASS_CONTENTS_INLINE);
    s_pass.open = 1;
    s_pass.rt = rt;
    s_pass.d = d;
    s_st.passes++;
    return 1;
}

/* ---- side passes --------------------------------------------------------- */

/* Titles leave the frame half drawn to draw a small target (a shadow, a glow) and come back to it, many times a frame.
 * On a GPU that draws in tiles each return loads the frame and its depth from memory, and each leave writes them there.
 * So the small target is drawn by the command buffer that runs before the open one, and the frame's pass stays open.
 * That is in order as long as the open one has not touched the target nor what its batches sample (side_ok). One it has
 * only sampled keeps its picture: the target goes on in another image (side_fresh). */
static void side_end(void)
{
    if (!s_side.open)
        return;
    s_side.open = 0;
    vk.CmdEndRenderPass(host_vk_pre_pass());
}

static void spare_free(int i)
{
    if (!s_spare[i].img.img)
        return;
    framebuffers_drop(s_spare[i].img.view);
    if (s_spare[i].alpha[0])
        host_vk_view_free(s_spare[i].alpha[0]);
    if (s_spare[i].alpha[1])
        host_vk_view_free(s_spare[i].alpha[1]);
    host_vk_img_free(&s_spare[i].img);
    memset(&s_spare[i], 0, sizeof s_spare[i]);
}

/* r's image is left as it is to the batches that sample it, and r goes on in another with the same pixels. */
static int side_fresh(Rt *r)
{
    HostVkImg img, old = r->img;
    VkImageView alpha[2] = { VK_NULL_HANDLE, VK_NULL_HANDLE };
    int i, at = 0, got = -1;

    for (i = 0; i < MAX_SPARE; i++) {
        if (got < 0 && s_spare[i].img.img && s_spare[i].img.w == old.w && s_spare[i].img.h == old.h
            && host_vk_done(s_spare[i].serial))
            got = i;
        if (s_spare[at].img.img && (!s_spare[i].img.img || s_spare[i].serial < s_spare[at].serial))
            at = i;
    }
    if (got >= 0) {
        at = got;
        img = s_spare[at].img;
        memcpy(alpha, s_spare[at].alpha, sizeof alpha);
    } else {
        if (!host_vk_img_make(&img, old.w, old.h, COLOR_FORMAT, COLOR_USAGE))
            return 0;
        spare_free(at);
    }
    if (!r->cleared) {
        VkImageCopy cp = { { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, { 0, 0, 0 },
                           { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, { 0, 0, 0 }, { old.w, old.h, 1 } };
        host_vk_img_pre(&old, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        host_vk_img_pre(&img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        vk.CmdCopyImage(host_vk_pre(), old.img, old.layout, img.img, img.layout, 1, &cp);
        host_vk_img_pre(&old, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
    s_spare[at].img = old;
    memcpy(s_spare[at].alpha, r->alpha[0], sizeof alpha);
    s_spare[at].serial = host_vk_now();
    r->img = img;
    memcpy(r->alpha[0], alpha, sizeof alpha);
    return 1;
}

/* A side pass into r is open on return. */
static int side_begin(Rt *r)
{
    VkClearValue cv;
    VkRenderPassBeginInfo bi = { VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, NULL, VK_NULL_HANDLE, VK_NULL_HANDLE,
                                 { { 0, 0 }, { r->img.w, r->img.h } }, 1, &cv };
    int lc;

    if (s_side.open && s_side.rt == r && !r->cleared && r->img.read_in != host_vk_now())
        return 1;
    side_end();
    if (host_vk_dead() || (r->img.read_in == host_vk_now() && !side_fresh(r)))
        return 0;
    lc = r->cleared ? 1 : r->img.layout == VK_IMAGE_LAYOUT_UNDEFINED ? 2 : 0;
    memset(&cv, 0, sizeof cv);
    memcpy(cv.color.float32, r->color, sizeof r->color);
    bi.renderPass = render_pass(NV_VK_COLOR, lc, 0, 0);
    bi.framebuffer = bi.renderPass ? framebuffer(bi.renderPass, r, NULL, r->img.w, r->img.h) : VK_NULL_HANDLE;
    if (!bi.framebuffer)
        return 0;
    r->cleared = 0;
    host_vk_img_pre(&r->img, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    vk.CmdBeginRenderPass(host_vk_pre_pass(), &bi, VK_SUBPASS_CONTENTS_INLINE);
    s_side.open = 1;
    s_side.rt = r;
    s_st.sides++;
    return 1;
}

/* ---- colour targets ------------------------------------------------------ */

static uint32_t px(const Rt *r, uint32_t v)
{
    return nv2a_gl_scale_px(v, r->sc);
}

static void snap_take(Rt *r)
{
    uint32_t len = nv2a_rt_len(&r->l);

    if (len != r->snap_len || !r->snap) {
        free(r->snap);
        r->snap = len ? (uint8_t *)malloc(len) : NULL;
        r->snap_len = r->snap ? len : 0;
    }
    if (r->snap)
        memcpy(r->snap, guest(r->l.va), len);
}

/* This back end wrote guest bytes [va, va + len): they are not the guest CPU's, for any target there. */
static void snap_refresh(uint32_t va, uint32_t len)
{
    int i;

    for (i = 0; i < MAX_RT; i++) {
        Rt *r = &s_rt[i];
        uint32_t lo, hi;
        if (!r->snap)
            continue;
        lo = va > r->l.va ? va : r->l.va;
        hi = va + len < r->l.va + r->snap_len ? va + len : r->l.va + r->snap_len;
        if (lo < hi)
            memcpy(r->snap + (lo - r->l.va), guest(lo), hi - lo);
    }
}

static void alpha_views_drop(Rt *r, int res)
{
    int i;

    for (i = 0; i < 2; i++) {
        host_vk_view_free(r->alpha[res][i]);
        r->alpha[res][i] = VK_NULL_HANDLE;
    }
}

/* The guest-size image of target r, current: r's own at scale 1, else a linear blit down. */
static HostVkImg *rt_resolve(Rt *r)
{
    rt_settle(r);
    if (r->sc == 1.0f)
        return &r->img;
    if (r->res.img && (r->res.w != r->gw || r->res.h != r->gh)) {
        alpha_views_drop(r, 1);
        host_vk_img_free(&r->res);
    }
    if (!r->res.img) {
        if (!host_vk_img_make(&r->res, r->gw, r->gh, COLOR_FORMAT, COLOR_USAGE))
            return NULL;
        r->res_serial = r->serial - 1;
    }
    if (r->res_serial != r->serial) {
        blit(&r->img, 0, 0, r->img.w, r->img.h, &r->res, 0, 0, r->gw, r->gh, VK_FILTER_LINEAR);
        r->res_serial = r->serial;
        s_st.resolves++;
    }
    return &r->res;
}

/* n rectangles of rgba (rows of r's width, all of its height) into r at guest size, then the box around them up to its
 * scale (nearest: a whole multiple repeats each pixel, and the resolve keeps the guest's exact ones). */
static int rt_write(Rt *r, const uint8_t *rgba, const VkBufferImageCopy *at, uint32_t n,
                    uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1)
{
    size_t len = (size_t)r->l.w * r->l.h * 4;
    HostVkImg *dst = rt_resolve(r);
    VkBufferImageCopy *cp;
    VkBuffer buf;
    VkDeviceSize off;
    void *p;
    uint32_t i;

    if (!dst)
        return 0;
    (void)cmd_out();
    p = host_vk_staging(len, &buf, &off);
    cp = p ? (VkBufferImageCopy *)malloc(n * sizeof *cp) : NULL;
    if (!cp)
        return 0;
    memcpy(p, rgba, len);
    for (i = 0; i < n; i++) {
        cp[i] = at[i];
        cp[i].bufferOffset += off;
        cp[i].bufferRowLength = r->l.w;
    }
    host_vk_img_to(dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    vk.CmdCopyBufferToImage(host_vk_cmd(), buf, dst->img, dst->layout, n, cp);
    free(cp);
    r->serial = ++s_serial;
    if (dst != &r->img) {
        uint32_t rx = px(r, x0), ry = px(r, y0);
        blit(dst, x0, y0, x1 - x0, y1 - y0, &r->img, rx, ry, px(r, x1) - rx, px(r, y1) - ry, VK_FILTER_NEAREST);
        r->res_serial = r->serial;
    }
    return 1;
}

static VkBufferImageCopy region(const Rt *r, uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    VkBufferImageCopy c = { ((VkDeviceSize)y * r->l.w + x) * 4, 0, 0, { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
                            { (int32_t)x, (int32_t)y, 0 }, { w, h, 1 } };
    return c;
}

/* What the title put there before the GPU held the surface, unless a clear made it moot. */
static void rt_seed(Rt *r)
{
    VkBufferImageCopy all;
    uint8_t *buf;

    if (!r->seed)
        return;
    r->seed = 0;
    buf = scratch((size_t)r->l.w * r->l.h * 4);
    if (!buf)
        return;
    nv2a_rt_load(&r->l, guest(r->l.va), buf);
    snap_take(r);
    all = region(r, 0, 0, r->l.w, r->l.h);
    rt_write(r, buf, &all, 1, 0, 0, r->l.w, r->l.h);
    s_st.seeds++;
}

/* Target r's image grew from w0 x h0: what guest memory holds in the part it did not have (a surface first drawn
 * through a smaller clip: the rows below it are still the title's own). */
static void rt_seed_grown(Rt *r, uint32_t w0, uint32_t h0)
{
    VkBufferImageCopy at[2];
    uint32_t n = 0, h = r->l.h < h0 ? r->l.h : h0;
    uint8_t *buf;

    if (r->seed || (r->l.w <= w0 && r->l.h <= h0) || !(buf = scratch((size_t)r->l.w * r->l.h * 4)))
        return;
    nv2a_rt_load_outside(&r->l, guest(r->l.va), w0, h0, buf);
    if (r->l.w > w0) {
        at[n] = region(r, w0, 0, r->l.w - w0, h);
        rt_write(r, buf, &at[n++], 1, w0, 0, r->l.w, h);
    }
    if (r->l.h > h0) {
        at[n] = region(r, 0, h0, r->l.w, r->l.h - h0);
        rt_write(r, buf, &at[n], 1, 0, h0, r->l.w, r->l.h);
    }
}

/* Past this many runs of changed pixels the box around them goes up whole. */
#define MAX_RUNS 4096

/* The guest CPU's writes into a surface the GPU holds (a movie, a loading bar) go into its image, every other pixel
 * staying as the GPU drew it (nv2a_gl.c, "guest CPU writes into targets"). once: at most once a frame. */
static void rt_cpu_check(Rt *r, int once)
{
    uint32_t len = nv2a_rt_len(&r->l), n = 0, prev = 0, x, y;
    const uint8_t *mem = guest(r->l.va);
    uint8_t *buf, *mask;
    VkBufferImageCopy *at;
    Nv2aRtDiff d;

    if (!s_cpu_writes || r->seed || !len)
        return;
    if (once) {
        if (r->cpu_frame == s_frame + 1)
            return;
        r->cpu_frame = s_frame + 1;
    }
    if (!r->snap || r->snap_len != len) {
        snap_take(r);
        return;
    }
    if (memcmp(mem, r->snap, len) == 0)
        return;
    buf = scratch((size_t)r->l.w * r->l.h * 5);
    if (!buf)
        return;
    mask = buf + (size_t)r->l.w * r->l.h * 4;
    nv2a_rt_diff(&r->l, mem, r->snap, buf, mask, &d);
    if (d.px) {                         /* else: bytes between the rows */
        if (d.runs > MAX_RUNS || d.px == (d.x1 - d.x0) * (d.y1 - d.y0))
            d.runs = 0;                 /* the box */
        at = (VkBufferImageCopy *)malloc((d.runs ? d.runs : 1) * sizeof *at);
        if (!at)
            return;
        if (!d.runs) {
            nv2a_rt_fill_box(&r->l, mem, buf, &d);
            at[n++] = region(r, d.x0, d.y0, d.x1 - d.x0, d.y1 - d.y0);
        }
        for (y = d.y0; d.runs && y < d.y1; y++) {
            const uint8_t *m = mask + (size_t)y * r->l.w;
            uint32_t row = n;
            for (x = d.x0; x < d.x1; ) {
                uint32_t e;
                if (!m[x]) {
                    x++;
                    continue;
                }
                for (e = x; e < d.x1 && m[e]; e++)
                    ;
                at[n++] = region(r, x, y, e - x, 1);
                x = e;
            }
            /* One run, the same as the one of the row above: one rectangle. */
            if (n - row == 1 && row - prev == 1 && at[prev].imageOffset.x == at[row].imageOffset.x
                && at[prev].imageExtent.width == at[row].imageExtent.width
                && at[prev].imageOffset.y + (int32_t)at[prev].imageExtent.height == (int32_t)y) {
                at[prev].imageExtent.height++;
                n = row;
            } else {
                prev = row;
            }
        }
        rt_write(r, buf, at, n, d.x0, d.y0, d.x1, d.y1);
        free(at);
        s_st.merges++;
    }
    snap_take(r);
}

/* The surface's pixels to guest memory, now. */
static void rt_readback(Rt *r)
{
    HostVkImg *src;

    if (!r->dirty)
        return;
    rt_cpu_check(r, 0);                 /* the guest CPU's writes would be lost */
    if (!host_vk_readback_buf(&s_read, (size_t)r->l.w * r->l.h * 4) || !(src = rt_resolve(r)))
        return;
    copy_out(src, r->l.w, r->l.h, &s_read);
    if (!host_vk_wait(submit()))
        return;
    host_vk_buf_invalidate(&s_read);
    nv2a_rt_store(&r->l, s_read.map, 0, guest(r->l.va));
    snap_refresh(r->l.va, nv2a_rt_len(&r->l));
    if (s_pend.pending && !s_pend.host && s_pend.l.va == r->l.va)
        s_pend.dropped = 1;             /* these pixels are newer */
    r->dirty = 0;
    s_st.readbacks++;
}

static void rt_free(Rt *r)
{
    rt_readback(r);
    if (s_side.rt == r)
        side_end();
    if (s_pass.open && s_pass.rt == r)
        pass_end();
    framebuffers_drop(r->img.view);
    alpha_views_drop(r, 0);
    alpha_views_drop(r, 1);
    host_vk_img_free(&r->img);
    host_vk_img_free(&r->res);
    host_vk_img_free(&r->copy);
    free(r->snap);
    memset(r, 0, sizeof *r);
}

/* A bigger image, keeping its pixels. */
static int rt_grow(Rt *r, uint32_t gw, uint32_t gh)
{
    HostVkImg to;
    VkImageCopy cp = { { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, { 0, 0, 0 }, { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
                       { 0, 0, 0 }, { r->img.w, r->img.h, 1 } };

    rt_settle(r);
    if (!host_vk_img_make(&to, px(r, gw), px(r, gh), COLOR_FORMAT, COLOR_USAGE))
        return 0;
    if (r->img.layout != VK_IMAGE_LAYOUT_UNDEFINED) {
        (void)cmd_out();
        host_vk_img_to(&r->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        host_vk_img_to(&to, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        vk.CmdCopyImage(host_vk_cmd(), r->img.img, r->img.layout, to.img, to.layout, 1, &cp);
    }
    framebuffers_drop(r->img.view);
    alpha_views_drop(r, 0);
    host_vk_img_free(&r->img);
    r->img = to;
    r->gw = gw;
    r->gh = gh;
    return 1;
}

static Rt *rt_find(const Nv2aSurface *s)
{
    int i;

    for (i = 0; i < MAX_RT; i++)
        if (s_rt[i].img.img && s_rt[i].l.va == s->color_va && s_rt[i].l.bpp == s->bytes_per_pixel)
            return &s_rt[i];
    return NULL;
}

/* The scale surface s draws at (nv2a_gl_scale.h: the policy, and a target's scale sticks to its memory). */
static float surface_scale(const Nv2aSurface *s)
{
    const Rt *r = s->color_valid ? rt_find(s) : NULL;
    Nv2aGlHeldTarget held;

    if (s_scale.scale == 1.0f || !r)
        return nv2a_gl_target_scale(&s_scale, s, NULL);
    held.sc = r->sc;
    held.pitch = r->l.pitch;
    held.swizzled = r->l.swz != 0;
    return nv2a_gl_target_scale(&s_scale, s, &held);
}

/* The target for surface s, as nv2a_gl.c's rt_get: the same memory in another layout or size keeps its image, another
 * pixel size or scale hands it back through guest memory. NULL: not a surface that can be held, or no memory. */
static Rt *rt_get(const Nv2aSurface *s)
{
    float sc = surface_scale(s);
    Nv2aRtLayout l;
    Rt *r, *spare = NULL, *oldest = NULL;
    int i;

    if (!nv2a_rt_layout(s, &l))
        return NULL;
    for (i = 0; i < MAX_RT; i++) {
        r = &s_rt[i];
        if (r->img.img && r->l.va == l.va) {
            if (r->l.bpp == l.bpp && r->sc == sc) {
                uint32_t w0 = r->gw, h0 = r->gh;
                if ((l.w > r->gw || l.h > r->gh)
                    && !rt_grow(r, l.w > r->gw ? l.w : r->gw, l.h > r->gh ? l.h : r->gh))
                    return NULL;
                if (r->l.swz == l.swz && r->l.pitch == l.pitch && !l.swz) {
                    /* Rows an earlier, taller pass drew still count. */
                    if (l.w < r->l.w) l.w = r->l.w;
                    if (l.h < r->l.h) l.h = r->l.h;
                }
                r->l = l;
                rt_seed_grown(r, w0, h0);
                return r;
            }
            rt_free(r);
        }
        if (!r->img.img) {
            if (!spare)
                spare = r;
        } else if (!oldest || r->used < oldest->used) {
            oldest = r;
        }
    }
    if (!spare) {
        rt_free(oldest);
        spare = oldest;
    }
    r = spare;
    if (!host_vk_img_make(&r->img, nv2a_gl_scale_px(l.w, sc), nv2a_gl_scale_px(l.h, sc), COLOR_FORMAT, COLOR_USAGE))
        return NULL;
    r->l = l;
    r->gw = l.w;
    r->gh = l.h;
    r->sc = sc;
    r->seed = 1;
    if (s_verbose)
        fprintf(stderr, "  [GPUVK] render target 0x%08X %ux%u bpp %u%s at %.2fx\n", l.va, l.w, l.h, l.bpp,
                l.swz ? " swizzled" : "", (double)sc);
    return r;
}

/* ---- depth --------------------------------------------------------------- */

static void depth_free(Depth *d)
{
    if (s_pass.open && s_pass.d == d)
        pass_end();
    framebuffers_drop(d->img.view);
    host_vk_view_free(d->sampled);
    host_vk_img_free(&d->img);
    memset(d, 0, sizeof *d);
}

/* The depth of zeta surface va at scale sc, at least w x h. A fresh one is far, as the CPU rasteriser's. */
static Depth *depth_get(uint32_t va, uint32_t w, uint32_t h, uint32_t zbpp, float sc)
{
    Depth *d, *spare = NULL, *oldest = NULL;
    int i;

    for (i = 0; i < MAX_DEPTH; i++) {
        d = &s_depth[i];
        if (d->img.img && d->va == va && d->sc == sc) {
            if (d->w >= w && d->h >= h) {
                d->used = s_frame;
                return d;
            }
            depth_free(d);
        }
        if (!d->img.img) {
            if (!spare)
                spare = d;
        } else if (!oldest || d->used < oldest->used) {
            oldest = d;
        }
    }
    if (!spare) {
        depth_free(oldest);
        spare = oldest;
    }
    d = spare;
    d->va = va;
    d->w = w < 640 ? 640 : w;
    d->h = h < 480 ? 480 : h;
    d->sc = sc;
    d->bytes = d->w * d->h * zbpp;
    d->used = s_frame;
    if (!host_vk_img_make(&d->img, nv2a_gl_scale_px(d->w, sc), nv2a_gl_scale_px(d->h, sc), vk.depth_format,
                        DEPTH_USAGE)) {
        memset(d, 0, sizeof *d);
        return NULL;
    }
    d->cleared = VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
    d->value.depth = 1.0f;
    d->value.stencil = 0;
    return d;
}

/* What a clear or a draw on surface s goes into (nv2a_gl.c's bind_target): the colour target with its depth, or the
 * depth alone. Neither when there is nothing to draw into: 0. */
static int target(const Nv2aSurface *s, uint32_t zeta_va, Rt **rt, Depth **d)
{
    uint32_t w = s->clip_x + s->width, h = s->clip_y + s->height, zbpp = (s->format >> 4 & 0xF) == 1 ? 2 : 4;

    *rt = NULL;
    *d = NULL;
    if (s->color_valid && !(s->color_masked && !rt_find(s))) {
        if (!(*rt = rt_get(s)))
            return 0;
        rt_cpu_check(*rt, 1);
        (*rt)->used = s_frame;
        if (zeta_va && !(*d = depth_get(zeta_va, (*rt)->gw, (*rt)->gh, zbpp, (*rt)->sc)))
            return 0;
        return 1;
    }
    return zeta_va && w && h && w <= 4096 && h <= 4096 && (*d = depth_get(zeta_va, w, h, zbpp, surface_scale(s))) != NULL;
}

/* ---- clears -------------------------------------------------------------- */

/* The pipeline that writes some colour channels only. */
static VkPipeline clear_pipe(int kind, uint32_t mask)
{
    VkPipeline *p = &s_clear_pipe[kind][mask];
    VkPipelineShaderStageCreateInfo st[2] = {
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_VERTEX_BIT, s_clear_vs,
          "main", NULL },
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_FRAGMENT_BIT, s_clear_fs,
          "main", NULL } };
    VkPipelineVertexInputStateCreateInfo vi = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
                                                NULL, 0, 0, NULL, 0, NULL };
    VkPipelineInputAssemblyStateCreateInfo ia = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
                                                  NULL, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_FALSE };
    VkPipelineViewportStateCreateInfo vp = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
                                             NULL, 0, 1, NULL, 1, NULL };
    VkPipelineRasterizationStateCreateInfo rs;
    VkPipelineMultisampleStateCreateInfo ms;
    VkPipelineDepthStencilStateCreateInfo ds;
    VkPipelineColorBlendAttachmentState ba;
    VkPipelineColorBlendStateCreateInfo bs;
    static const VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dy = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, NULL, 0, 2, dyn };
    VkGraphicsPipelineCreateInfo ci;

    if (*p)
        return *p;
    memset(&rs, 0, sizeof rs);
    rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rs.lineWidth = 1.0f;
    memset(&ms, 0, sizeof ms);
    ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    memset(&ds, 0, sizeof ds);
    ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    memset(&ba, 0, sizeof ba);
    ba.colorWriteMask = mask;
    memset(&bs, 0, sizeof bs);
    bs.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    bs.attachmentCount = 1;
    bs.pAttachments = &ba;
    memset(&ci, 0, sizeof ci);
    ci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    ci.stageCount = 2;
    ci.pStages = st;
    ci.pVertexInputState = &vi;
    ci.pInputAssemblyState = &ia;
    ci.pViewportState = &vp;
    ci.pRasterizationState = &rs;
    ci.pMultisampleState = &ms;
    ci.pDepthStencilState = &ds;
    ci.pColorBlendState = &bs;
    ci.pDynamicState = &dy;
    ci.layout = s_clear_layout;
    ci.renderPass = render_pass(kind, 0, 0, 0);
    if (!ci.renderPass || vk.CreateGraphicsPipelines(vk.device, vk.cache, 1, &ci, NULL, p) != VK_SUCCESS)
        *p = VK_NULL_HANDLE;
    return *p;
}

static void vk_clear(const Nv2aSurface *s, const Nv2aRenderState *rs, uint32_t flags, uint32_t argb,
                     uint32_t zstencil)
{
    Rt *rt;
    Depth *d;
    VkClearAttachment at[2];
    VkClearRect rect = { { { 0, 0 }, { 0, 0 } }, 0, 1 };
    VkClearDepthStencilValue zs;
    VkImageAspectFlags za = (flags & 1 ? VK_IMAGE_ASPECT_DEPTH_BIT : 0u)
                          | (flags & 2 ? VK_IMAGE_ASPECT_STENCIL_BIT : 0u);
    uint32_t mask = 0, n = 0, w, h;
    float color[4];
    int32_t c[4];

    if (host_vk_dead() || !target(s, rs->zeta_va, &rt, &d))
        return;
    s_st.clears++;
    if (rt && (flags & 0xF0)) {
        /* A 16-bit surface has no alpha: its image's stays 1. */
        mask = (flags & 0x10 ? VK_COLOR_COMPONENT_R_BIT : 0u) | (flags & 0x20 ? VK_COLOR_COMPONENT_G_BIT : 0u)
             | (flags & 0x40 ? VK_COLOR_COMPONENT_B_BIT : 0u)
             | (rt->l.bpp == 2 || (flags & 0x80) ? VK_COLOR_COMPONENT_A_BIT : 0u);
        color[0] = (float)(argb >> 16 & 0xFF) / 255.0f;
        color[1] = (float)(argb >> 8 & 0xFF) / 255.0f;
        color[2] = (float)(argb & 0xFF) / 255.0f;
        color[3] = rt->l.bpp == 2 ? 1.0f : (float)(argb >> 24) / 255.0f;
    }
    if (rt) {
        if (rt->seed && mask == 0xF && s->clip_x == 0 && s->clip_y == 0 && s->width >= rt->l.w
            && s->height >= rt->l.h) {
            rt->seed = 0;               /* the old bytes are gone */
            snap_take(rt);
            s_st.seeds_skipped++;
        }
        rt_seed(rt);
    }
    if (!d)
        za = 0;
    /* zclear_value() of the executor: Z16 in the low 16 bits, Z24 in the top 24. */
    zs.depth = (s->format >> 4 & 0xF) == 1 ? (float)(zstencil & 0xFFFF) / 65535.0f
                                           : (float)(zstencil >> 8) / 16777215.0f;
    zs.stencil = zstencil & 0xFF;

    nv2a_gl_scale_rect(s->clip_x, s->clip_y, s->width, s->height, rt ? rt->sc : d ? d->sc : 1.0f, c);
    w = rt ? rt->img.w : d->img.w;
    h = rt ? rt->img.h : d->img.h;
    if (c[0] >= (int32_t)w || c[1] >= (int32_t)h || c[2] <= 0 || c[3] <= 0)
        return;
    if (c[2] > (int32_t)w - c[0]) c[2] = (int32_t)w - c[0];
    if (c[3] > (int32_t)h - c[1]) c[3] = (int32_t)h - c[1];

    if (mask) {
        rt->dirty = 1;
        rt->serial = ++s_serial;
    }
    /* Whole images outside their pass: the next pass clears them as it loads. */
    if (mask == 0xF && c[0] == 0 && c[1] == 0 && c[2] == (int32_t)w && c[3] == (int32_t)h
        && !(s_pass.open && s_pass.rt == rt)) {
        rt->cleared = 1;
        memcpy(rt->color, color, sizeof color);
        mask = 0;
    }
    if (za && c[0] == 0 && c[1] == 0 && c[2] >= (int32_t)d->img.w && c[3] >= (int32_t)d->img.h
        && !(s_pass.open && s_pass.d == d)) {
        d->cleared |= za;
        if (za & VK_IMAGE_ASPECT_DEPTH_BIT)
            d->value.depth = zs.depth;
        if (za & VK_IMAGE_ASPECT_STENCIL_BIT)
            d->value.stencil = zs.stencil;
        za = 0;
    }
    if ((!mask && !za) || !pass_begin(rt, d))
        return;
    memset(at, 0, sizeof at);
    rect.rect.offset.x = c[0];
    rect.rect.offset.y = c[1];
    rect.rect.extent.width = (uint32_t)c[2];
    rect.rect.extent.height = (uint32_t)c[3];
    if (za) {
        at[n].aspectMask = za;
        at[n++].clearValue.depthStencil = zs;
    }
    if (mask == 0xF) {
        at[n].aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        memcpy(at[n++].clearValue.color.float32, color, sizeof color);
    } else if (mask) {
        VkPipeline p = clear_pipe(NV_VK_COLOR | (d ? NV_VK_DEPTH : 0), mask);
        VkViewport v = { 0.0f, 0.0f, (float)w, (float)h, 0.0f, 1.0f };
        VkCommandBuffer cb = host_vk_cmd();
        if (p) {
            vk.CmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
            vk.CmdSetViewport(cb, 0, 1, &v);
            vk.CmdSetScissor(cb, 0, 1, &rect.rect);
            vk.CmdPushConstants(cb, s_clear_layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof color, color);
            vis_end();                  /* a clear is not seen */
            vk.CmdDraw(cb, 3, 1, 0, 0);
            s_ons[0].cmd = 0;           /* a batch binds everything again */
        }
    }
    if (n)
        vk.CmdClearAttachments(host_vk_cmd(), n, at, 1, &rect);
}

/* ---- textures: what the stages sample ------------------------------------ */

int nv_vk_gpu_overlap(uint32_t va, uint32_t bytes, uint32_t *serial)
{
    int i, ov = 0;

    *serial = 0;
    for (i = 0; i < MAX_DEPTH; i++) {
        const Depth *d = &s_depth[i];
        if (d->img.img && s_frame - d->used <= 2 && va < d->va + d->bytes && d->va < va + bytes)
            return 2;
    }
    for (i = 0; i < MAX_RT; i++) {
        const Rt *r = &s_rt[i];
        if (!r->img.img || s_frame - r->used > 2)
            continue;
        if (va < r->l.va + nv2a_rt_len(&r->l) && r->l.va < va + bytes) {
            ov = 1;
            if (r->serial > *serial)
                *serial = r->serial;
        }
    }
    return ov;
}

void nv_vk_readback_overlapping(uint32_t va, uint32_t bytes)
{
    int i;

    for (i = 0; i < MAX_RT; i++) {
        Rt *r = &s_rt[i];
        if (r->img.img && r->dirty && va < r->l.va + nv2a_rt_len(&r->l) && r->l.va < va + bytes)
            rt_readback(r);
    }
}

uint32_t nv_vk_write_serial(void) { return s_serial; }

/* Can a texture of format `color` read target r's pixels as they are (nv2a_gl.c's rt_format_compatible)? *alpha: what
 * its alpha reads. */
static int rt_compatible(const Rt *r, uint32_t color, VkComponentSwizzle *alpha)
{
    *alpha = VK_COMPONENT_SWIZZLE_IDENTITY;
    if (r->l.bpp == 4) {
        if (color == 0x07 || color == 0x1E)              /* X8R8G8B8 */
            *alpha = VK_COMPONENT_SWIZZLE_ONE;
        return color == 0x06 || color == 0x12 || color == 0x07 || color == 0x1E;
    }
    if (r->l.cfmt == 3)                                  /* R5G6B5 */
        return color == 0x05 || color == 0x11;
    if (r->l.cfmt != 1 && r->l.cfmt != 2)
        return 0;
    if (color == 0x03 || color == 0x1C) {                /* X1R5G5B5 */
        *alpha = VK_COMPONENT_SWIZZLE_ONE;
        return 1;
    }
    *alpha = r->l.cfmt == 2 ? VK_COMPONENT_SWIZZLE_ONE : VK_COMPONENT_SWIZZLE_ZERO;     /* the X bit */
    return color == 0x02 || color == 0x10;
}

int nv_vk_copy_faces(HostVkImg *img, const Nv2aTexture *t, uint32_t stride, uint32_t serial)
{
    Rt *face[6] = { NULL };
    VkComponentSwizzle alpha;
    uint32_t i, f;

    if (!s_rt_direct || !d3d8_format_is_swizzled(t->color))
        return 0;
    for (i = 0; i < MAX_RT; i++) {
        Rt *r = &s_rt[i];
        if (!r->img.img || r->serial <= serial || t->offset >= r->l.va + nv2a_rt_len(&r->l)
            || r->l.va >= t->offset + 6 * stride)
            continue;
        f = (r->l.va - t->offset) / stride;
        if (r->l.va < t->offset || (r->l.va - t->offset) % stride || !r->l.swz || r->l.w != t->width
            || r->l.h != t->height || !rt_compatible(r, t->color, &alpha) || alpha != VK_COMPONENT_SWIZZLE_IDENTITY)
            return 0;
        face[f] = r;
    }
    for (f = 0; f < 6; f++) {
        VkImageBlit b = { { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, { { 0, 0, 0 }, { (int32_t)t->width, (int32_t)t->height, 1 } },
                          { VK_IMAGE_ASPECT_COLOR_BIT, 0, f, 1 }, { { 0, 0, 0 }, { (int32_t)t->width, (int32_t)t->height, 1 } } };
        HostVkImg *from;
        if (!face[f])
            continue;
        rt_cpu_check(face[f], 1);
        rt_seed(face[f]);
        if (!(from = rt_resolve(face[f])))
            return 0;
        (void)cmd_out();
        host_vk_img_to(from, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        host_vk_img_to(img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);      /* a blit: the two order their bytes differently */
        vk.CmdBlitImage(host_vk_cmd(), from->img, from->layout, img->img, img->layout, 1, &b, VK_FILTER_NEAREST);
        s_st.rt_copies++;
    }
    (void)cmd_out();
    host_vk_img_to(img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    return 1;
}

/* The colour target a texture is, when the GPU can sample it without a read-back (nv2a_gl.c's rt_for_texture). */
static Rt *rt_for_texture(const Nv2aTexture *t, uint32_t cube, VkComponentSwizzle *alpha)
{
    int i;

    for (i = 0; !cube && s_rt_direct && i < MAX_RT; i++) {
        Rt *r = &s_rt[i];
        if (!r->img.img || r->l.va != t->offset)
            continue;
        if (!rt_compatible(r, t->color, alpha) || t->width > r->l.w || t->height > r->l.h)
            return NULL;
        if (d3d8_format_is_swizzled(t->color) ? t->width != r->l.w || t->height != r->l.h
                                              : !r->l.swz && t->pitch != r->l.pitch)
            return NULL;
        rt_cpu_check(r, 1);
        return r;
    }
    return NULL;
}

static VkImageView alpha_view(const HostVkImg *img, VkImageView own[2], VkComponentSwizzle alpha)
{
    int one = alpha == VK_COMPONENT_SWIZZLE_ONE;

    if (alpha == VK_COMPONENT_SWIZZLE_IDENTITY)
        return img->view;
    if (!own[one])
        own[one] = host_vk_view(img, VK_IMAGE_ASPECT_COLOR_BIT, alpha);
    return own[one];
}

static int in_texels(const Nv2aPixelState *ps, const Nv2aTexture *t)
{
    return ps->shade == NV2A_SHADE_REPLACE
        || !(d3d8_format_is_swizzled(t->color) || d3d8_format_dxt_block_bytes(t->color));
}

/* Stage st samples colour target r, which the batch draws into when it is `into`: it then reads a copy of it taken
 * before the batch. sc: the scale the batch draws at; one at the guest's size reads as many texels as the guest has. */
static int stage_rt(Stage *g, Rt *r, const Nv2aPixelState *ps, const Nv2aTexture *t, VkComponentSwizzle alpha,
                    const Rt *into, float sc, int side, float scale[4])
{
    HostVkImg *img = &r->img;
    int res = 0;

    rt_seed(r);
    if (r->sc != 1.0f && sc == 1.0f) {
        if (!(img = rt_resolve(r)))
            return 0;
        res = 1;
    }
    rt_settle(r);
    if (r == into && !res) {
        VkImageCopy cp = { { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, { 0, 0, 0 },
                           { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, { 0, 0, 0 }, { r->img.w, r->img.h, 1 } };
        if (r->copy.img && (r->copy.w != r->img.w || r->copy.h != r->img.h))
            host_vk_img_free(&r->copy);
        if (!r->copy.img && !host_vk_img_make(&r->copy, r->img.w, r->img.h, COLOR_FORMAT, COLOR_USAGE))
            return 0;
        (void)cmd_out();
        host_vk_img_to(&r->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        host_vk_img_to(&r->copy, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        vk.CmdCopyImage(host_vk_cmd(), r->img.img, r->img.layout, r->copy.img, r->copy.layout, 1, &cp);
        img = &r->copy;
        s_st.rt_copies++;
    }
    if (img->layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
        if (s_side.on && host_vk_img_unused(img)) {
            host_vk_img_pre(img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);     /* the open pass goes on */
        } else {
            (void)cmd_out();
            host_vk_img_to(img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        }
    }
    if (!side)
        img->read_in = host_vk_now();
    if (img == &r->copy) {              /* its views last a batch */
        g->view = alpha == VK_COMPONENT_SWIZZLE_IDENTITY ? img->view
                                                         : host_vk_view(img, VK_IMAGE_ASPECT_COLOR_BIT, alpha);
        if (g->view != img->view)
            host_vk_view_free(g->view);
    } else {
        g->view = alpha_view(img, r->alpha[res], alpha);
    }
    g->samp = nv_vk_sampler(t, ps->shade, 1, -1);
    /* The image can be larger than the texture (a linear target is as wide as its pitch), at any scale. */
    scale[0] = (in_texels(ps, t) ? 1.0f : (float)t->width) / (float)r->gw;
    scale[1] = (in_texels(ps, t) ? 1.0f : (float)t->height) / (float)r->gh;
    nv2a_gl_tex_edge(t, r->gw, r->gh, res ? 1.0f : r->sc, scale);
    s_st.rt_direct++;
    return g->view && g->samp;
}

static uint32_t shadow_kind(uint32_t color)
{
    switch (color) {
    case 0x2C: case 0x2D: case 0x30: case 0x31: return NV2A_GL_TEX_SHADOW16;
    case 0x2A: case 0x2B: case 0x2E: case 0x2F: return NV2A_GL_TEX_SHADOW24;
    default: return 0;
    }
}

/* Stage st reads a depth surface the GPU holds through a depth compare (nv2a_gl.c's bind_shadow). Not the one the
 * batch draws into: white then, as for one nobody drew. */
static int stage_shadow(Stage *g, const Nv2aPixelState *ps, const Nv2aTexture *t, const Depth *into, float scale[4])
{
    Depth *d = NULL;
    int i, swz = d3d8_format_is_swizzled(t->color);

    for (i = 0; i < MAX_DEPTH; i++)
        if (s_depth[i].img.img && s_depth[i].va == t->offset && (!d || s_depth[i].used > d->used))
            d = &s_depth[i];
    if (!d || d == into || t->width > d->w || t->height > d->h)
        return 0;
    if (s_pass.open && s_pass.d == d)
        pass_end();
    depth_settle(d);
    if (d->img.layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
        (void)cmd_out();
        host_vk_img_to(&d->img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
    if (!d->sampled)
        d->sampled = host_vk_view(&d->img, VK_IMAGE_ASPECT_DEPTH_BIT, VK_COMPONENT_SWIZZLE_IDENTITY);
    g->view = d->sampled;
    g->samp = nv_vk_sampler(t, ps->shade, 1, (int)(ps->shadow_func & 7));
    scale[0] = (swz ? (float)t->width : 1.0f) / (float)d->w;
    scale[1] = (swz ? (float)t->height : 1.0f) / (float)d->h;
    nv2a_gl_tex_edge(t, d->w, d->h, d->sc, scale);
    s_st.shadows++;
    return g->view && g->samp;
}

/* Stage st samples a texture. Combiners: 2D, 3D, cube, and from stage 1 on the modes that read another and sample. */
static int stage_reads(const Nv2aPixelState *ps, int st)
{
    uint32_t mode = ps->stage[st].mode;

    if (ps->shade == NV2A_SHADE_COMBINERS
            ? !((mode >= 1 && mode <= 3) || (st && nv2a_stage_mode_reads_stage(mode) && mode != 0x0A && mode != 0x11))
            : (st || !mode))
        return 0;
    return ps->stage[st].valid;
}

/* The batch into rt goes into a side pass: rt is small beside the open pass, and neither it nor what the batch samples
 * was drawn since the last submit but by side passes. */
static int side_ok(const Rt *rt, const Depth *d, const Nv2aPixelState *ps, const Nv2aRenderState *rs)
{
    VkComponentSwizzle alpha;
    int st;

    if (!s_side.on || !s_pass.open || !s_pass.rt || !rt || d || s_pass.rt == rt || rs->zpass_enable
        || (uint64_t)rt->img.w * rt->img.h * 4 > (uint64_t)s_pass.w * s_pass.h)
        return 0;
    for (st = 0; st < 4; st++) {
        const Nv2aTexture *t = &ps->stage[st].tex;
        const Rt *r;
        if (!stage_reads(ps, st))
            continue;
        if (t->cube || shadow_kind(t->color))
            return 0;
        if (t->depth <= 1 && (r = rt_for_texture(t, 0, &alpha)) != NULL
            && (r == rt || r->seed || r->cleared || (r->sc != 1.0f && rt->sc == 1.0f)
                || r->img.put_in == host_vk_now()))
            return 0;
    }
    return s_pass.open && !rt->seed && rt->img.put_in != host_vk_now();
}

/* What each stage of the batch samples, ready to be: its kind for the shader, view, sampler, coordinate scale and LOD
 * bias (nv2a_gl.c's bind_stage_textures). Ends the open pass only when a target has to be read. */
static void stages(const Nv2aPixelState *ps, const Rt *rt, const Depth *d, float sc, int side, Stage g[4],
                   uint32_t kind[4], Nv2aVkUniforms *u)
{
    int st;

    memset(g, 0, 4 * sizeof *g);
    for (st = 0; st < 4; st++) {
        const Nv2aTexStage *ts = &ps->stage[st];
        const Nv2aTexture *t = &ts->tex;
        uint32_t mode = ts->mode, cube, levels = 1;
        int rc = ps->shade == NV2A_SHADE_COMBINERS;
        VkComponentSwizzle alpha;
        Rt *r;

        kind[st] = NV2A_GL_TEX_NONE;
        u->tscale[st][0] = u->tscale[st][1] = 1.0f;
        nv2a_gl_tex_edge(NULL, 0, 0, 1.0f, u->tscale[st]);
        if (!stage_reads(ps, st))
            continue;
        cube = rc && t->cube && (mode == 3 || mode == 0x0B || mode == 0x0C || mode == 0x0E || mode == 0x12);
        if (rc && (mode == 1 || mode == 2) && shadow_kind(t->color)) {
            if (stage_shadow(&g[st], ps, t, d, u->tscale[st]))
                kind[st] = shadow_kind(t->color);
            nv_vk_tex_unbound(st);
            continue;
        }
        if (t->depth > 1) {             /* a volume: never a render target */
            if (rc && mode != 1 && mode != 2 && mode != 0x0D)
                continue;
            if (nv_vk_tex_get(t, 0, st, s_frame, &g[st].view, &levels))
                kind[st] = NV2A_GL_TEX_3D;
        } else if ((r = rt_for_texture(t, cube, &alpha)) != NULL) {
            if (stage_rt(&g[st], r, ps, t, alpha, rt, sc, side, u->tscale[st]))
                kind[st] = NV2A_GL_TEX_2D;
            nv_vk_tex_unbound(st);
            continue;
        } else if (nv_vk_tex_get(t, cube, st, s_frame, &g[st].view, &levels)) {
            kind[st] = cube ? NV2A_GL_TEX_CUBE : NV2A_GL_TEX_2D;
            if (in_texels(ps, t)) {
                u->tscale[st][0] = 1.0f / (float)t->width;
                u->tscale[st][1] = 1.0f / (float)t->height;
            }
        }
        if (kind[st] == NV2A_GL_TEX_NONE)
            continue;
        g[st].samp = nv_vk_sampler(t, ps->shade, levels, -1);
        if (levels > 1)                 /* MIPMAP_LOD_BIAS: signed 5.8 */
            u->lodb[st] = (float)((int32_t)(t->filter << 19) >> 19) / 256.0f;
    }
}

/* ---- draws --------------------------------------------------------------- */

static void unpack4(uint32_t argb, float o[4])
{
    o[0] = (float)(argb >> 16 & 0xFF) / 255.0f;
    o[1] = (float)(argb >> 8 & 0xFF) / 255.0f;
    o[2] = (float)(argb & 0xFF) / 255.0f;
    o[3] = (float)(argb >> 24) / 255.0f;
}

/* The fragment shader's constants, but for what stages() filled in. */
static void uniforms(const Nv2aPixelState *ps, const Nv2aRenderState *rs, Nv2aVkUniforms *u)
{
    int i;

    u->aref = (float)(rs->alpha_ref & 0xFF);
    if (ps->shade != NV2A_SHADE_COMBINERS)
        return;
    for (i = 0; i < 8; i++) {
        unpack4(ps->rc.factor0[i], u->c0[i]);
        unpack4(ps->rc.factor1[i], u->c1[i]);
    }
    unpack4(ps->rc.final_c0, u->fc0);
    unpack4(ps->rc.final_c1, u->fc1);
    unpack4(ps->fog_color, u->fogc);
    for (i = 0; i < 4; i++) {
        memcpy(u->bm[i], ps->stage[i].bump_mat, sizeof u->bm[i]);
        u->bso[i][0] = ps->stage[i].bump_scale;
        u->bso[i][1] = ps->stage[i].bump_offset;
    }
    memcpy(u->eye, ps->eye, sizeof u->eye);
}

/* The state pipelines leave dynamic, what changed of it. A new command buffer knows none of it. */
static void dynamic(VkCommandBuffer c, const Nv2aRenderState *rs, const VkViewport *v, const VkRect2D *sci,
                    float line, float po_factor, float po_units)
{
    int all = !s_on.dyn_ok;
    float blend[4];
    uint32_t mask = rs->stencil_func_mask & 0xFF, wr = rs->stencil_write_mask & 0xFF, ref = rs->stencil_ref & 0xFF;

    unpack4(rs->blend_color, blend);
    if (all || memcmp(&s_on.view_port, v, sizeof *v) != 0)
        vk.CmdSetViewport(c, 0, 1, v);
    if (all || memcmp(&s_on.scissor, sci, sizeof *sci) != 0)
        vk.CmdSetScissor(c, 0, 1, sci);
    if (all || s_on.line != line)
        vk.CmdSetLineWidth(c, line);
    if (all || s_on.bias[0] != po_factor || s_on.bias[1] != po_units)
        vk.CmdSetDepthBias(c, po_units, 0.0f, po_factor);
    if (all || memcmp(s_on.blend, blend, sizeof blend) != 0)
        vk.CmdSetBlendConstants(c, blend);
    if (all || s_on.st_mask != mask)
        vk.CmdSetStencilCompareMask(c, VK_STENCIL_FACE_FRONT_AND_BACK, mask);
    if (all || s_on.st_write != wr)
        vk.CmdSetStencilWriteMask(c, VK_STENCIL_FACE_FRONT_AND_BACK, wr);
    if (all || s_on.st_ref != ref)
        vk.CmdSetStencilReference(c, VK_STENCIL_FACE_FRONT_AND_BACK, ref);
    s_on.view_port = *v;
    s_on.scissor = *sci;
    s_on.line = line;
    s_on.bias[0] = po_factor;
    s_on.bias[1] = po_units;
    memcpy(s_on.blend, blend, sizeof blend);
    s_on.st_mask = mask;
    s_on.st_write = wr;
    s_on.st_ref = ref;
    s_on.dyn_ok = 1;
}

/* The textures and constants of the batch, ready to be bound (bind_sets). */
static int batch_sets(const Stage g[4], const Nv2aVkUniforms *u)
{
    VkDescriptorBufferInfo bi = { VK_NULL_HANDLE, 0, sizeof *u };
    VkWriteDescriptorSet w;
    VkDeviceSize off;
    VkBuffer buf;
    int i, same = s_on.tex != VK_NULL_HANDLE;

    for (i = 0; i < 4; i++)
        same = same && s_on.view[i] == g[i].view && s_on.samp[i] == g[i].samp;
    if (!same) {
        for (i = 0; i < 4; i++) {
            s_on.samp[i] = g[i].samp;
            s_on.view[i] = g[i].view;
        }
        if (!(s_on.tex = host_vk_texture_set(nv_vk_set_layout[0], s_on.view, s_on.samp, 4)))
            return 0;
        s_on.sets |= 1;
    }
    if (!s_on.uni_ok || memcmp(&s_on.u, u, sizeof *u) != 0) {
        size_t align = (size_t)vk.props.limits.minUniformBufferOffsetAlignment;
        void *p = host_vk_stream(sizeof *u, align < 16 ? 16 : align, &buf, &off);
        if (!p)
            return 0;
        memcpy(p, u, sizeof *u);
        s_on.u = *u;
        s_on.uni_ok = 1;
        s_on.uni_off = (uint32_t)off;
        s_on.sets |= 2;
        if (buf != s_on.uni_buf || !s_on.uni) {
            if (!(s_on.uni = host_vk_set(nv_vk_set_layout[1])))
                return s_on.uni_ok = 0;
            bi.buffer = s_on.uni_buf = buf;
            memset(&w, 0, sizeof w);
            w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w.dstSet = s_on.uni;
            w.descriptorCount = 1;
            w.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
            w.pBufferInfo = &bi;
            vk.UpdateDescriptorSets(vk.device, 1, &w, 0, NULL);
        }
    }
    return 1;
}

/* What changed of the three sets, in one call: from the first that did to the last. */
static void bind_sets(VkCommandBuffer c)
{
    const VkDescriptorSet set[3] = { s_on.tex, s_on.uni, s_on.con };
    const uint32_t off[2] = { s_on.uni_off, s_on.con_off };
    uint32_t lo, hi;

    if (!s_on.sets)
        return;
    lo = s_on.sets & 1 ? 0 : s_on.sets & 2 ? 1 : 2;
    hi = s_on.sets & 4 ? 2 : s_on.sets & 2 ? 1 : 0;
    vk.CmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, nv_vk_layout, lo, hi - lo + 1, set + lo,
                             hi - (lo ? lo - 1 : 0), off + (lo ? lo - 1 : 0));
    s_on.sets = 0;
}

static float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static void bind_vertices(VkCommandBuffer c, uint32_t at, VkBuffer buf, VkDeviceSize off)
{
    if (s_on.vtx[at].buf == buf && s_on.vtx[at].off == off)
        return;
    vk.CmdBindVertexBuffers(c, at, 1, &buf, &off);
    s_on.vtx[at].buf = buf;
    s_on.vtx[at].off = off;
}

/* A program's vertices: where each input is, by binding, and the shader that reads them so. */
typedef struct {
    NvVkInputs in;
    Nv2aGlVshInfo info;
    struct { uint32_t lo, hi, base; } raw[16];      /* the guest bytes of a binding */
    uint32_t nraw;
    uint32_t nstream;                   /* gathered: the vec4s of a vertex */
} Program;

/* 0: the CPU must run it, or gather its vertices. */
static int program(const Nv2aProgramBatch *pb, Program *g)
{
    static const uint8_t formats[4][4] = {      /* by NV2A_GL_ATTR_*, components: formats every device reads */
        { VK_FORMAT_R32_SFLOAT, VK_FORMAT_R32G32_SFLOAT, VK_FORMAT_R32G32B32_SFLOAT, VK_FORMAT_R32G32B32A32_SFLOAT },
        { VK_FORMAT_R8_UNORM, VK_FORMAT_R8G8_UNORM, 0, VK_FORMAT_R8G8B8A8_UNORM },
        { VK_FORMAT_R16_SINT, VK_FORMAT_R16G16_SINT, 0, VK_FORMAT_R16G16B16A16_SINT },
        { VK_FORMAT_R32_SINT, 0, 0, 0 } };
    Nv2aGlVshAttr at[16];
    uint64_t fmt = 0;
    uint32_t a, j, k = 0;

    memset(g, 0, sizeof *g);
    if (pb->raw)
        for (a = 0; a < 16; a++)
            if (pb->streams & 1u << a) {
                uint32_t unit;
                if (!nv2a_vk_vsh_attr(pb->raw[a].type, pb->raw[a].size, &at[a]))
                    return 0;
                /* Vulkan reads whole components at their own alignment. */
                unit = at[a].kind == NV2A_GL_ATTR_UBYTE ? 1 : at[a].kind == NV2A_GL_ATTR_SHORT ? 2 : 4;
                if (pb->raw[a].offset % unit || pb->raw[a].stride % unit)
                    return 0;
                fmt |= (uint64_t)at[a].fmt << (4 * a);
            }
    if (!(g->in.vsh = nv_vk_vsh(pb, fmt, &g->info)))
        return 0;
    for (a = 0; a < 16; a++) {
        const Nv2aRawAttr *r = pb->raw ? &pb->raw[a] : NULL;
        uint32_t start, end;
        if (!(pb->streams & 1u << a))
            continue;
        g->nstream++;
        if (!(g->info.inputs & 1u << a))
            continue;
        g->in.inputs |= 1u << a;
        if (!r) {
            g->in.format[a] = VK_FORMAT_R32G32B32A32_SFLOAT;
            g->in.off[a] = (uint16_t)((g->nstream - 1) * 16);
            g->in.nbind = 1;
            continue;
        }
        /* Arrays that interleave share a binding (nv2a_gl.c's raw_bind). */
        g->in.format[a] = formats[at[a].kind][at[a].comps - 1];
        start = r->offset + pb->raw_first * r->stride;
        end = start + (pb->vertex_count - 1) * r->stride + at[a].bytes;
        for (j = 0; j < g->nraw; j++)
            if (g->in.stride[j] == r->stride
                && (start >= g->raw[j].base ? start - g->raw[j].base : g->raw[j].base - start) < r->stride)
                break;
        if (j == g->nraw) {
            g->nraw++;
            g->in.nbind++;
            g->raw[j].lo = g->raw[j].base = start;
            g->raw[j].hi = end;
            g->in.stride[j] = (uint16_t)r->stride;
        } else {
            if (start < g->raw[j].lo) g->raw[j].lo = start;
            if (end > g->raw[j].hi) g->raw[j].hi = end;
        }
        g->in.bind[a] = (uint8_t)j;
    }
    for (j = 0; j < g->nraw; j++)
        g->raw[j].lo &= ~3u;            /* what was aligned in guest memory is in the buffer */
    for (a = 0; a < 16 && pb->raw; a++)
        if (g->in.inputs & 1u << a)
            g->in.off[a] = (uint16_t)(pb->raw[a].offset + pb->raw_first * pb->raw[a].stride - g->raw[g->in.bind[a]].lo);
    if (!pb->raw && g->in.nbind)
        g->in.stride[0] = (uint16_t)(g->nstream * 16);
    for (a = 0; a < 16; a++)
        if (g->info.inputs & ~g->in.inputs & 1u << a) {
            g->in.format[a] = VK_FORMAT_R32G32B32A32_SFLOAT;
            g->in.bind[a] = (uint8_t)g->in.nbind;
            g->in.off[a] = (uint16_t)(a * 16);
            k |= 1u << a;
        }
    if (k) {
        g->in.inputs |= k;
        g->in.stride[g->in.nbind++] = 16 * 16;
        g->in.imm = 1;
    }
    return 1;
}

/* The constants the program reads, ready to be bound; sent again when one of them changed. */
static int batch_constants(const Nv2aProgramBatch *pb, const Nv2aGlVshInfo *in)
{
    int same = s_on.con_from == pb->constants && s_on.con_lo == in->c_lo && s_on.con_n >= in->c_n;
    uint32_t i;

    if (same && s_on.con_serial != pb->const_serial)
        for (i = 0; i < s_on.con_n && same; i++)
            same = pb->const_stamp[in->c_lo + i] <= s_on.con_serial;
    if (!same) {
        size_t align = (size_t)vk.props.limits.minUniformBufferOffsetAlignment;
        VkBuffer buf;
        VkDeviceSize off;
        void *p = host_vk_stream(in->c_n * sizeof *pb->constants, align < 16 ? 16 : align, &buf, &off);
        if (!p)
            return 0;
        memcpy(p, pb->constants[in->c_lo], in->c_n * sizeof *pb->constants);
        host_tally(HOST_COUNT_SENT_BYTES, in->c_n * sizeof *pb->constants);
        s_on.con_from = pb->constants;
        s_on.con_lo = in->c_lo;
        s_on.con_n = in->c_n;
        s_on.con_off = (uint32_t)off;
        s_on.sets |= 4;
        if (buf != s_on.con_buf) {
            VkDescriptorBufferInfo bi = { buf, 0, 192 * sizeof *pb->constants };    /* HOST_VK_PAST covers the last */
            VkWriteDescriptorSet w = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, VK_NULL_HANDLE, 0, 0, 1,
                                       VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, NULL, &bi, NULL };
            if (!(w.dstSet = s_on.con = host_vk_set(nv_vk_set_layout[2])))
                return 0;
            vk.UpdateDescriptorSets(vk.device, 1, &w, 0, NULL);
            s_on.con_buf = buf;
        }
    }
    s_on.con_serial = pb->const_serial;
    return 1;
}

/* The program's vertices and indices bound, and its constants ready (bind_sets). *first and *base: vkCmdDrawIndexed's. */
static int bind_program(VkCommandBuffer c, const Nv2aProgramBatch *pb, const Program *g, uint32_t *first, int32_t *base)
{
    VkBuffer buf;
    VkDeviceSize off;
    uint32_t j;
    void *p;

    *base = 0;
    for (j = 0; j < g->nraw; j++) {
        if (!nv_vk_geom_get(guest(g->raw[j].lo), g->raw[j].lo, g->raw[j].hi - g->raw[j].lo, s_frame, &buf, &off))
            return 0;
        bind_vertices(c, j, buf, off);
    }
    if (!pb->raw && g->in.nbind > g->in.imm) {
        size_t v = (size_t)g->nstream * 16, n = pb->vertex_count * v;
        if (!(p = host_vk_stream(n, v, &buf, &off)))
            return 0;
        memcpy(p, pb->attrs, n);
        host_tally(HOST_COUNT_SENT_BYTES, n);
        bind_vertices(c, 0, buf, 0);
        *base = (int32_t)(off / v);
    }
    if (g->in.imm) {
        if (!s_on.imm_buf || memcmp(s_on.imm, pb->imm, sizeof s_on.imm) != 0) {
            if (!(p = host_vk_stream(sizeof s_on.imm, 16, &s_on.imm_buf, &s_on.imm_off)))
                return 0;
            memcpy(p, pb->imm, sizeof s_on.imm);
            memcpy(s_on.imm, pb->imm, sizeof s_on.imm);
        }
        bind_vertices(c, g->in.nbind - 1, s_on.imm_buf, s_on.imm_off);
    }
    if (!(p = host_vk_stream(pb->index_count * 2u, 2, &buf, &off)))
        return 0;
    memcpy(p, pb->indices, pb->index_count * 2u);
    host_tally(HOST_COUNT_SENT_BYTES, pb->index_count * 2u);
    if (s_on.idx_buf != buf) {
        vk.CmdBindIndexBuffer(c, buf, 0, VK_INDEX_TYPE_UINT16);
        s_on.idx_buf = buf;
    }
    *first = (uint32_t)(off / 2);
    return batch_constants(pb, &g->info);
}

/* A batch: vertices the CPU transformed, or a program's (b->program). 0: such a one is the CPU's. */
static int batch(const Nv2aSurface *s, const Nv2aBatch *b)
{
    const Nv2aProgramBatch *pb = b->program;
    const Nv2aPixelState *ps = b->pixel;
    const Nv2aRenderState *rs = b->state;
    int z16 = (s->format >> 4 & 0xF) == 1, kind, st, side;
    uint32_t tex[4], gw, gh, w, h, count = pb ? pb->index_count : b->count, first = 0;
    float zmax = z16 ? 65535.0f : 16777215.0f, zmin = 0.0f;
    Nv2aGlShaderKey key;
    Nv2aVkUniforms u;
    NvVkPush push;
    VkViewport v;
    VkRect2D sci;
    VkPipeline pipe;
    VkCommandBuffer c;
    VkBuffer buf = VK_NULL_HANDLE;
    VkDeviceSize off;
    Program prog;
    Stage g[4];
    int32_t box[4], base = 0;
    float sc, line = 1.0f, psize = 1.0f, zc[2];
    Depth *d;
    Rt *rt;
    void *p;

    if (!(pb || b->full) || !ps || host_vk_dead()
        || count < (b->prim == NV2A_PRIM_POINTS ? 1u : b->prim == NV2A_PRIM_LINES ? 2u : 3u))
        return 1;
    if (pb && !program(pb, &prog))
        return 0;
    if (!target(s, rs->zeta_va, &rt, &d))
        return 1;
    if (rt)
        rt_seed(rt);
    sc = rt ? rt->sc : d->sc;
    gw = rt ? rt->gw : d->w;
    gh = rt ? rt->gh : d->h;
    w = rt ? rt->img.w : d->img.w;
    h = rt ? rt->img.h : d->img.h;
    nv2a_gl_scale_rect(s->clip_x, s->clip_y, s->width, s->height, sc, box);
    if (box[0] >= (int32_t)w || box[1] >= (int32_t)h || box[2] <= 0 || box[3] <= 0)
        return 1;
    if (box[2] > (int32_t)w - box[0]) box[2] = (int32_t)w - box[0];
    if (box[3] > (int32_t)h - box[1]) box[3] = (int32_t)h - box[1];

    memset(&u, 0, sizeof u);
    side = side_ok(rt, d, ps, rs);
    stages(ps, rt, d, sc, side, g, tex, &u);
    uniforms(ps, rs, &u);
    for (st = 0; st < 4; st++)
        if (tex[st] == NV2A_GL_TEX_NONE) {      /* the shader reads nothing there */
            g[st].view = nv_vk_tex_white();
            g[st].samp = nv_vk_sampler_none();
        }
    nv2a_gl_shader_key(ps, rs, tex, &key);
    key.point_sprite = b->prim == NV2A_PRIM_POINTS && b->point_sprite;
    key.flat = pb ? pb->flat : 0;
    kind = (rt ? NV_VK_COLOR : 0) | (d ? NV_VK_DEPTH : 0);
    st = nv_vk_pipe(&key, rs, b->prim, rt ? rt->l.bpp : 4, kind, pb ? &prog.in : NULL, &pipe);
    if (st == HOST_VK_NO_VS)
        return 0;
    if (st == HOST_VK_LATER) {
        s_st.later++;
        return 1;
    }
    if (st != HOST_VK_READY || (!pb && !(p = host_vk_stream((size_t)count * sizeof *b->full, sizeof *b->full, &buf, &off)))) {
        s_st.left_out++;
        return 1;
    }
    if (!pb) {
        memcpy(p, b->full, (size_t)count * sizeof *b->full);
        host_tally(HOST_COUNT_SENT_BYTES, (size_t)count * sizeof *b->full);
        first = (uint32_t)(off / sizeof *b->full);
    }
    if (!(side ? side_begin(rt) : pass_begin(rt, d)))
        return 1;
    s_onp = &s_ons[side];
    c = side ? host_vk_pre_pass() : host_vk_cmd();
    if (s_on.cmd != host_vk_now()) {
        memset(&s_on, 0, sizeof s_on);
        s_on.cmd = host_vk_now();
    }
    if (s_on.pipe != pipe) {
        vk.CmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
        s_on.pipe = pipe;
    }
    if (b->prim == NV2A_PRIM_POINTS)
        psize = vk.on.largePoints ? clampf(b->point_size * sc, 1.0f, vk.props.limits.pointSizeRange[1]) : 1.0f;
    if (b->prim == NV2A_PRIM_LINES && vk.on.wideLines)
        line = clampf(sc, 1.0f, vk.props.limits.lineWidthRange[1]);
    /* A program's batch is clipped at SET_CLIP_MIN and at the far end; the CPU has clipped the others. */
    if (pb && !rs->depth_clamp && rs->depth_min >= 0.0f && rs->depth_min < zmax)
        zmin = rs->depth_min;
    v.x = v.y = 0.0f;
    v.width = (float)w;
    v.height = (float)h;
    v.minDepth = zmin / zmax;
    v.maxDepth = 1.0f;
    sci.offset.x = box[0];
    sci.offset.y = box[1];
    sci.extent.width = (uint32_t)box[2];
    sci.extent.height = (uint32_t)box[3];
    /* The units count the zeta format's steps: one of Z16 is 256 of the 24-bit depth's here. The factor follows the
     * scale of a colour target, as the slope per pixel does. */
    if (rs->poly_offset_fill)
        dynamic(c, rs, &v, &sci, line, rs->poly_offset_factor * (rt ? sc : 1.0f),
                rs->poly_offset_units * (z16 ? 256.0f : 1.0f));
    else
        dynamic(c, rs, &v, &sci, line, 0.0f, 0.0f);
    memset(&push, 0, sizeof push);
    push.vp[0] = 2.0f / (float)gw;
    push.vp[1] = 2.0f / (float)gh;
    push.vp[2] = 1.0f / (zmax - zmin);
    push.vp[3] = vk.on.depthClamp ? 0.0f : 1.0f;
    push.psize = psize;
    if (pb) {
        push.xf[0] = pb->aa_sx;
        push.xf[1] = pb->aa_sy;
        push.xf[2] = zmin;
        nv2a_gl_vsh_depth_clamp(rs, zmax, zc);
        push.vp[3] = zc[0];
        push.xf[3] = zc[1];
        nv2a_gl_vsh_fog_uniform(pb->fog_enable, pb->fog_mode, pb->fog_param[0], pb->fog_param[1], push.fog);
    }
    if (!s_on.push_ok || memcmp(&s_on.push, &push, sizeof push) != 0) {
        vk.CmdPushConstants(c, nv_vk_layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof push, &push);
        s_on.push = push;
        s_on.push_ok = 1;
    }
    if (!batch_sets(g, &u))
        return 1;
    if (!side)                          /* a count under way in the open pass goes on */
        vis_batch(rs->zpass_enable != 0, sc);
    if (pb) {
        if (!bind_program(c, pb, &prog, &first, &base))
            return 1;
        bind_sets(c);
        vk.CmdDrawIndexed(c, count, 1, first, base, 0);
        s_st.programs++;
    } else {
        bind_vertices(c, 0, buf, 0);
        bind_sets(c);
        vk.CmdDraw(c, count, 1, first, 0);
    }
    if (rt && (rs->color_mask & 0x01010101u)) {
        rt->dirty = 1;
        rt->serial = ++s_serial;
    }
    s_st.draws++;
    host_tally(HOST_COUNT_DRAWS, 1);
    if (b->prim == NV2A_PRIM_TRIANGLES)
        s_st.tris += count / 3;
    return 1;
}

static void vk_draw(const Nv2aSurface *s, const Nv2aBatch *b) { (void)batch(s, b); }
static int vk_draw_program(const Nv2aSurface *s, const Nv2aBatch *b) { return !b->program || batch(s, b); }

/* ---- present ------------------------------------------------------------- */

/* The size target r's picture has in the window: its real one, *sw x *sh, with an anti-aliased surface's samples
 * averaged (as nv2a_gl.c's present_source). */
static void shown_size(const Rt *r, const Nv2aPresentSurface *now, uint32_t *w, uint32_t *h, uint32_t *sw, uint32_t *sh)
{
    uint32_t fx, fy;

    *sw = px(r, r->l.w);
    *sh = px(r, r->l.h);
    nv2a_gl_aa_factors(now, &fx, &fy);
    *w = *sw / fx;
    *h = *sh / fy;
}

/* Target r's picture for the flip into the next buffer: for the window (shown_size), or for guest memory at guest
 * size. */
static void issue(Rt *r, const Nv2aPresentSurface *now, int host)
{
    HostVkImg *src;
    uint32_t w, h;
    int b = s_back_next;

    if (host) {
        uint32_t sw, sh;
        rt_settle(r);
        src = &r->img;
        shown_size(r, now, &w, &h, &sw, &sh);
        if (sw != w || sh != h) {
            if (s_aa.img && (s_aa.w != w || s_aa.h != h))
                host_vk_img_free(&s_aa);
            if (!s_aa.img && !host_vk_img_make(&s_aa, w, h, COLOR_FORMAT, COLOR_USAGE))
                return;
            /* Half the size exactly: each pixel is the mean of its samples. */
            blit(src, 0, 0, sw, sh, &s_aa, 0, 0, w, h, VK_FILTER_LINEAR);
            src = &s_aa;
        }
    } else {
        src = rt_resolve(r);
        w = r->l.w;
        h = r->l.h;
    }
    if (!src || !host_vk_readback_buf(&s_back[b], (size_t)w * h * 4))
        return;
    copy_out(src, w, h, &s_back[b]);
    s_back_next = b ^ 1;
    memset(&s_pend, 0, sizeof s_pend);
    s_pend.pending = 1;
    s_pend.host = host;
    s_pend.buf = b;
    s_pend.w = w;
    s_pend.h = h;
    s_pend.l = r->l;
    s_pend.surf = *now;
    s_pend.serial = submit();
    if (host)
        r->shown_serial = r->serial;
    else
        r->dirty = 0;
}

/* The frame issued before, into *ready: 0 when there is none. */
static int collect(Nv2aPresentSurface *ready)
{
    HostVkBuf *b = &s_back[s_pend.buf];

    if (!s_pend.pending)
        return 0;
    s_pend.pending = 0;
    if (!host_vk_wait(s_pend.serial))
        return 0;
    host_vk_buf_invalidate(b);
    *ready = s_pend.surf;
    if (s_pend.host) {
        ready->host_px = b->map;
        ready->host_w = s_pend.w;
        ready->host_h = s_pend.h;
        ready->host_pitch = s_pend.w * 4;
        ready->host_format = NV2A_HOST_FORMAT_RGBX8888;
    } else if (!s_pend.dropped) {
        nv2a_rt_store(&s_pend.l, b->map, 0, guest(s_pend.l.va));
        snap_refresh(s_pend.l.va, nv2a_rt_len(&s_pend.l));
    }
    s_st.readbacks++;
    return 1;
}

/* Zero-copy (fb_gpu_frame.h): the window asks for the flip's picture, on this thread, before the flip is over. */
static int (*s_wanted)(void);
static struct {
    Rt *r;                              /* NULL: no flip under way */
    Nv2aPresentSurface surf;
} s_zc;
static XboxFbGpuFrame s_zc_frame;

static int zc_put(const XboxFbGpuFrame *f, int slot)
{
    uint32_t w, h, sw, sh;

    if (!s_zc.r || slot < 0 || slot >= HOST_VK_SHARE_SLOTS)
        return 0;
    rt_settle(s_zc.r);
    pass_end();
    shown_size(s_zc.r, &s_zc.surf, &w, &h, &sw, &sh);
    if (w != f->w || h != f->h || !host_vk_share_put(slot, &s_zc.r->img, sw, sh, w, h))
        return 0;
    s_st.submits++;
    s_st.shared++;
    return 1;
}

/* The window needs the pixels after all (frame generation, the video overlay): read back now. */
static const void *zc_pixels(const XboxFbGpuFrame *f, uint32_t *pitch, uint32_t *format)
{
    Nv2aPresentSurface got;

    if (!s_zc.r)
        return NULL;
    issue(s_zc.r, &s_zc.surf, 1);
    if (!collect(&got) || got.host_w != f->w || got.host_h != f->h)
        return NULL;
    *pitch = got.host_pitch;
    *format = got.host_format;
    return got.host_px;
}

/* Target r's picture goes to the window as an image both APIs see. 0 when the window cannot take one now. */
static int zc_present(Rt *r, const Nv2aPresentSurface *now, Nv2aPresentSurface *ready)
{
    static int said = -1;
    const char *no = NULL;
    uint32_t w, h, sw, sh;
    int on = s_wanted && host_vk_share_ok(&no);

    if (s_wanted && on != said) {
        said = on;
        fprintf(stderr, "  [GPUVK] frames reach the window %s%s\n", on ? "as images it draws, without a copy by the CPU"
                                                                         : "through the CPU: ", on ? "" : no);
    }
    if (!on || !s_wanted())
        return 0;
    shown_size(r, now, &w, &h, &sw, &sh);
    if (!w || !h)
        return 0;
    if (s_readback_present || s_readback_all)
        rt_readback(r);
    s_pend.pending = 0;                 /* a read-back under way is not shown */
    s_zc.r = r;
    s_zc.surf = *now;
    s_zc_frame.w = w;
    s_zc_frame.h = h;
    s_zc_frame.pixels = zc_pixels;
    s_zc_frame.put = zc_put;
    s_zc_frame.texture = host_vk_share_texture;
    s_zc_frame.drawn = host_vk_share_drawn;
    *ready = *now;
    ready->host_px = &s_zc_frame;
    ready->host_w = w;
    ready->host_h = h;
    ready->host_pitch = 0;
    ready->host_format = NV2A_HOST_FORMAT_GPU;
    r->shown_serial = r->serial;
    return 1;
}

int nv2a_vk_present_share(int (*wanted)(void))
{
    char why[160] = "";

    s_wanted = wanted && host_vk_share_window(why, sizeof why) ? wanted : NULL;
    if (wanted && !s_wanted)
        fprintf(stderr, "  [GPUVK] with Vulkan, frames reach the window through the CPU: %s\n", why);
    return s_wanted != NULL;
}

void nv2a_vk_present_window_lost(void) { host_vk_share_window_lost(); }

/* The flip's present (nv2a_backend_register_with_present), one frame behind unless told otherwise: the GPU then has a
 * whole frame's time to finish, and the CPU does not wait. A window gets the pixels straight, without a window they go
 * to guest memory. */
static int vk_present(const Nv2aPresentSurface *now, int sync, Nv2aPresentSurface *ready)
{
    Nv2aPresentSurface prev;
    int i, have, host = s_display_w != 0, fresh;
    Rt *r = NULL;

    *ready = *now;
    if (host_vk_dead())
        return 1;
    for (i = 0; i < MAX_RT; i++) {
        if (s_rt[i].img.img && s_rt[i].l.va == now->va)
            r = &s_rt[i];
        else if (s_readback_all && s_rt[i].img.img)
            rt_readback(&s_rt[i]);
    }
    if (s_pend.host && (!r || sync))
        s_pend.pending = 0;             /* a frame of guest memory comes between */
    have = collect(&prev);
    if (!r)
        return 1;                       /* not the GPU's: guest memory is current */
    rt_seed(r);
    rt_cpu_check(r, 0);
    if (!sync && zc_present(r, now, ready))
        return 1;
    if (sync || (!host && s_present_sync)) {
        rt_readback(r);
        return 1;
    }
    if (!host) {
        if (!r->dirty)
            return 1;                   /* guest memory has it */
        issue(r, now, 0);
        if (have)
            *ready = prev;
        return have;
    }
    if (s_readback_present || s_readback_all)
        rt_readback(r);
    fresh = r->serial != r->shown_serial;
    if (fresh)
        issue(r, now, 1);
    if (s_present_sync)
        have = collect(&prev);
    if (have) {
        *ready = prev;
        return 1;
    }
    /* Nothing new was drawn: the guest CPU may have written the frame, which is then in guest memory. */
    return !fresh && !r->dirty;
}

static void targets_drop(void)
{
    int i;

    for (i = 0; i < MAX_RT; i++) {
        s_rt[i].dirty = 0;
        if (s_rt[i].img.img)
            rt_free(&s_rt[i]);
    }
    for (i = 0; i < MAX_DEPTH; i++)
        if (s_depth[i].img.img)
            depth_free(&s_depth[i]);
    for (i = 0; i < MAX_SPARE; i++)
        spare_free(i);
    s_pend.pending = 0;
    s_zc.r = NULL;
}

static void (*s_after_flip)(void);
void nv2a_vk_set_after_flip(void (*f)(void)) { s_after_flip = f; }

/* The GPU's work of the submits that ended since the last flip, for the Benchmark. */
static void gpu_time(void)
{
    static uint64_t was;
    uint64_t now = host_vk_gpu_ns();

    if (now > was) {
        s_st.gpu_us += (uint32_t)((now - was) / 1000);
        host_tally(HOST_COUNT_GPU_NS, now - was);
    }
    if (now)
        host_tally(HOST_COUNT_GPU_FRAMES, 1);
    was = now;
}

static int memory_short(void);

static void vk_flip(void)
{
    s_zc.r = NULL;
    if (!host_vk_dead())
        (void)submit();                 /* the GPU starts on what is left */
    host_vk_maker_frame();
    gpu_time();
    s_frame++;
    s_st.frames++;
    if (s_verbose ? s_frame % 60 == 0 : s_frame % 600 == 0) {
        static HostVkMakerStats was;
        HostVkMakerStats p = host_vk_maker_stats();
        uint32_t up, kb, vn, vkb, vh, held, hkb;
        nv_vk_geom_stats(&vn, &vkb, &vh, &held, &hkb);
        nv_vk_tex_stats(&up, &kb);
        fprintf(stderr, "  [GPUVK] frame %u: %u batches (%u by the GPU's vertex programs, %u not drawn, %u waiting for their pipeline), %u triangles, %u clears, %u passes (%u more ahead of them), %u submits,"
                        " %u read-backs, %u seeds (%u skipped), %u CPU writes merged, %u resolves,"
                        " %u frames shown without a copy, %u textures sent (%u KB), %u targets sampled (%u copied), %u shadow maps,"
                        " %u shaders compiled (%u from disk), %u pipelines made (%u ahead), %u us waited, %u vertex ranges sent (%u KB, %u KB hashed;"
                        " %u held, %u KB), %u us of the GPU a frame\n",
                s_frame, s_st.draws, s_st.programs, s_st.left_out, s_st.later, s_st.tris, s_st.clears, s_st.passes, s_st.sides, s_st.submits,
                s_st.readbacks, s_st.seeds, s_st.seeds_skipped, s_st.merges, s_st.resolves, s_st.shared, up, kb, s_st.rt_direct,
                s_st.rt_copies, s_st.shadows, p.compiled - was.compiled, p.loaded - was.loaded,
                p.made - was.made, p.ahead - was.ahead, p.waited_us - was.waited_us, vn, vkb, vh, held, hkb, s_st.gpu_us / s_st.frames);
        memset(&s_st, 0, sizeof s_st);
        was = p;
    }
    if (host_vk_dead()) {
        void (*next)(void) = s_on_lost;
        fprintf(stderr, "  [GPUVK] the Vulkan device is lost: what only it held is gone\n");
        nv2a_vk_uninstall();
        if (next)
            next();
        return;
    }
    if (memory_short()) {
        void (*next)(void) = s_on_lost;
        nv2a_vk_uninstall();
        if (next)
            next();
        return;
    }
    if (s_after_flip)
        s_after_flip();             /* last: another back end may be the one registered now */
}

/* Save states (nv2a_backend.h). */
static void vk_state(int op)
{
    Nv2aPresentSurface done;
    int i;

    if (host_vk_dead())
        return;
    if (op == NV2A_BACKEND_STATE_FLUSH) {
        if (!s_pend.host)
            (void)collect(&done);
        for (i = 0; i < MAX_RT; i++)
            if (s_rt[i].img.img)
                rt_readback(&s_rt[i]);
    } else if (op == NV2A_BACKEND_STATE_DROP) {
        targets_drop();
        nv_vk_tex_drop();
        nv_vk_geom_drop();
        (void)submit();
    }
}

/* GPU memory ran out during the frame, so something of it was not drawn: every surface goes to guest memory, everything
 * is freed, and the next frames make again what they need. 1 when that no longer helps (TIGHT_TIMES within TIGHT_FRAMES
 * of each other): OpenGL is to go on, from guest memory. */
enum { TIGHT_TIMES = 4, TIGHT_FRAMES = 1800 };
static struct { uint32_t n, at; } s_tight;

static int memory_short(void)
{
    static long fake = -2;

    if (fake == -2) {               /* RECOMP_GPU_FAKE_RESET=<frame>,oom, as for OpenGL */
        const char *f = getenv("RECOMP_GPU_FAKE_RESET");
        fake = f && strstr(f, "oom") ? strtol(f, NULL, 10) : -1;
    }
    if (fake >= 0 && s_frame == (uint32_t)fake)
        host_vk_fail_memory(8);
    if (!host_vk_short())
        return 0;
    s_tight.n = s_tight.n && s_frame - s_tight.at < TIGHT_FRAMES ? s_tight.n + 1 : 1;
    s_tight.at = s_frame;
    fprintf(stderr, "  [GPUVK] out of GPU memory at frame %u: %s\n", s_frame,
            s_tight.n < TIGHT_TIMES ? "everything is freed and made again as needed" : "again, OpenGL goes on");
    vk_state(NV2A_BACKEND_STATE_FLUSH);
    vk_state(NV2A_BACKEND_STATE_DROP);
    host_vk_img_free(&s_aa);
    host_vk_settle();
    (void)host_vk_short();          /* the flush's own */
    return s_tight.n >= TIGHT_TIMES;
}

/* ---- start --------------------------------------------------------------- */

static Nv2aBackend s_backend = {
    vk_clear, vk_draw, vk_flip,
    NV2A_BACKEND_CAP_PIXEL | NV2A_BACKEND_CAP_CULL | NV2A_BACKEND_CAP_POINTS_LINES | NV2A_BACKEND_CAP_VOLUME
        | NV2A_BACKEND_CAP_PROGRAM | NV2A_BACKEND_CAP_FLAT_FIRST,
    vk_zpass_read, vk_zpass_end, vk_zpass_resolve, vk_draw_program, vk_zpass_flush,
    vk_state
};

static VkShaderModule shader(const uint32_t *code, size_t size)
{
    VkShaderModuleCreateInfo ci = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, NULL, 0, size, code };
    VkShaderModule m = VK_NULL_HANDLE;

    return vk.CreateShaderModule(vk.device, &ci, NULL, &m) == VK_SUCCESS ? m : VK_NULL_HANDLE;
}

static int objects_make(void)
{
    VkRenderPass pass[4] = { VK_NULL_HANDLE, render_pass(1, 0, 0, 0), render_pass(2, 0, 0, 0), render_pass(3, 0, 0, 0) };
    VkPushConstantRange pr = { VK_SHADER_STAGE_FRAGMENT_BIT, 0, 16 };
    VkPipelineLayoutCreateInfo li = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 0, NULL, 1, &pr };

    s_clear_vs = shader(spv_clear_vert, sizeof spv_clear_vert);
    s_clear_fs = shader(spv_clear_frag, sizeof spv_clear_frag);
    return s_clear_vs && s_clear_fs && pass[1] && pass[2] && pass[3]
        && vk.CreatePipelineLayout(vk.device, &li, NULL, &s_clear_layout) == VK_SUCCESS && nv_vk_pipe_start(pass);
}

int nv2a_vk_install(void (*on_lost)(void))
{
    char why[256] = "";
    const char *e;

    if (vk.device && !host_vk_dead()) {   /* it was resting */
        s_on_lost = on_lost;
        nv2a_backend_register_with_present(&s_backend, vk_present);
        return 1;
    }
    if (vk.device)
        nv2a_vk_uninstall();
    if (!host_vk_open("xbox: Vulkan", why, sizeof why)) {
        fprintf(stderr, "  [GPUVK] Vulkan cannot be used: %s\n", why);
        return 0;
    }
    if (!objects_make()) {
        fprintf(stderr, "  [GPUVK] Vulkan cannot be used: %s refuses the first shaders\n", vk.props.deviceName);
        nv2a_vk_uninstall();
        return 0;
    }
    nv_vk_tex_start();
    s_on_lost = on_lost;
    s_verbose = env_on("RECOMP_GPU_VERBOSE");
    s_cpu_writes = !(getenv("RECOMP_GPU_CPU_WRITES") && !env_on("RECOMP_GPU_CPU_WRITES"));
    s_rt_direct = !(getenv("RECOMP_GPU_RT_DIRECT") && !env_on("RECOMP_GPU_RT_DIRECT"));
    s_side.on = !(getenv("RECOMP_GPU_VK_SIDE") && !env_on("RECOMP_GPU_VK_SIDE"));
    host_vk_pre_pass_end(side_end);
    e = getenv("RECOMP_GPU_PRESENT");
    s_present_sync = e && strcmp(e, "sync") == 0;
#ifdef XBOXRECOMP_LSFG
    s_present_sync |= framegen_policy_force_present_sync();
#endif
    e = getenv("RECOMP_GPU_READBACK");
    s_readback_all = e && strcmp(e, "all") == 0;
    s_readback_present = e && strcmp(e, "present") == 0;
    fprintf(stderr, "  [GPUVK] Vulkan %u.%u on %s, driver %u.%u.%u, depth %s (experimental)\n",
            VK_VERSION_MAJOR(vk.props.apiVersion), VK_VERSION_MINOR(vk.props.apiVersion), vk.props.deviceName,
            VK_VERSION_MAJOR(vk.props.driverVersion), VK_VERSION_MINOR(vk.props.driverVersion),
            VK_VERSION_PATCH(vk.props.driverVersion),
            vk.depth_format == VK_FORMAT_D24_UNORM_S8_UINT ? "24 bits" : "32 bits");
    nv2a_gl_scale_from_env(&s_scale, "GPUVK", s_display_w, s_display_h, vk.props.limits.maxImageDimension2D);
    /* Without precise counts a device only says whether anything passed. */
    s_backend.caps &= ~NV2A_BACKEND_CAP_ZPASS_ANY;
    if (!vk.on.occlusionQueryPrecise)
        s_backend.caps |= NV2A_BACKEND_CAP_ZPASS_ANY;
    /* RECOMP_GPU_VBO=0: every program's vertices gathered by the executor. */
    s_backend.caps &= ~NV2A_BACKEND_CAP_RAW_VERTEX;
    if (!(getenv("RECOMP_GPU_VBO") && !env_on("RECOMP_GPU_VBO")))
        s_backend.caps |= NV2A_BACKEND_CAP_RAW_VERTEX;
    nv2a_backend_register_with_present(&s_backend, vk_present);
    return 1;
}

void nv2a_vk_uninstall(void)
{
    int i, j, k, l;

    nv2a_backend_register(NULL);
    if (vk.device) {
        vk.DeviceWaitIdle(vk.device);
        targets_drop();
        nv_vk_tex_drop();
        nv_vk_geom_drop();
        nv_vk_pipe_stop();
        for (i = 0; i < MAX_FB; i++)
            if (s_fb[i].fb)
                vk.DestroyFramebuffer(vk.device, s_fb[i].fb, NULL);
        host_vk_buf_free(&s_read);
        host_vk_buf_free(&s_back[0]);
        host_vk_buf_free(&s_back[1]);
        host_vk_img_free(&s_aa);
        for (i = 0; i < 4; i++) {
            for (j = 0; j < 16; j++)
                if (s_clear_pipe[i][j])
                    vk.DestroyPipeline(vk.device, s_clear_pipe[i][j], NULL);
            for (j = 0; j < 3; j++)
                for (k = 0; k < 3; k++)
                    for (l = 0; l < 3; l++)
                        if (s_rp[i][j][k][l])
                            vk.DestroyRenderPass(vk.device, s_rp[i][j][k][l], NULL);
        }
        if (s_vis.pool) vk.DestroyQueryPool(vk.device, s_vis.pool, NULL);
        if (s_clear_layout) vk.DestroyPipelineLayout(vk.device, s_clear_layout, NULL);
        if (s_clear_vs) vk.DestroyShaderModule(vk.device, s_clear_vs, NULL);
        if (s_clear_fs) vk.DestroyShaderModule(vk.device, s_clear_fs, NULL);
    }
    memset(&s_vis, 0, sizeof s_vis);
    memset(s_fb, 0, sizeof s_fb);
    memset(s_rp, 0, sizeof s_rp);
    memset(s_clear_pipe, 0, sizeof s_clear_pipe);
    memset(&s_pass, 0, sizeof s_pass);
    memset(s_ons, 0, sizeof s_ons);
    memset(&s_st, 0, sizeof s_st);
    memset(&s_tight, 0, sizeof s_tight);
    s_clear_layout = VK_NULL_HANDLE;
    s_clear_vs = s_clear_fs = VK_NULL_HANDLE;
    s_back_next = 0;
    s_frame = 0;
    free(s_scratch);
    s_scratch = NULL;
    s_scratch_cap = 0;
    host_vk_close();
}

void nv2a_vk_rest(void)
{
    vk_state(NV2A_BACKEND_STATE_FLUSH);
    vk_state(NV2A_BACKEND_STATE_DROP);
    host_shader_progress_reset();
}

void nv2a_vk_set_display_size(uint32_t w, uint32_t h)
{
    s_display_w = w;
    s_display_h = h;
}
