/* A small original Xbox program: a lighthouse at dusk, drawn by the NV2A. It is ours, start to finish (no SDK, no
 * asset), so the app can be shown, filmed and tried without a game. build.py makes the XBE.
 *
 * It does what a title does: contiguous memory from the kernel, a pushbuffer kicked by DMA_PUT, vertex arrays, the
 * fixed-function transform, a depth buffer, a flip a frame. */
typedef unsigned int u32;
typedef unsigned char u8;
#define STD __attribute__((stdcall))

/* The kernel thunk table (build.py puts it first in .data; the loader fills it in). */
extern void *const thunk[];
#define AvSetDisplayMode          ((void(STD *)(u32, u32, u32, u32, u32, u32))thunk[0])
#define KeDelayExecutionThread    ((int(STD *)(int, int, const long long *))thunk[1])
#define MmAllocateContiguousMemory ((void *(STD *)(u32))thunk[2])
#define KeTickCount               (*(volatile u32 *)thunk[3])
#define PsCreateSystemThreadEx    ((int(STD *)(void **, u32, u32, u32, u32 *, void *, void *, int, int, \
                                               void(STD *)(void *, void *)))thunk[4])

#define REG(a) (*(volatile u32 *)(0xFD000000u + (a)))
#define PHYS(p) ((u32)(p) & 0x0FFFFFFFu)
#define W 640
#define H 480
#define MAXV 24000

typedef struct { float x, y, z; u32 c; } Vtx;

static u32 *pb, *pb_base[2];
static Vtx *vb, *vb_base[2];
static u32 nv;
static float M[16];              /* world to screen, row major */
static float sun_x, sun_y, sun_z;
static float eye_x, eye_y, eye_z;

void *memset(void *d, int c, u32 n) { u8 *p = d; while (n--) *p++ = (u8)c; return d; }
void *memcpy(void *d, const void *s, u32 n) { u8 *p = d; const u8 *q = s; while (n--) *p++ = *q++; return d; }

static float fsqrt(float v) { __asm__("fsqrt" : "+t"(v)); return v; }
static float fsin(float a)
{
    float x, y;
    int k = (int)(a * 0.15915494f);
    a -= (float)k * 6.2831853f;
    if (a > 3.1415927f) a -= 6.2831853f;
    if (a < -3.1415927f) a += 6.2831853f;
    x = 1.2732395f * a - 0.40528473f * a * (a < 0 ? -a : a);
    y = x * (x < 0 ? -x : x);
    return 0.225f * (y - x) + x;
}
static float fcos(float a) { return fsin(a + 1.5707963f); }

static void m(u32 method, u32 v) { *pb++ = 1u << 18 | method; *pb++ = v; }
static void mf(u32 method, float f) { union { float f; u32 u; } x; x.f = f; m(method, x.u); }

static u32 rgb(float r, float g, float b)
{
    int R = (int)(r * 255), G = (int)(g * 255), B = (int)(b * 255);
    R = R < 0 ? 0 : R > 255 ? 255 : R;
    G = G < 0 ? 0 : G > 255 ? 255 : G;
    B = B < 0 ? 0 : B > 255 ? 255 : B;
    return 0xFF000000u | (u32)R << 16 | (u32)G << 8 | (u32)B;
}

/* Dusk: the light of a face from its normal, then the haze of the distance. */
static u32 shade(float r, float g, float b, float nx, float ny, float nz, float cx, float cy, float cz)
{
    float l = nx * sun_x + ny * sun_y + nz * sun_z, d, h;
    float dx = cx - eye_x, dy = cy - eye_y, dz = cz - eye_z;
    if (l < 0) l = 0;
    r *= 0.34f + 1.05f * l;
    g *= 0.36f + 0.72f * l;
    b *= 0.52f + 0.42f * l;
    d = fsqrt(dx * dx + dy * dy + dz * dz);
    h = (d - 14) / 70;
    h = h < 0 ? 0 : h > 0.92f ? 0.92f : h;
    return rgb(r + (0.93f - r) * h, g + (0.52f - g) * h, b + (0.45f - b) * h);
}

static void v3(float x, float y, float z, u32 c)
{
    if (nv < MAXV) { vb[nv].x = x; vb[nv].y = y; vb[nv].z = z; vb[nv].c = c; nv++; }
}

