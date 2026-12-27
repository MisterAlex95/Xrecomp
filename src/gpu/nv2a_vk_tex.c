/* See nv2a_vk_tex.h. */
#include "nv2a_vk_tex.h"
#include "nv2a_rt.h"
#include "nv2a_tex_watch.h"
#include "platform/host_hash.h"
#include "d3d/d3d8_swizzle.h"
#include "platform/host_measure.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

ptrdiff_t xbox_GetMemoryOffset(void);

struct NvVkTex {
    uint32_t offset, color, width, height, pitch, palette, cube, levels, depth;    /* key; depth: 0 for one slice */
    uint32_t bytes;                     /* 0: a free entry */
    uint64_t hash;
    HostVkImg img;
    uint32_t checked, used;             /* frames of the last hash and of the last use */
    uint32_t changed, serial;           /* frame its bytes last changed; the targets' last write when it went up */
    int changes;                        /* they changed after the entry was made */
    int failed;                         /* a format nobody decodes: no texture until its bytes change */
    uint64_t cmd;                       /* the last command buffer that samples it */
    int next;                           /* in its bucket, -1 the last */
    Nv2aTexWatch watch;
};

#define MAX_TEX 2048
#define BUCKETS 1024                    /* power of two */
#define MAX_SAMPLERS 512
#define MAX_LEVELS 13
static NvVkTex s_tex[MAX_TEX];
static int s_bucket[BUCKETS], s_ntex, s_started;
static const NvVkTex *s_bound[4];       /* what each unit sampled last */
static HostVkImg s_white;
static int s_bilinear, s_mips, s_recheck_frame, s_recheck_full;
static uint32_t s_uploads, s_kb;

typedef struct {
    uint32_t linear, mip, cmp;          /* mip: 0 level 0 only, 1 nearest, 2 between two; cmp: 1 + a VkCompareOp */
    uint32_t wrap[3];
    uint32_t border;
    float lo, hi;
} SamplerKey;
static struct { SamplerKey k; VkSampler s; } s_samp[MAX_SAMPLERS];
static int s_nsamp;
static VkSampler s_none;                /* one of them: nv_vk_sampler_none's */

static const uint8_t *guest(uint32_t va)
{
    return (const uint8_t *)xbox_GetMemoryOffset() + va;
}

static int env_is(const char *name, int absent)
{
    const char *e = getenv(name);
    return e && *e ? strcmp(e, "0") != 0 : absent;
}

void nv_vk_tex_start(void)
{
    const char *a = getenv("RECOMP_TEX_ANISO"), *r = getenv("RECOMP_GPU_TEX_RECHECK");
    int i;

    s_bilinear = env_is("RECOMP_TEX_BILINEAR", 0) || (a && (strcmp(a, "8") == 0 || strcmp(a, "16") == 0));
    s_mips = env_is("RECOMP_GPU_MIPS", 1);
    s_recheck_frame = r && strcmp(r, "frame") == 0;
    s_recheck_full = r && strcmp(r, "full") == 0;
    for (i = 0; i < BUCKETS; i++)
        s_bucket[i] = -1;
    s_started = 1;
}

static uint32_t bucket(const Nv2aTexture *t, uint32_t cube)
{
    uint32_t h = (t->offset >> 7) ^ (t->offset >> 19) ^ t->color * 0x9E37u ^ t->width * 31u ^ t->height * 131u ^ cube;
    return h & (BUCKETS - 1);
}

static void entry_free(int i)
{
    NvVkTex *e = &s_tex[i];
    Nv2aTexture k;
    int *at;

    memset(&k, 0, sizeof k);
    k.offset = e->offset;
    k.color = e->color;
    k.width = e->width;
    k.height = e->height;
    for (at = &s_bucket[bucket(&k, e->cube)]; *at >= 0; at = &s_tex[*at].next)
        if (*at == i) {
            *at = e->next;
            break;
        }
    host_vk_img_free(&e->img);
    memset(e, 0, sizeof *e);
    s_ntex--;
}

/* A free entry. The ones not sampled for a second go first when the table is nearly full, then those this frame and
 * the last did not use. */
