/* A renderer of a few lines on src/vk: two triangles, each through the maker, read back; a second run finds shaders and
 * pipelines on disk and draws the same; a shader that does not compile leaves its batch out. */
#include "vk/host_vk_maker.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define W 64
#define H 64
static int s_fail;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #c); s_fail = 1; } } while (0)

/* This console's state: is the triangle's colour added to what is there? */
typedef struct { HostVkKey code; uint32_t add, pad; } Key;

static VkRenderPass s_pass;
static VkPipelineLayout s_layout;
static const char *s_dir;
static int s_threads;

static VkPipeline make(const void *key, VkShaderModule vs, VkShaderModule fs)
{
    const Key *k = (const Key *)key;
    VkPipelineShaderStageCreateInfo st[2] = {
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_VERTEX_BIT, vs, "main", NULL },
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fs, "main",
          NULL } };
    VkPipelineVertexInputStateCreateInfo vi = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, NULL, 0,
                                                0, NULL, 0, NULL };
    VkPipelineInputAssemblyStateCreateInfo ia = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, NULL, 0,
                                                  VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_FALSE };
    VkViewport v = { 0, 0, W, H, 0, 1 };
    VkRect2D sc = { { 0, 0 }, { W, H } };
    VkPipelineViewportStateCreateInfo vp = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, NULL, 0, 1, &v,
                                             1, &sc };
    VkPipelineRasterizationStateCreateInfo rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, NULL, 0,
        VK_FALSE, VK_FALSE, VK_POLYGON_MODE_FILL, VK_CULL_MODE_NONE, VK_FRONT_FACE_CLOCKWISE, VK_FALSE, 0, 0, 0, 1 };
    VkPipelineMultisampleStateCreateInfo ms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, NULL, 0,
                                                VK_SAMPLE_COUNT_1_BIT, VK_FALSE, 0, NULL, VK_FALSE, VK_FALSE };
    VkPipelineColorBlendAttachmentState ba = { k->add, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE, VK_BLEND_OP_ADD,
                                               VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE, VK_BLEND_OP_MAX, 15 };
    VkPipelineColorBlendStateCreateInfo bs = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, NULL, 0,
                                               VK_FALSE, VK_LOGIC_OP_CLEAR, 1, &ba, { 0 } };
    VkGraphicsPipelineCreateInfo ci = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, NULL, 0, 2, st, &vi, &ia,
        NULL, &vp, &rs, &ms, NULL, &bs, NULL, s_layout, s_pass, 0, VK_NULL_HANDLE, -1 };
    VkPipeline p = VK_NULL_HANDLE;

    return vk.CreateGraphicsPipelines(vk.device, vk.cache, 1, &ci, NULL, &p) == VK_SUCCESS ? p : VK_NULL_HANDLE;
}

static int valid(const void *key) { return ((const Key *)key)->add <= 1; }
static int dir(char *out, size_t n) { return snprintf(out, n, "%s", s_dir) < (int)n; }
static void thread(int starts) { __atomic_add_fetch(&s_threads, starts ? 1 : -1, __ATOMIC_SEQ_CST); }
static const HostVkMaking s_making = { 1, sizeof(Key), make, valid, dir, thread };

/* The left or the right half of the picture, in one colour. */
static const char VS[] = "#version 450\n"
    "void main() { vec2 p = vec2(gl_VertexIndex & 1, gl_VertexIndex >> 1);\n"
    "gl_Position = vec4(p.x * 2.0 * %s, p.y * 4.0 - 1.0, 0.0, 1.0); }\n";
static const char FS[] = "#version 450\nlayout(location = 0) out vec4 o;\nvoid main() { o = vec4(%s, 1.0); }\n";

static int draw(VkCommandBuffer c, const char *side, const char *colour, uint32_t add)
{
    char vs[512], fs[512];
    VkPipeline p = VK_NULL_HANDLE;
    Key k;
    int r;

    snprintf(vs, sizeof vs, VS, side);
    snprintf(fs, sizeof fs, FS, colour);
    memset(&k, 0, sizeof k);
    k.add = add;
    r = host_vk_pipe(&k, host_vk_code(fs, 1), host_vk_code(vs, 0), &p);
    if (r == HOST_VK_READY) {
        vk.CmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
        vk.CmdDraw(c, 3, 1, 0, 0);
    }
    return r;
}

