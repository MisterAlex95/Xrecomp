package fr.adserver.xrecomp;

import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.graphics.Shader;

/**
 * A game's picture in any frame, for the new interface: its art whole (never cut to a strip) on its own colours, or,
 * without art, a poster made of its initials and two slanted bands. The colours come from the game's key (TitleArt), so
 * a game keeps its poster. Drawn in code: no picture of a real game is needed anywhere.
 */
final class Poster {
    private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint bmp = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final Paint text = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Path band = new Path();
    private final RectF r = new RectF();
    /** The last gradient made: rows of the same height ask for few. */
    private final java.util.HashMap<Long, Shader> shaders = new java.util.HashMap<>();

    Poster() {
        text.setTypeface(Theme.MEDIUM);
    }

    static int hue(String key) {
        return TitleArt.titleHue(key);
    }

    /** The poster's dark ground, its strong band and its light one. */
    static int[] colors(int hue) {
        return new int[] { Theme.hsv(hue, 0.62f, 0.30f), Theme.hsv(hue, 0.60f, 0.46f), Theme.hsv(hue + 40, 0.48f, 0.92f) };
    }

    private void ground(Canvas c, RectF f, int hue) {
        long k = (long)hue << 32 | (long)Math.round(f.height()) & 0xffffffffL;
        Shader s = shaders.get(k);
        if (s == null) {
            if (shaders.size() > 200)
                shaders.clear();
            int[] p = colors(hue);
            s = new LinearGradient(0, 0, 0, f.height(), p[1], p[0], Shader.TileMode.CLAMP);
            shaders.put(k, s);
        }
        c.save();
        c.translate(f.left, f.top);
        fill.setShader(s);
        fill.setAlpha(255);
        c.drawRect(0, 0, f.width(), f.height(), fill);
        fill.setShader(null);
        c.restore();
    }

    private void slant(Canvas c, RectF f, float from, float to, int color) {
        float lean = f.height() * 0.55f, w = f.width();
        band.reset();
        band.moveTo(f.left + w * from + lean, f.top);
        band.lineTo(f.left + w * to + lean, f.top);
        band.lineTo(f.left + w * to - lean * 0.2f, f.bottom);
        band.lineTo(f.left + w * from - lean * 0.2f, f.bottom);
        band.close();
        fill.setColor(color);
        c.drawPath(band, fill);
    }

    /** A picture's own hue, for what shows beside it (its colours averaged; read once per picture). */
    private final java.util.WeakHashMap<Bitmap, Integer> hues = new java.util.WeakHashMap<>();

    private int hue(Bitmap b, int none) {
        Integer h = hues.get(b);
        if (h == null) {
            Bitmap one = Bitmap.createScaledBitmap(b, 1, 1, true);
            Bitmap soft = one.getConfig() == Bitmap.Config.HARDWARE ? one.copy(Bitmap.Config.ARGB_8888, false) : one;
            float[] hsv = new float[3];
            android.graphics.Color.colorToHSV(soft.getPixel(0, 0), hsv);
            h = hsv[1] < 0.08f ? none : Math.round(hsv[0]);   // a grey picture: the game's own hue
            hues.put(b, h);
        }
        return h;
    }

    /** The picture filling f, cut where it must (more at the bottom than at the top), or the poster without art. */
    void fill(Canvas c, RectF f, Bitmap art, int hue, String initials) {
        if (art == null) {
            draw(c, f, null, hue, initials);
            return;
        }
        float s = Math.max(f.width() / art.getWidth(), f.height() / art.getHeight());
        float w = art.getWidth() * s, h = art.getHeight() * s, top = f.top - (h - f.height()) * 0.35f;
        r.set(f.centerX() - w / 2, top, f.centerX() + w / 2, top + h);
        c.drawBitmap(art, null, r, bmp);
    }

    /** The picture in f (the caller clips the corners). art: may be null; initials then, unless empty. */
    void draw(Canvas c, RectF f, Bitmap art, int hue, String initials) {
        if (art != null) {
            float a = art.getWidth() / (float)art.getHeight(), fa = f.width() / f.height();
            boolean cover = a / fa > 0.8f && a / fa < 1.25f;   // nearly the frame's shape: fill it
            if (!cover)
                ground(c, f, hue(art, hue));
            float s = cover ? Math.max(f.width() / art.getWidth(), f.height() / art.getHeight())
                            : Math.min(f.width() / art.getWidth(), f.height() / art.getHeight());
            float w = art.getWidth() * s / 2, h = art.getHeight() * s / 2;
            r.set(f.centerX() - w, f.centerY() - h, f.centerX() + w, f.centerY() + h);
            c.drawBitmap(art, null, r, bmp);
            return;
        }
        ground(c, f, hue);
        int[] p = colors(hue);
        slant(c, f, 0.62f, 0.86f, Theme.alpha(p[1], 0.9f));
        slant(c, f, 0.86f, 0.92f, p[2]);
        if (initials == null || initials.isEmpty())
            return;
        text.setTextSize(f.height() * 0.46f);
        text.setColor(0xFFF4F6F5);
        Paint.FontMetrics fm = text.getFontMetrics();
        c.drawText(initials, f.left + f.width() * 0.44f - text.measureText(initials) / 2,
                   f.top + f.height() * (Theme.portrait && f.width() > f.height() ? 0.42f : 0.5f)
                       - (fm.ascent + fm.descent) / 2, text);
    }
}
