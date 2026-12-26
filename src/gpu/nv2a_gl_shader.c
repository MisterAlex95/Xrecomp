/**
 * Register combiners to GLSL. See nv2a_gl_shader.h.
 *
 * Every rule here is a transcription of the CPU code that draws the same
 * pixel; the comments name the function each block mirrors.
 */
#include "nv2a_gl_shader.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

void nv2a_gl_shader_key(const Nv2aPixelState *ps, const Nv2aRenderState *rs,
                        const uint32_t tex_kind[4], Nv2aGlShaderKey *key)
{
    uint32_t s, n;

    memset(key, 0, sizeof *key);
    key->shade = ps->shade;
    for (s = 0; s < 4; s++)
        key->tex_kind[s] = tex_kind[s];
    if (ps->shade == NV2A_SHADE_COMBINERS) {
        n = ps->rc.control & 0xFF;
        if (n > 8)
            n = 8;
        key->stages = n;
        key->flags = ps->rc.control >> 8;
        for (s = 0; s < n; s++) {
            key->color_icw[s] = ps->rc.color_icw[s];
            key->alpha_icw[s] = ps->rc.alpha_icw[s];
            key->color_ocw[s] = ps->rc.color_ocw[s];
            key->alpha_ocw[s] = ps->rc.alpha_ocw[s];
        }
        key->final0 = ps->rc.final0;
        key->final1 = ps->rc.final1;
        key->stage_program = ps->rc.stage_program & 0xFFFFF;
        for (s = 0; s < 4; s++)
            if (((key->stage_program >> (s * 5)) & 0x1F) == 5)
                key->clip_plane_mode = ps->clip_plane_mode;
        for (s = 1; s < 4; s++) {
            uint32_t mode = (key->stage_program >> (s * 5)) & 0x1F, src, smode;
            const Nv2aTexture *t;
            int in = nv2a_stage_input(ps->other_stage_input, (int)s);
            if (nv2a_stage_mode_dot(mode))
                key->dot_map[s] = 0x10 | ((ps->dot_mapping >> ((s - 1) * 4)) & 7);
            if (in >= 0 && (nv2a_stage_mode_dot(mode) || mode == 0x0F || mode == 0x10))
                key->dep_src[s] = 0x10 | (uint32_t)in;
            if (mode != 6 && mode != 7)
                continue;
            if (in < 0)
                continue;                   /* not fetched yet: reads zero */
            src = (uint32_t)in;
            key->bump_src[s] = 0x10 | src;
            smode = (key->stage_program >> (src * 5)) & 0x1F;
            t = &ps->stage[src].tex;
            if ((smode == 1 || smode == 2) && tex_kind[src] == NV2A_GL_TEX_2D
                && ps->stage[src].valid) {
                uint32_t mag = (t->filter >> 24) & 0xF, min = (t->filter >> 16) & 0xFF;
                key->bump_fetch[src] = NV2A_GL_DSDT_TEXEL
                    | (mag == 2 || min == 2 || min == 4 || min == 6 ? NV2A_GL_DSDT_LINEAR : 0)
                    | (t->addr_u == 1 ? NV2A_GL_DSDT_WRAP_U : 0)
                    | (t->addr_v == 1 ? NV2A_GL_DSDT_WRAP_V : 0);
            }
        }
    }
    if (ps->shade == NV2A_SHADE_COMBINERS)
        for (s = 0; s < 4; s++) {
            uint32_t mode = (key->stage_program >> (s * 5)) & 0x1F, b, src = 0;
            for (b = 1; b < 4; b++)
                if ((key->bump_src[b] & 0x10) && (key->bump_src[b] & 0xF) == s)
                    src = 1;
            if (mode >= 1 && mode <= 3 && tex_kind[s] != NV2A_GL_TEX_NONE
                && tex_kind[s] != NV2A_GL_TEX_SHADOW16 && tex_kind[s] != NV2A_GL_TEX_SHADOW24
                && !src && ps->stage[s].valid)
                key->tex_signed[s] = ps->stage[s].tex.filter >> 28;
        }
    /* alpha_test_pass(): ALWAYS and anything unknown pass, so they are "off".
     * The screen-space path never alpha-tests. */
    if (rs->alpha_test_enable && ps->shade != NV2A_SHADE_REPLACE
        && rs->alpha_func >= 0x200 && rs->alpha_func <= 0x206)
        key->alpha_func = rs->alpha_func;
}

uint64_t nv2a_gl_shader_key_hash(const Nv2aGlShaderKey *key)
{
    /* Once a draw: eight bytes at a time (the key is 32-bit words, and lives
     * in memory only, so the value may differ between versions). */
    const unsigned char *p = (const unsigned char *)key;
    uint64_t h = 1469598103934665603ull, w;
    size_t i;

    for (i = 0; i + 8 <= sizeof *key; i += 8) {
        memcpy(&w, p + i, 8);
        h = (h ^ w) * 0xFF51AFD7ED558CCDull;
        h ^= h >> 32;
    }
    for (; i < sizeof *key; i++)
        h = (h ^ p[i]) * 1099511628211ull;
    return h ^ (h >> 32);
}