static void tri(const float *a, const float *b, const float *c, float r, float g, float bl)
{
    float ux = b[0] - a[0], uy = b[1] - a[1], uz = b[2] - a[2], wx = c[0] - a[0], wy = c[1] - a[1], wz = c[2] - a[2];
    float nx = uy * wz - uz * wy, ny = uz * wx - ux * wz, nz = ux * wy - uy * wx;
    float n = fsqrt(nx * nx + ny * ny + nz * nz) + 0.00001f;
    u32 col = shade(r, g, bl, nx / n, ny / n, nz / n, (a[0] + b[0] + c[0]) / 3, (a[1] + b[1] + c[1]) / 3,
                    (a[2] + b[2] + c[2]) / 3);
    v3(a[0], a[1], a[2], col); v3(b[0], b[1], b[2], col); v3(c[0], c[1], c[2], col);
}

static void quad(const float *a, const float *b, const float *c, const float *d, float r, float g, float bl)
{
    tri(a, b, c, r, g, bl);
    tri(a, c, d, r, g, bl);
}

/* A ring of n faces between two radii and two heights. */
static void ring(float x, float z, float r0, float y0, float r1, float y1, int n, float r, float g, float b)
{
    int i;
    for (i = 0; i < n; i++) {
        float a = 6.2831853f * (float)i / (float)n, e = 6.2831853f * (float)(i + 1) / (float)n;
        float p[3], q[3], s[3], t[3];
        p[0] = x + r0 * fcos(a); p[1] = y0; p[2] = z + r0 * fsin(a);
        q[0] = x + r0 * fcos(e); q[1] = y0; q[2] = z + r0 * fsin(e);
        s[0] = x + r1 * fcos(e); s[1] = y1; s[2] = z + r1 * fsin(e);
        t[0] = x + r1 * fcos(a); t[1] = y1; t[2] = z + r1 * fsin(a);
        quad(p, t, s, q, r, g, b);
    }
}

static float noise(int i, int k)
{
    u32 h = (u32)i * 374761393u + (u32)k * 668265263u;
    h = (h ^ h >> 13) * 1274126177u;
    return (float)((h >> 8) & 1023) / 1023.0f;
}

static float land(float x, float z, float cx, float cz, float r, float h, int s)
{
    float dx = x - cx, dz = z - cz, d = fsqrt(dx * dx + dz * dz) / r;
    if (d >= 1) return -0.6f;
    d = 1 - d * d;
    return -0.6f + (h + 0.6f) * d + 0.7f * d * (noise((int)(x * 3) + s, (int)(z * 3)) - 0.5f);
}

static void island(float cx, float cz, float r, float h, int s)
{
    int i, k, n = 12;
    float st = 2 * r / (float)n;
    for (i = 0; i < n; i++)
        for (k = 0; k < n; k++) {
            float x = cx - r + st * (float)i, z = cz - r + st * (float)k, p[4][3], top;
            int c;
            for (c = 0; c < 4; c++) {
                p[c][0] = x + (c == 1 || c == 2 ? st : 0);
                p[c][2] = z + (c >= 2 ? st : 0);
                p[c][1] = land(p[c][0], p[c][2], cx, cz, r, h, s);
            }
            top = (p[0][1] + p[1][1] + p[2][1] + p[3][1]) / 4;
            if (top < -0.55f) continue;
            if (top < 0.35f) quad(p[0], p[3], p[2], p[1], 0.80f, 0.66f, 0.46f);
            else if (top < h * 0.72f) quad(p[0], p[3], p[2], p[1], 0.30f, 0.47f, 0.33f);
            else quad(p[0], p[3], p[2], p[1], 0.46f, 0.44f, 0.46f);
        }
}

static void tree(float x, float y, float z, float s)
{
    ring(x, z, 0.09f * s, y, 0.07f * s, y + 0.5f * s, 5, 0.40f, 0.27f, 0.20f);
    ring(x, z, 0.55f * s, y + 0.4f * s, 0, y + 1.3f * s, 7, 0.20f, 0.40f, 0.31f);
    ring(x, z, 0.42f * s, y + 0.9f * s, 0, y + 1.8f * s, 7, 0.24f, 0.45f, 0.34f);
}

static float wave(float x, float z, float t)
{
    return 0.13f * fsin(x * 0.7f + t * 1.3f) + 0.10f * fsin(z * 0.9f - t * 1.1f) + 0.05f * fsin((x + z) * 1.7f + t * 2.1f);
}

