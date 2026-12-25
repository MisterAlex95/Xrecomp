package fr.adserver.xrecomp;

/**
 * The picture filters (src/video/present_shaders.c) on a small still picture, in Java: what the bottom screen's Filters
 * panel shows of each. The same formulas at the preset's own strength; the game itself is drawn by the real ones.
 */
final class FilterPictures {
    static final String NONE = "none";
    /** As the settings list them, the most visible first: the first four are on the first page. */
    static final String[] ALL = { NONE, ConsoleVideo.SHADER_FILM, ConsoleVideo.SHADER_NEON, ConsoleVideo.SHADER_POCKET,
                                  ConsoleVideo.SHADER_SCANLINES, ConsoleVideo.SHADER_CRT, ConsoleVideo.SHADER_LCD,
                                  ConsoleVideo.SHADER_SHARP, ConsoleVideo.SHADER_FXAA, ConsoleVideo.SHADER_CAS };

    /** Those a game of console c is drawn with: an Xbox game has no pixel grid (fb_present_sdl.c). */
    static String[] of(Console c) {
        if (c != null && c != Console.XBOX)
            return ALL;
        java.util.List<String> l = new java.util.ArrayList<>(java.util.Arrays.asList(ALL));
        l.remove(ConsoleVideo.SHADER_LCD);
        return l.toArray(new String[0]);
    }

    private final int[] src;
    private final int w, h;
    /** The whole picture's size on the screen, and the console pixels it holds. */
    private final float outW, outH, cellsX, cellsY;
    private final float[] a = new float[3], b = new float[3], c = new float[3], d = new float[3], e = new float[3];

    /** src: w x h ARGB, shown outH pixels high. */
    FilterPictures(int[] src, int w, int h, int outH) {
        this.src = src;
        this.w = w;
        this.h = h;
        this.outH = outH;
        outW = outH * (float)w / h;
        int k = Math.max(1, (h + 120) / 240);   // present_shader_console_cells
        cellsY = Math.max(1, h / k);
        cellsX = cellsY * w / h;
    }

    /** cw x ch pixels of the screen's middle, through the filter. */
    int[] middle(String filter, int cw, int ch) {
        int[] out = new int[cw * ch];
        float x0 = (float)Math.floor((outW - cw) / 2), y0 = (float)Math.floor((outH - ch) / 2);
        for (int y = 0; y < ch; y++)
            for (int x = 0; x < cw; x++) {
                float fx = x0 + x + 0.5f, fy = y0 + y + 0.5f;
                pixel(filter, fx / outW, fy / outH, (int)fx, a);
                out[y * cw + x] = 0xFF000000 | channel(a[0]) << 16 | channel(a[1]) << 8 | channel(a[2]);
            }
        return out;
    }

    private static int channel(float v) {
        return Math.round(Math.max(0, Math.min(1, v)) * 255);
    }

    private void pixel(String filter, float u, float v, int px, float[] o) {
        switch (filter) {
        case ConsoleVideo.SHADER_SCANLINES:
            linear(u, v, o);
            scale(o, mix(1.1f, 0.6f, band(v)));   // strength 50
            break;
        case ConsoleVideo.SHADER_CRT: {
            float st = 0.6f, k = st * clamp(outW / cellsX - 1);
            linear(u, v, o);
            scale(o, mix(1 + 0.25f * st, 1 - 0.7f * st, band(v)));
            for (int i = 0; i < 3; i++)
                o[i] *= mix(1, (px % 3 == i ? 1 : 0.65f) * 1.2f, k);
            break;
        }
        case ConsoleVideo.SHADER_LCD: {
            texel((int)Math.floor(u * w), (int)Math.floor(v * h), o);
            float gx = grid(u * cellsX, outW / cellsX), gy = grid(v * cellsY, outH / cellsY);
            scale(o, 1 - 0.35f * Math.max(gx, gy));   // strength 50
            break;
        }
        case ConsoleVideo.SHADER_SHARP: {
            float tx = u * w - 0.5f, ty = v * h - 0.5f, ix = (float)Math.floor(tx), iy = (float)Math.floor(ty);
            float s = Math.max(1, (float)Math.floor(outH / h));
            linear((ix + 0.5f + clamp((tx - ix - 0.5f) * s + 0.5f)) / w, (iy + 0.5f + clamp((ty - iy - 0.5f) * s + 0.5f)) / h, o);
            break;
        }
        case ConsoleVideo.SHADER_FXAA:
            fxaa(u, v, Math.max(1 / outW, 1f / w), Math.max(1 / outH, 1f / h), o);
            break;
        case ConsoleVideo.SHADER_CAS:
            cas(u, v, Math.max(1 / outW, 1f / w), Math.max(1 / outH, 1f / h), o);
            break;
        default:
            linear(u, v, o);
            float[] m = matrix(filter);
            if (m != null)
                colours(o, m);
            break;
        }
    }