const char *nv2a_gl_glsl_header(int gles)
{
    /* GLSL ES 3.00 defaults samplers to lowp (and sampler2DShadow to
     * nothing): texel values and cube/projective lookups at full precision,
     * as on desktop. */
    return gles ? "#version 300 es\nprecision highp float;\nprecision highp int;\n"
                  "precision highp sampler2D;\nprecision highp samplerCube;\n"
                  "precision highp sampler2DShadow;\nprecision highp sampler3D;\n"
                : "#version 330 core\n";
}

const char *nv2a_gl_vertex_body(void)
{
    return
        "layout(location = 0) in vec4 a_pos;\n"
        "layout(location = 1) in vec4 a_d0;\n"
        "layout(location = 2) in vec4 a_d1;\n"
        "layout(location = 3) in float a_fog;\n"
        "layout(location = 4) in vec4 a_t0;\n"
        "layout(location = 5) in vec4 a_t1;\n"
        "layout(location = 6) in vec4 a_t2;\n"
        "layout(location = 7) in vec4 a_t3;\n"
        "uniform vec4 u_vp;\n"
        "uniform float u_psize;\n"
        "out vec4 v_d0;\nout vec4 v_d1;\nout float v_fog;\n"
        "out vec4 v_t0;\nout vec4 v_t1;\nout vec4 v_t2;\nout vec4 v_t3;\n"
        "void main() {\n"
        /* Surface pixels and window z back to clip space, times w so the
         * divide gives them back and every varying is interpolated with 1/w,
         * as the CPU rasteriser interpolates texture coordinates. Row y of
         * the surface is row y of the render target: no flip anywhere. */
        "  float w = a_pos.w;\n"
        "  gl_Position = vec4((a_pos.x * u_vp.x - 1.0) * w,\n"
        "                     (a_pos.y * u_vp.y - 1.0) * w,\n"
        "                     (a_pos.z * u_vp.z - 1.0) * w, w);\n"
        /* u_vp.w = 1 where the context has no depth clamp (GLES without
         * GL_EXT_depth_clamp): clamp z per vertex instead, so window z
         * outside the zeta range is not clipped away. Per vertex, not per
         * fragment: a triangle crossing the range gets a slightly different
         * depth slope than with real depth clamp. */
        "  if (u_vp.w > 0.5)\n"
        "    gl_Position.z = clamp(gl_Position.z, -w, w);\n"
        "  v_d0 = a_d0; v_d1 = a_d1; v_fog = a_fog;\n"
        "  v_t0 = a_t0; v_t1 = a_t1; v_t2 = a_t2; v_t3 = a_t3;\n"
        /* Points (XBA-120): SET_POINT_SIZE in surface pixels, clamped by
         * the back end to the context's range. */
        "  gl_PointSize = u_psize;\n"
        "}\n";
}

/* ---- a small string builder ------------------------------------------- */

typedef struct {
    char *buf;
    size_t cap, len;
    int overflow;
} Sb;

static void sb(Sb *b, const char *fmt, ...)
{
    va_list ap;
    int n;

    if (b->overflow)
        return;
    va_start(ap, fmt);
    n = vsnprintf(b->buf + b->len, b->cap - b->len, fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n >= b->cap - b->len) {
        b->overflow = 1;
        return;
    }
    b->len += (size_t)n;
}

/* ---- combiner operands (nv2a_combiner.c read_rgb / read_alpha / map_in) */

static const char *map_fmt(uint32_t byte)
{
    switch ((byte >> 5) & 7) {
    case 0:  return "max(%s, 0.0)";                       /* unsigned identity */
    case 1:  return "(1.0 - clamp(%s, 0.0, 1.0))";        /* unsigned invert   */
    case 2:  return "(2.0 * max(%s, 0.0) - 1.0)";         /* expand normal     */
    case 3:  return "(-2.0 * max(%s, 0.0) + 1.0)";        /* expand negate     */
    case 4:  return "(max(%s, 0.0) - 0.5)";               /* half-bias normal  */
    case 5:  return "(-max(%s, 0.0) + 0.5)";              /* half-bias negate  */
    case 6:  return "(%s)";                               /* signed identity   */
    default: return "(-(%s))";                            /* signed negate     */
    }
}

static void emit_rgb(Sb *b, const char *name, uint32_t byte)
{
    char src[32];

    byte &= 0xFF;
    if (byte & 0x10)
        snprintf(src, sizeof src, "vec3(R%u.a)", byte & 0xF);
    else
        snprintf(src, sizeof src, "R%u.rgb", byte & 0xF);
    sb(b, "    vec3 %s = ", name);
    sb(b, map_fmt(byte), src);
    sb(b, ";\n");
}

static void emit_alpha(Sb *b, const char *name, uint32_t byte)
{
    char src[16];

    byte &= 0xFF;
    snprintf(src, sizeof src, "R%u.%c", byte & 0xF, (byte & 0x10) ? 'a' : 'b');
    sb(b, "    float %s = ", name);
    sb(b, map_fmt(byte), src);
    sb(b, ";\n");
}

/* map_out(): output scale and bias. */
static const char *out_fmt(uint32_t mapping)
{
    switch (mapping) {
    case 0x08: return "(%s - 0.5)";
    case 0x10: return "(%s * 2.0)";
    case 0x18: return "((%s - 0.5) * 2.0)";
    case 0x20: return "(%s * 4.0)";
    case 0x30: return "(%s * 0.5)";
    default:   return "%s";
    }
}

static void emit_clamped(Sb *b, const char *type, const char *name,
                         uint32_t mapping, const char *src)
{
    sb(b, "    %s %s = clamp(", type, name);
    sb(b, out_fmt(mapping), src);
    sb(b, ", -1.0, 1.0);\n");
}