static void sea(float t)
{
    int i, k, n = 34;
    float st = 3.2f;
    for (i = 0; i < n; i++)
        for (k = 0; k < n; k++) {
            float x = st * (float)(i - n / 2), z = st * (float)(k - n / 2) - 18, p[4][3];
            int c;
            for (c = 0; c < 4; c++) {
                p[c][0] = x + (c == 1 || c == 2 ? st : 0);
                p[c][2] = z + (c >= 2 ? st : 0);
                p[c][1] = wave(p[c][0], p[c][2], t);
            }
            quad(p[0], p[3], p[2], p[1], 0.16f, 0.36f, 0.48f);
        }
}

static void boat(float t)
{
    float a = t * 0.16f, x = 9.5f * fcos(a), z = 9.5f * fsin(a), y = wave(x, z, t) + 0.05f;
    float dx = -fsin(a), dz = fcos(a), sx = dz, sz = -dx;
    float b[6][3], s[4][3];
    int i;
    static const float f[6][3] = { { -1.1f, 0.5f, 0.45f }, { -1.1f, 0.5f, -0.45f }, { 0.6f, 0.5f, 0.45f },
                                   { 0.6f, 0.5f, -0.45f }, { 1.5f, 0.62f, 0 }, { 0, -0.1f, 0 } };
    static const float g[4][3] = { { 0.1f, 0.7f, 0 }, { 0.1f, 3.1f, 0 }, { -1.1f, 0.8f, 0.25f }, { 1.3f, 0.8f, -0.1f } };
    for (i = 0; i < 6; i++) {
        b[i][0] = x + dx * f[i][0] + sx * f[i][2]; b[i][1] = y + f[i][1]; b[i][2] = z + dz * f[i][0] + sz * f[i][2];
    }
    for (i = 0; i < 4; i++) {
        s[i][0] = x + dx * g[i][0] + sx * g[i][2]; s[i][1] = y + g[i][1]; s[i][2] = z + dz * g[i][0] + sz * g[i][2];
    }
    tri(b[0], b[2], b[5], 0.62f, 0.24f, 0.20f); tri(b[2], b[4], b[5], 0.62f, 0.24f, 0.20f);
    tri(b[4], b[3], b[5], 0.62f, 0.24f, 0.20f); tri(b[3], b[1], b[5], 0.62f, 0.24f, 0.20f);
    tri(b[1], b[0], b[5], 0.62f, 0.24f, 0.20f);
    quad(b[0], b[1], b[3], b[2], 0.70f, 0.52f, 0.36f); tri(b[2], b[3], b[4], 0.70f, 0.52f, 0.36f);
    tri(s[0], s[1], s[2], 0.98f, 0.95f, 0.86f); tri(s[0], s[3], s[1], 0.95f, 0.80f, 0.62f);
}

static void lighthouse(float x, float y, float z)
{
    int i;
    for (i = 0; i < 6; i++) {
        float r0 = 0.95f - 0.075f * (float)i, r1 = r0 - 0.075f, y0 = y + 0.95f * (float)i;
        if (i & 1) ring(x, z, r0, y0, r1, y0 + 0.95f, 14, 0.82f, 0.26f, 0.22f);
        else ring(x, z, r0, y0, r1, y0 + 0.95f, 14, 0.95f, 0.93f, 0.88f);
    }
    y += 5.7f;
    ring(x, z, 0.5f, y, 0.82f, y + 0.12f, 14, 0.30f, 0.32f, 0.38f);
    ring(x, z, 0.82f, y + 0.12f, 0.36f, y + 0.14f, 14, 0.42f, 0.44f, 0.50f);
    ring(x, z, 0.62f, y + 0.92f, 0, y + 1.5f, 14, 0.78f, 0.24f, 0.20f);
    for (i = 0; i < 10; i++) {   /* the lamp: its own light */
        float a = 0.62831853f * (float)i, e = 0.62831853f * (float)(i + 1);
        float ax = x + 0.36f * fcos(a), az = z + 0.36f * fsin(a), ex = x + 0.36f * fcos(e), ez = z + 0.36f * fsin(e);
        v3(ax, y + 0.14f, az, 0xFFFFE9A8u); v3(ax, y + 0.94f, az, 0xFFFFF6D8u); v3(ex, y + 0.94f, ez, 0xFFFFF6D8u);
        v3(ax, y + 0.14f, az, 0xFFFFE9A8u); v3(ex, y + 0.94f, ez, 0xFFFFF6D8u); v3(ex, y + 0.14f, ez, 0xFFFFE9A8u);
    }
}

