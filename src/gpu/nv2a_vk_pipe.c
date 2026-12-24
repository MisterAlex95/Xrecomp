/* See nv2a_vk_pipe.h. */
#include "nv2a_vk_pipe.h"
#include "nv2a_vk_glsl.h"
#include "nv2a_vk_spv.h"
#include "nv2a_hash.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

VkPipelineLayout nv_vk_layout;
VkDescriptorSetLayout nv_vk_set_layout[3];

#define MAX_SHADERS 2048                /* powers of two */
#define MAX_PIPES 4096
#define MAX_VSH 512
#define TEXT_CAP (128u << 10)

typedef struct {
    int used;
    Nv2aGlShaderKey key;
    VkShaderModule fs;                  /* null: it does not compile */
} Shader;
static Shader *s_shader;
static uint32_t s_nshader;

/* Everything a pipeline is made of, what does not apply at zero. */
/* Vertex shaders made from programs. */
typedef struct {
    uint64_t hash;                      /* 0: empty */
    uint32_t count;
    uint64_t formats;
    Nv2aGlVshInfo info;
    VkShaderModule vs;                  /* null: it cannot be made */
} Vsh;
static Vsh *s_vsh;
static uint32_t s_nvsh;

typedef struct {
    uint32_t shader;                    /* index in s_shader */
    NvVkInputs in;                      /* in.vsh 0: vertices the CPU transformed */
    uint32_t kind, prim;
    uint32_t blend, src, dst, eq, mask;
    uint32_t depth, depth_write, depth_func;
    uint32_t stencil, st_func, st_fail, st_zfail, st_zpass;
    uint32_t cull, front, bias;
} PipeKey;
static struct { int used; PipeKey k; VkPipeline p; } *s_pipe;
static uint32_t s_npipe;
static VkShaderModule s_vs;
static char *s_text;
static int s_cull;
static uint32_t s_st_shaders, s_st_pipes, s_st_us;

static uint32_t now_us(void)
{
    struct timespec t;

    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec * 1000000ll + t.tv_nsec / 1000);
}

static VkShaderModule module(const uint32_t *code, size_t bytes)
{
    VkShaderModuleCreateInfo ci = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, NULL, 0, bytes, code };
    VkShaderModule m = VK_NULL_HANDLE;

    return vk.CreateShaderModule(vk.device, &ci, NULL, &m) == VK_SUCCESS ? m : VK_NULL_HANDLE;
}

int nv_vk_pipe_start(void)
{
    VkDescriptorSetLayoutBinding tex[4];
    VkDescriptorSetLayoutBinding ub = { 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1,
                                        VK_SHADER_STAGE_FRAGMENT_BIT, NULL };
    VkDescriptorSetLayoutCreateInfo di = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, 4, tex };
    VkPushConstantRange pr = { VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(NvVkPush) };
    VkPipelineLayoutCreateInfo li = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 3, nv_vk_set_layout,
                                      1, &pr };
    const char *e = getenv("RECOMP_GPU_CULL");
    uint32_t i;

    s_cull = !(e && strcmp(e, "0") == 0);
    for (i = 0; i < 4; i++) {
        tex[i] = ub;
        tex[i].binding = i;
        tex[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    }
    if (vk.CreateDescriptorSetLayout(vk.device, &di, NULL, &nv_vk_set_layout[0]) != VK_SUCCESS)
        return 0;
    di.bindingCount = 1;
    di.pBindings = &ub;
    if (vk.CreateDescriptorSetLayout(vk.device, &di, NULL, &nv_vk_set_layout[1]) != VK_SUCCESS)
        return 0;
    ub.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
    if (vk.CreateDescriptorSetLayout(vk.device, &di, NULL, &nv_vk_set_layout[2]) != VK_SUCCESS
        || vk.CreatePipelineLayout(vk.device, &li, NULL, &nv_vk_layout) != VK_SUCCESS)
        return 0;
    s_vs = module(spv_tri_vert, sizeof spv_tri_vert);
    s_shader = (Shader *)calloc(MAX_SHADERS, sizeof *s_shader);
    s_vsh = (Vsh *)calloc(MAX_VSH, sizeof *s_vsh);
    s_pipe = calloc(MAX_PIPES, sizeof *s_pipe);
    s_text = (char *)malloc(TEXT_CAP);
    return s_vs && s_shader && s_vsh && s_pipe && s_text;
}