/* One general combiner stage (nv2a_rc_eval, the loop body). */
static void emit_stage(Sb *b, const Nv2aGlShaderKey *k, uint32_t s)
{
    uint32_t icw = k->color_icw[s], ocw = k->color_ocw[s];
    uint32_t aicw = k->alpha_icw[s], aocw = k->alpha_ocw[s];
    uint32_t fl = ocw >> 12, afl = aocw >> 12, d;

    sb(b, "  {\n");
    /* One c0/c1 for every stage, or one per stage. */
    sb(b, "    R1 = u_c0[%u]; R2 = u_c1[%u];\n",
       (k->flags & 0x010) ? s : 0u, (k->flags & 0x100) ? s : 0u);
    if ((fl & 4) || (afl & 4)) {
        if (k->flags & 1)
            sb(b, "    bool mux = R12.a >= 0.5;\n");
        else
            sb(b, "    bool mux = (int(R12.a * 255.0) & 1) != 0;\n");
    }
    /* Both portions read before either writes. */
    emit_rgb(b, "A", icw >> 24); emit_rgb(b, "B", icw >> 16);
    emit_rgb(b, "C", icw >> 8);  emit_rgb(b, "D", icw);
    emit_alpha(b, "aA", aicw >> 24); emit_alpha(b, "aB", aicw >> 16);
    emit_alpha(b, "aC", aicw >> 8);  emit_alpha(b, "aD", aicw);

    sb(b, "    vec3 pab = %s;\n", (fl & 2) ? "vec3(dot(A, B))" : "A * B");
    sb(b, "    vec3 pcd = %s;\n", (fl & 1) ? "vec3(dot(C, D))" : "C * D");
    sb(b, "    vec3 psum = %s;\n", (fl & 4) ? "(mux ? pcd : pab)" : "pab + pcd");
    emit_clamped(b, "vec3", "ab", fl & 0x38, "pab");
    emit_clamped(b, "vec3", "cd", fl & 0x38, "pcd");
    emit_clamped(b, "vec3", "ms", fl & 0x38, "psum");
    sb(b, "    float qab = aA * aB, qcd = aC * aD;\n");
    sb(b, "    float qsum = %s;\n", (afl & 4) ? "(mux ? qcd : qab)" : "qab + qcd");
    emit_clamped(b, "float", "aab", afl & 0x38, "qab");
    emit_clamped(b, "float", "acd", afl & 0x38, "qcd");
    emit_clamped(b, "float", "ams", afl & 0x38, "qsum");

    /* RGB destinations; blue-to-alpha also writes the destination's .a. */
    if ((d = (ocw >> 4) & 0xF) != 0) {
        sb(b, "    R%u.rgb = ab;\n", d);
        if (fl & 0x80) sb(b, "    R%u.a = ab.b;\n", d);
    }
    if ((d = ocw & 0xF) != 0) {
        sb(b, "    R%u.rgb = cd;\n", d);
        if (fl & 0x40) sb(b, "    R%u.a = cd.b;\n", d);
    }
    if ((d = (ocw >> 8) & 0xF) != 0)
        sb(b, "    R%u.rgb = ms;\n", d);
    if ((d = (aocw >> 4) & 0xF) != 0) sb(b, "    R%u.a = aab;\n", d);
    if ((d = aocw & 0xF) != 0)        sb(b, "    R%u.a = acd;\n", d);
    if ((d = (aocw >> 8) & 0xF) != 0) sb(b, "    R%u.a = ams;\n", d);
    /* Register 0 is zero whatever was "written" to it. */
    sb(b, "    R0 = vec4(0.0);\n  }\n");
}

/* The final combiner (nv2a_rc_eval, after the loop). */
static void emit_final(Sb *b, const Nv2aGlShaderKey *k)
{
    uint32_t f0 = k->final0, f1 = k->final1, ff = f1 & 0xFF;

    sb(b, "  R1 = u_fc0; R2 = u_fc1;\n");
    sb(b, "  {\n    vec3 fa = %s;\n    vec3 fb = %s;\n",
       (ff & 0x40) ? "1.0 - R5.rgb" : "R5.rgb",
       (ff & 0x20) ? "1.0 - R12.rgb" : "R12.rgb");
    sb(b, "    R14 = vec4(%s, 0.0);\n  }\n",
       (ff & 0x80) ? "clamp(fa + fb, 0.0, 1.0)" : "fa + fb");
    sb(b, "  {\n");
    emit_rgb(b, "E", f1 >> 24);
    emit_rgb(b, "F", f1 >> 16);
    sb(b, "    R15 = vec4(E * F, 0.0);\n  }\n");
    sb(b, "  {\n");
    emit_rgb(b, "A", f0 >> 24); emit_rgb(b, "B", f0 >> 16);
    emit_rgb(b, "C", f0 >> 8);  emit_rgb(b, "D", f0);
    emit_alpha(b, "G", f1 >> 8);
    sb(b, "    o = vec4(D + C * (1.0 - A) + B * A, G);\n  }\n");
}

/* Stage st's dot mapping applied to its input stage's texel (the
 * dot_mapping rule in nv2a_backend.h): mapping 0 reads T (after the
 * filter's signed channels), the others U, the texel as fetched. */
