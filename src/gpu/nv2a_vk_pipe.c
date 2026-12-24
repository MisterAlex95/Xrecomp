/* See nv2a_vk_pipe.h. */
#include "nv2a_vk_pipe.h"
#include "nv2a_vk_glsl.h"
#include "nv2a_vk_spv.h"
#include "nv2a_vk_store.h"
#include "nv2a_hash.h"
#include "platform/host_shader_progress.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

extern void xbox_HostThreadFloat(const char *role);     /* kernel_thread.c */
extern void recomp_host_cpus_untrack(void);             /* host_cpus.c */

VkPipelineLayout nv_vk_layout;
VkDescriptorSetLayout nv_vk_set_layout[3];

/* Tables, open addressing; what is in one stays in place until all of it goes (drop). Powers of two. */
#define MAX_CODE 4096
#define MAX_SHADERS 2048
#define MAX_VSH 512
#define MAX_PIPES 4096
#define TEXT_CAP (128u << 10)

/* A shader by its text. The executor puts it there; then the maker (the worker, or the executor without one) has it. */
typedef struct {
    uint64_t hash;                      /* 0: empty */
    int fragment;
    char *text;                         /* until it is compiled */
    uint32_t *spv;                      /* from disk, until it is a module */
    size_t bytes;
    VkShaderModule mod;
    int state;                          /* 0 to do, 1 mod is there, -1 it cannot be made */
} Code;
static Code *s_code;
static uint32_t s_ncode;

/* The title's fragment states, and the programs, to their code. */
static struct { int used; Nv2aGlShaderKey key; uint32_t code; } *s_shader;
static uint32_t s_nshader;
static struct {
    uint64_t hash;                      /* 0: empty */
    uint32_t count, ok, code;
    uint64_t formats;
    Nv2aGlVshInfo info;
} *s_vsh;
static uint32_t s_nvsh;

/* A pipeline, by the text of its shaders: the same from one run to the next (it is written to disk as it is). */
typedef struct {
    uint64_t fs, vs;                    /* Code.hash; vs 0: vertices the CPU transformed */
    NvVkInputs in;                      /* in.vsh 0 */
    uint32_t kind, prim;
    uint32_t blend, src, dst, eq, mask;
    uint32_t depth, depth_write, depth_func;
    uint32_t stencil, st_func, st_fail, st_zfail, st_zpass;
    uint32_t cull, front, bias;
} PipeKey;
enum { P_EMPTY, P_QUEUED, P_MAKING, P_READY, P_FAILED, P_FAILED_VS };
typedef struct {
    PipeKey k;
    uint32_t fs, vs;                    /* in s_code */
    VkPipeline p;
    int state;                          /* P_*; atomic, the maker publishes the last three */
    int next[2];                        /* in the queues it is in */
    int known;                          /* the list on disk has it */
} Pipe;
static Pipe *s_pipe;
static uint32_t s_npipe;

static VkRenderPass s_rp[4];
static VkShaderModule s_vs;
static char *s_text;
static int s_cull;

/* The worker and what it has to do: LIVE, for a batch that waits, goes before AHEAD, the last run's pipelines. */
enum { LIVE, AHEAD };
static pthread_t s_worker;
static pthread_mutex_t s_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_cv = PTHREAD_COND_INITIALIZER, s_idle = PTHREAD_COND_INITIALIZER;
static struct { int head, tail; } s_queue[2];
static int s_worker_on, s_quit, s_busy, s_save;

static int s_store;                     /* 0 not opened, 1 open, -1 nothing is kept */
static uint32_t s_unsaved, s_frames;    /* pipelines the driver's cache has and the disk has not; flips since */
static uint32_t s_wait_max_us, s_wait_left_us;
static NvVkPipeStats s_st;

#define STORE_VERSION 1u                /* another glslang, or another meaning of what is written: one more */
enum { REC_FRAGMENT = 1, REC_VERTEX = 2, REC_PIPE = 3 };

static uint64_t now_us(void)
{
    struct timespec t;

    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u;
}

static VkShaderModule module(const uint32_t *code, size_t bytes)
{
    VkShaderModuleCreateInfo ci = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, NULL, 0, bytes, code };
    VkShaderModule m = VK_NULL_HANDLE;

    return vk.CreateShaderModule(vk.device, &ci, NULL, &m) == VK_SUCCESS ? m : VK_NULL_HANDLE;
}