/* A full table starts over: what the GPU still uses is freed once it is done. */
static void pipes_drop(void)
{
    uint32_t i;

    for (i = 0; s_pipe && i < MAX_PIPES; i++)
        if (s_pipe[i].p)
            nv_vk_pipeline_free(s_pipe[i].p);
    if (s_pipe)
        memset(s_pipe, 0, MAX_PIPES * sizeof *s_pipe);
    s_npipe = 0;
}

static void shaders_drop(void)
{
    uint32_t i;

    pipes_drop();                       /* they go by the shader's place */
    for (i = 0; s_shader && i < MAX_SHADERS; i++)
        if (s_shader[i].fs)
            vk.DestroyShaderModule(vk.device, s_shader[i].fs, NULL);    /* a pipeline does not need it any more */
    if (s_shader)
        memset(s_shader, 0, MAX_SHADERS * sizeof *s_shader);
    s_nshader = 0;
}

static void vsh_drop(void)
{
    uint32_t i;

    pipes_drop();
    for (i = 0; s_vsh && i < MAX_VSH; i++)
        if (s_vsh[i].vs)
            vk.DestroyShaderModule(vk.device, s_vsh[i].vs, NULL);
    if (s_vsh)
        memset(s_vsh, 0, MAX_VSH * sizeof *s_vsh);
    s_nvsh = 0;
}

void nv_vk_pipe_stop(void)
{
    int i;

    shaders_drop();
    vsh_drop();
    if (s_vs) vk.DestroyShaderModule(vk.device, s_vs, NULL);
    if (nv_vk_layout) vk.DestroyPipelineLayout(vk.device, nv_vk_layout, NULL);
    for (i = 0; i < 3; i++) {
        if (nv_vk_set_layout[i]) vk.DestroyDescriptorSetLayout(vk.device, nv_vk_set_layout[i], NULL);
        nv_vk_set_layout[i] = VK_NULL_HANDLE;
    }
    s_vs = VK_NULL_HANDLE;
    nv_vk_layout = VK_NULL_HANDLE;
    free(s_shader);
    free(s_vsh);
    free(s_pipe);
    free(s_text);
    s_shader = NULL;
    s_vsh = NULL;
    s_pipe = NULL;
    s_text = NULL;
}

static int shader_get(const Nv2aGlShaderKey *key)
{
    uint32_t at = (uint32_t)nv2a_gl_shader_key_hash(key) & (MAX_SHADERS - 1), t0;
    char log[1024] = "too long";
    uint32_t *code = NULL;
    size_t bytes = 0;

    for (; s_shader[at].used; at = (at + 1) & (MAX_SHADERS - 1))
        if (memcmp(&s_shader[at].key, key, sizeof *key) == 0)
            return (int)at;
    if (s_nshader >= MAX_SHADERS * 3 / 4) {
        shaders_drop();
        return shader_get(key);
    }
    t0 = now_us();
    s_shader[at].used = 1;
    s_shader[at].key = *key;
    s_nshader++;
    if (nv2a_vk_fragment_text(key, s_text, TEXT_CAP))
        code = nv2a_vk_glsl(s_text, 1, &bytes, log, sizeof log);
    if (code)
        s_shader[at].fs = module(code, bytes);
    if (!s_shader[at].fs)
        fprintf(stderr, "  [GPUVK] a shader does not compile, its batches are left out: %s\n",
                code ? "the driver refuses it" : log);
    free(code);
    s_st_shaders++;
    s_st_us += now_us() - t0;
    return (int)at;
}

uint32_t nv_vk_vsh(const Nv2aProgramBatch *pb, uint64_t formats, Nv2aGlVshInfo *info)
{
    uint64_t h = (pb->hash ^ (formats * 0xC2B2AE3D27D4EB4Full)) | 1;
    uint32_t at = (uint32_t)(h ^ h >> 32) & (MAX_VSH - 1), t0;
    char log[1024] = "too long, or without an end";
    uint32_t *code = NULL;
    size_t bytes = 0;
    Vsh *v;

    for (; s_vsh[at].hash; at = (at + 1) & (MAX_VSH - 1))
        if (s_vsh[at].hash == h && s_vsh[at].count == pb->ins_count && s_vsh[at].formats == formats) {
            *info = s_vsh[at].info;
            return s_vsh[at].vs ? at + 1 : 0;
        }
    if (s_nvsh >= MAX_VSH * 3 / 4) {
        vsh_drop();
        return nv_vk_vsh(pb, formats, info);
    }
    t0 = now_us();
    v = &s_vsh[at];
    v->hash = h;
    v->count = pb->ins_count;
    v->formats = formats;
    s_nvsh++;
    if (pb->ffp ? nv2a_gl_vsh_ffp_body(pb->ffp, NV2A_GL_VSH_VULKAN, formats, s_text, TEXT_CAP, &v->info)
                : nv2a_gl_vsh_body_fmt(pb->ins, pb->ins_count, NV2A_GL_VSH_VULKAN, formats, s_text, TEXT_CAP, &v->info))
        code = nv2a_vk_glsl(s_text, 0, &bytes, log, sizeof log);
    if (code)
        v->vs = module(code, bytes);
    if (!v->vs)
        fprintf(stderr, "  [GPUVK] a vertex program does not compile, the CPU runs it: %s\n",
                code ? "the driver refuses it" : log);
    free(code);
    s_st_shaders++;
    s_st_us += now_us() - t0;
    *info = v->info;
    return v->vs ? at + 1 : 0;
}