static void emit_dotmap(Sb *b, const Nv2aGlShaderKey *k, uint32_t st)
{
    uint32_t src = k->dep_src[st] & 0xF, m = k->dot_map[st] & 7;
    char t[8];

    if (!(k->dep_src[st] & 0x10)) {
        sb(b, "vec3(0.0)");
        return;
    }
    snprintf(t, sizeof t, "%c%u", m && k->tex_signed[src] ? 'U' : 'T', src);
    switch (m) {
    case 0:  sb(b, "%s.rgb", t); break;
    case 1:  sb(b, "nv_m1(%s.rgb)", t); break;
    case 2:  sb(b, "nv_m2(%s.rgb)", t); break;
    case 3:  sb(b, "nv_m3(%s.rgb)", t); break;
    case 4:  sb(b, "vec3(%s.gb, 1.0)", t); break;
    case 5:  sb(b, "nv_hemi(nv_m1(%s.gbb).xy)", t); break;
    case 6:  sb(b, "nv_hemi(nv_m2(%s.gbb).xy)", t); break;
    default: sb(b, "nv_hemi(nv_m3(%s.gbb).xy)", t); break;
    }
}

/* P<st>: the stage's dot of its s, t, r with the mapped input texel. */
static void emit_dot(Sb *b, const Nv2aGlShaderKey *k, uint32_t st)
{
    sb(b, "  P%u = dot(v_t%u.xyz, ", st, st);
    emit_dotmap(b, k, st);
    sb(b, ");\n");
}

/* T<st> from a cube map at V<st>; a 2D texture at its x, y (what a CUBEMAP
 * stage does without a cube); white without a texture. */
static void emit_cube(Sb *b, const Nv2aGlShaderKey *k, uint32_t st)
{
    if (k->tex_kind[st] == NV2A_GL_TEX_CUBE)
        sb(b, "  vec4 T%u = texture(u_t%u, V%u, u_lodb[%u]);\n", st, st, st, st);
    else if (k->tex_kind[st] == NV2A_GL_TEX_2D)
        sb(b, "  vec4 T%u = texture(u_t%u, nv_tc(V%u.xy, u_tscale[%u]), u_lodb[%u]);\n",
           st, st, st, st, st);
    else
        sb(b, "  vec4 T%u = vec4(%s);\n", st,
           k->tex_kind[st] == NV2A_GL_TEX_NONE ? "1.0" : "0.0");
}