    private static final float[] FILM = { 0.213f, 0.715f, 0.072f, 0, 0.213f, 0.715f, 0.072f, 0, 0.213f, 0.715f, 0.072f, 0 },
                                 NEON = { 1.6f, 0, 0.5f, 0, 0, 0.7f, 0.6f, 0, 0.5f, 0, 2, 0 },
                                 POCKET = { 0.2f, 0.4f, 0.1f, 0.05f, 0.3f, 0.8f, 0.2f, 0.12f, 0.1f, 0.3f, 0.1f, 0.04f };

    /** The colour filters' (present_shaders.c XR_COLOURS), null for the others. */
    static float[] matrix(String filter) {
        return ConsoleVideo.SHADER_FILM.equals(filter) ? FILM : ConsoleVideo.SHADER_NEON.equals(filter) ? NEON
             : ConsoleVideo.SHADER_POCKET.equals(filter) ? POCKET : null;
    }

    /** One colour through the matrix, in linear light. */
    static void colours(float[] o, float[] m) {
        double r = light(o[0]), g = light(o[1]), b = light(o[2]);
        for (int i = 0; i < 3; i++) {
            double l = Math.max(0, Math.min(1, m[4 * i] * r + m[4 * i + 1] * g + m[4 * i + 2] * b + m[4 * i + 3]));
            o[i] = (float)(l <= 0.0031308 ? l * 12.92 : 1.055 * Math.pow(l, 1 / 2.4) - 0.055);
        }
    }

    /** A whole picture through a colour filter, for the page of settings; b itself for the others. */
    static android.graphics.Bitmap through(android.graphics.Bitmap b, String filter) {
        float[] m = matrix(filter);
        if (m == null || b == null)
            return b;
        int w = b.getWidth(), h = b.getHeight();
        int[] px = new int[w * h];
        b.getPixels(px, 0, w, 0, 0, w, h);
        float[] c = new float[3];
        int was = 0, is = 0;
        for (int i = 0; i < px.length; i++) {
            if (i == 0 || px[i] != was) {   // a run of one colour is worked out once
                was = px[i];
                c[0] = (was >> 16 & 255) / 255f;
                c[1] = (was >> 8 & 255) / 255f;
                c[2] = (was & 255) / 255f;
                colours(c, m);
                is = was & 0xFF000000 | channel(c[0]) << 16 | channel(c[1]) << 8 | channel(c[2]);
            }
            px[i] = is;
        }
        return android.graphics.Bitmap.createBitmap(px, w, h, android.graphics.Bitmap.Config.ARGB_8888);
    }

    private static double light(float c) {
        return c <= 0.04045 ? c / 12.92 : Math.pow((c + 0.055) / 1.055, 2.4);
    }

    private static float clamp(float v) {
        return Math.max(0, Math.min(1, v));
    }

    private static float mix(float x, float y, float k) {
        return x + (y - x) * k;
    }

    private static void scale(float[] o, float k) {
        for (int i = 0; i < 3; i++)
            o[i] *= k;
    }

    private static float smooth(float from, float to, float x) {
        float t = clamp((x - from) / (to - from));
        return t * t * (3 - 2 * t);
    }

    private static float fract(float x) {
        return x - (float)Math.floor(x);
    }

    /** scan_band: 1 in the lower half of a console line. */
    private float band(float v) {
        float px = outH / cellsY, s = 0.5f / Math.max(px, 1), f = fract(v * cellsY);
        return (smooth(0.5f - s, 0.5f + s, f) - smooth(1 - s, 1 + s, f)) * clamp(px - 1);
    }