/* ---- render state (nv2a_gl.c's apply_state) ------------------------------ */

static uint32_t blend_factor(uint32_t f, int src)
{
    switch (f) {
    case 0x0000: return VK_BLEND_FACTOR_ZERO;
    case 0x0300: return VK_BLEND_FACTOR_SRC_COLOR;
    case 0x0301: return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
    case 0x0302: return VK_BLEND_FACTOR_SRC_ALPHA;
    case 0x0303: return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    case 0x0304: return VK_BLEND_FACTOR_DST_ALPHA;
    case 0x0305: return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
    case 0x0306: return VK_BLEND_FACTOR_DST_COLOR;
    case 0x0307: return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
    case 0x0308: return src ? VK_BLEND_FACTOR_SRC_ALPHA_SATURATE : VK_BLEND_FACTOR_ONE;
    case 0x8001: return VK_BLEND_FACTOR_CONSTANT_COLOR;
    case 0x8002: return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR;
    case 0x8003: return VK_BLEND_FACTOR_CONSTANT_ALPHA;
    case 0x8004: return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA;
    default:     return VK_BLEND_FACTOR_ONE;
    }
}

static uint32_t blend_op(uint32_t eq)
{
    switch (eq) {
    case 0x8007: return VK_BLEND_OP_MIN;
    case 0x8008: return VK_BLEND_OP_MAX;
    case 0x800A: return VK_BLEND_OP_SUBTRACT;
    case 0x800B: return VK_BLEND_OP_REVERSE_SUBTRACT;
    default:     return VK_BLEND_OP_ADD;
    }
}

/* Both count from NEVER in the same order. */
static uint32_t compare(uint32_t f)
{
    return f >= 0x200 && f <= 0x207 ? f - 0x200 : VK_COMPARE_OP_ALWAYS;
}

static uint32_t stencil_op(uint32_t op)
{
    switch (op) {
    case 0:      return VK_STENCIL_OP_ZERO;
    case 0x1E01: return VK_STENCIL_OP_REPLACE;
    case 0x1E02: return VK_STENCIL_OP_INCREMENT_AND_CLAMP;
    case 0x1E03: return VK_STENCIL_OP_DECREMENT_AND_CLAMP;
    case 0x150A: return VK_STENCIL_OP_INVERT;
    case 0x8507: return VK_STENCIL_OP_INCREMENT_AND_WRAP;
    case 0x8508: return VK_STENCIL_OP_DECREMENT_AND_WRAP;
    default:     return VK_STENCIL_OP_KEEP;
    }
}