/* One texture stage's contribution (nv2a_pb_exec.c rc_stage_fetch). */
static void emit_fetch(Sb *b, const Nv2aGlShaderKey *k, uint32_t st)
{
    uint32_t mode = (k->stage_program >> (st * 5)) & 0x1F, kind = k->tex_kind[st], j;

    switch (mode) {
    case 0:                                       /* NONE */
        sb(b, "  vec4 T%u = vec4(0.0, 0.0, 0.0, 1.0);\n", st);
        return;
    case 1: case 2:                               /* PROJECT2D / 3D */
        if (kind == NV2A_GL_TEX_SHADOW16 || kind == NV2A_GL_TEX_SHADOW24) {
            /* xemu psh.c psh_append_shadowmap: PROJECT3D compares the
             * stored depth with r/q clamped to the depth format's range
             * (the sampler's compare function: SET_SHADOW_DEPTH_FUNC with
             * its operands swapped, nv2a_gl.c bind_shadow); PROJECT2D
             * compares with 0. Window depth is stored as z/zmax, so the
             * reference is normalised the same way. */
            const char *zmax = kind == NV2A_GL_TEX_SHADOW16 ? "65535.0" : "16777215.0";
            sb(b, "  float q%u = v_t%u.w != 0.0 ? v_t%u.w : 1.0;\n", st, st, st);
            if (mode == 2)
                sb(b, "  float r%u = clamp(v_t%u.z / q%u, 0.0, %s) / %s;\n",
                   st, st, st, zmax, zmax);
            else
                sb(b, "  float r%u = 0.0;\n", st);
            sb(b, "  vec4 T%u = vec4(texture(u_t%u, vec3(nv_tc(v_t%u.xy / q%u, u_tscale[%u]), r%u)));\n",
               st, st, st, st, st, st);
            return;
        }
        if (kind == NV2A_GL_TEX_NONE) {
            sb(b, "  vec4 T%u = vec4(1.0);\n", st);  /* unusable: white */
            return;
        }
        if (kind == NV2A_GL_TEX_3D) {
            sb(b, "  float q%u = v_t%u.w != 0.0 ? v_t%u.w : 1.0;\n", st, st, st);
            sb(b, "  vec4 T%u = texture(u_t%u, vec3(nv_tc(v_t%u.xy / q%u, u_tscale[%u]), v_t%u.z / q%u),"
                  " u_lodb[%u]);\n", st, st, st, st, st, st, st, st);
            return;
        }
        sb(b, "  float q%u = v_t%u.w != 0.0 ? v_t%u.w : 1.0;\n", st, st, st);
        sb(b, "  vec4 T%u = texture(u_t%u, nv_tc(v_t%u.xy / q%u, u_tscale[%u]), u_lodb[%u]);\n",
           st, st, st, st, st, st);
        return;
    case 3:                                       /* CUBEMAP */
        if (kind == NV2A_GL_TEX_CUBE)
            sb(b, "  vec4 T%u = texture(u_t%u, v_t%u.xyz, u_lodb[%u]);\n", st, st, st, st);
        else if (kind == NV2A_GL_TEX_2D)          /* not a cube: plain 2D, no divide */
            sb(b, "  vec4 T%u = texture(u_t%u, nv_tc(v_t%u.xy, u_tscale[%u]), u_lodb[%u]);\n",
               st, st, st, st, st);
        else
            sb(b, "  vec4 T%u = vec4(1.0);\n", st);
        return;
    case 4:                                       /* PASSTHRU */
        sb(b, "  vec4 T%u = clamp(v_t%u, 0.0, 1.0);\n", st, st);
        return;
    case 5:                                       /* CLIPPLANE */
        for (j = 0; j < 4; j++) {
            int ge = (k->clip_plane_mode >> (st * 4 + j)) & 1;
            sb(b, "  if (v_t%u[%u] %s 0.0) discard;\n", st, j, ge ? ">=" : "<");
        }
        sb(b, "  vec4 T%u = vec4(0.0);\n", st);
        return;
    case 6: case 7: {                             /* BUMPENVMAP[_LUM] */
        /* xemu psh.c: dU, dV the input texel's blue and green as signed
         * bytes, L its red; coordinates (not divided by q) plus the matrix
         * times (dU, dV); mode 7 scales the texel by scale * L + offset.
         * rc_stage_fetch does the same on the CPU. */
        uint32_t src = k->bump_src[st] & 0xF, f = k->bump_fetch[src];
        if (!(k->bump_src[st] & 0x10)) {
            sb(b, "  vec4 T%u = vec4(0.0);\n", st);
            return;
        }
        if (f & NV2A_GL_DSDT_TEXEL)
            sb(b, "  vec3 B%u = nv_dsdtl(u_t%u, nv_tc(v_t%u.xy / q%u, u_tscale[%u]), %s, bvec2(%s, %s));\n",
               st, src, src, src, src, (f & NV2A_GL_DSDT_LINEAR) ? "true" : "false",
               (f & NV2A_GL_DSDT_WRAP_U) ? "true" : "false",
               (f & NV2A_GL_DSDT_WRAP_V) ? "true" : "false");
        else
            sb(b, "  vec3 B%u = vec3(nv_s8(T%u.b), nv_s8(T%u.g), T%u.r);\n",
               st, src, src, src);
        if (kind != NV2A_GL_TEX_2D) {
            sb(b, "  vec4 T%u = vec4(1.0);\n", st);  /* unusable: white */
            return;
        }
        sb(b, "  vec2 D%u = mat2(u_bm[%u].xy, u_bm[%u].zw) * B%u.xy;\n", st, st, st, st);
        sb(b, "  vec4 T%u = texture(u_t%u, nv_tc(v_t%u.xy + D%u, u_tscale[%u]), u_lodb[%u]);\n",
           st, st, st, st, st, st);
        if (mode == 7)
            sb(b, "  T%u *= u_bso[%u].x * B%u.z + u_bso[%u].y;\n", st, st, st, st);
        return;
    }
    case 0x09:                                    /* DOT_ST */
        emit_dot(b, k, st);
        if (kind == NV2A_GL_TEX_2D && st > 0)
            sb(b, "  vec4 T%u = texture(u_t%u, nv_tc(vec2(P%u, P%u), u_tscale[%u]), u_lodb[%u]);\n",
               st, st, st - 1, st, st, st);
        else
            sb(b, "  vec4 T%u = vec4(%s);\n", st, kind == NV2A_GL_TEX_NONE ? "1.0" : "0.0");
        return;
    case 0x0A:                                    /* DOT_ZW */
        emit_dot(b, k, st);
        if (st > 0)
            sb(b, "  ZW = P%u != 0.0 ? P%u / P%u : -1.0;\n", st, st - 1, st);
        sb(b, "  vec4 T%u = vec4(0.0);\n", st);
        return;
    case 0x0B:                                    /* DOT_RFLCT_DIFF */
        emit_dot(b, k, st);
        if (st == 2) {
            /* Stage 3's dot, as it will compute it, from an input already
             * fetched (else zero). */
            sb(b, "  float N%u = 0.0;\n", st);
            if ((k->dot_map[3] & 0x10) && (k->dep_src[3] & 0x10) && (k->dep_src[3] & 0xF) < st) {
                sb(b, "  N%u = dot(v_t3.xyz, ", st);
                emit_dotmap(b, k, 3);
                sb(b, ");\n");
            }
            sb(b, "  vec3 V%u = vec3(P1, P2, N%u);\n", st, st);
            emit_cube(b, k, st);
        } else {
            sb(b, "  vec4 T%u = vec4(0.0);\n", st);
        }
        return;
    case 0x0C: case 0x12:                         /* DOT_RFLCT_SPEC[_CONST] */
        emit_dot(b, k, st);
        if (st == 3) {
            sb(b, "  vec3 N%u = vec3(P1, P2, P3);\n", st);
            if (mode == 0x0C)
                sb(b, "  vec3 E%u = vec3(v_t1.w, v_t2.w, v_t3.w);\n", st);
            else
                sb(b, "  vec3 E%u = u_eye;\n", st);
            sb(b, "  float NN%u = dot(N%u, N%u);\n", st, st, st);
            sb(b, "  vec3 V%u = NN%u != 0.0 ? 2.0 * N%u * dot(N%u, E%u) / NN%u - E%u : -E%u;\n",
               st, st, st, st, st, st, st, st);
            emit_cube(b, k, st);
        } else {
            sb(b, "  vec4 T%u = vec4(0.0);\n", st);
        }
        return;
    case 0x0D:                                    /* DOT_STR_3D */
        emit_dot(b, k, st);
        if (st == 3 && kind == NV2A_GL_TEX_3D)
            sb(b, "  vec4 T%u = texture(u_t%u, vec3(nv_tc(vec2(P1, P2), u_tscale[%u]), P3), u_lodb[%u]);\n",
               st, st, st, st);
        else if (st == 3 && kind == NV2A_GL_TEX_2D)
            sb(b, "  vec4 T%u = texture(u_t%u, nv_tc(vec2(P1, P2), u_tscale[%u]), u_lodb[%u]);\n",
               st, st, st, st);
        else
            sb(b, "  vec4 T%u = vec4(%s);\n", st, kind == NV2A_GL_TEX_NONE ? "1.0" : "0.0");
        return;
    case 0x0E:                                    /* DOT_STR_CUBE */
        emit_dot(b, k, st);
        if (st == 3) {
            sb(b, "  vec3 V%u = vec3(P1, P2, P3);\n", st);
            emit_cube(b, k, st);
        } else {
            sb(b, "  vec4 T%u = vec4(0.0);\n", st);
        }
        return;
    case 0x0F: case 0x10:                         /* DPNDNT_AR / _GB */
        if (kind == NV2A_GL_TEX_2D) {
            if (k->dep_src[st] & 0x10)
                sb(b, "  vec4 T%u = texture(u_t%u, nv_tc(T%u.%s, u_tscale[%u]), u_lodb[%u]);\n",
                   st, st, k->dep_src[st] & 0xF, mode == 0x0F ? "ar" : "gb", st, st);
            else
                sb(b, "  vec4 T%u = texture(u_t%u, vec2(0.0), u_lodb[%u]);\n", st, st, st);
        } else {
            sb(b, "  vec4 T%u = vec4(%s);\n", st, kind == NV2A_GL_TEX_NONE ? "1.0" : "0.0");
        }
        return;
    case 0x11:                                    /* DOTPRODUCT */
        emit_dot(b, k, st);
        sb(b, "  vec4 T%u = vec4(0.0);\n", st);
        return;
    default:
        /* BRDF (8) and codes that are not modes: zero, on the CPU path too. */
        sb(b, "  vec4 T%u = vec4(0.0);\n", st);
        return;
    }
}

