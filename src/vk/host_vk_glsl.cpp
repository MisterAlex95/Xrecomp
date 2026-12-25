/* See vk/host_vk_glsl.h. */
#include "host_vk_glsl.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "glslang/Public/ShaderLang.h"
#include "SPIRV/GlslangToSpv.h"

/* What our own shaders may use; the device's limits are Vulkan's business. */
static TBuiltInResource limits()
{
    TBuiltInResource r;

    memset(&r, 0, sizeof r);
    r.maxLights = 32;
    r.maxClipPlanes = 6;
    r.maxTextureUnits = r.maxTextureCoords = 32;
    r.maxVertexAttribs = 64;
    r.maxVertexUniformComponents = r.maxFragmentUniformComponents = 4096;
    r.maxVertexUniformVectors = r.maxFragmentUniformVectors = 1024;
    r.maxVaryingFloats = r.maxVaryingComponents = 60;
    r.maxVaryingVectors = r.maxVertexOutputVectors = r.maxFragmentInputVectors = 15;
    r.maxVertexOutputComponents = r.maxFragmentInputComponents = 64;
    r.maxVertexTextureImageUnits = r.maxTextureImageUnits = 16;
    r.maxCombinedTextureImageUnits = 32;
    r.maxDrawBuffers = 4;
    r.minProgramTexelOffset = -8;
    r.maxProgramTexelOffset = 7;
    r.maxClipDistances = r.maxCullDistances = r.maxCombinedClipAndCullDistances = 8;
    r.maxSamples = 4;
    r.limits.nonInductiveForLoops = r.limits.whileLoops = r.limits.doWhileLoops = 1;
    r.limits.generalUniformIndexing = r.limits.generalAttributeMatrixVectorIndexing = 1;
    r.limits.generalVaryingIndexing = r.limits.generalSamplerIndexing = 1;
    r.limits.generalVariableIndexing = r.limits.generalConstantMatrixVectorIndexing = 1;
    return r;
}

/* The names and lines, which a driver only reads past, out of a module of n words. Returns what is left of it. */
static size_t strip(unsigned int *w, size_t n)
{
    size_t at = 5, to = 5, k;

    while (at < n) {
        const unsigned int op = w[at] & 0xFFFF, len = w[at] >> 16;
        if (!len || at + len > n)
            return 0;
        /* OpSourceContinued, OpSource, OpSourceExtension, OpName, OpMemberName, OpString, OpLine, OpNoLine,
         * OpModuleProcessed */
        if (!((op >= 2 && op <= 8) || op == 317 || op == 330))
            for (k = 0; k < len; k++)
                w[to++] = w[at + k];
        at += len;
    }
    return n < 5 ? 0 : to;
}

extern "C" uint32_t *host_vk_glsl(const char *text, int fragment, size_t *bytes, char *log, size_t n)
{
    static const bool ready = glslang::InitializeProcess();    /* once, whatever the thread; never undone */
    static const TBuiltInResource res = limits();
    const EShMessages rules = (EShMessages)(EShMsgSpvRules | EShMsgVulkanRules);
    const EShLanguage stage = fragment ? EShLangFragment : EShLangVertex;
    glslang::TShader shader(stage);
    glslang::TProgram program;
    std::vector<unsigned int> code;
    uint32_t *out;

    *bytes = 0;
    if (n)
        log[0] = 0;
    if (!ready)
        return NULL;
    shader.setStrings(&text, 1);
    shader.setEnvInput(glslang::EShSourceGlsl, stage, glslang::EShClientVulkan, 100);
    shader.setEnvClient(glslang::EShClientVulkan, glslang::EShTargetVulkan_1_1);
    shader.setEnvTarget(glslang::EShTargetSpv, glslang::EShTargetSpv_1_3);
    if (!shader.parse(&res, 450, false, rules)) {
        snprintf(log, n, "%s", shader.getInfoLog());
        return NULL;
    }
    program.addShader(&shader);
    if (!program.link(rules)) {
        snprintf(log, n, "%s", program.getInfoLog());
        return NULL;
    }
    glslang::GlslangToSpv(*program.getIntermediate(stage), code);
    code.resize(strip(code.data(), code.size()));
    out = code.empty() ? NULL : (uint32_t *)malloc(code.size() * sizeof code[0]);
    if (!out)
        return NULL;
    *bytes = code.size() * sizeof code[0];
    memcpy(out, code.data(), *bytes);
    return out;
}