static void key_of(PipeKey *k, uint32_t shade, const Nv2aRenderState *rs, uint32_t prim, uint32_t bpp, int kind)
{
    uint32_t cm = rs->color_mask;

    memset(k, 0, sizeof *k);
    k->kind = (uint32_t)kind;
    k->prim = prim;
    if (kind & NV_VK_COLOR) {
        /* A 16-bit surface has no alpha: its image's stays 1. */
        k->mask = (cm & 0x00010000u ? VK_COLOR_COMPONENT_R_BIT : 0u) | (cm & 0x00000100u ? VK_COLOR_COMPONENT_G_BIT : 0u)
                | (cm & 0x00000001u ? VK_COLOR_COMPONENT_B_BIT : 0u)
                | (bpp == 4 && (cm & 0x01000000u) ? VK_COLOR_COMPONENT_A_BIT : 0u);
        if (k->mask && rs->blend_enable && !(rs->blend_src == 1 && rs->blend_dst == 0)) {
            k->blend = 1;
            k->src = blend_factor(rs->blend_src, 1);
            k->dst = blend_factor(rs->blend_dst, 0);
            k->eq = blend_op(rs->blend_eq);
        }
    }
    if ((kind & NV_VK_DEPTH) && shade != NV2A_SHADE_REPLACE) {
        if (rs->depth_test_enable || rs->depth_write) {
            k->depth = 1;
            k->depth_write = rs->depth_write != 0;
            k->depth_func = rs->depth_test_enable ? compare(rs->depth_func) : VK_COMPARE_OP_ALWAYS;
        }
        if (rs->stencil_enable) {
            k->stencil = 1;
            k->st_func = compare(rs->stencil_func);
            k->st_fail = stencil_op(rs->stencil_fail);
            k->st_zfail = stencil_op(rs->stencil_zfail);
            k->st_zpass = stencil_op(rs->stencil_zpass);
        }
        k->bias = rs->poly_offset_fill != 0;
    }
    /* Row y of the surface is row y of the image and Vulkan's window has y down, as the title's: its winding is ours
     * (OpenGL's, seen from below, is the opposite). */
    if (s_cull && rs->cull_enable && prim == NV2A_PRIM_TRIANGLES) {
        k->cull = rs->cull_face == 0x404 ? VK_CULL_MODE_FRONT_BIT : rs->cull_face == 0x405 ? VK_CULL_MODE_BACK_BIT
                : rs->cull_face == 0x408 ? VK_CULL_MODE_FRONT_AND_BACK : 0u;
        k->front = rs->front_face == 0x901 ? VK_FRONT_FACE_COUNTER_CLOCKWISE : VK_FRONT_FACE_CLOCKWISE;
    }
}

static VkPipeline make(const PipeKey *k, VkRenderPass rp)
{
    static const VkVertexInputAttributeDescription at[8] = {
        { 0, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Nv2aVertexFull, pos) },
        { 1, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Nv2aVertexFull, d0) },
        { 2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Nv2aVertexFull, d1) },
        { 3, 0, VK_FORMAT_R32_SFLOAT, offsetof(Nv2aVertexFull, fog) },
        { 4, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Nv2aVertexFull, tex[0]) },
        { 5, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Nv2aVertexFull, tex[1]) },
        { 6, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Nv2aVertexFull, tex[2]) },
        { 7, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Nv2aVertexFull, tex[3]) } };
    static const VkVertexInputBindingDescription bind = { 0, sizeof(Nv2aVertexFull), VK_VERTEX_INPUT_RATE_VERTEX };
    VkVertexInputAttributeDescription pat[16];
    VkVertexInputBindingDescription pbind[16];
    uint32_t i, n = 0;
    static const VkDynamicState dyn[8] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR,
        VK_DYNAMIC_STATE_LINE_WIDTH, VK_DYNAMIC_STATE_DEPTH_BIAS, VK_DYNAMIC_STATE_BLEND_CONSTANTS,
        VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK, VK_DYNAMIC_STATE_STENCIL_WRITE_MASK,
        VK_DYNAMIC_STATE_STENCIL_REFERENCE };
    VkPipelineShaderStageCreateInfo st[2] = {
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_VERTEX_BIT,
          k->in.vsh ? s_vsh[k->in.vsh - 1].vs : s_vs, "main", NULL },
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_FRAGMENT_BIT,
          s_shader[k->shader].fs, "main", NULL } };
    VkPipelineVertexInputStateCreateInfo vi = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
                                                NULL, 0, 1, &bind, 8, at };
    VkPipelineInputAssemblyStateCreateInfo ia = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
        NULL, 0, k->prim == NV2A_PRIM_POINTS ? VK_PRIMITIVE_TOPOLOGY_POINT_LIST
                 : k->prim == NV2A_PRIM_LINES ? VK_PRIMITIVE_TOPOLOGY_LINE_LIST : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
        VK_FALSE };
    VkPipelineViewportStateCreateInfo vp = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
                                             NULL, 0, 1, NULL, 1, NULL };
    VkPipelineRasterizationStateCreateInfo rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
        NULL, 0, vk.on.depthClamp && !k->in.vsh, VK_FALSE, VK_POLYGON_MODE_FILL, k->cull, (VkFrontFace)k->front, k->bias,
        0.0f, 0.0f, 0.0f, 1.0f };
    /* Lines as OpenGL draws them (one pixel a step), where the device can. */
    VkPipelineRasterizationLineStateCreateInfoEXT ln = {
        VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_LINE_STATE_CREATE_INFO_EXT, NULL,
        VK_LINE_RASTERIZATION_MODE_BRESENHAM_EXT, VK_FALSE, 0, 0 };
    VkPipelineMultisampleStateCreateInfo ms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
        NULL, 0, VK_SAMPLE_COUNT_1_BIT, VK_FALSE, 0.0f, NULL, VK_FALSE, VK_FALSE };
    VkStencilOpState so = { (VkStencilOp)k->st_fail, (VkStencilOp)k->st_zpass, (VkStencilOp)k->st_zfail,
                            (VkCompareOp)k->st_func, 0, 0, 0 };
    VkPipelineDepthStencilStateCreateInfo ds = { VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
        NULL, 0, k->depth, k->depth_write, (VkCompareOp)k->depth_func, VK_FALSE, k->stencil, so, so, 0.0f, 1.0f };
    VkPipelineColorBlendAttachmentState ba = { k->blend, (VkBlendFactor)k->src, (VkBlendFactor)k->dst,
        (VkBlendOp)k->eq, (VkBlendFactor)k->src, (VkBlendFactor)k->dst, (VkBlendOp)k->eq, k->mask };
    VkPipelineColorBlendStateCreateInfo bs = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
        NULL, 0, VK_FALSE, VK_LOGIC_OP_CLEAR, k->kind & NV_VK_COLOR ? 1u : 0u, &ba, { 0 } };
    VkPipelineDynamicStateCreateInfo dy = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, NULL, 0, 8, dyn };
    VkGraphicsPipelineCreateInfo ci = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, NULL, 0, 2, st, &vi, &ia,
        NULL, &vp, &rs, &ms, &ds, &bs, &dy, nv_vk_layout, rp, 0, VK_NULL_HANDLE, -1 };
    VkPipeline p = VK_NULL_HANDLE;

    if (k->in.vsh) {
        for (i = 0; i < 16; i++)
            if (k->in.inputs & 1u << i) {
                VkVertexInputAttributeDescription a = { i, k->in.bind[i], (VkFormat)k->in.format[i], k->in.off[i] };
                pat[n++] = a;
            }
        for (i = 0; i < k->in.nbind; i++) {
            pbind[i].binding = i;
            pbind[i].stride = k->in.stride[i];
            pbind[i].inputRate = k->in.imm && i == k->in.nbind - 1 ? VK_VERTEX_INPUT_RATE_INSTANCE
                                                                   : VK_VERTEX_INPUT_RATE_VERTEX;
        }
        vi.vertexBindingDescriptionCount = k->in.nbind;
        vi.pVertexBindingDescriptions = pbind;
        vi.vertexAttributeDescriptionCount = n;
        vi.pVertexAttributeDescriptions = pat;
    }
    if (vk.lines && k->prim == NV2A_PRIM_LINES)
        rs.pNext = &ln;
    if (vk.CreateGraphicsPipelines(vk.device, vk.cache, 1, &ci, NULL, &p) != VK_SUCCESS) {
        fprintf(stderr, "  [GPUVK] a pipeline cannot be made: its batches are left out\n");
        return VK_NULL_HANDLE;
    }
    return p;
}

