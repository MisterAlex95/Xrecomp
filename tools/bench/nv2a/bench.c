/* Synthetic Xbox frames through the real executor and back end, over an OpenGL or a Vulkan that does nothing: what is
 * left is our own CPU work and the calls we make. Nothing here comes from a game. Numbers of a PC: they compare two builds, they say
 * nothing of a phone's frame rate. Run it with run.sh (README.md).
 *
 *   bench SCENE [batches a frame] [frames]
 *   static   the same 1000 objects every frame
 *   small    the same, 24 vertices each
 *   mixed    a tenth of them rewritten every frame
 *   dynamic  half of them rewritten every frame
 *   walk     10 new objects a frame, as a camera crossing a level
 * RECOMP_PB_RUNS=0, RECOMP_GPU_GEOM_CACHE=0: without that optimisation.
 * RECOMP_GPU=vulkan: the Vulkan back end.
 * REALGL=1 keeps the driver's state calls and drops the draws only (OpenGL), REALVK=1 the driver's recording of
 * commands and drops their submission (Vulkan). */
#include "../../../src/gpu/nv2a_gl.c"
#include <math.h>
#ifdef BENCH_VK
#include "vk/host_vk_dev.h"
#include "nv2a_gpu.h"
#endif
#include <time.h>
#define MEM_BYTES (128u << 20)
#define FB 0x00100000u
#define VB 0x02000000u
#define TEX 0x01000000u
static uint8_t *s_mem;
ptrdiff_t xbox_GetMemoryOffset(void) { return (ptrdiff_t)s_mem; }
const char *xbox_path_save_dir_utf8(void) { return NULL; }
void xbox_HostThreadFloat(const char *role) { (void)role; }
uint32_t g_xbox_image_lo, g_xbox_image_hi, g_xbox_stack_base, g_xbox_stack_size;
uint32_t xbox_ContiguousAllocatedBytes(void) { return 0; }
void xbox_FramebufferWindowSet(uint32_t va, uint32_t pitch) { (void)va; (void)pitch; }
void xbox_FramebufferWindowSetAA(uint32_t sy) { (void)sy; }
void xbox_FramebufferWindowSetFormat(uint32_t f) { (void)f; }
uint32_t xbox_Nv2aFenceWordVa(void) { return 0; }
void xbox_FramebufferWindowStart(void) {}
void xbox_FramebufferWindowFrameStats(uint32_t d) { (void)d; }
void xbox_FramebufferWindowFrameTris(uint32_t t) { (void)t; }
void xbox_FramebufferWindowPresent(uint32_t va, uint32_t p) { (void)va; (void)p; }
int xbox_FramebufferWindowPresentHost(const void *px, uint32_t w, uint32_t h, uint32_t p, uint32_t f)
{ (void)px; (void)w; (void)h; (void)p; (void)f; return 0; }
void xbox_Nv2aFrameCounterFlip(void) {}
uint32_t xbox_VblankCount(void) { return 0; }
uint64_t xbox_HostNowNs(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000ull + t.tv_nsec; }
void xbox_HostSleepNs(uint64_t ns) { (void)ns; }
uint32_t xbox_Nv2aFrameCountersOwned(void) { return 0; }
volatile uint32_t *xbox_Nv2aRegPtr(uint32_t o) { (void)o; return NULL; }
extern void nv2a_pb_exec_method(uint32_t subch, uint32_t method, uint32_t param);
extern void nv2a_gpu_ffp_enable(int on);
extern void nv2a_pb_scan_segment(uint32_t start_va, uint32_t end_va);
void xbox_Nv2aAckBusyBits(void) {}
/* A frame is written as a pushbuffer and walked, so the words' decoding is measured too; the set-up goes straight in. */
#define PB 0x04000000u
static uint32_t s_pb;                                           /* where the next word goes; 0: not writing one */
static void w(uint32_t v) { memcpy(s_mem + s_pb, &v, 4); s_pb += 4; }
static void m(uint32_t me, uint32_t p) { if (s_pb) { w(1u << 18 | me); w(p); } else nv2a_pb_exec_method(0, me, p); }
static void mf(uint32_t me, float f) { uint32_t u; memcpy(&u, &f, 4); m(me, u); }
/* ---- the null GL ---- */
#define VOIDS(X) X(DrawElements) X(DrawArrays) X(BindBuffer) X(BindTexture) X(BindVertexArray) X(UseProgram) \
 X(ActiveTexture) X(BufferData) X(BufferSubData) X(DeleteBuffers) X(DeleteVertexArrays) X(VertexAttribPointer) \
 X(VertexAttribIPointer) X(EnableVertexAttribArray) X(DisableVertexAttribArray) X(VertexAttrib4fv) \
 X(Uniform4fv) X(Uniform2fv) X(Uniform1fv) X(Uniform1f) X(Uniform1i) X(Uniform2f) X(Uniform4f) X(Uniform3fv) X(UniformMatrix2fv) \
 X(TexImage2D) X(TexSubImage2D) X(TexParameteri) X(TexParameterf) X(TexParameterfv) X(TexStorage2D) X(PixelStorei) \
 X(BindFramebuffer) X(Clear) X(ClearColor) X(ClearDepthf) X(ClearStencil) X(ColorMask) X(DepthMask) X(StencilMask) \
 X(StencilFunc) X(StencilOp) X(DepthFunc) X(Enable) X(Disable) X(BlendFuncSeparate) X(BlendFunc) X(BlendEquation) X(BlendColor) \
 X(CullFace) X(FrontFace) X(Viewport) X(Scissor) X(DepthRangef) X(PolygonOffset) X(Flush) X(ReadPixels) X(BlitFramebuffer) \
 X(FlushMappedBufferRange) X(DeleteSync) X(BindBufferBase) X(DepthRange) X(ClearDepth)