    private static float grid(float at, float px) {
        return clamp((fract(at) + 0.5f / px - 1 + 1 / px) * px) * clamp(px - 1.5f);
    }

    private void texel(int x, int y, float[] o) {
        int p = src[Math.max(0, Math.min(h - 1, y)) * w + Math.max(0, Math.min(w - 1, x))];
        o[0] = (p >> 16 & 255) / 255f;
        o[1] = (p >> 8 & 255) / 255f;
        o[2] = (p & 255) / 255f;
    }

    private void linear(float u, float v, float[] o) {
        float x = u * w - 0.5f, y = v * h - 0.5f;
        int ix = (int)Math.floor(x), iy = (int)Math.floor(y);
        float fx = x - ix, fy = y - iy;
        int x0 = Math.max(0, Math.min(w - 1, ix)), x1 = Math.max(0, Math.min(w - 1, ix + 1)),
            y0 = Math.max(0, Math.min(h - 1, iy)) * w, y1 = Math.max(0, Math.min(h - 1, iy + 1)) * w;
        int p = src[y0 + x0], q = src[y0 + x1], r = src[y1 + x0], s = src[y1 + x1];
        for (int i = 0, sh = 16; i < 3; i++, sh -= 8)
            o[i] = (((p >> sh & 255) * (1 - fx) + (q >> sh & 255) * fx) * (1 - fy)
                    + ((r >> sh & 255) * (1 - fx) + (s >> sh & 255) * fx) * fy) / 255f;
    }

    private static float luma(float[] c) {
        return 0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2];
    }

    private float lumaAt(float u, float v) {
        linear(u, v, b);
        return luma(b);
    }

    private void fxaa(float u, float v, float dx, float dy, float[] o) {
        linear(u, v, o);
        float nw = lumaAt(u - dx / 2, v - dy / 2), ne = lumaAt(u + dx / 2, v - dy / 2), sw = lumaAt(u - dx / 2, v + dy / 2),
              se = lumaAt(u + dx / 2, v + dy / 2), m = luma(o);
        float lo = Math.min(m, Math.min(Math.min(nw, ne), Math.min(sw, se))),
              hi = Math.max(m, Math.max(Math.max(nw, ne), Math.max(sw, se)));
        if (hi - lo < Math.max(0.0312f, 0.125f * hi))
            return;
        float x = sw + se - nw - ne, y = nw + sw - ne - se, red = Math.max((nw + ne + sw + se) * 0.03125f, 0.0078125f),
              k = Math.min(Math.abs(x), Math.abs(y)) + red;
        x = Math.max(-8, Math.min(8, x / k)) * dx;
        y = Math.max(-8, Math.min(8, y / k)) * dy;
        linear(u - x / 6, v - y / 6, b);
        linear(u + x / 6, v + y / 6, c);
        linear(u - x / 2, v - y / 2, d);
        linear(u + x / 2, v + y / 2, e);
        for (int i = 0; i < 3; i++) {
            b[i] = 0.5f * (b[i] + c[i]);
            c[i] = 0.5f * b[i] + 0.25f * (d[i] + e[i]);
        }
        float l = luma(c);
        System.arraycopy(l < lo || l > hi ? b : c, 0, o, 0, 3);
    }

    private void cas(float u, float v, float dx, float dy, float[] o) {
        linear(u, v, o);
        linear(u, v - dy, b);
        linear(u, v + dy, c);
        linear(u - dx, v, d);
        linear(u + dx, v, e);
        for (int i = 0; i < 3; i++) {
            float lo = Math.min(o[i], Math.min(Math.min(b[i], c[i]), Math.min(d[i], e[i]))),
                  hi = Math.max(o[i], Math.max(Math.max(b[i], c[i]), Math.max(d[i], e[i])));
            float k = -0.1f * (float)Math.sqrt(clamp(Math.min(lo, 1 - hi) / Math.max(hi, 0.0001f)));   // strength 50
            o[i] = (o[i] + (b[i] + c[i] + d[i] + e[i]) * k) / (1 + 4 * k);
        }
    }
}