VkPipeline nv_vk_pipe(const Nv2aGlShaderKey *key, const Nv2aRenderState *rs, uint32_t prim, uint32_t bpp, int kind,
                      const NvVkInputs *in, VkRenderPass rp)
{
    int sh = shader_get(key);
    uint32_t at, t0;
    PipeKey k;

    if (!s_shader[sh].fs || !rp)
        return VK_NULL_HANDLE;
    key_of(&k, key->shade, rs, prim, bpp, kind);
    k.shader = (uint32_t)sh;
    if (in)
        k.in = *in;
    if (s_npipe >= MAX_PIPES * 3 / 4)
        pipes_drop();
    at = (uint32_t)nv2a_hash4((const uint8_t *)&k, sizeof k);
    for (at = (at ^ at >> 16) & (MAX_PIPES - 1); s_pipe[at].used; at = (at + 1) & (MAX_PIPES - 1))
        if (memcmp(&s_pipe[at].k, &k, sizeof k) == 0)
            return s_pipe[at].p;
    t0 = now_us();
    s_pipe[at].used = 1;
    s_pipe[at].k = k;
    s_pipe[at].p = make(&k, rp);
    s_npipe++;
    s_st_pipes++;
    s_st_us += now_us() - t0;
    return s_pipe[at].p;
}

void nv_vk_pipe_stats(uint32_t *shaders, uint32_t *pipes, uint32_t *us)
{
    *shaders = s_st_shaders;
    *pipes = s_st_pipes;
    *us = s_st_us;
    s_st_shaders = s_st_pipes = s_st_us = 0;
}