static void beam(float x, float y, float z, float t)
{
    int s;
    for (s = 0; s < 2; s++) {
        float a = t * 0.9f + (s ? 3.1415927f : 0), c = fcos(a), q = fsin(a), f = 26;
        v3(x, y + 0.12f, z, 0x70FFF0B8u); v3(x + f * c - 2.2f * q, y + 1.7f, z + f * q + 2.2f * c, 0x00FFE9A8u);
        v3(x + f * c + 2.2f * q, y - 1.3f, z + f * q - 2.2f * c, 0x00FFE9A8u);
    }
}

static void draw(u32 first, u32 end)
{
    u32 base = PHYS(vb_base[0] == vb ? vb_base[0] : vb_base[1]);
    m(0x1720, base); m(0x172C, base + 12);
    m(0x17FC, 5);
    while (first < end) {
        u32 n = end - first > 255 ? 255 : end - first;
        m(0x1810, (n - 1) << 24 | first);
        first += n;
    }
    m(0x17FC, 0);
}

static void matrix(const float *v)
{
    int i;
    for (i = 0; i < 16; i++) mf(0x0680 + 4 * (u32)i, v[i]);
}

static void camera(float t)
{
    float a = 0.9f + t * 0.055f, r = 17.5f + 2.5f * fsin(t * 0.11f);
    float tx = 0, ty = 3.1f, tz = 0, fx, fy, fz, sx, sz, ux, uy, uz, n, k = 1.55f, zn = 0.5f, zf = 260;
    float A = zf / (zf - zn), B = -zn * zf / (zf - zn), Z = 16777215.0f;
    float R[4], U[4], F[4];
    int i;
    eye_x = r * fcos(a); eye_z = r * fsin(a); eye_y = 4.6f + 1.2f * fsin(t * 0.17f);
    fx = tx - eye_x; fy = ty - eye_y; fz = tz - eye_z;
    n = fsqrt(fx * fx + fy * fy + fz * fz); fx /= n; fy /= n; fz /= n;
    n = fsqrt(fx * fx + fz * fz); sx = fz / n; sz = -fx / n;
    ux = fy * sz; uy = fz * sx - fx * sz; uz = -fy * sx;
    R[0] = sx; R[1] = 0; R[2] = sz; R[3] = -(sx * eye_x + sz * eye_z);
    U[0] = ux; U[1] = uy; U[2] = uz; U[3] = -(ux * eye_x + uy * eye_y + uz * eye_z);
    F[0] = fx; F[1] = fy; F[2] = fz; F[3] = -(fx * eye_x + fy * eye_y + fz * eye_z);
    for (i = 0; i < 4; i++) {
        M[i] = R[i] * k * 0.75f * (W / 2) + F[i] * (W / 2);
        M[4 + i] = -U[i] * k * (H / 2) + F[i] * (H / 2);
        M[8 + i] = F[i] * A * Z + (i == 3 ? B * Z : 0);
        M[12 + i] = F[i];
    }
}