#define X(n) C_##n,
enum { VOIDS(X) C_GenBuffers, C_GenVertexArrays, C_N };
#undef X
static uint64_t s_calls[C_N], s_updata;
static const char *s_cn[] = {
#define X(n) #n,
VOIDS(X) "GenBuffers", "GenVertexArrays" };
#undef X
#define X(n) static void stub_##n(void) { s_calls[C_##n]++; }
VOIDS(X)
#undef X
static GLuint s_name = 100000;
static void stub_GenB(GLsizei n, GLuint *o) { s_calls[C_GenBuffers]++; while (n--) *o++ = s_name++; }
static void stub_GenV(GLsizei n, GLuint *o) { s_calls[C_GenVertexArrays]++; while (n--) *o++ = s_name++; }
static void stub_BD(GLenum t, GLsizeiptr n, const void *p, GLenum u) { (void)t; (void)u; s_calls[C_BufferData]++; if (p) s_updata += n; }
static uint8_t s_map[64 << 20];
static void *stub_map(GLenum t, GLintptr o, GLsizeiptr l, GLbitfield a) { (void)t; (void)a; s_updata += l; return s_map + (o % (32 << 20)); }
static GLboolean stub_unmap(GLenum t) { (void)t; return GL_TRUE; }
static GLsync stub_fence(GLenum c, GLbitfield f) { (void)c; (void)f; return (GLsync)s_map; }
static GLenum stub_wait(GLsync s, GLbitfield f, GLuint64 t) { (void)s; (void)f; (void)t; return GL_ALREADY_SIGNALED; }
static GLenum stub_err(void) { return 0; }
static void null_gl(void)
{
#define X(n) *(void **)&epoxy_gl##n = (void *)stub_##n;
    if (getenv("REALGL")) { epoxy_glDrawElements = (void *)stub_DrawElements; epoxy_glClear = (void *)stub_Clear; epoxy_glReadPixels = (void *)stub_ReadPixels; return; }
    VOIDS(X)
#undef X
    epoxy_glGenBuffers = stub_GenB; epoxy_glGenVertexArrays = stub_GenV; epoxy_glBufferData = stub_BD;
    epoxy_glMapBufferRange = stub_map; epoxy_glUnmapBuffer = stub_unmap; epoxy_glFenceSync = stub_fence;
    epoxy_glClientWaitSync = stub_wait; epoxy_glGetError = stub_err;
}
#ifdef BENCH_VK
/* ---- the null Vulkan ---- */
/* Commands (counted), then what goes with them and answers yes. The memory and the objects stay the driver's. */
#define VK_VOIDS(X) X(CmdPipelineBarrier) X(CmdCopyBufferToImage) X(CmdCopyImageToBuffer) X(CmdCopyImage) X(CmdBlitImage) \
 X(CmdClearColorImage) X(CmdClearDepthStencilImage) X(CmdBeginRenderPass) X(CmdEndRenderPass) X(CmdClearAttachments) \
 X(CmdBindPipeline) X(CmdSetViewport) X(CmdSetScissor) X(CmdPushConstants) X(CmdDraw) X(UpdateDescriptorSets) \
 X(CmdBindDescriptorSets) X(CmdBindVertexBuffers) X(CmdSetBlendConstants) X(CmdSetDepthBias) \
 X(CmdSetStencilCompareMask) X(CmdSetStencilWriteMask) X(CmdSetStencilReference) X(CmdSetLineWidth) X(CmdDrawIndexed) \
 X(CmdBindIndexBuffer) X(CmdResetQueryPool) X(CmdBeginQuery) X(CmdEndQuery) X(CmdWriteTimestamp)