/* Helpers for bump-env stages: a byte as the hardware's signed texel
 * component (two's complement over 127, xemu's sign3), and dU, dV, L
 * of a 2D texture texel by texel, signed before the bilinear blend. */
static void emit_bump_helpers(Sb *b)
{
    sb(b, "float nv_s8(float x) {\n"
          "  x = floor(x * 255.0 + 0.5);\n"
          "  return (x >= 128.0 ? x - 256.0 : x) / 127.0;\n"
          "}\n"
          "ivec2 nv_addr(ivec2 c, ivec2 sz, bvec2 wrap) {\n"
          "  ivec2 m = c - sz * ivec2(floor(vec2(c) / vec2(sz)));\n"
          "  ivec2 l = clamp(c, ivec2(0), sz - 1);\n"
          "  return ivec2(wrap.x ? m.x : l.x, wrap.y ? m.y : l.y);\n"
          "}\n"
          "vec3 nv_dsdtl(sampler2D s, vec2 uv, bool lin, bvec2 wrap) {\n"
          "  ivec2 sz = textureSize(s, 0);\n"
          "  vec2 p = uv * vec2(sz) - (lin ? 0.5 : 0.0);\n"
          "  ivec2 i0 = ivec2(floor(p));\n"
          "  vec2 f = lin ? p - floor(p) : vec2(0.0);\n"
          "  vec3 acc = vec3(0.0);\n"
          "  for (int k = 0; k < 4; k++) {\n"
          "    ivec2 o = ivec2(k & 1, k >> 1);\n"
          "    float w = (o.x == 1 ? f.x : 1.0 - f.x) * (o.y == 1 ? f.y : 1.0 - f.y);\n"
          "    if (w == 0.0) continue;\n"
          "    vec4 t = texelFetch(s, nv_addr(i0 + o, sz, wrap), 0);\n"
          "    acc += w * vec3(nv_s8(t.b), nv_s8(t.g), t.r);\n"
          "  }\n"
          "  return acc;\n"
          "}\n");
}

/* The dot mappings (nv2a_backend.h; xemu psh.c sign1, sign2, sign3), on
 * the byte each channel holds. */
static void emit_dot_helpers(Sb *b)
{
    sb(b, "vec3 nv_m1(vec3 c) {\n"
          "  return (floor(c * 255.0 + 0.5) - 128.0) / 127.0;\n"
          "}\n"
          "vec3 nv_m2(vec3 c) {\n"
          "  vec3 x = floor(c * 255.0 + 0.5);\n"
          "  return mix((x + 0.5) / 127.5, (x - 255.5) / 127.5, step(128.0, x));\n"
          "}\n"
          "vec3 nv_m3(vec3 c) {\n"
          "  vec3 x = floor(c * 255.0 + 0.5);\n"
          "  return mix(x, x - 256.0, step(128.0, x)) / 127.0;\n"
          "}\n"
          "vec3 nv_hemi(vec2 h) {\n"
          "  return vec3(h, sqrt(max(1.0 - dot(h, h), 0.0)));\n"
          "}\n");
}