/* One run of the title: *st what it had to make. */
static void run(uint32_t px[W * H], HostVkMakerStats *st)
{
    VkAttachmentDescription at = { 0, VK_FORMAT_R8G8B8A8_UNORM, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_CLEAR,
        VK_ATTACHMENT_STORE_OP_STORE, VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE,
        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
    VkAttachmentReference ar = { 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
    VkSubpassDescription sp = { 0, VK_PIPELINE_BIND_POINT_GRAPHICS, 0, NULL, 1, &ar, NULL, NULL, 0, NULL };
    VkRenderPassCreateInfo rp = { VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, NULL, 0, 1, &at, 1, &sp, 0, NULL };
    VkPipelineLayoutCreateInfo li = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 0, NULL, 0, NULL };
    VkFramebufferCreateInfo fi = { VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, NULL, 0, VK_NULL_HANDLE, 1, NULL, W, H,
                                   1 };
    VkClearValue cv = { .color = { .float32 = { 0, 0, 0, 1 } } };
    VkRenderPassBeginInfo bi = { VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, NULL, VK_NULL_HANDLE, VK_NULL_HANDLE,
                                 { { 0, 0 }, { W, H } }, 1, &cv };
    VkBufferImageCopy cp = { 0, 0, 0, { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, { 0, 0, 0 }, { W, H, 1 } };
    HostVkImg img;
    HostVkBuf back;
    VkFramebuffer fb;
    VkCommandBuffer c;
    char why[256] = "";

    memset(&back, 0, sizeof back);
    if (!host_vk_open("test", why, sizeof why)) {
        fprintf(stderr, "no Vulkan device: %s\n", why);
        exit(getenv("XBR_NEED_VULKAN") ? 1 : 77);
    }
    CHECK(vk.CreateRenderPass(vk.device, &rp, NULL, &s_pass) == VK_SUCCESS);
    CHECK(vk.CreatePipelineLayout(vk.device, &li, NULL, &s_layout) == VK_SUCCESS);
    CHECK(host_vk_maker_start(&s_making));
    host_vk_maker_open();
    CHECK(host_vk_img_make(&img, W, H, VK_FORMAT_R8G8B8A8_UNORM,
                           VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT));
    fi.renderPass = bi.renderPass = s_pass;
    fi.pAttachments = &img.view;
    CHECK(vk.CreateFramebuffer(vk.device, &fi, NULL, &fb) == VK_SUCCESS);
    bi.framebuffer = fb;
    host_vk_img_to(&img, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    c = host_vk_cmd();
    vk.CmdBeginRenderPass(c, &bi, VK_SUBPASS_CONTENTS_INLINE);
    CHECK(draw(c, "-1.0", "1.0, 0.0, 0.0", 0) == HOST_VK_READY);
    CHECK(draw(c, "1.0", "0.0, 1.0, 0.0", 0) == HOST_VK_READY);
    CHECK(draw(c, "1.0", "0.0, 0.0, 1.0", 1) == HOST_VK_READY);
    CHECK(draw(c, "1.0", "0.0, 0.0", 0) == HOST_VK_NEVER);          /* a vec4 of three */
    CHECK(draw(c, "nothing", "1.0, 1.0, 1.0", 0) == HOST_VK_NO_VS);
    vk.CmdEndRenderPass(c);
    host_vk_img_to(&img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    CHECK(host_vk_readback_buf(&back, W * H * 4));
    vk.CmdCopyImageToBuffer(host_vk_cmd(), img.img, img.layout, back.buf, 1, &cp);
    CHECK(host_vk_wait(host_vk_submit()));
    CHECK(host_vk_gpu_ns() > 0 || !vk.props.limits.timestampComputeAndGraphics);
    CHECK(host_vk_gpu_ns() < 60000000000ull);
    host_vk_buf_invalidate(&back);
    memcpy(px, back.map, W * H * 4);
    host_vk_maker_frame();
    *st = host_vk_maker_stats();
    host_vk_fb_free(fb);
    host_vk_img_free(&img);
    host_vk_buf_free(&back);
    vk.DeviceWaitIdle(vk.device);
    host_vk_maker_stop();
    CHECK(s_threads == 0);
    vk.DestroyPipelineLayout(vk.device, s_layout, NULL);
    vk.DestroyRenderPass(vk.device, s_pass, NULL);
    CHECK(host_vk_errors() <= 0);
    host_vk_close();
}

int main(int argc, char **argv)
{
    static uint32_t a[W * H], b[W * H];
    HostVkMakerStats s1, s2;
    char f[1024];

    s_dir = argc > 1 ? argv[1] : ".";
    mkdir(s_dir, 0755);
    snprintf(f, sizeof f, "%s/vulkan.list", s_dir);
    remove(f);
    snprintf(f, sizeof f, "%s/vulkan.cache", s_dir);
    remove(f);
    run(a, &s1);
    CHECK(a[H / 2 * W + 4] == 0xFF0000FFu && a[H / 2 * W + W / 2 + 4] == 0xFFFFFF00u);
    CHECK(s1.loaded == 0 && s1.made + s1.ahead == 5);
    run(b, &s2);
    CHECK(memcmp(a, b, sizeof a) == 0);
    CHECK(s2.loaded == 5 && s2.compiled < s1.compiled);
    printf("compiled %u then %u, from disk %u then %u: %s\n", s1.compiled, s2.compiled, s1.loaded, s2.loaded,
           s_fail ? "FAILED" : "ok");
    return s_fail;
}