#define VK_YES(X) X(QueueSubmit) X(ResetCommandPool) X(BeginCommandBuffer) X(EndCommandBuffer) X(ResetFences) \
 X(WaitForFences) X(GetFenceStatus) X(ResetDescriptorPool)
#define X(n) V_##n,
enum { VK_VOIDS(X) VK_YES(X) V_AllocateDescriptorSets, V_N };
#undef X
static uint64_t s_vcalls[V_N];
static const char *s_vn[] = {
#define X(n) #n,
VK_VOIDS(X) VK_YES(X) "AllocateDescriptorSets" };
#undef X
#define X(n) static void vstub_##n(void) { s_vcalls[V_##n]++; }
VK_VOIDS(X)
#undef X
#define X(n) static VkResult vstub_##n(void) { s_vcalls[V_##n]++; return VK_SUCCESS; }
VK_YES(X)
#undef X
static VkResult vstub_sets(VkDevice d, const VkDescriptorSetAllocateInfo *a, VkDescriptorSet *o)
{ static uintptr_t n = 4096; uint32_t i; (void)d; s_vcalls[V_AllocateDescriptorSets]++; for (i = 0; i < a->descriptorSetCount; i++) o[i] = (VkDescriptorSet)(n += 16); return VK_SUCCESS; }
static void null_vk(void)
{
    vk.DeviceWaitIdle(vk.device);
    if (getenv("REALVK")) { *(void **)&vk.QueueSubmit = (void *)vstub_QueueSubmit; *(void **)&vk.WaitForFences = (void *)vstub_WaitForFences; *(void **)&vk.GetFenceStatus = (void *)vstub_GetFenceStatus; return; }
#define X(n) *(void **)&vk.n = (void *)vstub_##n;
    VK_VOIDS(X) VK_YES(X)
#undef X
    vk.AllocateDescriptorSets = vstub_sets;
}
#endif
static int s_vulkan;
static uint32_t rng = 1;
static uint32_t rnd(void) { return rng = rng * 1103515245u + 12345u, rng >> 8; }
static void put_vb(uint32_t at, uint32_t nv) { uint32_t i, k; for (i = 0; i < nv; i++) for (k = 0; k < 8; k++) { float f = (float)(rnd() % 640); memcpy(s_mem + at + 32 * i + 4 * k, &f, 4); } }
static void batch(uint32_t vb, uint32_t nv, uint32_t ni, uint32_t tex, uint32_t seed, int dyn_ix)
{
    uint32_t k, a = seed * 2654435761u;
    m(0x1B00, TEX + tex * 0x8000);                              /* texture 0: 64x64 A8R8G8B8 swizzled */
    m(0x1720, vb); m(0x172C, vb + 12); m(0x1744, vb + 16);
    for (k = 0; k < 8; k++) mf(0x0680 + 4 * k, (float)((seed + k) % 97));
    m(0x0340, seed & 0x7F);
    m(0x17FC, 5);
    for (k = 0; k < ni; k += 2) { uint32_t x, y; a = a * 1103515245u + 12345u + (uint32_t)dyn_ix; x = (a >> 8) % nv; y = (a >> 18) % nv; if (s_pb && !k) w(0x40000000u | (ni + 1) / 2 << 18 | 0x1800); if (s_pb) w(x | y << 16); else m(0x1800, x | y << 16); }
    m(0x17FC, 0);
}
static void flip(void) { Nv2aPresentSurface now, rd; memset(&now, 0, sizeof now); now.va = FB; now.pitch = 2560; now.bpp = 4; now.format = 8; now.w = 640; now.h = 480; (void)rd; m(0x0130, 0); if (!s_vulkan) gl_flip(); }
static void frame(const char *sc, uint32_t f, uint32_t nb)
{
    uint32_t i, nv = 120, ni = 240;
    s_pb = PB;
    m(0x1D94, 0xF3);
    for (i = 0; i < nb; i++) {
        uint32_t vb = VB + i * 4096, sd = i, dyn = 0;
        if (!strcmp(sc, "small")) { nv = 24; ni = 36; }
        if (!strcmp(sc, "mixed") && i % 10 == 9) {              /* a tenth is dynamic: a 4 MB ring */
            vb = VB + (24u << 20) + ((f * (nb / 10) + i / 10) % 1024) * 4096; put_vb(vb, nv); dyn = f;
        }
        if (!strcmp(sc, "dynamic") && i % 2) {
            vb = VB + (24u << 20) + ((f * (nb / 2) + i / 2) % 1024) * 4096; put_vb(vb, nv); dyn = f;
        }
        if (!strcmp(sc, "walk")) { sd = i + f * 10; vb = VB + (sd % 6000) * 4096; }  /* a camera crossing a level */
        batch(vb, nv, ni, sd % 64, sd, (int)dyn);
    }
    i = s_pb; s_pb = 0;
    nv2a_pb_scan_segment(PB, i);
    flip();
}
static int cmp(const void *a, const void *b) { double x = *(double *)a, y = *(double *)b; return x < y ? -1 : x > y; }
int main(int c, char **v)
{
    const char *sc = c > 1 ? v[1] : "static"; uint32_t nb = c > 2 ? atoi(v[2]) : 1000, nf = c > 3 ? atoi(v[3]) : 300, i, a;
    static const float M[16] = { 320, 0, 0, 320, 0, -240, 0, 240, 0, 0, 1, 0, 0, 0, 0, 1 };
    double *t = malloc(nf * sizeof *t), sum = 0;
    s_mem = calloc(1, MEM_BYTES);
    setenv("RECOMP_PB_EXEC", "1", 1); setenv("RECOMP_GPU", "1", 0); setenv("RECOMP_GPU_SHADER_WAIT_MS", "600000", 1);
#ifdef BENCH_VK
    s_vulkan = !strcmp(getenv("RECOMP_GPU"), "vulkan");
    if (s_vulkan) { if (!nv2a_gpu_install_from_env() || !vk.device) { puts("no Vulkan"); return 77; } }
    else
#endif
    if (!nv2a_gl_install_from_env()) return 1;
    /* As with a window: frames go there, not to guest memory. */
    nv2a_gl_set_display_size(640, 480); setenv("RECOMP_GPU_SCALE", "1", 1);
#ifdef BENCH_VK
    nv2a_gpu_set_display_size(640, 480);
#endif
    m(0x0208, 0x0128); m(0x0200, 640u << 16); m(0x0204, 480u << 16); m(0x020C, 2560 | 2560u << 16); m(0x0210, FB); m(0x0214, 0x00300000);
    m(0x0358, 0x01010101u); m(0x1D94, 0xF3);
    for (i = 0; i < 16; i++) mf(0x0680 + 4 * i, M[i]);
    for (a = 0; a < 16; a++) m(0x1760 + 4 * a, 2);
    m(0x1760, 2 | 3 << 4 | 32 << 8); m(0x176C, 0 | 4 << 4 | 32 << 8); m(0x1784, 2 | 2 << 4 | 32 << 8);
    m(0x1B04, 6u << 24 | 6u << 20 | 1u << 16 | 0x06u << 8 | 2u << 4 | 0x9); m(0x1B08, 0x00010101); m(0x1B0C, 0x4003FFC0); m(0x1B14, 0x02022000);
    m(0x1E70, 1);
    m(0x0300, 1); m(0x033C, 0x204); m(0x1E94, 0); nv2a_gpu_ffp_enable(1);
    for (i = 0; i < 6000; i++) put_vb(VB + i * 4096, 8);
    for (i = 0; i < 64 * 0x8000; i += 4) { uint32_t r = rnd(); memcpy(s_mem + TEX + i, &r, 4); }
    for (i = 0; i < 8; i++) batch(VB + i * 4096, 24, 36, i, i, 0);
    flip();
#ifdef BENCH_VK
    if (s_vulkan) { null_vk(); goto ready; }
#endif
    if (s_init <= 0) { puts("no GL"); return 77; }
    null_gl(); vb_drop_all(); ib_drop_all();
ready:
    for (i = 0; i < 20; i++) frame(sc, i, nb);
    memset(s_calls, 0, sizeof s_calls); s_updata = 0;
#ifdef BENCH_VK
    memset(s_vcalls, 0, sizeof s_vcalls);
#endif
    for (i = 0; i < nf; i++) { uint64_t t0 = xbox_HostNowNs(); frame(sc, 20 + i, nb); t[i] = (xbox_HostNowNs() - t0) / 1e6; sum += t[i]; }
    qsort(t, nf, sizeof *t, cmp);
    printf("%-6s %-8s %u batches: median %.3f p95 %.3f p99 %.3f max %.3f mean %.3f ms/frame | up %.0f KB/f |", s_vulkan ? "vulkan" : "opengl", sc, nb, t[nf / 2], t[nf * 95 / 100], t[nf * 99 / 100], t[nf - 1], sum / nf, s_updata / 1024.0 / nf);
    for (i = 0; i < C_N; i++) if (s_calls[i] / (double)nf >= 0.05) printf(" %s %.1f", s_cn[i], s_calls[i] / (double)nf);
#ifdef BENCH_VK
    for (i = 0; i < V_N; i++) if (s_vcalls[i] / (double)nf >= 0.05) printf(" %s %.1f", s_vn[i], s_vcalls[i] / (double)nf);
#endif
    puts(""); return 0;
}