static void emit_alpha_test(Sb *b, uint32_t func)
{
    const char *op;

    switch (func) {
    case 0x200: sb(b, "  discard;\n"); return;    /* NEVER */
    case 0x201: op = "<";  break;
    case 0x202: op = "=="; break;
    case 0x203: op = "<="; break;
    case 0x204: op = ">";  break;
    case 0x205: op = "!="; break;
    case 0x206: op = ">="; break;
    default: return;
    }
    /* alpha_test_pass(): the alpha in 0..255, rounded, against the ref. */
    sb(b, "  if (!(int(o.a * 255.0 + 0.5) %s int(u_aref))) discard;\n", op);
}

static const char *sampler_type(uint32_t kind)
{
    switch (kind) {
    case NV2A_GL_TEX_CUBE:     return "samplerCube";
    case NV2A_GL_TEX_3D:       return "sampler3D";
    case NV2A_GL_TEX_SHADOW16:
    case NV2A_GL_TEX_SHADOW24: return "sampler2DShadow";
    default:                   return "sampler2D";
    }
}

void nv2a_gl_tex_edge(const Nv2aTexture *t, uint32_t w, uint32_t h, float sc, float s[4])
{
    s[2] = t && t->addr_u >= 3 && t->width < w ? ((float)t->width * sc - 0.5f) / ((float)w * sc) : 1e9f;
    s[3] = t && t->addr_v >= 3 && t->height < h ? ((float)t->height * sc - 0.5f) / ((float)h * sc) : 1e9f;
}

/* What the shader reads and writes, for GL and for Vulkan. */
static void emit_io_gl(Sb *b, const Nv2aGlShaderKey *k)
{
    uint32_t st;

    sb(b, "%sin vec4 v_d0;\n%sin vec4 v_d1;\nin float v_fog;\n"
          "in vec4 v_t0;\nin vec4 v_t1;\nin vec4 v_t2;\nin vec4 v_t3;\n", k->flat ? "flat " : "", k->flat ? "flat " : "");
    for (st = 0; st < 4; st++)
        sb(b, "uniform %s u_t%u;\n", sampler_type(k->tex_kind[st]), st);
    sb(b, "uniform vec4 u_tscale[4];\nuniform vec4 u_c0[8];\nuniform vec4 u_c1[8];\n"
          "uniform vec4 u_fc0;\nuniform vec4 u_fc1;\nuniform vec4 u_fogc;\n"
          "uniform float u_aref;\n"
          "uniform vec4 u_bm[4];\nuniform vec2 u_bso[4];\n"
          "uniform vec4 u_lodb;\nuniform vec3 u_eye;\n"
          "layout(location = 0) out vec4 o_color;\n");
    /* Point sprites: every stage's coordinates are the position inside the
     * point, (0,0) at its top left -- gl_PointCoord's t runs from the top in
     * window space, and guest row 0 is GL row 0 (no flip), so t is turned
     * over -- divided by the stage's scale, which the fetch multiplies by. */
    if (k->point_sprite)
        for (st = 0; st < 4; st++)
            sb(b, "#define v_t%u vec4(vec2(gl_PointCoord.x, 1.0 - gl_PointCoord.y)"
                  " / u_tscale[%u].xy, 0.0, 1.0)\n", st, st);
}

/* The same names over Vulkan's interface (nv2a_vk_draw.c): locations 0-6, the four textures in set 0, every constant
 * in one block, set 1 (Nv2aVkUniforms). gl_PointCoord's t runs down the image there, as the guest's. */
static void emit_io_vk(Sb *b, const Nv2aGlShaderKey *k)
{
    uint32_t st;

    sb(b, "#version 450\n"
          "layout(location = 0) %sin vec4 v_d0;\nlayout(location = 1) %sin vec4 v_d1;\n"
          "layout(location = 2) in float v_fog;\n", k->flat ? "flat " : "", k->flat ? "flat " : "");
    for (st = 0; st < 4; st++)
        sb(b, "layout(location = %u) in vec4 v_t%u;\n", 3 + st, st);
    for (st = 0; st < 4; st++)
        sb(b, "layout(set = 0, binding = %u) uniform %s u_t%u;\n", st, sampler_type(k->tex_kind[st]), st);
    sb(b, "layout(set = 1, binding = 0, std140) uniform U {\n"
          "  vec4 u_c0[8];\n  vec4 u_c1[8];\n  vec4 u_fc0;\n  vec4 u_fc1;\n  vec4 u_fogc;\n  vec4 u_bm[4];\n"
          /* a column each, a vec4 apart: u_tscale[i] is stage i's pair */
          "  mat4x2 u_bso;\n  mat4 u_tscale;\n"
          "  vec4 u_lodb;\n  vec3 u_eye;\n  float u_aref;\n};\n"
          "layout(location = 0) out vec4 o_color;\n");
    if (k->point_sprite)
        for (st = 0; st < 4; st++)
            sb(b, "#define v_t%u vec4(gl_PointCoord / u_tscale[%u].xy, 0.0, 1.0)\n", st, st);
}