static NvVkTex *entry_new(uint32_t frame)
{
    static const uint32_t age[2] = { 60, 2 };
    int i, pass;

    for (pass = 0; pass < 2 && s_ntex >= MAX_TEX - 1 - pass * MAX_TEX / 8; pass++)
        for (i = 0; i < MAX_TEX; i++)
            if (s_tex[i].bytes && frame - s_tex[i].used >= age[pass])
                entry_free(i);
    for (i = 0; i < MAX_TEX; i++)
        if (!s_tex[i].bytes)
            return &s_tex[i];
    return NULL;                        /* two thousand textures in two frames */
}

static uint64_t tex_hash(const Nv2aTexture *t, uint32_t bytes)
{
    uint64_t h = host_hash4(guest(t->offset), bytes);

    host_tally(HOST_COUNT_HASHED_BYTES, bytes);
    if (t->color == 0x0B && t->palette)          /* the palette is content too */
        h ^= host_hash4(guest(t->palette), 1024) * 31u;
    return h;
}

/* This frame's look at a texture long unchanged (nv2a_tex_watch.h): 1 when it still is. */
static int watched(NvVkTex *e, uint32_t frame)
{
    if (s_recheck_full || e->bytes < NV2A_TEX_WATCH_BYTES || e->palette || frame - e->changed < NV2A_TEX_WATCH_AFTER)
        return 0;
    if (!e->watch.on) {
        nv2a_tex_watch_start(&e->watch, guest(e->offset), e->bytes);
        return 0;
    }
    host_tally(HOST_COUNT_HASHED_BYTES, e->bytes / NV2A_TEX_WATCH_PARTS);
    return nv2a_tex_watch_same(&e->watch, guest(e->offset), e->bytes);
}

/* The levels of one face (or of a volume): as many as RECOMP_GPU_MIPS allows and the texture has. */
static uint32_t levels_of(const Nv2aTexture *t, Nv2aTexture lv[MAX_LEVELS])
{
    uint32_t want = s_mips && t->levels > 1 ? t->levels : 1, n;

    for (n = 0; n < want && n < MAX_LEVELS; n++) {
        if (!nv2a_backend_texture_level(t, n, &lv[n])) {
            if (n)
                break;
            lv[0] = *t;                 /* a struct made by hand: level 0 as it is */
        }
        lv[n].cube = 0;
        if (lv[n].width == 1 && lv[n].height == 1 && lv[n].depth <= 1)
            return n + 1;
    }
    return n;
}

static size_t level_bytes(const Nv2aTexture *t, uint32_t block)
{
    size_t slices = t->depth > 1 ? t->depth : 1;

    return block ? (size_t)((t->width + 3) / 4) * ((t->height + 3) / 4) * block
                 : (size_t)t->width * t->height * slices * 4;
}

/* Guest memory into the entry's image, by the command buffer that runs before the open one: a render pass that is open
 * stays so. An image that command buffer samples already is left to it, and the entry gets another. */