/* The sky, in screen space, behind everything. */
static void sky(void)
{
    static const float I[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    static const u32 c[5] = { 0xFF1B2347u, 0xFF4A3A6Bu, 0xFFA3567Au, 0xFFEE8F72u, 0xFFF9C48Au };
    static const float y[5] = { 0, 110, 200, 275, 480 };
    float X, Y, q;
    int i;
    u32 a = nv;
    matrix(I);
    for (i = 0; i < 4; i++) {
        v3(0, y[i], 1, c[i]); v3(W, y[i], 1, c[i]); v3(W, y[i + 1], 1, c[i + 1]);
        v3(0, y[i], 1, c[i]); v3(W, y[i + 1], 1, c[i + 1]); v3(0, y[i + 1], 1, c[i + 1]);
    }
    /* the sun, where its direction meets the screen */
    q = M[12] * sun_x + M[13] * sun_y + M[14] * sun_z;
    if (q > 0.05f) {
        X = (M[0] * sun_x + M[1] * sun_y + M[2] * sun_z) / q;
        Y = (M[4] * sun_x + M[5] * sun_y + M[6] * sun_z) / q;
        for (i = 0; i < 28; i++) {
            float e = 0.22439948f * (float)i, g = 0.22439948f * (float)(i + 1);
            v3(X, Y, 1, 0xFFFFF3CFu); v3(X + 34 * fcos(e), Y + 34 * fsin(e), 1, 0xFFFFDDA0u);
            v3(X + 34 * fcos(g), Y + 34 * fsin(g), 1, 0xFFFFDDA0u);
        }
    }
    m(0x030C, 0); m(0x035C, 0);               /* no depth test, no depth written */
    draw(a, nv);
}

static void setup(u32 color, u32 depth)
{
    u32 i;
    m(0x0208, 0x0128); m(0x0200, W << 16); m(0x0204, H << 16); m(0x020C, W * 4 | (W * 4) << 16);
    m(0x0210, color); m(0x0214, depth);
    m(0x0358, 0x01010101u);
    for (i = 0; i < 16; i++) m(0x1760 + 4 * i, 2);
    m(0x1760, 2 | 3 << 4 | 16 << 8);          /* position: 3 floats */
    m(0x176C, 0 | 4 << 4 | 16 << 8);          /* diffuse: D3DCOLOR */
    m(0x1E94, 0); m(0x0300, 0); m(0x0304, 0); m(0x0308, 0); m(0x0314, 0); m(0x1E70, 0);
    m(0x0354, 0x0203); m(0x035C, 1);          /* depth: less or equal, written */
    m(0x1E60, 0); m(0x0288, 4); m(0x028C, 0x1400);   /* the colour is the vertex's */
    m(0x0394, 0); m(0x0398, 0x4B7FFFFFu);     /* depth range */
}

static void STD run(void *c1, void *c2)
{
    u32 *color[2], *depth, f = 0, t0, a;
    u8 *all;
    float t;
    long long wait = -10000;                  /* 1 ms */
    (void)c1; (void)c2;
    all = MmAllocateContiguousMemory(0x100000 * 6);
    color[0] = (u32 *)all; color[1] = (u32 *)(all + 0x130000); depth = (u32 *)(all + 0x260000);
    vb_base[0] = (Vtx *)(all + 0x390000); vb_base[1] = (Vtx *)(all + 0x3F8000);
    pb_base[0] = (u32 *)(all + 0x460000); pb_base[1] = (u32 *)(all + 0x480000);
    AvSetDisplayMode(0xFD000000u, 0, 0, 0, W * 4, PHYS(color[0]));
    sun_x = -0.81f; sun_y = 0.13f; sun_z = -0.572f;
    pb = pb_base[0];
    REG(0x800044) = PHYS(pb);
    REG(0x800040) = PHYS(pb);
    t0 = KeTickCount;
    for (;;) {
        u32 *was = pb, due = t0 + (f * 50) / 3;
        pb = pb_base[f & 1]; vb = vb_base[f & 1]; nv = 0;
        t = (float)f / 60.0f;
        camera(t);
        setup(PHYS(color[f & 1]), PHYS(depth));
        m(0x1D8C, 0xFFFFFF00u); m(0x1D90, 0xFF1B2347u); m(0x1D98, (W - 1) << 16); m(0x1D9C, (H - 1) << 16);
        m(0x1D94, 0xF3);
        sky();
        m(0x030C, 1); m(0x035C, 1);
        matrix(M);
        a = nv;
        sea(t);
        island(0, 0, 6.5f, 2.2f, 11);
        island(-22, -15, 8, 3.4f, 57);
        island(17, -26, 9, 4.2f, 91);
        island(24, 14, 6, 2.0f, 23);
        lighthouse(0.4f, 1.75f, 0);
        tree(-2.4f, 1.0f, 1.6f, 1.2f); tree(-3.1f, 0.7f, -0.6f, 1.0f); tree(2.6f, 1.0f, -2.2f, 1.3f);
        tree(1.7f, 0.9f, 3.0f, 0.9f); tree(-1.2f, 1.3f, -2.9f, 1.1f);
        boat(t);
        draw(a, nv);
        a = nv;
        beam(0.4f, 8.0f, 0, t);
        m(0x0304, 1); m(0x0344, 0x0302); m(0x0348, 1); m(0x0350, 0x8006); m(0x035C, 0);   /* the beam adds its light */
        draw(a, nv);
        m(0x0304, 0); m(0x035C, 1);
        m(0x0110, 0);
        m(0x0130, 0);                         /* the flip */
        if (f) { *was = PHYS(pb_base[f & 1]) | 1; }
        __asm__ __volatile__("" : : : "memory");
        REG(0x800040) = PHYS(pb);
        while (REG(0x800044) != PHYS(pb)) KeDelayExecutionThread(0, 0, &wait);
        while ((int)(KeTickCount - due) < 0) KeDelayExecutionThread(0, 0, &wait);
        f++;
    }
}

/* The entry point makes the title's thread and returns, as every title's start-up code does: a save state freezes the
 * threads the kernel made. */
void start(void)
{
    void *handle;
    u32 id;
    PsCreateSystemThreadEx(&handle, 0, 0x10000, 0, &id, 0, 0, 0, 0, run);
}