static size_t fragment_body(const Nv2aGlShaderKey *k, char *buf, size_t cap, void (*io)(Sb *, const Nv2aGlShaderKey *))
{
    Sb b;
    uint32_t st, s;

    b.buf = buf; b.cap = cap; b.len = 0; b.overflow = 0;
    if (!cap)
        return 0;
    buf[0] = 0;
    io(&b, k);
    /* A stage's coordinates in the image it reads, not past the texture's
     * edge in a larger one (nv2a_gl_tex_edge). */
    sb(&b, "vec2 nv_tc(vec2 c, vec4 s) { return min(c * s.xy, s.zw); }\n");
    if (k->shade == NV2A_SHADE_COMBINERS
        && (k->bump_src[1] | k->bump_src[2] | k->bump_src[3]
            | k->tex_signed[0] | k->tex_signed[1] | k->tex_signed[2] | k->tex_signed[3]))
        emit_bump_helpers(&b);
    for (st = 0; st < 4; st++)
        if (k->shade == NV2A_SHADE_COMBINERS && (k->dot_map[st] & 0x10)) {
            emit_dot_helpers(&b);
            break;
        }
    sb(&b, "void main() {\n  vec4 o;\n");

    if (k->shade == NV2A_SHADE_COMBINERS) {
        int zw = 0;
        sb(&b, "  float P0 = 0.0, P1 = 0.0, P2 = 0.0, P3 = 0.0, ZW = 0.0;\n");
        for (st = 0; st < 4; st++) {
            static const char ch[4] = { 'a', 'r', 'g', 'b' };
            uint32_t c;
            emit_fetch(&b, k, st);
            if (k->tex_signed[st])
                sb(&b, "  vec4 U%u = T%u;\n", st, st);
            for (c = 0; c < 4; c++)
                if ((k->tex_signed[st] >> c) & 1)
                    sb(&b, "  T%u.%c = nv_s8(T%u.%c);\n", st, ch[c], st, ch[c]);
            if (((k->stage_program >> (st * 5)) & 0x1F) == 0x0A && st > 0)
                zw = 1;
        }
        /* DOT_ZW: the depth is z / w of the two dots, the fragment dropped
         * where that is outside 0..1 (NV_texture_shader
         * DOT_PRODUCT_DEPTH_REPLACE); normalised depth is the stored
         * depth over its maximum, as the rest of the pipeline keeps it. */
        if (zw)
            sb(&b, "  if (!(ZW >= 0.0 && ZW <= 1.0)) discard;\n"
                   "  gl_FragDepth = ZW;\n");
        /* Only the registers a program can read before writing need a value:
         * zero, r0, r1 and the final-combiner specials. */
        sb(&b, "  vec4 R0 = vec4(0.0), R1 = vec4(0.0), R2 = vec4(0.0);\n"
               "  vec4 R3 = vec4(u_fogc.rgb, v_fog);\n"
               "  vec4 R4 = v_d0, R5 = v_d1, R6 = vec4(0.0), R7 = vec4(0.0);\n"
               "  vec4 R8 = T0, R9 = T1, R10 = T2, R11 = T3;\n"
               "  vec4 R12 = vec4(0.0, 0.0, 0.0, %s), R13 = vec4(0.0);\n"
               "  vec4 R14 = vec4(0.0), R15 = vec4(0.0);\n",
           /* r0.a starts as texture 0's alpha, or 1 with stage 0 off. */
           (k->stage_program & 0x1F) ? "T0.a" : "1.0");
        for (s = 0; s < k->stages; s++)
            emit_stage(&b, k, s);
        if (k->final0 || k->final1)
            emit_final(&b, k);
        else
            sb(&b, "  o = R12;\n");
        sb(&b, "  o = clamp(o, 0.0, 1.0);\n");
    } else if (k->shade == NV2A_SHADE_MODULATE) {
        /* xf_rows without combiners: stage 0 texel * diffuse. */
        if (k->tex_kind[0] != NV2A_GL_TEX_NONE)
            sb(&b, "  o = texture(u_t0, %s, u_lodb[0]) * clamp(v_d0, 0.0, 1.0);\n",
               k->tex_kind[0] == NV2A_GL_TEX_3D ? "vec3(nv_tc(v_t0.xy, u_tscale[0]), v_t0.z)"
                                                : "nv_tc(v_t0.xy, u_tscale[0])");
        else
            sb(&b, "  o = clamp(v_d0, 0.0, 1.0);\n");
    } else {
        /* raster_triangle: the texel as it is, else the flat colour. */
        if (k->tex_kind[0] != NV2A_GL_TEX_NONE)
            sb(&b, "  o = texture(u_t0, %s, u_lodb[0]);\n",
               k->tex_kind[0] == NV2A_GL_TEX_3D ? "vec3(nv_tc(v_t0.xy, u_tscale[0]), v_t0.z)"
                                                : "nv_tc(v_t0.xy, u_tscale[0])");
        else
            sb(&b, "  o = clamp(v_d0, 0.0, 1.0);\n");
    }
    if (k->alpha_func)
        emit_alpha_test(&b, k->alpha_func);
    sb(&b, "  o_color = o;\n}\n");
    return b.overflow ? 0 : b.len;
}

size_t nv2a_gl_fragment_body(const Nv2aGlShaderKey *k, char *buf, size_t cap)
{
    return fragment_body(k, buf, cap, emit_io_gl);
}

size_t nv2a_vk_fragment_text(const Nv2aGlShaderKey *k, char *buf, size_t cap)
{
    return fragment_body(k, buf, cap, emit_io_vk);
}