/* ---- making (the worker, or the executor without one) -------------------- */

static int code_make(Code *c)
{
    char log[1024] = "";

    if (c->state)
        return c->state > 0;
    if (!c->spv) {
        c->spv = nv2a_vk_glsl(c->text, c->fragment, &c->bytes, log, sizeof log);
        __atomic_add_fetch(&s_st.compiled, 1, __ATOMIC_RELAXED);
        if (c->spv)
            nv_vk_store_put(c->fragment ? REC_FRAGMENT : REC_VERTEX, &c->hash, sizeof c->hash, c->spv, c->bytes);
    } else {
        __atomic_add_fetch(&s_st.loaded, 1, __ATOMIC_RELAXED);
    }
    if (c->spv)
        c->mod = module(c->spv, c->bytes);
    if (!c->mod)
        fprintf(stderr, "  [GPUVK] a %s does not compile, %s: %s\n", c->fragment ? "shader" : "vertex program",
                c->fragment ? "its batches are left out" : "the CPU runs it", c->spv ? "the driver refuses it" : log);
    free(c->text);
    free(c->spv);
    c->text = NULL;
    c->spv = NULL;
    c->state = c->mod ? 1 : -1;
    return c->mod != VK_NULL_HANDLE;
}

static VkPipeline make(const PipeKey *k, VkShaderModule vs, VkShaderModule fs)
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
          vs, "main", NULL },
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_FRAGMENT_BIT,
          fs, "main", NULL } };
    VkPipelineVertexInputStateCreateInfo vi = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
                                                NULL, 0, 1, &bind, 8, at };
    VkPipelineInputAssemblyStateCreateInfo ia = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
        NULL, 0, k->prim == NV2A_PRIM_POINTS ? VK_PRIMITIVE_TOPOLOGY_POINT_LIST
                 : k->prim == NV2A_PRIM_LINES ? VK_PRIMITIVE_TOPOLOGY_LINE_LIST : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
        VK_FALSE };
    VkPipelineViewportStateCreateInfo vp = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
                                             NULL, 0, 1, NULL, 1, NULL };
    VkPipelineRasterizationStateCreateInfo rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
        NULL, 0, vk.on.depthClamp && !k->vs, VK_FALSE, VK_POLYGON_MODE_FILL, k->cull, (VkFrontFace)k->front, k->bias,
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
        NULL, &vp, &rs, &ms, &ds, &bs, &dy, nv_vk_layout, s_rp[k->kind], 0, VK_NULL_HANDLE, -1 };
    VkPipeline p = VK_NULL_HANDLE;

    if (k->vs) {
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

static void pipe_make(Pipe *e)
{
    int state = P_READY;

    if (e->k.vs && !code_make(&s_code[e->vs]))
        state = P_FAILED_VS;
    else if (!code_make(&s_code[e->fs])
             || !(e->p = make(&e->k, e->k.vs ? s_code[e->vs].mod : s_vs, s_code[e->fs].mod)))
        state = P_FAILED;
    if (state == P_READY && !e->known)
        nv_vk_store_put(REC_PIPE, &e->k, sizeof e->k, NULL, 0);
    __atomic_store_n(&e->state, state, __ATOMIC_RELEASE);
}

/* ---- the worker ---------------------------------------------------------- */

static void queue_put(int q, uint32_t i)        /* s_mu held */
{
    s_pipe[i].next[q] = -1;
    if (s_queue[q].tail >= 0)
        s_pipe[s_queue[q].tail].next[q] = (int)i;
    else
        s_queue[q].head = (int)i;
    s_queue[q].tail = (int)i;
}

static int queue_take(int q)
{
    int i = s_queue[q].head;

    if (i >= 0 && (s_queue[q].head = s_pipe[i].next[q]) < 0)
        s_queue[q].tail = -1;
    return i;
}

static void *worker(void *arg)
{
    (void)arg;
    xbox_HostThreadFloat("shader worker");      /* off the guest's core, as the executor */
    pthread_mutex_lock(&s_mu);
    for (;;) {
        int ahead = s_queue[LIVE].head < 0, i = queue_take(ahead ? AHEAD : LIVE), todo;
        if (i < 0 && !s_save) {
            s_busy = 0;
            pthread_cond_broadcast(&s_idle);
            if (s_quit)
                break;
            pthread_cond_wait(&s_cv, &s_mu);
            continue;
        }
        s_busy = 1;
        if (i < 0) {
            s_save = 0;
            pthread_mutex_unlock(&s_mu);
            nv_vk_store_cache_save();
        } else {
            todo = s_pipe[i].state == P_QUEUED;         /* a batch may have asked for one that was AHEAD */
            if (todo)
                __atomic_store_n(&s_pipe[i].state, P_MAKING, __ATOMIC_RELAXED);
            pthread_mutex_unlock(&s_mu);
            if (todo)
                pipe_make(&s_pipe[i]);
            if (todo)
                __atomic_add_fetch(ahead ? &s_st.ahead : &s_st.made, 1, __ATOMIC_RELAXED);
            if (ahead)
                host_shader_progress_done(1);
        }
        pthread_mutex_lock(&s_mu);
    }
    pthread_mutex_unlock(&s_mu);
    recomp_host_cpus_untrack();
    return NULL;
}

/* Nothing queued and nothing in the making, for as long as the caller queues nothing. */
static void quiet(void)
{
    int i;

    if (!s_worker_on)
        return;
    pthread_mutex_lock(&s_mu);
    while (queue_take(LIVE) >= 0)
        ;
    while ((i = queue_take(AHEAD)) >= 0)
        host_shader_progress_done(1);
    while (s_busy)
        pthread_cond_wait(&s_idle, &s_mu);
    pthread_mutex_unlock(&s_mu);
}

static void store_open(void);

/* ---- the tables ---------------------------------------------------------- */

/* A full table: all of them start over. What the GPU still uses is freed once it is done. */
static void drop(void)
{
    uint32_t i;

    quiet();
    for (i = 0; s_pipe && i < MAX_PIPES; i++)
        if (s_pipe[i].p)
            nv_vk_pipeline_free(s_pipe[i].p);
    for (i = 0; s_code && i < MAX_CODE; i++) {
        if (s_code[i].mod)
            vk.DestroyShaderModule(vk.device, s_code[i].mod, NULL);     /* a pipeline does not need it any more */
        free(s_code[i].text);
        free(s_code[i].spv);
    }
    if (s_pipe) memset(s_pipe, 0, MAX_PIPES * sizeof *s_pipe);
    if (s_code) memset(s_code, 0, MAX_CODE * sizeof *s_code);
    if (s_shader) memset(s_shader, 0, MAX_SHADERS * sizeof *s_shader);
    if (s_vsh) memset(s_vsh, 0, MAX_VSH * sizeof *s_vsh);
    s_npipe = s_ncode = s_nshader = s_nvsh = 0;
}

/* Where the code of this hash is, or goes. */
static uint32_t code_at(uint64_t h)
{
    uint32_t at = (uint32_t)(h ^ h >> 32) & (MAX_CODE - 1);

    while (s_code[at].hash && s_code[at].hash != h)
        at = (at + 1) & (MAX_CODE - 1);
    return at;
}

/* s_text's. */
static uint32_t code_of_text(int fragment)
{
    uint64_t h = (nv2a_hash4((const uint8_t *)s_text, strlen(s_text)) & ~1ull) | 2u | (uint64_t)fragment;
    uint32_t at = code_at(h);

    if (!s_code[at].hash) {
        s_code[at].fragment = fragment;
        s_code[at].text = strdup(s_text);
        s_code[at].state = s_code[at].text ? 0 : -1;
        s_code[at].hash = h;
        s_ncode++;
    }
    return at;
}

static uint32_t shader_get(const Nv2aGlShaderKey *key)
{
    uint32_t at = (uint32_t)nv2a_gl_shader_key_hash(key) & (MAX_SHADERS - 1);

    for (; s_shader[at].used; at = (at + 1) & (MAX_SHADERS - 1))
        if (memcmp(&s_shader[at].key, key, sizeof *key) == 0)
            return s_shader[at].code;
    if (!nv2a_vk_fragment_text(key, s_text, TEXT_CAP))
        s_text[0] = 0;                  /* it will not compile, which is said once */
    s_shader[at].used = 1;
    s_shader[at].key = *key;
    s_shader[at].code = code_of_text(1);
    s_nshader++;
    return s_shader[at].code;
}

/* Room for one more of everything. Before a batch's first lookup: its numbers stay good until the next. */
static void room(void)
{
    if (s_ncode >= MAX_CODE / 4 * 3 || s_nshader >= MAX_SHADERS / 4 * 3 || s_nvsh >= MAX_VSH / 4 * 3
        || s_npipe >= MAX_PIPES / 4 * 3)
        drop();
}

uint32_t nv_vk_vsh(const Nv2aProgramBatch *pb, uint64_t formats, Nv2aGlVshInfo *info)
{
    uint64_t h = (pb->hash ^ (formats * 0xC2B2AE3D27D4EB4Full)) | 1;
    uint32_t at;

    store_open();
    room();
    for (at = (uint32_t)(h ^ h >> 32) & (MAX_VSH - 1); s_vsh[at].hash; at = (at + 1) & (MAX_VSH - 1))
        if (s_vsh[at].hash == h && s_vsh[at].count == pb->ins_count && s_vsh[at].formats == formats)
            break;
    if (!s_vsh[at].hash) {
        s_vsh[at].hash = h;
        s_vsh[at].count = pb->ins_count;
        s_vsh[at].formats = formats;
        s_nvsh++;
        s_vsh[at].ok = (pb->ffp ? nv2a_gl_vsh_ffp_body(pb->ffp, NV2A_GL_VSH_VULKAN, formats, s_text, TEXT_CAP,
                                                       &s_vsh[at].info)
                                : nv2a_gl_vsh_body_fmt(pb->ins, pb->ins_count, NV2A_GL_VSH_VULKAN, formats, s_text,
                                                       TEXT_CAP, &s_vsh[at].info)) != 0;
        if (s_vsh[at].ok)
            s_vsh[at].code = code_of_text(0);
    }
    *info = s_vsh[at].info;
    return s_vsh[at].ok ? at + 1 : 0;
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

/* Where the pipeline of this key is, or goes. */
static uint32_t pipe_at(const PipeKey *k)
{
    uint64_t h = nv2a_hash4((const uint8_t *)k, sizeof *k);
    uint32_t at = (uint32_t)(h ^ h >> 32) & (MAX_PIPES - 1);

    while (__atomic_load_n(&s_pipe[at].state, __ATOMIC_RELAXED) != P_EMPTY
           && memcmp(&s_pipe[at].k, k, sizeof *k) != 0)
        at = (at + 1) & (MAX_PIPES - 1);
    return at;
}

/* ---- what the title keeps on disk ---------------------------------------- */

static void record(uint32_t type, const uint8_t *p, size_t n)
{
    if (type == REC_PIPE && n == sizeof(PipeKey) && s_npipe < MAX_PIPES / 2) {
        PipeKey k;
        uint32_t at, fs, vs;
        memcpy(&k, p, sizeof k);
        fs = code_at(k.fs);
        vs = k.vs ? code_at(k.vs) : 0;
        at = pipe_at(&k);
        if (s_pipe[at].state != P_EMPTY || !s_code[fs].hash || (k.vs && !s_code[vs].hash) || k.kind < 1 || k.kind > 3
            || k.in.nbind > 16)
            return;
        s_pipe[at].k = k;
        s_pipe[at].fs = fs;
        s_pipe[at].vs = vs;
        s_pipe[at].known = 1;
        s_pipe[at].state = P_QUEUED;
        s_npipe++;
        if (s_worker_on) {
            queue_put(AHEAD, at);       /* the worker is not told yet */
            host_shader_progress_expect(1);
        }
    } else if ((type == REC_FRAGMENT || type == REC_VERTEX) && n > sizeof(uint64_t) && n % 4 == 0
               && s_ncode < MAX_CODE / 2) {
        uint64_t h;
        uint32_t at;
        memcpy(&h, p, sizeof h);
        at = code_at(h);
        if (!h || s_code[at].hash || !(s_code[at].spv = (uint32_t *)malloc(n - sizeof h)))
            return;
        s_code[at].bytes = n - sizeof h;
        memcpy(s_code[at].spv, p + sizeof h, s_code[at].bytes);
        s_code[at].fragment = type == REC_FRAGMENT;
        s_code[at].hash = h;
        s_ncode++;
    }
}

/* The first time something is drawn: the title is in memory then, and its directory known. */
static void store_open(void)
{
    if (s_store)
        return;
    host_shader_progress_reset();
    pthread_mutex_lock(&s_mu);
    s_store = nv_vk_store_open((uint64_t)STORE_VERSION << 32 | sizeof(PipeKey), record) ? 1 : -1;
    if (s_store > 0)
        nv_vk_store_cache_load();
    pthread_cond_signal(&s_cv);
    pthread_mutex_unlock(&s_mu);
    if (s_store > 0)
        fprintf(stderr, "  [GPUVK] %u shaders and %u pipelines from the last runs\n", s_ncode, s_npipe);
}

void nv_vk_pipe_frame(void)
{
    uint32_t made = __atomic_load_n(&s_st.ahead, __ATOMIC_RELAXED) + __atomic_load_n(&s_st.made, __ATOMIC_RELAXED);

    store_open();
    s_wait_left_us = s_wait_max_us * 2u;
    /* A title is ended by killing it: the driver's cache is written while it runs, when it has something new. */
    if (++s_frames >= 600 && made != s_unsaved && s_store > 0 && s_worker_on) {
        s_frames = 0;
        s_unsaved = made;
        pthread_mutex_lock(&s_mu);
        s_save = 1;
        pthread_cond_signal(&s_cv);
        pthread_mutex_unlock(&s_mu);
    }
}

/* ---- the executor's side ------------------------------------------------- */

int nv_vk_pipe_start(const VkRenderPass pass[4])
{
    VkDescriptorSetLayoutBinding tex[4];
    VkDescriptorSetLayoutBinding ub = { 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1,
                                        VK_SHADER_STAGE_FRAGMENT_BIT, NULL };
    VkDescriptorSetLayoutCreateInfo di = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, 4, tex };
    VkPushConstantRange pr = { VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(NvVkPush) };
    VkPipelineLayoutCreateInfo li = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 3, nv_vk_set_layout,
                                      1, &pr };
    const char *cull = getenv("RECOMP_GPU_CULL"), *async = getenv("RECOMP_GPU_ASYNC_SHADERS");
    const char *wait = getenv("RECOMP_GPU_SHADER_WAIT_MS");
    double ms = wait && *wait ? atof(wait) : 4.0;
    uint32_t i;

    s_cull = !(cull && strcmp(cull, "0") == 0);
    s_wait_max_us = ms <= 0 ? 0 : ms >= 600000.0 ? 600000000u : (uint32_t)(ms * 1000.0);
    s_wait_left_us = s_wait_max_us * 2u;
    memset(&s_st, 0, sizeof s_st);
    s_store = 0;
    s_unsaved = s_frames = 0;
    for (i = 0; i < 4; i++) {
        s_rp[i] = pass[i];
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
    s_code = (Code *)calloc(MAX_CODE, sizeof *s_code);
    s_shader = calloc(MAX_SHADERS, sizeof *s_shader);
    s_vsh = calloc(MAX_VSH, sizeof *s_vsh);
    s_pipe = (Pipe *)calloc(MAX_PIPES, sizeof *s_pipe);
    s_text = (char *)malloc(TEXT_CAP);
    if (!s_vs || !s_code || !s_shader || !s_vsh || !s_pipe || !s_text)
        return 0;
    s_queue[0].head = s_queue[0].tail = s_queue[1].head = s_queue[1].tail = -1;
    s_quit = s_busy = s_save = 0;
    s_worker_on = !(async && strcmp(async, "0") == 0) && pthread_create(&s_worker, NULL, worker, NULL) == 0;
    return 1;
}

void nv_vk_pipe_stop(void)
{
    int i;

    quiet();
    if (s_worker_on) {
        pthread_mutex_lock(&s_mu);
        s_quit = 1;
        pthread_cond_signal(&s_cv);
        pthread_mutex_unlock(&s_mu);
        pthread_join(s_worker, NULL);
        s_worker_on = 0;
    }
    if (s_store > 0 && !nv_vk_dead() && s_st.made + s_st.ahead != s_unsaved)
        nv_vk_store_cache_save();
    nv_vk_store_close();
    s_store = 0;
    drop();
    if (s_vs) vk.DestroyShaderModule(vk.device, s_vs, NULL);
    if (nv_vk_layout) vk.DestroyPipelineLayout(vk.device, nv_vk_layout, NULL);
    for (i = 0; i < 3; i++) {
        if (nv_vk_set_layout[i]) vk.DestroyDescriptorSetLayout(vk.device, nv_vk_set_layout[i], NULL);
        nv_vk_set_layout[i] = VK_NULL_HANDLE;
    }
    s_vs = VK_NULL_HANDLE;
    nv_vk_layout = VK_NULL_HANDLE;
    free(s_code);
    free(s_shader);
    free(s_vsh);
    free(s_pipe);
    free(s_text);
    s_code = NULL;
    s_shader = NULL;
    s_vsh = NULL;
    s_pipe = NULL;
    s_text = NULL;
}

/* Is it made, now or within the batch's and the frame's waiting time? */
static int wait_for(Pipe *e)
{
    uint64_t t0 = now_us(), spent = 0;
    uint32_t budget = s_wait_max_us < s_wait_left_us ? s_wait_max_us : s_wait_left_us;

    while (budget && __atomic_load_n(&e->state, __ATOMIC_ACQUIRE) < P_READY) {
        struct timespec nap = { 0, 100000 };
        if ((spent = now_us() - t0) >= budget)
            break;
        nanosleep(&nap, NULL);
    }
    s_wait_left_us = spent < s_wait_left_us ? s_wait_left_us - (uint32_t)spent : 0;
    s_st.waited_us += (uint32_t)spent;
    return __atomic_load_n(&e->state, __ATOMIC_ACQUIRE) >= P_READY;
}

int nv_vk_pipe(const Nv2aGlShaderKey *key, const Nv2aRenderState *rs, uint32_t prim, uint32_t bpp, int kind,
               const NvVkInputs *in, VkPipeline *p)
{
    uint32_t fs, vs = 0, at;
    PipeKey k;
    Pipe *e;
    int state;

    store_open();
    if (!in)
        room();                         /* else nv_vk_vsh made it */
    fs = shader_get(key);
    memset(&k, 0, sizeof k);
    k.fs = s_code[fs].hash;
    if (in) {
        vs = s_vsh[in->vsh - 1].code;
        k.vs = s_code[vs].hash;
        k.in = *in;
        k.in.vsh = 0;                   /* a place in this run's table */
    }
    key_of(&k, key->shade, rs, prim, bpp, kind);
    at = pipe_at(&k);
    e = &s_pipe[at];
    state = __atomic_load_n(&e->state, __ATOMIC_ACQUIRE);
    if (state < P_READY) {
        int fresh = state == P_EMPTY;
        if (fresh) {
            e->k = k;
            e->fs = fs;
            e->vs = vs;
            s_npipe++;
            host_shader_progress_live();        /* the badge: "COMPILING... (n)" */
        }
        if (s_worker_on) {
            /* One that is AHEAD in the queue comes first now, once: it stays in both, and is made once. */
            pthread_mutex_lock(&s_mu);
            if (fresh || (__atomic_load_n(&e->state, __ATOMIC_RELAXED) == P_QUEUED && e->known == 1)) {
                __atomic_store_n(&e->state, P_QUEUED, __ATOMIC_RELAXED);
                e->known *= 2;
                queue_put(LIVE, at);
                pthread_cond_signal(&s_cv);
            }
            pthread_mutex_unlock(&s_mu);
            if (!wait_for(e))
                return NV_VK_PIPE_LATER;
        } else {
            pipe_make(e);
            s_st.made++;
        }
        state = e->state;
    }
    *p = e->p;
    return state == P_READY ? NV_VK_PIPE_READY : state == P_FAILED_VS ? NV_VK_PIPE_CPU : NV_VK_PIPE_NEVER;
}

NvVkPipeStats nv_vk_pipe_stats(void)
{
    NvVkPipeStats r;

    r.compiled = __atomic_load_n(&s_st.compiled, __ATOMIC_RELAXED);
    r.loaded = __atomic_load_n(&s_st.loaded, __ATOMIC_RELAXED);
    r.made = __atomic_load_n(&s_st.made, __ATOMIC_RELAXED);
    r.ahead = __atomic_load_n(&s_st.ahead, __ATOMIC_RELAXED);
    r.waited_us = s_st.waited_us;       /* the caller's thread writes it */
    return r;
}