static int upload(NvVkTex *e, const Nv2aTexture *t)
{
    static Nv2aTexture lv[6][MAX_LEVELS];
    VkBufferImageCopy cp[6 * MAX_LEVELS];
    uint32_t block = vk.on.textureCompressionBC && !e->depth ? d3d8_format_dxt_block_bytes(t->color) : 0;
    uint32_t faces = e->cube ? 6 : 1, f, l, n = 0, nlev = MAX_LEVELS;
    VkFormat fmt = !block ? VK_FORMAT_B8G8R8A8_UNORM : t->color == 0x0C ? VK_FORMAT_BC1_RGBA_UNORM_BLOCK
                 : t->color == 0x0E ? VK_FORMAT_BC2_UNORM_BLOCK : VK_FORMAT_BC3_UNORM_BLOCK;
    size_t total = 0, at = 0;
    VkBuffer buf;
    VkDeviceSize off;
    uint8_t *p;

    if (e->cube && t->width != t->height)
        return 0;
    if (e->depth && t->depth > vk.props.limits.maxImageDimension3D)
        return 0;
    for (f = 0; f < faces; f++) {
        Nv2aTexture one = *t;
        one.cube = 0;
        one.offset += f * (e->bytes / 6);
        l = levels_of(&one, lv[f]);
        if (l < nlev)
            nlev = l;
    }
    for (f = 0; f < faces; f++)
        for (l = 0; l < nlev; l++)
            total += (level_bytes(&lv[f][l], block) + 15) & ~(size_t)15;
    if (!nlev || !(p = (uint8_t *)host_vk_staging(total, &buf, &off)))
        return 0;
    for (f = 0; f < faces; f++)
        for (l = 0; l < nlev; l++) {
            const Nv2aTexture *o = &lv[f][l];
            size_t size = level_bytes(o, block);
            VkBufferImageCopy c = { off + at, 0, 0, { VK_IMAGE_ASPECT_COLOR_BIT, l, f, 1 }, { 0, 0, 0 },
                                    { o->width, o->height, o->depth > 1 ? o->depth : 1 } };
            if (block)
                memcpy(p + at, guest(o->offset), size);
            else if (!nv2a_backend_decode_texture(o, (uint32_t *)(void *)(p + at)))
                return 0;               /* 0xAARRGGBB words are B, G, R, A bytes */
            cp[n++] = c;
            at += (size + 15) & ~(size_t)15;
        }
    if (e->img.img && (e->cmd == host_vk_now() || e->img.levels != nlev || e->img.format != fmt))
        host_vk_img_free(&e->img);
    if (!e->img.img && !host_vk_tex_make(&e->img, t->width, t->height, e->depth, e->cube != 0, nlev, fmt))
        return 0;
    host_vk_img_pre(&e->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    vk.CmdCopyBufferToImage(host_vk_pre(), buf, e->img.img, e->img.layout, n, cp);
    host_vk_img_pre(&e->img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    s_uploads++;
    s_kb += (uint32_t)(total >> 10);
    host_tally(HOST_COUNT_SENT_BYTES, total);
    return 1;
}

/* The entry for t with its bytes up to date, or NULL (nv2a_gl.c's tex_get). */
static NvVkTex *entry_get(const Nv2aTexture *t, uint32_t cube, int unit, uint32_t frame)
{
    uint32_t slot = bucket(t, cube), depth = t->depth > 1 ? t->depth : 0, bytes, serial = 0;
    uint32_t pitch = nv2a_tex_key_pitch(t), palette = nv2a_tex_key_palette(t);
    Nv2aTexture q = *t;
    NvVkTex *e = NULL;
    uint64_t h;
    int i, ov;

    if (!t->width || !t->height || t->width > 4096 || t->height > 4096)
        return NULL;
    for (i = s_bucket[slot]; i >= 0; i = s_tex[i].next) {
        NvVkTex *c = &s_tex[i];
        if (c->offset == t->offset && c->color == t->color && c->width == t->width && c->height == t->height
            && c->pitch == pitch && c->palette == palette && c->cube == cube && c->levels == t->levels
            && c->depth == depth) {
            e = c;
            break;
        }
    }
    if (e) {
        e->used = frame;
        ov = nv_vk_gpu_overlap(t->offset, e->bytes, &serial);
        if (ov == 2 || (ov == 1 && serial <= e->serial))
            return e;                   /* depth the GPU keeps, or a target nobody drew into since */
        if (ov == 1) {
            if (cube && !e->failed && e->img.img && t->levels <= 1
                && nv_vk_copy_faces(&e->img, t, e->bytes / 6, e->serial)) {
                e->serial = nv_vk_write_serial();
                return e;
            }
            nv_vk_readback_overlapping(t->offset, e->bytes);
            e->serial = nv_vk_write_serial();
            e->checked = frame;
            e->failed = !upload(e, t);
            return e;
        }
        /* Hashed once a frame; again in the frame only when the unit sampled something else in between and the
         * texture changed lately, or is new and may still be filling. */
        if (e->checked == frame
            && (s_recheck_frame || s_bound[unit] == e
                || (!(e->changes && frame - e->changed < 60) && e->changed != frame)))
            return e;
        nv_vk_readback_overlapping(t->offset, e->bytes);
        e->checked = frame;
        if (watched(e, frame))
            return e;
        h = tex_hash(t, e->bytes);
        if (h == e->hash)
            return e;
        e->hash = h;
        e->watch.on = 0;
        e->changed = frame;
        e->changes = 1;
        e->serial = nv_vk_write_serial();
        e->failed = !upload(e, t);
        return e;
    }
    q.cube = cube;
    bytes = nv2a_backend_texture_bytes(&q);
    if (!bytes || !(e = entry_new(frame)))
        return NULL;
    memset(e, 0, sizeof *e);
    e->offset = t->offset;
    e->color = t->color;
    e->width = t->width;
    e->height = t->height;
    e->pitch = pitch;
    e->palette = palette;
    e->cube = cube;
    e->levels = t->levels;
    e->depth = depth;
    e->bytes = bytes;
    e->next = s_bucket[slot];
    s_bucket[slot] = (int)(e - s_tex);
    s_ntex++;
    nv_vk_readback_overlapping(t->offset, bytes);
    e->hash = nv_vk_gpu_overlap(t->offset, bytes, &serial) ? 0 : tex_hash(t, bytes);
    e->used = e->checked = e->changed = frame;
    e->serial = nv_vk_write_serial();
    e->failed = !upload(e, t);
    return e;
}

int nv_vk_tex_get(const Nv2aTexture *t, uint32_t cube, int unit, uint32_t frame, VkImageView *view, uint32_t *levels)
{
    NvVkTex *e = entry_get(t, cube, unit, frame);

    if (!e || e->failed || !e->img.img)
        return 0;
    s_bound[unit] = e;
    e->cmd = host_vk_now();
    *view = e->img.view;
    *levels = e->img.levels;
    return 1;
}

void nv_vk_tex_unbound(int unit)
{
    s_bound[unit] = NULL;
}

/* ---- samplers ------------------------------------------------------------ */

static uint32_t wrap(uint32_t a, uint32_t border)
{
    switch (a) {
    case 1:  return VK_SAMPLER_ADDRESS_MODE_REPEAT;
    case 2:  return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
    case 4:  return border ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    default: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    }
}

VkSampler nv_vk_sampler(const Nv2aTexture *t, uint32_t shade, uint32_t levels, int compare)
{
    /* The NV2A compares "stored depth <func> r/q", Vulkan "r <func> stored depth": the operands swap. */
    static const uint8_t swapped[8] = { VK_COMPARE_OP_NEVER, VK_COMPARE_OP_GREATER, VK_COMPARE_OP_EQUAL,
        VK_COMPARE_OP_GREATER_OR_EQUAL, VK_COMPARE_OP_LESS, VK_COMPARE_OP_NOT_EQUAL, VK_COMPARE_OP_LESS_OR_EQUAL,
        VK_COMPARE_OP_ALWAYS };
    uint32_t mag = t->filter >> 24 & 0xF, min = t->filter >> 16 & 0xFF;
    VkSamplerCustomBorderColorCreateInfoEXT bc = { VK_STRUCTURE_TYPE_SAMPLER_CUSTOM_BORDER_COLOR_CREATE_INFO_EXT, NULL,
                                                   { { 0 } }, VK_FORMAT_UNDEFINED };
    VkSamplerCreateInfo ci;
    SamplerKey k;
    int i;

    /* As the CPU rasteriser filters: the title's choice through the combiners, else the nearest texel. */
    memset(&k, 0, sizeof k);
    k.linear = s_bilinear || (shade == NV2A_SHADE_COMBINERS && (mag == 2 || min == 2 || min == 4 || min == 6));
    if (compare >= 0) {
        k.cmp = 1u + swapped[compare & 7];
        k.linear &= (uint32_t)vk.depth_linear;
    }
    k.wrap[0] = wrap(t->addr_u, t->border_color);
    k.wrap[1] = wrap(t->addr_v, t->border_color);
    k.wrap[2] = t->depth > 1 ? wrap(t->addr_p, 0) : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (k.wrap[0] == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER || k.wrap[1] == VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER)
        k.border = t->border;
    if (levels > 1 && min >= 3 && min <= 6) {
        k.mip = min <= 4 ? 1 : 2;       /* BOX/TENT_NEARESTLOD, BOX/TENT_TENT_LOD */
        k.lo = (float)(t->control0 >> 18 & 0xFFF) / 256.0f;
        k.hi = (float)(t->control0 >> 6 & 0xFFF) / 256.0f;
        if (k.hi < k.lo)
            k.hi = k.lo;
    }
    for (i = 0; i < s_nsamp; i++)
        if (memcmp(&s_samp[i].k, &k, sizeof k) == 0)
            return s_samp[i].s;
    if (s_nsamp == MAX_SAMPLERS) {
        while (s_nsamp)
            host_vk_sampler_free(s_samp[--s_nsamp].s);
        s_none = VK_NULL_HANDLE;
    }
    memset(&ci, 0, sizeof ci);
    ci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    ci.magFilter = ci.minFilter = k.linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    ci.mipmapMode = k.mip == 2 ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    ci.addressModeU = (VkSamplerAddressMode)k.wrap[0];
    ci.addressModeV = (VkSamplerAddressMode)k.wrap[1];
    ci.addressModeW = (VkSamplerAddressMode)k.wrap[2];
    ci.compareEnable = k.cmp != 0;
    ci.compareOp = k.cmp ? (VkCompareOp)(k.cmp - 1) : VK_COMPARE_OP_ALWAYS;
    ci.minLod = k.lo;
    ci.maxLod = k.hi;                   /* 0 without mip levels */
    ci.borderColor = VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
    if (k.border == 0xFF000000u) {
        ci.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK;
    } else if (k.border == 0xFFFFFFFFu) {
        ci.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
    } else if (k.border && vk.border) {
        ci.borderColor = VK_BORDER_COLOR_FLOAT_CUSTOM_EXT;
        for (i = 0; i < 4; i++)
            bc.customBorderColor.float32[i] = (float)(k.border >> (i == 3 ? 24 : 16 - i * 8) & 0xFF) / 255.0f;
        ci.pNext = &bc;
    } else if (k.border >> 24 >= 0x80) {        /* the nearest of the three */
        ci.borderColor = (k.border >> 16 & 0xFF) + (k.border >> 8 & 0xFF) + (k.border & 0xFF) >= 383
                       ? VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE : VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK;
    }
    if (vk.CreateSampler(vk.device, &ci, NULL, &s_samp[s_nsamp].s) != VK_SUCCESS)
        return VK_NULL_HANDLE;
    s_samp[s_nsamp].k = k;
    return s_samp[s_nsamp++].s;
}

VkSampler nv_vk_sampler_none(void)
{
    static const Nv2aTexture none;

    if (!s_none)
        s_none = nv_vk_sampler(&none, NV2A_SHADE_REPLACE, 1, -1);
    return s_none;
}

VkImageView nv_vk_tex_white(void)
{
    VkClearColorValue v = { { 1.0f, 1.0f, 1.0f, 1.0f } };
    VkImageSubresourceRange all = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };

    if (!s_white.img) {
        if (!host_vk_tex_make(&s_white, 1, 1, 0, 0, 1, VK_FORMAT_B8G8R8A8_UNORM))
            return VK_NULL_HANDLE;
        host_vk_img_pre(&s_white, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        vk.CmdClearColorImage(host_vk_pre(), s_white.img, s_white.layout, &v, 1, &all);
        host_vk_img_pre(&s_white, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
    return s_white.view;
}

void nv_vk_tex_drop(void)
{
    int i;

    if (!s_started)
        return;
    for (i = 0; i < MAX_TEX; i++)
        if (s_tex[i].bytes)
            entry_free(i);
    while (s_nsamp)
        host_vk_sampler_free(s_samp[--s_nsamp].s);
    s_none = VK_NULL_HANDLE;
    host_vk_img_free(&s_white);
    memset(s_bound, 0, sizeof s_bound);
}

void nv_vk_tex_stats(uint32_t *uploads, uint32_t *kb)
{
    *uploads = s_uploads;
    *kb = s_kb;
    s_uploads = s_kb = 0;
}
