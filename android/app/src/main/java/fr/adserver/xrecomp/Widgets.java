package fr.adserver.xrecomp;

import android.animation.ValueAnimator;
import android.content.Context;
import android.graphics.Canvas;
import android.graphics.ColorFilter;
import android.graphics.Insets;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.PixelFormat;
import android.graphics.RadialGradient;
import android.graphics.Rect;
import android.graphics.RectF;
import android.graphics.Shader;
import android.graphics.drawable.Drawable;
import android.os.SystemClock;
import android.text.Layout;
import android.text.StaticLayout;
import android.text.TextPaint;
import android.text.TextUtils;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.Gravity;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.TextView;
import android.view.ViewGroup;
import android.view.ViewTreeObserver;
import android.view.WindowInsets;

/**
 * The launcher's custom views and drawables (XBA-41), drawn on Canvas in design pixels (Theme). Framework classes
 * only: no AndroidX, no images, no font files.
 */
final class Widgets {
    private Widgets() {}

    private static Paint fill(int color) {
        Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        p.setStyle(Paint.Style.FILL);
        p.setColor(color);
        return p;
    }

    private static Paint stroke(int color, float width) {
        Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        p.setStyle(Paint.Style.STROKE);
        p.setStrokeWidth(width);
        p.setStrokeCap(Paint.Cap.ROUND);
        p.setStrokeJoin(Paint.Join.ROUND);
        p.setColor(color);
        return p;
    }

    private static TextPaint textPaint(float size, android.graphics.Typeface face, int color) {
        TextPaint p = new TextPaint(Paint.ANTI_ALIAS_FLAG);
        p.setTextSize(size);
        p.setTypeface(face);
        p.setColor(color);
        return p;
    }

    /**
     * s cut to avail pixels with « … », measured with p itself (Paint.breakText): TextUtils.ellipsize let a long
     * French setting title run under its value (the U1 bug), so the rows do not rely on it.
     */
    static String fit(String s, Paint p, float avail) {
        if (s == null || s.isEmpty() || p.measureText(s) <= avail)
            return s == null ? "" : s;
        float room = Math.max(0, avail - p.measureText("…"));
        int n = p.breakText(s, true, room, null);
        return n <= 0 ? "…" : s.substring(0, n).trim() + "…";
    }

    /** p narrowed (to 80 % at most) so that s holds in avail pixels; s, cut when it still does not. Undo: setTextScaleX(1). */
    static String squeeze(String s, Paint p, float avail) {
        p.setTextScaleX(1);
        for (int k = 98; k >= 80 && p.measureText(s) > avail; k -= 2)   // step by step: hinted widths are not linear
            p.setTextScaleX(k / 100f);
        return fit(s, p, avail);
    }

    /** A list that fades out, in the new interface, at an end it goes on past, instead of cutting a line of text in two.
     * Its rows draw over its padding (setClipToPadding(false)): the fade ends at the view's edge, not at the padding's. */
    static class FadingScroll extends android.widget.ScrollView {
        FadingScroll(Context c) {
            super(c);
            setVerticalFadingEdgeEnabled(Theme.newUi);
            setFadingEdgeLength(64);
        }

        @Override
        protected boolean isPaddingOffsetRequired() {
            return true;
        }

        @Override
        protected int getTopPaddingOffset() {
            return -getPaddingTop();
        }

        @Override
        protected int getBottomPaddingOffset() {
            return getPaddingBottom();
        }
    }

    /** A column of text that is never cut at the bottom, in the new interface: its text narrows its size, step by step
     * down to MIN, until the column holds in the height it is given. */
    static final class FitColumn extends android.widget.LinearLayout {
        private static final float STEP = 0.96f, MIN = 0.72f;

        FitColumn(Context c) {
            super(c);
            setOrientation(VERTICAL);
        }

        @Override
        protected void onMeasure(int ws, int hs) {
            int room = MeasureSpec.getSize(hs);
            if (Theme.newUi && MeasureSpec.getMode(hs) != MeasureSpec.UNSPECIFIED && room > 0) {
                int free = MeasureSpec.makeMeasureSpec(0, MeasureSpec.UNSPECIFIED);
                super.onMeasure(ws, free);
                for (float k = STEP; k >= MIN && getMeasuredHeight() > room; k *= STEP) {
                    for (int i = 0; i < getChildCount(); i++)
                        if (getChildAt(i) instanceof TextView) {
                            TextView t = (TextView)getChildAt(i);
                            t.setTextSize(android.util.TypedValue.COMPLEX_UNIT_PX, t.getTextSize() * STEP);
                        }
                    super.onMeasure(ws, free);
                }
            }
            super.onMeasure(ws, hs);
        }
    }

    /** The footer's line: one line, or, in the new interface, two smaller ones when it does not hold in one. */
    static final class NoteText extends TextView {
        private boolean two;

        NoteText(Context c) {
            super(c);
        }

        @Override
        protected void onMeasure(int ws, int hs) {
            int room = MeasureSpec.getSize(ws) - getCompoundPaddingLeft() - getCompoundPaddingRight();
            if (Theme.newUi && MeasureSpec.getMode(ws) != MeasureSpec.UNSPECIFIED && (two || getMaxLines() == 1)) {
                lines(false);
                if (getPaint().measureText(getText().toString()) > room)
                    lines(true);
            }
            super.onMeasure(ws, hs);
        }

        private void lines(boolean twice) {
            if (two == twice)
                return;
            two = twice;
            setSingleLine(!twice);
            setMaxLines(twice ? 2 : 1);
            setTextSize(android.util.TypedValue.COMPLEX_UNIT_PX, twice ? Theme.T_HINT : Theme.T_BODY);
        }
    }

    private static int blend(int a, int b, float t) {
        t = Math.max(0, Math.min(1, t));
        int aa = a >>> 24, ar = a >> 16 & 0xff, ag = a >> 8 & 0xff, ab = a & 0xff;
        int ba = b >>> 24, br = b >> 16 & 0xff, bg = b >> 8 & 0xff, bb = b & 0xff;
        return Math.round(aa + (ba - aa) * t) << 24 | Math.round(ar + (br - ar) * t) << 16
               | Math.round(ag + (bg - ag) * t) << 8 | Math.round(ab + (bb - ab) * t);
    }

    // ---- Stage: the 1920 x 1080 design grid, scaled to the screen ----------------------------------------------

    /**
     * Holds the launcher's content at design size (1080 high and 1920 wide on 16:9; wider or taller to match the
     * screen's shape, and narrower down to Theme.DESIGN_MIN_W on a 4:3 or square one, so the text keeps its size) and
     * scales it to fill the window less the display cutout. Touch and focus go through the transform.
     */
    static final class Stage extends ViewGroup {
        private final View content;
        private Insets cut = Insets.NONE;
        private float scale = 1;
        private int dw = Theme.DESIGN_W, dh = Theme.DESIGN_H;

        Stage(Context c, View content) {
            super(c);
            this.content = content;
            addView(content);
            setOnApplyWindowInsetsListener((v, in) -> {
                Insets i = in.getInsets(WindowInsets.Type.displayCutout());
                if (!i.equals(cut)) {
                    cut = i;
                    requestLayout();
                }
                return WindowInsets.CONSUMED;
            });
        }

        /**
         * The stage's design width for a window of w x h pixels (cutout left out): 1920 on 16:9, wider on a wider
         * screen, down to Theme.DESIGN_MIN_W on a narrower one.
         */
        static int designWidth(int w, int h) {
            float sc = Math.min(Math.max(1, w) / (float)Theme.minW(w, h), Math.max(1, h) / (float)Theme.DESIGN_H);
            return Math.round(Math.max(1, w) / sc);
        }

        /** The design width for the activity's window now, before the stage is measured (the library's columns). */
        static int designWidth(android.app.Activity a) {
            android.view.WindowMetrics m = a.getWindowManager().getCurrentWindowMetrics();
            Rect b = m.getBounds();
            Insets i = m.getWindowInsets().getInsets(WindowInsets.Type.displayCutout());
            return designWidth(b.width() - i.left - i.right, b.height() - i.top - i.bottom);
        }

        /** The stage's design height for the activity's window now: DESIGN_H, more on a screen held upright. */
        static int designHeight(android.app.Activity a) {
            android.view.WindowMetrics m = a.getWindowManager().getCurrentWindowMetrics();
            Rect b = m.getBounds();
            Insets i = m.getWindowInsets().getInsets(WindowInsets.Type.displayCutout());
            int w = Math.max(1, b.width() - i.left - i.right), h = Math.max(1, b.height() - i.top - i.bottom);
            return Math.round(h / Math.min(w / (float)Theme.minW(w, h), h / (float)Theme.DESIGN_H));
        }

        @Override
        protected void onMeasure(int wSpec, int hSpec) {
            int w = MeasureSpec.getSize(wSpec), h = MeasureSpec.getSize(hSpec);
            int aw = Math.max(1, w - cut.left - cut.right), ah = Math.max(1, h - cut.top - cut.bottom);
            scale = Math.min(aw / (float)Theme.minW(aw, ah), ah / (float)Theme.DESIGN_H);
            ArtCache.setScale(scale);   // art is decoded at the size it is drawn
            dw = Math.round(aw / scale);
            dh = Math.round(ah / scale);
            content.measure(MeasureSpec.makeMeasureSpec(dw, MeasureSpec.EXACTLY),
                            MeasureSpec.makeMeasureSpec(dh, MeasureSpec.EXACTLY));
            setMeasuredDimension(w, h);
        }

        @Override
        protected void onLayout(boolean changed, int l, int t, int r, int b) {
            content.layout(0, 0, dw, dh);
            content.setPivotX(0);
            content.setPivotY(0);
            content.setScaleX(scale);
            content.setScaleY(scale);
            content.setTranslationX(cut.left);
            content.setTranslationY(cut.top);
        }
    }

    // ---- Backgrounds ---------------------------------------------------------------------------------------------

    abstract static class SimpleDrawable extends Drawable {
        @Override
        public void setAlpha(int alpha) {}

        @Override
        public void setColorFilter(ColorFilter cf) {}

        /** Abstract in Drawable, so it has to be there, though the framework no longer reads it. */
        @Override
        @Deprecated
        public int getOpacity() {
            return PixelFormat.TRANSLUCENT;
        }
    }

    /**
     * The screen behind everything: a dark gradient, and either the game theme's hero (its title image, tiny, blurred
     * and luminance-capped by GamePalette.bakeHero) washing in from the right — Home and Preparing only — or one soft
     * glow (the accent, or the game's GLOW). The shaders are made once per size and colours, not per frame.
     */
    static final class Backdrop extends SimpleDrawable {
        /** The glow's opacity (only without a hero: the hero is the light then). */
        static final float GLOW_ALPHA = 0.07f;
        /** The hero's opacity at its strongest. */
        static final float HERO_ALPHA = 0.85f;
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint heroP = new Paint(Paint.FILTER_BITMAP_FLAG | Paint.DITHER_FLAG);
        private int glow = Theme.GLOW;
        private android.graphics.Bitmap hero;
        /** The new interface's big picture (a game's art or its poster), on the right; coverOn: there is one. */
        private android.graphics.Bitmap cover;
        private boolean coverOn;
        private int coverHue;
        private String coverText = "";
        private final Poster poster = new Poster();
        private final RectF coverR = new RectF();
        private Shader coverSide, coverFoot, coverTop;
        private Shader bg, glowS, heroS;
        private int shaderW = -1, shaderH = -1;

        Backdrop() {
            paint.setDither(true);
        }

        /** The glow's colour (the game theme's GLOW; the accent for the stock look). The second is not drawn. */
        void setGlows(int color, int color2) {
            if (color != glow) {
                glow = color;
                shaderW = -1;
                invalidateSelf();
            }
        }

        /** The hero backdrop (null: none). */
        void setHero(android.graphics.Bitmap b) {
            if (b != hero) {
                hero = b;
                shaderW = -1;
                invalidateSelf();
            }
        }

        /** A game's picture, on the right (above, upright), fading into the ground: no blur, two gradients. */
        void setCover(android.graphics.Bitmap b, int hue, String initials) {
            if (coverOn && b == cover && hue == coverHue && initials.equals(coverText))
                return;
            coverOn = true;
            cover = b;
            coverHue = hue;
            coverText = initials;
            invalidateSelf();
        }

        void clearCover() {
            if (coverOn)
                invalidateSelf();
            coverOn = false;
            cover = null;
        }

        boolean coverForTest() {
            return coverOn;
        }

        private void drawCover(Canvas c, float w, float h) {
            c.save();
            c.clipRect(coverR);
            // On a square stage the title and its buttons run over the poster's initials: the bands alone there.
            poster.fill(c, coverR, cover, coverHue, !Theme.portrait && w < 1.3f * h ? "" : coverText);
            c.restore();
            RectF r = coverR;
            paint.setShader(coverSide);
            if (coverSide != null)
                c.drawRect(r.left - 1, r.top, r.right, r.bottom, paint);
            paint.setShader(coverFoot);
            c.drawRect(r.left, r.top, r.right, r.bottom + 1, paint);
            if (coverTop != null) {
                paint.setShader(coverTop);
                c.drawRect(r, paint);
            }
            paint.setShader(null);
        }

        int glowForTest() {
            return glow;
        }

        android.graphics.Bitmap heroForTest() {
            return hero;
        }

        private void makeShaders(float w, float h) {
            bg = new LinearGradient(0, 0, 0, h, Theme.BG_TOP, Theme.BG_BOTTOM, Shader.TileMode.CLAMP);
            glowS = hero != null ? null
                    : new RadialGradient(w * 0.86f, h * 0.08f, w * 0.55f, Theme.alpha(glow, GLOW_ALPHA), 0,
                                         Shader.TileMode.CLAMP);
            heroS = null;
            if (hero != null) {
                // Cover-fit, centred; gone left of 30 % of the width, at HERO_ALPHA from 85 %; gone in the bottom 40 %,
                // where the buttons and hints stay on the plain gradient.
                // The hero is tiny (GamePalette.HERO_SIDE); HWUI samples a BitmapShader inside a ComposeShader
                // nearest-neighbour, which showed 40-pixel blocks. Upscale it smoothly first, and ask for linear
                // filtering where the platform has it.
                android.graphics.Bitmap img = hero;
                int up = Math.max(1, Math.round(Math.max(w, h) / 4 / Math.max(hero.getWidth(), hero.getHeight())));
                if (up > 1)
                    img = android.graphics.Bitmap.createScaledBitmap(hero, hero.getWidth() * up,
                                                                     hero.getHeight() * up, true);
                android.graphics.BitmapShader bs = new android.graphics.BitmapShader(img, Shader.TileMode.CLAMP,
                                                                                     Shader.TileMode.CLAMP);
                if (android.os.Build.VERSION.SDK_INT >= 33)
                    bs.setFilterMode(android.graphics.BitmapShader.FILTER_MODE_LINEAR);
                float sc = Math.max(w / img.getWidth(), h / img.getHeight());
                android.graphics.Matrix m = new android.graphics.Matrix();
                m.setScale(sc, sc);
                m.postTranslate((w - img.getWidth() * sc) / 2, (h - img.getHeight() * sc) / 2);
                bs.setLocalMatrix(m);
                int top = Theme.alpha(0xFF000000, HERO_ALPHA);
                Shader fx = new LinearGradient(w * 0.30f, 0, w * 0.85f, 0, 0x00000000, top, Shader.TileMode.CLAMP);
                Shader fy = new LinearGradient(0, h * 0.25f, 0, h * 0.60f, 0xFF000000, 0x00000000,
                                               Shader.TileMode.CLAMP);
                Shader mask = new android.graphics.ComposeShader(fx, fy, android.graphics.PorterDuff.Mode.DST_IN);
                heroS = new android.graphics.ComposeShader(bs, mask, android.graphics.PorterDuff.Mode.DST_IN);
            }
            if (Theme.portrait)
                coverR.set(0, 0, w, h * 0.36f);
            else
                coverR.set(w * 0.22f, 0, w, h * 0.56f);
            int ground = Theme.blend(Theme.BG_TOP, Theme.BG_BOTTOM, coverR.height() / h * 0.6f);
            int none = ground & 0x00FFFFFF;
            coverSide = Theme.portrait ? null
                    : new android.graphics.ComposeShader(   // the ground itself, so that the picture has no edge
                            bg, new LinearGradient(coverR.left, 0, coverR.left + coverR.width() * 0.58f, 0,
                                                   new int[] { 0xFF000000, 0xE0000000, 0xB0000000, 0 },   // the words end about there
                                                   new float[] { 0, 0.42f, 0.74f, 1 }, Shader.TileMode.CLAMP),
                            android.graphics.PorterDuff.Mode.DST_IN);
            coverTop = !Theme.portrait ? null   // the system's clock is over the picture there
                       : new LinearGradient(0, 0, 0, Theme.TOP_BAR_H * 1.2f, Theme.alpha(ground, 0.55f), none,
                                            Shader.TileMode.CLAMP);
            int foot = Theme.blend(Theme.BG_TOP, Theme.BG_BOTTOM, coverR.height() / h);
            coverFoot = Theme.portrait   // the title and the quiet lines under it are over the picture there
                        ? new LinearGradient(0, coverR.height() * 0.42f, 0, coverR.bottom,
                                             new int[] { none, Theme.alpha(foot, 0.91f), foot }, new float[] { 0, 0.55f, 1 },
                                             Shader.TileMode.CLAMP)
                        : new LinearGradient(0, coverR.height() * 0.45f, 0, coverR.bottom,   // the first row's count is over its end
                                             new int[] { none, Theme.alpha(foot, 0.9f), foot }, new float[] { 0, 0.58f, 1 },
                                             Shader.TileMode.CLAMP);
            shaderW = (int)w;
            shaderH = (int)h;
        }

        @Override
        public void draw(Canvas c) {
            Rect b = getBounds();
            float w = b.width(), h = b.height();
            if (shaderW != (int)w || shaderH != (int)h)
                makeShaders(w, h);
            paint.setShader(bg);
            c.drawRect(b, paint);
            if (heroS != null && !coverOn) {
                heroP.setShader(heroS);
                c.drawRect(b, heroP);
            }
            if (glowS != null && !coverOn) {
                paint.setShader(glowS);
                c.drawRect(b, paint);
            }
            paint.setShader(null);
            if (coverOn)
                drawCover(c, w, h);
        }
    }

    /** An overlay's surface (the Options sheet, the in-game drawer): a flat fill, no outline. */
    static final class Panel extends SimpleDrawable {
        private final Paint bg = fill(Theme.PANEL);
        private final RectF r = new RectF();
        private final float radius;

        Panel() {
            this(Theme.RADIUS);
        }

        Panel(float radius) {
            this.radius = radius;
        }

        @Override
        public void draw(Canvas c) {
            Rect b = getBounds();
            r.set(b);
            if (radius <= 0)
                c.drawRect(r, bg);
            else
                c.drawRoundRect(r, radius, radius, bg);
        }
    }

    // ---- Icons -----------------------------------------------------------------------------------------------------

    enum Icon {
        PLAY, SLIDERS, GEAR, DISC, INFO, FOLDER, KEY, COPY, SWAP, TRASH, ARROW, CHECK, BACK, RESET, PAD, SOUND, BUZZ,
        // The library's search and sort pills, a favourite (XBA-206).
        SEARCH, SORT, STAR,
        // XBA-319: the library's Show pill (on the device, on the network).
        CLOUD,
        // The in-game menu's (GameMenu), drawn by PanelIcons.
        CAMERA, SHARE, HOME, POWER, BARS, SCREEN,
        // the new library's options, the new in-game menu's actions
        LIST, SAVE, LOAD, FAST, PICTURE, MORE
    }

    /** A five-pointed star of outer radius r centred on (cx, cy), point up (a favourite, XBA-206). */
    static Path star(float cx, float cy, float r) {
        Path p = new Path();
        for (int i = 0; i < 10; i++) {
            double a = Math.PI / 5 * i - Math.PI / 2;
            float rr = i % 2 == 0 ? r : r * 0.42f;
            float x = cx + (float)(Math.cos(a) * rr), y = cy + (float)(Math.sin(a) * rr);
            if (i == 0)
                p.moveTo(x, y);
            else
                p.lineTo(x, y);
        }
        p.close();
        return p;
    }

    /** Draws an icon in a box of side s centred on (cx, cy), with the stroke paint p (its colour is kept). */
    /** What stands for the picture of a saved game that has none: a plain face with a picture's sign. */
    static void noPicture(Canvas c, RectF r, float radius) {
        c.drawRoundRect(r, radius, radius, fill(Theme.PANEL_HI));
        float s = Math.min(64, Math.min(r.width(), r.height()) * 0.42f);
        drawIcon(c, Icon.PICTURE, r.centerX(), r.centerY(), s, stroke(Theme.TEXT_DIM, 3.5f));
    }

    static void drawIcon(Canvas c, Icon icon, float cx, float cy, float s, Paint p) {
        float h = s / 2;
        Path path = new Path();
        Paint f = new Paint(p);
        f.setStyle(Paint.Style.FILL);
        switch (icon) {
        case PLAY:
            path.moveTo(cx - h * 0.45f, cy - h * 0.62f);
            path.lineTo(cx + h * 0.62f, cy);
            path.lineTo(cx - h * 0.45f, cy + h * 0.62f);
            path.close();
            c.drawPath(path, f);
            break;
        case SLIDERS:
            for (int i = -1; i <= 1; i++) {
                float y = cy + i * h * 0.6f, kx = cx + (i == 0 ? h * 0.35f : -h * 0.3f);
                c.drawLine(cx - h * 0.8f, y, cx + h * 0.8f, y, p);
                c.drawCircle(kx, y, h * 0.2f, f);
            }
            break;
        case LIST:
            for (int i = -1; i <= 1; i++)
                c.drawLine(cx - h * 0.85f, cy + i * h * 0.55f, cx + h * 0.85f, cy + i * h * 0.55f, p);
            break;
        case SAVE:
        case LOAD: {   // an arrow into its tray, or out of it
            float d = icon == Icon.SAVE ? 1 : -1, a = cy - h * 0.15f;
            c.drawLine(cx, a - h * 0.55f, cx, a + h * 0.55f, p);
            c.drawLine(cx, a + d * h * 0.55f, cx - h * 0.36f, a + d * h * 0.2f, p);
            c.drawLine(cx, a + d * h * 0.55f, cx + h * 0.36f, a + d * h * 0.2f, p);
            path.moveTo(cx - h * 0.8f, cy + h * 0.35f);
            path.lineTo(cx - h * 0.8f, cy + h * 0.8f);
            path.lineTo(cx + h * 0.8f, cy + h * 0.8f);
            path.lineTo(cx + h * 0.8f, cy + h * 0.35f);
            c.drawPath(path, p);
            break;
        }
        case FAST:
            for (int i = 0; i < 2; i++) {
                float x = cx - h * 0.75f + i * h * 0.75f;
                path.moveTo(x, cy - h * 0.5f);
                path.lineTo(x + h * 0.75f, cy);
                path.lineTo(x, cy + h * 0.5f);
                path.close();
            }
            c.drawPath(path, f);
            break;
        case PICTURE:
            c.drawRoundRect(cx - h * 0.85f, cy - h * 0.65f, cx + h * 0.85f, cy + h * 0.65f, h * 0.12f, h * 0.12f, p);
            path.moveTo(cx - h * 0.7f, cy + h * 0.45f);
            path.lineTo(cx - h * 0.2f, cy - h * 0.15f);
            path.lineTo(cx + h * 0.1f, cy + h * 0.2f);
            path.lineTo(cx + h * 0.35f, cy - h * 0.05f);
            path.lineTo(cx + h * 0.75f, cy + h * 0.4f);
            c.drawPath(path, p);
            break;
        case MORE:
            for (int i = -1; i <= 1; i++)
                c.drawCircle(cx + i * h * 0.6f, cy, h * 0.17f, f);
            break;
        case GEAR:
            c.drawCircle(cx, cy, h * 0.52f, p);
            c.drawCircle(cx, cy, h * 0.18f, p);
            for (int i = 0; i < 8; i++) {
                double a = Math.PI / 4 * i;
                float x = (float)Math.cos(a), y = (float)Math.sin(a);
                c.drawLine(cx + x * h * 0.55f, cy + y * h * 0.55f, cx + x * h * 0.82f, cy + y * h * 0.82f, p);
            }
            break;
        case DISC:
            c.drawCircle(cx, cy, h * 0.82f, p);
            c.drawCircle(cx, cy, h * 0.22f, p);
            c.drawArc(cx - h * 0.55f, cy - h * 0.55f, cx + h * 0.55f, cy + h * 0.55f, 200, 60, false, p);
            break;
        case SEARCH:
            c.drawCircle(cx - h * 0.15f, cy - h * 0.15f, h * 0.55f, p);
            c.drawLine(cx + h * 0.25f, cy + h * 0.25f, cx + h * 0.8f, cy + h * 0.8f, p);
            break;
        case SORT:
            for (int i = -1; i <= 1; i++) {   // three lines, shorter and shorter
                float y = cy + i * h * 0.55f;
                c.drawLine(cx - h * 0.8f, y, cx - h * 0.8f + h * (1.6f - (i + 1) * 0.45f), y, p);
            }
            break;
        case STAR:
            c.drawPath(star(cx, cy, h * 0.9f), f);
            break;
        case CLOUD: {   // an outlined cloud: two bumps on a rounded base
            Path cl = new Path();
            cl.addCircle(cx - h * 0.3f, cy - h * 0.05f, h * 0.42f, Path.Direction.CW);
            cl.addCircle(cx + h * 0.3f, cy - h * 0.2f, h * 0.5f, Path.Direction.CW);
            cl.addRoundRect(new RectF(cx - h * 0.85f, cy, cx + h * 0.9f, cy + h * 0.55f), h * 0.27f, h * 0.27f,
                            Path.Direction.CW);
            c.drawPath(cl, f);
            break;
        }
        case INFO:
            c.drawCircle(cx, cy, h * 0.82f, p);
            c.drawLine(cx, cy - h * 0.05f, cx, cy + h * 0.42f, p);
            c.drawCircle(cx, cy - h * 0.36f, p.getStrokeWidth() * 0.75f, f);
            break;
        case FOLDER:
            path.moveTo(cx - h * 0.85f, cy + h * 0.6f);
            path.lineTo(cx - h * 0.85f, cy - h * 0.6f);
            path.lineTo(cx - h * 0.25f, cy - h * 0.6f);
            path.lineTo(cx - h * 0.05f, cy - h * 0.38f);
            path.lineTo(cx + h * 0.85f, cy - h * 0.38f);
            path.lineTo(cx + h * 0.85f, cy + h * 0.6f);
            path.close();
            c.drawPath(path, p);
            break;
        case KEY:
            c.drawCircle(cx - h * 0.4f, cy, h * 0.36f, p);
            c.drawLine(cx - h * 0.04f, cy, cx + h * 0.85f, cy, p);
            c.drawLine(cx + h * 0.55f, cy, cx + h * 0.55f, cy + h * 0.32f, p);
            c.drawLine(cx + h * 0.82f, cy, cx + h * 0.82f, cy + h * 0.26f, p);
            break;
        case COPY:
            c.drawRoundRect(cx - h * 0.75f, cy - h * 0.45f, cx + h * 0.35f, cy + h * 0.8f, h * 0.12f, h * 0.12f, p);
            path.moveTo(cx - h * 0.35f, cy - h * 0.65f);
            path.lineTo(cx - h * 0.35f, cy - h * 0.8f);
            path.lineTo(cx + h * 0.75f, cy - h * 0.8f);
            path.lineTo(cx + h * 0.75f, cy + h * 0.4f);
            path.lineTo(cx + h * 0.55f, cy + h * 0.4f);
            c.drawPath(path, p);
            break;
        case SWAP:
            c.drawLine(cx - h * 0.75f, cy - h * 0.3f, cx + h * 0.75f, cy - h * 0.3f, p);
            c.drawLine(cx + h * 0.45f, cy - h * 0.6f, cx + h * 0.75f, cy - h * 0.3f, p);
            c.drawLine(cx + h * 0.75f, cy + h * 0.3f, cx - h * 0.75f, cy + h * 0.3f, p);
            c.drawLine(cx - h * 0.45f, cy + h * 0.6f, cx - h * 0.75f, cy + h * 0.3f, p);
            break;
        case TRASH:
            c.drawLine(cx - h * 0.8f, cy - h * 0.5f, cx + h * 0.8f, cy - h * 0.5f, p);
            c.drawLine(cx - h * 0.25f, cy - h * 0.75f, cx + h * 0.25f, cy - h * 0.75f, p);
            path.moveTo(cx - h * 0.6f, cy - h * 0.5f);
            path.lineTo(cx - h * 0.48f, cy + h * 0.8f);
            path.lineTo(cx + h * 0.48f, cy + h * 0.8f);
            path.lineTo(cx + h * 0.6f, cy - h * 0.5f);
            c.drawPath(path, p);
            break;
        case ARROW:
            c.drawLine(cx - h * 0.7f, cy, cx + h * 0.7f, cy, p);
            c.drawLine(cx + h * 0.25f, cy - h * 0.45f, cx + h * 0.7f, cy, p);
            c.drawLine(cx + h * 0.25f, cy + h * 0.45f, cx + h * 0.7f, cy, p);
            break;
        case CHECK:
            c.drawLine(cx - h * 0.6f, cy, cx - h * 0.15f, cy + h * 0.45f, p);
            c.drawLine(cx - h * 0.15f, cy + h * 0.45f, cx + h * 0.65f, cy - h * 0.45f, p);
            break;
        case BACK:
            c.drawLine(cx + h * 0.7f, cy, cx - h * 0.7f, cy, p);
            c.drawLine(cx - h * 0.25f, cy - h * 0.45f, cx - h * 0.7f, cy, p);
            c.drawLine(cx - h * 0.25f, cy + h * 0.45f, cx - h * 0.7f, cy, p);
            break;
        case RESET:
            c.drawArc(cx - h * 0.7f, cy - h * 0.7f, cx + h * 0.7f, cy + h * 0.7f, -60, 300, false, p);
            c.drawLine(cx + h * 0.35f, cy - h * 0.61f, cx + h * 0.35f, cy - h * 0.2f, p);
            c.drawLine(cx + h * 0.35f, cy - h * 0.61f, cx - h * 0.05f, cy - h * 0.61f, p);
            break;
        case PAD:
            c.drawRoundRect(cx - h * 0.85f, cy - h * 0.45f, cx + h * 0.85f, cy + h * 0.5f, h * 0.42f, h * 0.42f, p);
            c.drawLine(cx - h * 0.62f, cy, cx - h * 0.28f, cy, p);
            c.drawLine(cx - h * 0.45f, cy - h * 0.17f, cx - h * 0.45f, cy + h * 0.17f, p);
            c.drawCircle(cx + h * 0.36f, cy - h * 0.1f, p.getStrokeWidth() * 0.8f, f);
            c.drawCircle(cx + h * 0.56f, cy + h * 0.1f, p.getStrokeWidth() * 0.8f, f);
            break;
        case SOUND:
            path.moveTo(cx - h * 0.75f, cy - h * 0.25f);
            path.lineTo(cx - h * 0.4f, cy - h * 0.25f);
            path.lineTo(cx, cy - h * 0.62f);
            path.lineTo(cx, cy + h * 0.62f);
            path.lineTo(cx - h * 0.4f, cy + h * 0.25f);
            path.lineTo(cx - h * 0.75f, cy + h * 0.25f);
            path.close();
            c.drawPath(path, p);
            c.drawArc(cx - h * 0.35f, cy - h * 0.45f, cx + h * 0.45f, cy + h * 0.45f, -50, 100, false, p);
            c.drawArc(cx - h * 0.25f, cy - h * 0.8f, cx + h * 0.8f, cy + h * 0.8f, -50, 100, false, p);
            break;
        case BUZZ:
            c.drawRoundRect(cx - h * 0.3f, cy - h * 0.7f, cx + h * 0.3f, cy + h * 0.7f, h * 0.12f, h * 0.12f, p);
            c.drawLine(cx - h * 0.55f, cy - h * 0.3f, cx - h * 0.55f, cy + h * 0.3f, p);
            c.drawLine(cx + h * 0.55f, cy - h * 0.3f, cx + h * 0.55f, cy + h * 0.3f, p);
            c.drawLine(cx - h * 0.78f, cy - h * 0.15f, cx - h * 0.78f, cy + h * 0.15f, p);
            c.drawLine(cx + h * 0.78f, cy - h * 0.15f, cx + h * 0.78f, cy + h * 0.15f, p);
            break;
        case CAMERA:
            PanelIcons.draw(c, PanelIcons.Icon.CAMERA, cx, cy, s, p);
            break;
        case SHARE:
            PanelIcons.draw(c, PanelIcons.Icon.SHARE, cx, cy, s, p);
            break;
        case HOME:
            PanelIcons.draw(c, PanelIcons.Icon.HOME, cx, cy, s, p);
            break;
        case POWER:
            PanelIcons.draw(c, PanelIcons.Icon.POWER, cx, cy, s, p);
            break;
        case BARS:
            PanelIcons.draw(c, PanelIcons.Icon.BARS, cx, cy, s, p);
            break;
        case SCREEN:
            PanelIcons.draw(c, PanelIcons.Icon.SCREEN, cx, cy, s, p);
            break;
        }
    }

    /** The app's mark: a rounded square around a glowing diamond. Generic, drawn in code. */
    static final class BrandMark extends View {
        private final Paint frame = stroke(Theme.ACCENT, 3.5f);
        private final Paint gem = fill(Theme.ACCENT);
        private final RectF r = new RectF();
        private final Path p = new Path();

        BrandMark(Context c) {
            super(c);
            gem.setShadowLayer(14, 0, 0, Theme.alpha(Theme.ACCENT, 0.7f));
        }

        @Override
        protected void onDraw(Canvas c) {
            float s = Math.min(getWidth(), getHeight()), cx = getWidth() / 2f, cy = getHeight() / 2f;
            r.set(cx - s * 0.42f, cy - s * 0.42f, cx + s * 0.42f, cy + s * 0.42f);
            c.drawRoundRect(r, s * 0.16f, s * 0.16f, frame);
            float d = s * 0.2f;
            p.reset();
            p.moveTo(cx, cy - d);
            p.lineTo(cx + d, cy);
            p.lineTo(cx, cy + d);
            p.lineTo(cx - d, cy);
            p.close();
            c.drawPath(p, gem);
        }
    }

    // ---- Selectable: what the focus lands on (list rows, buttons) ----------------------------------------------------

    interface Cycler {
        void step(int dir);
    }

    /**
     * A focusable the launcher's one highlight (Glide) lands on: a list row (MenuRow) or a button (PillButton). It
     * grows a little when focused (Theme.FOCUS_SCALE) and runs onPress (the « select » feedback) before a click.
     * Dim ones stay focusable so that a press can say why nothing happens.
     */
    abstract static class Selectable extends View {
        String title = "";
        boolean dim;
        /** Run on a click (A, Enter or a tap) before the click listener: the launcher's « select » feedback. */
        Runnable onPress;
        float focusT;
        private ValueAnimator anim;

        Selectable(Context c) {
            super(c);
            setFocusable(true);
            setClickable(true);
            // The plate is drawn here; Android's own focus highlight (API 26+) would add a grey square behind it.
            setDefaultFocusHighlightEnabled(false);
        }

        /** The focus plate inside the view: its inset on the sides and at the top and bottom, and its corner. */
        abstract float plateInsetX();

        abstract float plateInsetY();

        abstract float plateRadius(float plateHeight);

        /** Draws its own focus frame (the new interface): the gliding plate stays off it. */
        boolean framed() {
            return false;
        }

        void setDim(boolean dim) {
            this.dim = dim;
            invalidate();
        }

        void setTitle(String s) {
            title = s == null ? "" : s;
            invalidate();
        }

        ValueAnimator focusAnimatorForTest() {
            return anim;
        }

        @Override
        public boolean performClick() {
            if (onPress != null)
                onPress.run();
            return super.performClick();
        }

        @Override
        protected void onFocusChanged(boolean gained, int direction, Rect previous) {
            super.onFocusChanged(gained, direction, previous);
            if (anim != null)
                anim.cancel();
            anim = ValueAnimator.ofFloat(focusT, gained ? 1 : 0);
            anim.setDuration(Theme.ANIM_FOCUS_MS);
            anim.addUpdateListener(a -> {
                focusT = (float)a.getAnimatedValue();
                float s = 1 + (Theme.FOCUS_SCALE - 1) * focusT;
                setScaleX(s);
                setScaleY(s);
                invalidate();
            });
            anim.start();
        }

        @Override
        protected void drawableStateChanged() {
            super.drawableStateChanged();
            invalidate();
        }
    }

    // ---- MenuRow: a list row (label and value) ------------------------------------------------------------------------

    /**
     * A list row, drawn on Canvas: its label, and on the right a value or a badge (« Press A again »). A setting
     * (cycler set) shows « < value > » arrows when focused only; left and right step it (and so do taps on the
     * arrows), and the value pulses when it changes. A setting keeps the width of its widest choice (setChoices), so the
     * label does not move as the value changes; when the label and that width do not fit side by side (a narrow
     * column: the in-game menu's drawer, « As in Settings (…) » choices), the row is stacked: the label on the first
     * line, whole, the value under it, the arrows at the right edge. The row's description is not drawn: the screen shows the
     * focused row's in a quiet column of its own. A subtitle (one line under the label) is for the rare row that must
     * say more where it is (the in-game menu's « Press again to quit »).
     */
    static final class MenuRow extends Selectable {
        /** What the focused row's description column says. */
        String description;
        /** Drawn under the label, one line (rare: see the class comment). */
        String subtitle;
        String badge, value;
        int badgeColor = Theme.TEXT_DIM;
        /** The value's colour when not focused (0: TEXT_DIM); Game settings draws a game's own value in ACCENT. */
        int valueColor;
        Cycler cycler;
        /** The second screen shows this row (LauncherCompanion.explain): its value changed. */
        Runnable onValue;
        /**
         * XBA-182: a picture at the right side (a save state's), as tall as the focus plate, its aspect kept; with one
         * the value and the badge are not drawn.
         */
        android.graphics.Bitmap thumb;
        boolean pictureless;   // a saved game that has no picture

        private float tickT, valueReserve;
        private ValueAnimator tickAnim;
        private final Paint fillP = fill(0), chevP = fill(Theme.ACCENT);
        private final TextPaint titleP = textPaint(Theme.T_ROW, Theme.MEDIUM, Theme.TEXT);
        private final TextPaint subP = textPaint(Theme.T_SMALL, Theme.REGULAR, Theme.TEXT_DIM);
        private final TextPaint valueP = textPaint(Theme.T_BODY, Theme.REGULAR, Theme.TEXT_DIM);
        private final TextPaint badgeP = textPaint(Theme.T_SMALL, Theme.MEDIUM, Theme.TEXT_DIM);
        private final RectF r = new RectF(), thumbR = new RectF();
        private final Path tri = new Path(), thumbClip = new Path();
        private final Paint thumbP = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
        private float leftArrowX = -1;
        private boolean downOnLeftArrow;
        private static final float ARROW = 10, ARROW_GAP = 18, THUMB_PAD = 4, THUMB_RADIUS = 8;

        MenuRow(Context c) {
            super(c);
        }

        /** The in-game band's lines: an action (its icon beside its name) and a saved game (its picture beside it). */
        private boolean action, slot, lit, danger, under;

        void setAction(Icon icon, boolean danger) {
            action = true;
            cardIcon = icon;
            this.danger = danger;
            invalidate();
        }

        /** The action whose places are shown, or that is on. */
        void setLit(boolean on) {
            lit = on;
            invalidate();
        }

        void setStacked(boolean on) {
            under = on;
            invalidate();
        }

        boolean litForTest() {
            return lit;
        }

        void setSlot() {
            slot = true;
            invalidate();
        }

        private void drawAction(Canvas c, float w, float h) {
            r.set(0, 0, w, h);
            if (isPressed()) {
                fillP.setColor(Theme.alpha(Theme.TEXT, 0.1f));
                c.drawRoundRect(r, Theme.PLATE_RADIUS, Theme.PLATE_RADIUS, fillP);
            }
            drawFrame(c, r, Theme.PLATE_RADIUS, -Theme.FRAME_W, focusT, iconP);
            iconP.setStrokeWidth(3.5f);
            int ink = danger ? Theme.ERROR : lit || focusT > 0.5f ? Theme.ACCENT : Theme.TEXT;
            iconP.setColor(ink);
            badgeP.setTypeface(Theme.BOLD);
            badgeP.setColor(ink);
            Paint.FontMetrics fm = badgeP.getFontMetrics();
            float tw = badgeP.measureText(title), room = w - 30, line = fm.descent - fm.ascent;
            if (!under && 40 + 12 + tw <= room) {
                float x = (w - 52 - tw) / 2;
                drawIcon(c, cardIcon, x + 20, h / 2, 40, iconP);
                c.drawText(title, x + 52, h / 2 - (fm.ascent + fm.descent) / 2, badgeP);
            } else {   // a narrow stage, or longer words: under the icon, smaller rather than cut
                float size = badgeP.getTextSize(), widest = 0;
                for (String s : title.split(" "))
                    widest = Math.max(widest, badgeP.measureText(s));
                if (widest > w - 24)      // clear of the frame
                    badgeP.setTextSize(size * Math.max(0.75f, (w - 24) / widest));
                String[] l = twoLines(title, badgeP, w - 16);
                float all = 40 + 8 + (l[1] == null ? 1 : 2) * line, y = (h - all) / 2;
                drawIcon(c, cardIcon, w / 2, y + 20, 40, iconP);
                y += 48 - fm.ascent;
                for (String s : l) {
                    if (s != null)
                        c.drawText(s, (w - badgeP.measureText(s)) / 2, y, badgeP);
                    y += line;
                }
                badgeP.setTextSize(size);
            }
            if (lit) {
                fillP.setColor(Theme.ACCENT);
                c.drawRoundRect(18, h - 14, w - 18, h - 8, 3, 3, fillP);
            }
        }

        private void drawSlot(Canvas c, float w, float h) {
            r.set(0, 0, w, h);
            fillP.setColor(Theme.alpha(Theme.PANEL_HI, isPressed() ? 1 : 0.8f));
            c.drawRoundRect(r, Theme.PLATE_RADIUS, Theme.PLATE_RADIUS, fillP);
            drawFrame(c, r, Theme.PLATE_RADIUS, 1, focusT, iconP);
            iconP.setStrokeWidth(3.5f);
            float ph = h - 24, pw = Math.min(ph * 1.6f, w * 0.46f);
            thumbR.set(12, 12, 12 + pw, 12 + ph);
            if (thumb != null) {
                thumbClip.reset();
                thumbClip.addRoundRect(thumbR, 12, 12, Path.Direction.CW);
                c.save();
                c.clipPath(thumbClip);
                float s = Math.max(pw / thumb.getWidth(), ph / thumb.getHeight());
                float x = thumbR.centerX(), y = thumbR.centerY(), tw = thumb.getWidth() * s / 2, th = thumb.getHeight() * s / 2;
                r.set(x - tw, y - th, x + tw, y + th);
                thumbP.setAlpha(255);
                c.drawBitmap(thumb, null, r, thumbP);
                c.restore();
            } else if (pictureless) {
                noPicture(c, thumbR, 12);
            } else {
                iconP.setColor(Theme.alpha(Theme.TEXT_DIM, 0.45f));
                iconP.setPathEffect(new android.graphics.DashPathEffect(new float[] { 12, 9 }, 0));
                c.drawRoundRect(thumbR, 12, 12, iconP);
                iconP.setPathEffect(null);
                iconP.setColor(dim ? Theme.TEXT_FAINT : Theme.TEXT_DIM);
                float x = thumbR.centerX(), y = thumbR.centerY();
                if (!dim) {
                    c.drawLine(x - 18, y, x + 18, y, iconP);
                    c.drawLine(x, y - 18, x, y + 18, iconP);
                }
            }
            float x = thumbR.right + 18, room = w - x - 12;
            badgeP.setTypeface(Theme.BOLD);
            badgeP.setColor(dim ? Theme.TEXT_FAINT : Theme.TEXT);
            subP.setColor(dim ? Theme.TEXT_FAINT : Theme.TEXT_DIM);
            Paint.FontMetrics a = badgeP.getFontMetrics(), b = subP.getFontMetrics();
            String[] t = twoLines(title, badgeP, room), u = twoLines(subtitle == null ? "" : subtitle, subP, room);
            float ah = a.descent - a.ascent, bh = b.descent - b.ascent;
            float y = (h - ah * (t[1] == null ? 1 : 2) - bh * (u[1] == null ? 1 : 2)) / 2;
            for (String s : t)
                if (s != null) {
                    c.drawText(s, x, y - a.ascent, badgeP);
                    y += ah;
                }
            for (String s : u)
                if (s != null) {
                    c.drawText(s, x, y - b.ascent, subP);
                    y += bh;
                }
        }

        /** The in-game band's shape (the new interface): an icon, or a large picture, over the words. */
        private boolean card;
        private Icon cardIcon;
        private final Paint iconP = stroke(Theme.TEXT, 3.5f);

        void setCard(Icon icon) {
            card = true;
            cardIcon = icon;
            invalidate();
        }

        /**
         * The mosaic's shapes (Game settings, the new interface): a profile's card (its bars, or a check once chosen),
         * a setting's tile (its name, its value, whether it is this game's own) and the experts' door. Left and right
         * go to the next tile; A steps the value.
         */
        static final int TILE_PROFILE = 1, TILE_SETTING = 2, TILE_DOOR = 3;
        private int tile, bars;
        private String tileValue;
        private final TextPaint bigP = textPaint(Theme.T_TITLE, Theme.BOLD, Theme.TEXT);

        void setTile(int kind, int bars, Icon icon) {
            tile = kind;
            this.bars = bars;
            cardIcon = icon;
            invalidate();
        }

        /** What the tile shows for the value: the value alone, not where it comes from. */
        void setTileValue(String s) {
            tileValue = s;
            setContentDescription(title + ", " + s);
            invalidate();
        }

        boolean isTile() {
            return tile != 0;
        }

        @Override
        boolean framed() {
            return tile != 0 || action || slot || card && Theme.newUi;
        }

        private void drawTile(Canvas c, float w, float h) {
            float rad = Theme.PLATE_RADIUS, x = 26;
            r.set(0, 0, w, h);
            fillP.setColor(Theme.alpha(Theme.PANEL_HI, isPressed() ? 1 : 0.75f));
            c.drawRoundRect(r, rad, rad, fillP);
            boolean chosen = tile == TILE_PROFILE && value != null && !value.isEmpty();
            if (chosen) {
                iconP.setColor(Theme.ACCENT);
                iconP.setStrokeWidth(5);
                c.drawRoundRect(2.5f, 2.5f, w - 2.5f, h - 2.5f, rad, rad, iconP);
                iconP.setStrokeWidth(3.5f);
            }
            drawFrame(c, r, rad, 1, focusT, iconP);
            iconP.setStrokeWidth(3.5f);
            iconP.setColor(Theme.TEXT);
            Paint.FontMetrics bm = bigP.getFontMetrics(), sm = subP.getFontMetrics();
            float bh = bm.descent - bm.ascent, sh = sm.descent - sm.ascent + 2;
            if (tile == TILE_PROFILE) {
                String[] l = subtitle == null ? new String[0] : subtitle.split(" · ", 2);
                float y = (h - bh - 8 - l.length * sh) / 2;
                bigP.setTextSize(Theme.T_TITLE);
                bigP.setColor(Theme.TEXT);
                c.drawText(fit(title, bigP, w - 2 * x - 140), x, y - bm.ascent, bigP);
                float cy = y + bh / 2, right = w - x;
                if (chosen) {
                    ShelvesView.mark(c, fillP, PlayState.READY, right - 20, cy, 20, Theme.ACCENT);
                } else {
                    for (int i = 0; i < 3; i++) {
                        fillP.setColor(i < bars ? Theme.ACCENT : Theme.alpha(Theme.TEXT_DIM, 0.3f));
                        c.drawRoundRect(right - 136 + i * 48, cy - 7, right - 100 + i * 48, cy + 7, 7, 7, fillP);
                    }
                }
                y += bh + 8;
                for (int i = 0; i < l.length; i++, y += sh) {
                    subP.setTypeface(i == 0 ? Theme.REGULAR : Theme.BOLD);
                    subP.setColor(i == 0 ? Theme.TEXT_DIM : Theme.TEXT);
                    c.drawText(fit(l[i], subP, w - 2 * x), x, y - sm.ascent, subP);
                }
                return;
            }
            bigP.setTextSize(Theme.T_ROW);
            subP.setTypeface(Theme.REGULAR);
            float bottom = h - 20;
            String under = tile == TILE_DOOR ? subtitle : badge;
            if (under != null && !under.isEmpty()) {
                subP.setColor(tile == TILE_DOOR ? Theme.TEXT_DIM : Theme.ACCENT);
                float tx = x;
                if (tile == TILE_SETTING) {
                    fillP.setColor(Theme.ACCENT);
                    c.drawCircle(x + 7, bottom - 10, 7, fillP);
                    tx += 24;
                }
                c.drawText(fit(under, subP, w - tx - 16), tx, bottom, subP);
            }
            bottom -= sh;
            String v = tile == TILE_DOOR ? title : tileValue != null ? tileValue : value == null ? "" : value;
            bigP.setColor(dim ? Theme.TEXT_FAINT : blend(Theme.TEXT, Theme.ACCENT, tickT));
            c.drawText(squeeze(v, bigP, w - 2 * x), x, bottom, bigP);
            bigP.setTextScaleX(1);
            if (tile == TILE_DOOR) {
                drawIcon(c, cardIcon, h < 190 ? w - x - 18 : x + 22, h < 190 ? 40 : 46, h < 190 ? 36 : 44, iconP);   // a low tile: beside its words
                return;
            }
            subP.setColor(dim ? Theme.TEXT_FAINT : Theme.TEXT_DIM);
            String[] l = h < 190 ? new String[] { fit(title, subP, w - x - 14), null } : twoLines(title, subP, w - x - 14);
            c.drawText(l[0], x, 18 - sm.ascent, subP);
            if (l[1] != null)
                c.drawText(l[1], x, 18 - sm.ascent + sh, subP);
        }

        private void drawCard(Canvas c, float w, float h) {
            r.set(0, 0, w, h);
            fillP.setColor(Theme.alpha(Theme.PANEL_HI, isPressed() ? 1 : 0.7f));
            c.drawRoundRect(r, Theme.ROW_RADIUS, Theme.ROW_RADIUS, fillP);
            drawFrame(c, r, Theme.ROW_RADIUS, 1, focusT, iconP);
            iconP.setStrokeWidth(3.5f);
            int ink = dim ? Theme.TEXT_FAINT : Theme.TEXT;
            subP.setColor(dim ? Theme.TEXT_FAINT : Theme.TEXT_DIM);
            badgeP.setColor(ink);
            if (cardIcon == null) {   // a saved game
                float ph = h - 92;
                thumbR.set(8, 8, w - 8, ph);
                thumbClip.reset();
                thumbClip.addRoundRect(thumbR, THUMB_RADIUS, THUMB_RADIUS, Path.Direction.CW);
                c.save();
                c.clipPath(thumbClip);
                fillP.setColor(Theme.alpha(Theme.BG_BOTTOM, 0.6f));
                c.drawRect(thumbR, fillP);
                if (thumb != null) {
                    float s = Math.max(thumbR.width() / thumb.getWidth(), thumbR.height() / thumb.getHeight());
                    float x = thumbR.centerX(), y = thumbR.centerY(), tw = thumb.getWidth() * s / 2, th = thumb.getHeight() * s / 2;
                    r.set(x - tw, y - th, x + tw, y + th);
                    thumbP.setAlpha(255);
                    c.drawBitmap(thumb, null, r, thumbP);
                } else if (pictureless) {
                    noPicture(c, thumbR, 0);
                }
                c.restore();
                c.drawText(fit(title, badgeP, w - 28), 14, h - 54, badgeP);
                if (subtitle != null)
                    c.drawText(fit(subtitle, subP, w - 28), 14, h - 18, subP);
                return;
            }
            boolean said = value != null && !value.isEmpty();
            iconP.setColor(ink);
            drawIcon(c, cardIcon, w / 2, 50, 40, iconP);
            String[] l = twoLines(title, badgeP, w - 20);
            float y = l[1] == null ? (said ? 116 : 130) : 112;
            for (String t : l) {
                if (t != null)
                    c.drawText(t, (w - badgeP.measureText(t)) / 2, y, badgeP);
                y += 34;
            }
            if (said && l[1] == null) {
                valueP.setColor(Theme.ACCENT);
                String v = fit(value, valueP, w - 20);
                c.drawText(v, (w - valueP.measureText(v)) / 2, 156, valueP);
            }
        }

        /** s on one line, or cut at the space that shares it best over two. */
        private static String[] twoLines(String s, Paint p, float w) {
            if (p.measureText(s) <= w)
                return new String[] { s, null };
            int cut = -1;
            float best = Float.MAX_VALUE;
            for (int i = s.indexOf(' '); i > 0; i = s.indexOf(' ', i + 1)) {
                float m = Math.max(p.measureText(s.substring(0, i)), p.measureText(s.substring(i + 1)));
                if (m < best) {
                    best = m;
                    cut = i;
                }
            }
            return cut < 0 ? new String[] { fit(s, p, w), null }
                           : new String[] { fit(s.substring(0, cut), p, w), fit(s.substring(cut + 1), p, w) };
        }

        MenuRow set(String title, String description) {
            this.title = title == null ? "" : title;
            this.description = description;
            invalidate();
            return this;
        }

        @Override
        float plateInsetX() {
            return 0;
        }

        @Override
        float plateInsetY() {
            return card || framed() ? 0 : 4;
        }

        @Override
        float plateRadius(float plateHeight) {
            return Theme.ROW_RADIUS;
        }

        /** The labels a setting can show: the value column is as wide as the widest. */
        void setChoices(String[] labels) {
            float m = 0;
            for (String l : labels)
                m = Math.max(m, valueP.measureText(l));
            valueReserve = m;
            invalidate();
        }

        void setValue(String value) {
            boolean changed = this.value != null && !this.value.equals(value);
            this.value = value;
            if (onValue != null)
                onValue.run();
            if (changed)
                tick();
            invalidate();
        }

        /** The value's pulse (Theme.ANIM_TICK_MS). */
        private void tick() {
            if (tickAnim != null)
                tickAnim.cancel();
            tickAnim = ValueAnimator.ofFloat(1, 0);
            tickAnim.setDuration(Theme.ANIM_TICK_MS);
            tickAnim.addUpdateListener(a -> {
                tickT = (float)a.getAnimatedValue();
                invalidate();
            });
            tickAnim.start();
        }

        ValueAnimator tickAnimatorForTest() {
            return tickAnim;
        }

        void setValueColor(int color) {
            valueColor = color;
            invalidate();
        }

        private int valueBase() {
            return valueColor != 0 ? valueColor : Theme.TEXT_DIM;
        }

        void setBadge(String badge, int color) {
            this.badge = badge;
            this.badgeColor = color;
            invalidate();
        }

        void setDescription(String s) {
            description = s;
        }

        void setSubtitle(String s) {
            subtitle = s;
            invalidate();
        }

        /** A saved game's picture; null: one saved without (an older version's), a stand-in says it is not empty. */
        void setThumb(android.graphics.Bitmap b) {
            thumb = b;
            pictureless = b == null;
            invalidate();
        }

        @Override
        public boolean onKeyDown(int keyCode, KeyEvent e) {
            if (cycler != null && tile == 0 && (keyCode == KeyEvent.KEYCODE_DPAD_LEFT || keyCode == KeyEvent.KEYCODE_DPAD_RIGHT)) {
                cycler.step(keyCode == KeyEvent.KEYCODE_DPAD_LEFT ? -1 : 1);
                return true;
            }
            return super.onKeyDown(keyCode, e);
        }

        /** A tap that starts and ends on the left arrow steps back; any other tap is a click (one step forward). */
        @Override
        public boolean onTouchEvent(MotionEvent e) {
            if (e.getAction() == MotionEvent.ACTION_DOWN)
                downOnLeftArrow = cycler != null && leftArrowX >= 0 && Math.abs(e.getX() - leftArrowX) < 48;
            if (downOnLeftArrow && e.getAction() == MotionEvent.ACTION_UP && Math.abs(e.getX() - leftArrowX) < 48) {
                downOnLeftArrow = false;
                MotionEvent cancel = MotionEvent.obtain(e);
                cancel.setAction(MotionEvent.ACTION_CANCEL);
                super.onTouchEvent(cancel);   // clears the pressed state without a click
                cancel.recycle();
                cycler.step(-1);
                return true;
            }
            return super.onTouchEvent(e);
        }

        @Override
        protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), t = focusT;
            if (action || slot) {
                leftArrowX = -1;
                if (action)
                    drawAction(c, w, h);
                else
                    drawSlot(c, w, h);
                return;
            }
            if (tile != 0) {
                leftArrowX = -1;
                drawTile(c, w, h);
                return;
            }
            if (card) {
                drawCard(c, w, h);
                return;
            }
            r.set(plateInsetX(), plateInsetY(), w - plateInsetX(), h - plateInsetY());
            if (isPressed()) {
                fillP.setColor(Theme.alpha(Theme.ACCENT, 0.12f));
                c.drawRoundRect(r, Theme.ROW_RADIUS, Theme.ROW_RADIUS, fillP);
            }
            float x = Theme.ROW_INSET, right = w - Theme.ROW_INSET, textRight = right;
            leftArrowX = -1;
            if (thumb != null && thumb.getWidth() > 0 && thumb.getHeight() > 0) {
                float th = Math.max(1, h - 2 * plateInsetY() - 2 * THUMB_PAD);
                float tw = th * thumb.getWidth() / thumb.getHeight();
                thumbR.set(right - tw, (h - th) / 2, right, (h + th) / 2);
                thumbClip.reset();
                thumbClip.addRoundRect(thumbR, THUMB_RADIUS, THUMB_RADIUS, Path.Direction.CW);
                c.save();
                c.clipPath(thumbClip);
                thumbP.setAlpha(dim ? 110 : 255);
                c.drawBitmap(thumb, null, thumbR, thumbP);
                c.restore();
                textRight = right - tw - Theme.S4;
            } else if (pictureless) {
                float th = Math.max(1, h - 2 * plateInsetY() - 2 * THUMB_PAD), tw = th * 4 / 3;
                thumbR.set(right - tw, (h - th) / 2, right, (h + th) / 2);
                noPicture(c, thumbR, THUMB_RADIUS);
                textRight = right - tw - Theme.S4;
            } else if (value != null && stacked(x, right)) {
                drawStacked(c, x, right, h, t);
                return;
            } else if (value != null && (badge == null || badge.isEmpty() || cycler != null)) {
                float vw = valueP.measureText(value), col = Math.max(vw, valueReserve);
                float arrows = cycler != null ? ARROW + ARROW_GAP : 0;
                // The value sits at the right edge, and moves left to make room for its arrows when focused.
                float vRight = right - arrows * t, vx = vRight - vw, cy = h / 2;
                valueP.setColor(dim ? Theme.TEXT_FAINT
                                    : blend(blend(valueBase(), Theme.ACCENT, t), Theme.ACCENT, tickT));
                Paint.FontMetrics fm = valueP.getFontMetrics();
                c.save();
                float s = 1 + 0.14f * tickT;
                c.scale(s, s, vx + vw / 2, cy);
                c.drawText(value, vx, cy - (fm.ascent + fm.descent) / 2, valueP);
                c.restore();
                if (cycler != null && t > 0.01f && !dim) {
                    chevP.setColor(Theme.alpha(Theme.ACCENT, t));
                    float lx = vx - ARROW_GAP - ARROW;
                    triangle(c, lx, cy, ARROW, -1);
                    triangle(c, right - ARROW, cy, ARROW, 1);
                    leftArrowX = lx + ARROW / 2;
                } else if (cycler != null) {
                    leftArrowX = vx - ARROW_GAP - ARROW / 2;
                }
                textRight = right - 2 * arrows - col - Theme.S4;
                if (badge != null && !badge.isEmpty()) {   // a setting's badge (« This game »): left of its value
                    float bw = badgeP.measureText(badge), bx = right - 2 * arrows - col - Theme.S2 - bw;
                    badgeP.setColor(dim ? Theme.TEXT_FAINT : badgeColor);
                    Paint.FontMetrics bf = badgeP.getFontMetrics();
                    c.drawText(badge, bx, cy - (bf.ascent + bf.descent) / 2, badgeP);
                    textRight = bx - Theme.S4;
                }
            } else if (badge != null && !badge.isEmpty()) {
                badgeP.setColor(badgeColor);
                float bw = badgeP.measureText(badge);
                Paint.FontMetrics fm = badgeP.getFontMetrics();
                c.drawText(badge, right - bw, h / 2 - (fm.ascent + fm.descent) / 2, badgeP);
                textRight = right - bw - Theme.S4;
            }

            float avail = Math.max(10, textRight - x);
            titleP.setColor(dim ? Theme.TEXT_FAINT : blend(Theme.TEXT, Theme.TEXT_BRIGHT, t));
            String ti = fit(title, titleP, avail);
            Paint.FontMetrics tf = titleP.getFontMetrics();
            if (subtitle == null || subtitle.isEmpty()) {
                if (Theme.newUi && !ti.equals(title)) {   // a question longer than its row: whole, over two lines
                    float size = titleP.getTextSize();
                    titleP.setTextSize(size * 0.84f);
                    String[] l = twoLines(title, titleP, avail);
                    Paint.FontMetrics lf = titleP.getFontMetrics();
                    float line = (lf.descent - lf.ascent) * 0.95f, y = h / 2 - (lf.ascent + lf.descent) / 2;
                    if (l[1] == null) {
                        c.drawText(l[0], x, y, titleP);
                    } else {
                        c.drawText(l[0], x, y - line / 2, titleP);
                        c.drawText(l[1], x, y + line / 2, titleP);
                    }
                    titleP.setTextSize(size);
                    return;
                }
                c.drawText(ti, x, h / 2 - (tf.ascent + tf.descent) / 2, titleP);
                return;
            }
            Paint.FontMetrics sf = subP.getFontMetrics();
            float titleH = -tf.ascent, subH = -sf.ascent, gap = Theme.S1;
            float top = (h - (titleH + gap + subH)) / 2;
            c.drawText(ti, x, top + titleH, titleP);
            subP.setColor(dim ? Theme.TEXT_FAINT : Theme.TEXT_DIM);
            c.drawText(fit(subtitle, subP, avail), x, top + titleH + gap + subH, subP);
        }

        /**
         * A setting whose label and widest value do not fit side by side (the label would be cut): stacked. Decided on
         * the widest choice, not the value shown, so a row does not switch layout as it is stepped. A setting's badge
         * (« This game ») counts too: it sits left of the value, or after it under the label when stacked.
         */
        private boolean stacked(float x, float right) {
            if (subtitle != null && !subtitle.isEmpty())
                return false;
            boolean tagged = badge != null && !badge.isEmpty();
            if (cycler == null && (!Theme.newUi || tagged))   // a row that opens something, with its state: as a setting
                return false;
            float col = Math.max(valueP.measureText(value), valueReserve);
            float tag = tagged ? badgeP.measureText(badge) + Theme.S2 : 0;
            return titleP.measureText(title) > right - arrowRoom() - col - tag - Theme.S4 - x;
        }

        /** What a setting's two arrows take at the right edge; a row that is not one has none. */
        private float arrowRoom() {
            return cycler != null ? 2 * (ARROW + ARROW_GAP) : 0;
        }

        boolean stackedForTest() {
            return value != null && stacked(Theme.ROW_INSET, getWidth() - Theme.ROW_INSET);
        }

        /**
         * The stacked row: the label, whole, then the value (and its badge) under it; the arrows at the right edge when
         * focused.
         */
        private void drawStacked(Canvas c, float x, float right, float h, float t) {
            float avail = Math.max(10, right - arrowRoom() - x);
            Paint.FontMetrics tf = titleP.getFontMetrics(), vf = valueP.getFontMetrics();
            float titleH = -tf.ascent, valueH = -vf.ascent, gap = Theme.S1 / 2f;
            float top = (h - (titleH + gap + valueH + vf.descent)) / 2;
            titleP.setColor(dim ? Theme.TEXT_FAINT : blend(Theme.TEXT, Theme.TEXT_BRIGHT, t));
            c.drawText(fit(title, titleP, avail), x, top + titleH, titleP);
            String v = fit(value, valueP, avail);
            float vw = valueP.measureText(v), vy = top + titleH + gap + valueH;
            valueP.setColor(dim ? Theme.TEXT_FAINT : blend(blend(valueBase(), Theme.ACCENT, t), Theme.ACCENT, tickT));
            c.save();
            float s = 1 + 0.14f * tickT;
            c.scale(s, s, x + vw / 2, vy + (vf.ascent + vf.descent) / 2);
            c.drawText(v, x, vy, valueP);
            c.restore();
            if (badge != null && !badge.isEmpty()) {
                float bx = x + vw + Theme.S2;
                badgeP.setColor(dim ? Theme.TEXT_FAINT : badgeColor);
                c.drawText(fit(badge, badgeP, Math.max(0, x + avail - bx)), bx, vy, badgeP);
            }
            if (cycler == null)
                return;
            float cy = h / 2, lx = right - ARROW - ARROW_GAP - ARROW;
            if (t > 0.01f && !dim) {
                chevP.setColor(Theme.alpha(Theme.ACCENT, t));
                triangle(c, lx, cy, ARROW, -1);
                triangle(c, right - ARROW, cy, ARROW, 1);
            }
            leftArrowX = lx + ARROW / 2;
        }

        private void triangle(Canvas c, float x, float cy, float s, int dir) {
            tri.reset();
            if (dir < 0) {
                tri.moveTo(x + s, cy - s);
                tri.lineTo(x, cy);
                tri.lineTo(x + s, cy + s);
            } else {
                tri.moveTo(x, cy - s);
                tri.lineTo(x + s, cy);
                tri.lineTo(x, cy + s);
            }
            tri.close();
            c.drawPath(tri, chevP);
        }
    }

    // ---- PillButton: Home's Play and its quiet neighbours ---------------------------------------------------------

    /** The new interface's focus: a plain frame around what A acts on, gap away from it. */
    static void drawFrame(Canvas c, RectF r, float radius, float gap, float t, Paint p) {
        if (t <= 0)
            return;
        float g = gap + Theme.FRAME_W / 2f;
        p.setStyle(Paint.Style.STROKE);
        p.setStrokeWidth(Theme.FRAME_W);
        p.setColor(Theme.alpha(Theme.TEXT, t));
        c.drawRoundRect(r.left - g, r.top - g, r.right + g, r.bottom + g, radius + g, radius + g, p);
    }

    /**
     * A pill-shaped button with an optional icon. The primary one (Play, Prepare) is solid ACCENT with GLYPH_INK text
     * when focused, ACCENT on ACCENT_FACE otherwise; a quiet one (Settings, Controls, Manage) is a soft PANEL_HI pill
     * that the focus plate lights. A dim primary stays quiet.
     */
    static final class PillButton extends Selectable {
        Icon icon;
        private boolean primary;
        /** Icon only, a circle (PillRow, when the labels do not fit on one line). */
        private boolean compact;
        private final Paint fillP = fill(0), iconP = stroke(Theme.TEXT, 3.5f);
        private final TextPaint labelP = textPaint(Theme.T_ROW, Theme.MEDIUM, Theme.TEXT);
        private final TextPaint markP = textPaint(Theme.T_SMALL, Theme.MEDIUM, Theme.GLYPH_INK);
        private final RectF r = new RectF(), markR = new RectF();
        /** The new interface: the controller's button that does the same, drawn before the label. */
        private String glyph;
        /** On a plate of its own (the library's corner): no face, a larger icon. */
        private boolean flat;
        private final Paint ringP = stroke(Theme.TEXT, 3);
        private final TextPaint glyphP = textPaint(Theme.T_BODY - 1, Theme.BOLD, Theme.TEXT);
        private static final float GLYPH = 50;
        /** A short count after the label, in an ACCENT bubble (Game settings: how many values are the game's own). */
        String mark;
        private static final float MARK_PAD = 12, MARK_H = 36;

        PillButton(Context c) {
            super(c);
        }

        PillButton set(Icon icon, String title, boolean primary) {
            this.icon = icon;
            this.title = title == null ? "" : title;
            this.primary = primary;
            requestLayout();
            invalidate();
            return this;
        }

        PillButton glyph(String g) {
            if (!java.util.Objects.equals(g, glyph)) {
                glyph = g;
                requestLayout();
                invalidate();
            }
            return this;
        }

        PillButton flat() {
            flat = true;
            return this;
        }

        String glyphForTest() {
            return glyph;
        }

        /** What stands before the label: the button's letter, else the icon. */
        private float leadW() {
            return glyph != null ? GLYPH : icon != null ? 28 : 0;
        }

        /** The count bubble after the label, or none (null, empty). */
        void setMark(String m) {
            mark = m == null || m.isEmpty() ? null : m;
            requestLayout();
            invalidate();
        }

        private float markWidth() {
            return mark == null ? 0 : Math.max(MARK_H, markP.measureText(mark) + 2 * MARK_PAD);
        }

        boolean primaryForTest() {
            return primary;
        }

        boolean canCompact() {
            return icon != null && !primary;
        }

        boolean isCompact() {
            return compact;
        }

        /** Icon only (the label becomes the content description), or back to icon and label. */
        void setCompact(boolean on) {
            on = on && canCompact();
            if (on == compact)
                return;
            compact = on;
            setContentDescription(on ? title : null);
            requestLayout();
            invalidate();
        }

        /** The width the label and icon need, padding included. */
        int naturalWidth() {
            if (compact)
                return Theme.BUTTON_H;
            float w = labelP.measureText(title) + 2 * Theme.S5;
            if (mark != null)
                w += Theme.S2 + markWidth();
            if (leadW() > 0)
                w += leadW() + Theme.S2;
            return Math.round(w);
        }

        @Override
        protected void onMeasure(int wSpec, int hSpec) {
            int w = MeasureSpec.getMode(wSpec) == MeasureSpec.EXACTLY ? MeasureSpec.getSize(wSpec) : naturalWidth();
            int h = MeasureSpec.getMode(hSpec) == MeasureSpec.EXACTLY ? MeasureSpec.getSize(hSpec) : Theme.BUTTON_H;
            setMeasuredDimension(w, h);
        }

        @Override
        float plateInsetX() {
            return 0;
        }

        @Override
        float plateInsetY() {
            return 0;
        }

        @Override
        float plateRadius(float plateHeight) {
            return Theme.newUi ? Theme.PLATE_RADIUS : plateHeight / 2;
        }

        @Override
        boolean framed() {
            return Theme.newUi;
        }

        /** The fill when focused (tests: the accent of the theme). */
        int focusedFillForTest() {
            return primary && !dim ? Theme.ACCENT : Theme.PANEL_HI;
        }

        @Override
        protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), t = focusT;
            r.set(0, 0, w, h);
            int face, ink;
            float rad = plateRadius(h);
            if (Theme.newUi && primary && !dim) {   // the one main action: always in full colour
                face = Theme.ACCENT;
                ink = Theme.GLYPH_INK;
            } else if (primary && !dim) {
                face = blend(Theme.ACCENT_FACE, Theme.ACCENT, t);
                ink = blend(Theme.ACCENT, Theme.GLYPH_INK, t);
            } else {
                face = Theme.alpha(Theme.PANEL_HI, 0.8f);
                ink = dim ? Theme.TEXT_FAINT : blend(Theme.TEXT, Theme.TEXT_BRIGHT, t);
            }
            fillP.setColor(face);
            if (!flat)
                c.drawRoundRect(r, rad, rad, fillP);
            if (isPressed()) {
                fillP.setColor(primary && Theme.newUi ? 0x22000000 : Theme.alpha(Theme.ACCENT, 0.12f));
                c.drawRoundRect(r, rad, rad, fillP);
            }
            if (Theme.newUi)
                drawFrame(c, r, rad, flat ? -Theme.S1 : Theme.FRAME_GAP, t, ringP);
            labelP.setTypeface(Theme.newUi ? Theme.BOLD : Theme.MEDIUM);
            labelP.setColor(ink);
            iconP.setColor(ink);
            float iw = leadW(), ig = iw > 0 ? Theme.S2 : 0;
            if (compact) {
                drawIcon(c, icon, w / 2, h / 2, flat ? 40 : 28, iconP);
                if (mark != null)   // a dot at the top right says there is a count
                    drawMarkDot(c, w, h);
                return;
            }
            float mw = markWidth(), mg = mark != null ? Theme.S2 : 0;
            String label = fit(title, labelP, Math.max(10, w - 2 * Theme.S4 - iw - ig - mw - mg));
            float lw = labelP.measureText(label), total = iw + ig + lw + mg + mw, x = (w - total) / 2;
            if (glyph != null) {
                ringP.setStrokeWidth(3);
                ringP.setColor(ink);
                glyphP.setColor(ink);
                c.drawCircle(x + iw / 2, h / 2, GLYPH / 2 - 1.5f, ringP);
                Paint.FontMetrics gm = glyphP.getFontMetrics();
                c.drawText(glyph, x + iw / 2 - glyphP.measureText(glyph) / 2, h / 2 - (gm.ascent + gm.descent) / 2,
                           glyphP);
            } else if (icon != null) {
                drawIcon(c, icon, x + iw / 2, h / 2, iw, iconP);
            }
            Paint.FontMetrics fm = labelP.getFontMetrics();
            c.drawText(label, x + iw + ig, h / 2 - (fm.ascent + fm.descent) / 2, labelP);
            if (mark != null) {
                float mx = x + iw + ig + lw + mg;
                markR.set(mx, (h - MARK_H) / 2, mx + mw, (h + MARK_H) / 2);
                fillP.setColor(dim ? Theme.TEXT_FAINT : Theme.ACCENT);
                c.drawRoundRect(markR, MARK_H / 2, MARK_H / 2, fillP);
                markP.setColor(Theme.GLYPH_INK);
                Paint.FontMetrics mf = markP.getFontMetrics();
                c.drawText(mark, markR.centerX() - markP.measureText(mark) / 2,
                           h / 2 - (mf.ascent + mf.descent) / 2, markP);
            }
        }

        private void drawMarkDot(Canvas c, float w, float h) {
            fillP.setColor(dim ? Theme.TEXT_FAINT : Theme.ACCENT);
            c.drawCircle(w * 0.78f, h * 0.22f, 8, fillP);
        }
    }

    /**
     * Home's layout (the art tile, then the title column): side by side on a wide stage (16:9 and wider), stacked
     * on a narrow one (4:3, square: a single-screen handheld), where the art shrinks to {@link Theme#ART_COMPACT} and
     * the column gets the full width, so the buttons keep their labels. The first child is the art, the second the
     * column; the switch happens in onMeasure, from the width the row is given.
     */
    static final class HeroRow extends LinearLayout {
        /** Narrower than this (design pixels), the row stacks. */
        static final int STACK_BELOW = 1500;

        HeroRow(Context c) {
            super(c);
            setOrientation(HORIZONTAL);
        }

        /** True once measured stacked (tests). */
        boolean stacked() {
            return getOrientation() == VERTICAL;
        }

        @Override
        protected void onMeasure(int wSpec, int hSpec) {
            if (getChildCount() == 2 && MeasureSpec.getMode(wSpec) != MeasureSpec.UNSPECIFIED) {
                boolean stack = MeasureSpec.getSize(wSpec) < STACK_BELOW;
                LayoutParams art = (LayoutParams)getChildAt(0).getLayoutParams();
                LayoutParams info = (LayoutParams)getChildAt(1).getLayoutParams();
                setOrientation(stack ? VERTICAL : HORIZONTAL);
                setGravity(stack ? Gravity.CENTER_VERTICAL | Gravity.START : Gravity.CENTER_VERTICAL);
                art.width = art.height = stack ? Theme.ART_COMPACT : Theme.ART;
                info.width = stack ? LayoutParams.MATCH_PARENT : 0;
                info.weight = stack ? 0 : 1;
                info.leftMargin = stack ? 0 : Theme.S5;
                info.topMargin = stack ? Theme.S4 : 0;
            }
            super.onMeasure(wSpec, hSpec);
        }
    }

    /**
     * A list screen's two columns (the list, then the focused row's description): the list is listW wide while the
     * description keeps descMin beside it; on a narrower stage (4:3, square) the list gives way, never below half.
     * The first child is the list (its width set here, its negative left margin kept), the second the description.
     */
    static final class ListSplit extends LinearLayout {
        private final int listW, descMin;
        /** The description's room under the list on an upright stage. */
        static final int DESC_UPRIGHT = 420;
        int descUpright = DESC_UPRIGHT;

        ListSplit(Context c, int listW, int descMin) {
            super(c);
            this.listW = listW;
            this.descMin = descMin;
            setOrientation(HORIZONTAL);
        }

        @Override
        protected void onMeasure(int wSpec, int hSpec) {
            if (getChildCount() == 2 && Theme.portrait) {
                // Upright: the list over the whole width, the focused row's description under it.
                setOrientation(VERTICAL);
                LayoutParams list = (LayoutParams)getChildAt(0).getLayoutParams();
                LayoutParams desc = (LayoutParams)getChildAt(1).getLayoutParams();
                list.width = LayoutParams.MATCH_PARENT;
                list.height = 0;
                list.weight = 1;
                list.rightMargin = list.leftMargin;
                desc.width = LayoutParams.MATCH_PARENT;
                desc.height = descUpright;
                desc.weight = 0;
                desc.leftMargin = 0;
            } else if (getChildCount() == 2 && MeasureSpec.getMode(wSpec) != MeasureSpec.UNSPECIFIED) {
                int w = MeasureSpec.getSize(wSpec);
                LayoutParams list = (LayoutParams)getChildAt(0).getLayoutParams();
                LayoutParams desc = (LayoutParams)getChildAt(1).getLayoutParams();
                int room = w - desc.leftMargin - descMin - list.leftMargin;   // the margin is negative: the plates
                list.width = Math.max(Math.min(listW, room), w / 2);
            }
            super.onMeasure(wSpec, hSpec);
        }
    }

    /**
     * A row of PillButtons that stays on one line: when the buttons do not fit, the quiet pills with an icon turn
     * into icon-only circles, from the last one back, until they do.
     */
    static final class PillRow extends LinearLayout {
        PillRow(Context c) {
            super(c);
            setOrientation(HORIZONTAL);
            setClipChildren(false);
        }

        /** A focused pill grows (FOCUS_SCALE) past the row's edges: neither the row nor what holds it cuts it. */
        @Override
        protected void onAttachedToWindow() {
            super.onAttachedToWindow();
            for (android.view.ViewParent p = getParent();
                 p instanceof ViewGroup && !(p instanceof Stage) && !(p instanceof android.widget.ScrollView); p = p.getParent())
                ((ViewGroup)p).setClipChildren(false);
        }

        @Override
        protected void onMeasure(int wSpec, int hSpec) {
            for (int i = 0; i < getChildCount(); i++)
                if (getChildAt(i) instanceof PillButton)
                    ((PillButton)getChildAt(i)).setCompact(false);
            super.onMeasure(wSpec, hSpec);
            if (MeasureSpec.getMode(wSpec) == MeasureSpec.UNSPECIFIED)
                return;
            int avail = MeasureSpec.getSize(wSpec) - getPaddingLeft() - getPaddingRight();
            for (int i = getChildCount() - 1; i >= 0 && used() > avail; i--) {
                View v = getChildAt(i);
                if (v instanceof PillButton && ((PillButton)v).canCompact()) {
                    ((PillButton)v).setCompact(true);
                    super.onMeasure(wSpec, hSpec);
                }
            }
        }

        /** The children's measured widths and margins. */
        private int used() {
            int u = 0;
            for (int i = 0; i < getChildCount(); i++) {
                View v = getChildAt(i);
                if (v.getVisibility() == GONE)
                    continue;
                LayoutParams p = (LayoutParams)v.getLayoutParams();
                u += v.getMeasuredWidth() + p.leftMargin + p.rightMargin;
            }
            return u;
        }
    }

    // ---- Tile, Flow, SavesStrip: a game's page (the new interface) ------------------------------------------------------

    /** One thing to do with a game: an icon, its name, and what it is set to. */
    static final class Tile extends Selectable {
        static final int H = 128;
        private final Icon icon;
        private String sub = "";
        private final Paint faceP = fill(0), iconP = stroke(Theme.TEXT, 3.5f);
        private final TextPaint nameP = textPaint(Theme.T_BODY, Theme.BOLD, Theme.TEXT);
        private final TextPaint subP = textPaint(Theme.T_SMALL - 2, Theme.REGULAR, Theme.TEXT_DIM);
        private final Paint frameP = stroke(Theme.TEXT, Theme.FRAME_W);
        private final RectF r = new RectF();

        Tile(Context c, Icon icon, String title, String sub) {
            super(c);
            this.icon = icon;
            this.title = title;
            setSub(sub);
        }

        @Override
        boolean framed() {
            return true;
        }

        void setSub(String s) {
            sub = s == null ? "" : s;
            setContentDescription(sub.isEmpty() ? title : title + ", " + sub);
            invalidate();
        }

        @Override
        float plateInsetX() {
            return 0;
        }

        @Override
        float plateInsetY() {
            return 0;
        }

        @Override
        float plateRadius(float h) {
            return Theme.ROW_RADIUS;
        }

        @Override
        protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            r.set(0, 0, w, h);
            faceP.setColor(Theme.alpha(Theme.PANEL_HI, isPressed() ? 1 : 0.75f));
            c.drawRoundRect(r, Theme.ROW_RADIUS, Theme.ROW_RADIUS, faceP);
            drawFrame(c, r, Theme.ROW_RADIUS, 1, focusT, frameP);   // the next tile is close
            iconP.setColor(Theme.TEXT);
            drawIcon(c, icon, 42, h / 2, 38, iconP);
            Paint.FontMetrics a = nameP.getFontMetrics(), b = subP.getFontMetrics();
            float th = a.descent - a.ascent, sh = sub.isEmpty() ? 0 : b.descent - b.ascent + 2, y = (h - th - sh) / 2;
            c.drawText(fit(title, nameP, w - 86), 76, y - a.ascent, nameP);
            if (sh > 0)
                c.drawText(fit(sub, subP, w - 86), 76, y + th + 2 - b.ascent, subP);
        }
    }

    /** One stage of a Prepare on a game's page: its number (a check once done), its name, what happens in it. */
    static final class StepCard extends View {
        static final int H = 176;
        private final int n;
        private int state;
        private final String name;
        private final TextPaint nameP = textPaint(Theme.T_ROW - 2, Theme.BOLD, Theme.TEXT);
        private final TextPaint numP = textPaint(44, Theme.BOLD, Theme.WARN);
        private final TextPaint subP = textPaint(Theme.T_BODY, Theme.REGULAR, Theme.TEXT_DIM);
        private final Paint faceP = fill(0), ringP = stroke(Theme.WARN, 4);
        private final String subText;
        private android.text.StaticLayout lines;

        /** state: -1 to do, 0 now, 1 done. */
        StepCard(Context c, int n, String name, String sub, int state) {
            super(c);
            this.n = n;
            this.name = name;
            this.subText = sub;
            this.state = state;
            setContentDescription(n + ". " + name + ", " + sub);
        }

        void setState(int state) {
            if (state == this.state)
                return;
            this.state = state;
            invalidate();
        }

        int stateForTest() {
            return state;
        }

        @Override
        protected void onSizeChanged(int w, int h, int ow, int oh) {
            lines = android.text.StaticLayout.Builder.obtain(subText, 0, subText.length(), subP, Math.max(1, w - 52))
                            .setMaxLines(2).setEllipsize(TextUtils.TruncateAt.END).build();
        }

        @Override
        protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            faceP.setColor(Theme.alpha(Theme.PANEL_HI, 0.75f));
            c.drawRoundRect(0, 0, w, h, Theme.PLATE_RADIUS, Theme.PLATE_RADIUS, faceP);
            if (state == 0)
                c.drawRoundRect(2, 2, w - 2, h - 2, Theme.PLATE_RADIUS, Theme.PLATE_RADIUS, ringP);
            float cy = 50, x = 26;
            if (state > 0) {
                ShelvesView.mark(c, faceP, PlayState.READY, x + 18, cy, 18, Theme.OK);
                x += 52;
            } else {
                numP.setColor(n == 4 ? Theme.OK : Theme.WARN);
                Paint.FontMetrics fm = numP.getFontMetrics();
                String s = String.valueOf(n);
                c.drawText(s, x, cy - (fm.ascent + fm.descent) / 2, numP);
                x += numP.measureText(s) + 16;
            }
            Paint.FontMetrics fm = nameP.getFontMetrics();
            c.drawText(fit(name, nameP, w - x - 20), x, cy - (fm.ascent + fm.descent) / 2, nameP);
            if (lines != null) {
                c.save();
                c.translate(26, 88);
                lines.draw(c);
                c.restore();
            }
        }
    }

    /**
     * Game settings' first screen: a large picture with three cards beside it and a line of tiles under them. The
     * first child is the picture, the next three the cards. Upright, or square with many tiles, they reflow.
     */
    static final class Mosaic extends ViewGroup {
        private static final int GAP = 14, CARDS = 3;
        private float pictureH;

        Mosaic(Context c) {
            super(c);
            setClipChildren(false);
        }

        private void place(int i, float l, float t, float w, float h, boolean lay) {
            View v = getChildAt(i);
            if (lay)
                v.layout(Math.round(l), Math.round(t), Math.round(l + w), Math.round(t + h));
            else
                v.measure(MeasureSpec.makeMeasureSpec(Math.round(w), MeasureSpec.EXACTLY),
                          MeasureSpec.makeMeasureSpec(Math.round(h), MeasureSpec.EXACTLY));
        }

        /** Measures or lays out the children in w x h (h 0: as tall as it takes); the height. */
        private int run(int w, int h, boolean lay) {
            int tiles = getChildCount() - 1 - CARDS;
            if (Theme.portrait) {
                float y = 0, ch = 176, th = 196, tw = (w - GAP) / 2f, ph = pictureH;
                place(0, 0, y, w, ph, lay);
                y += ph + GAP;
                for (int i = 0; i < CARDS; i++, y += ch + GAP)
                    place(1 + i, 0, y, w, ch, lay);
                for (int i = 0; i < tiles; i++)
                    place(1 + CARDS + i, i % 2 * (tw + GAP), y + i / 2 * (th + GAP), tw, th, lay);
                return Math.round(y + (tiles + 1) / 2 * (th + GAP));
            }
            int cols = w >= 1500 || tiles <= 3 ? tiles : (tiles + 1) / 2, lines = (tiles + cols - 1) / Math.max(1, cols);
            float th = lines > 1 ? 150 : Math.max(150, Math.min(210, h * 0.225f));
            float top = h - lines * (th + GAP), side = w * (w >= 1500 ? 0.335f : 0.37f), ch = (top - 2 * GAP) / CARDS;
            place(0, 0, 0, w - side - GAP, top, lay);
            for (int i = 0; i < CARDS; i++)
                place(1 + i, w - side, i * (ch + GAP), side, ch, lay);
            float tw = (w - (cols - 1) * GAP) / (float)cols;
            for (int i = 0; i < tiles; i++)
                place(1 + CARDS + i, i % cols * (tw + GAP), top + GAP + i / cols * (th + GAP), tw, th, lay);
            return h;
        }

        @Override
        protected void onMeasure(int wSpec, int hSpec) {
            int w = MeasureSpec.getSize(wSpec), room = MeasureSpec.getSize(hSpec);   // upright: what the scroller shows
            pictureH = w * 0.68f;
            int over = Theme.portrait && room > 0 ? run(w, room, false) - GAP - room : 0;
            if (over > 0)   // a lower picture when that shows everything at once
                pictureH = Math.max(w * 0.45f, pictureH - over);
            setMeasuredDimension(w, run(w, room, false));
        }

        @Override
        protected void onLayout(boolean changed, int l, int t, int r, int b) {
            run(r - l, b - t, true);
        }
    }

    /** Children of one height in equal columns, as many as fit at least minW wide. */
    static final class Flow extends ViewGroup {
        private final int minW, childH;

        Flow(Context c, int minW, int childH) {
            super(c);
            this.minW = minW;
            this.childH = childH;
            setClipChildren(false);
        }

        private int columns(int w) {
            int most = Math.max(1, (w + Theme.S2) / (minW + Theme.S2)), n = Math.max(1, getChildCount());
            return n <= most ? most : Math.min(most, (n + (n - 1) / most) / ((n - 1) / most + 1));   // even lines
        }

        @Override
        protected void onMeasure(int wSpec, int hSpec) {
            int w = MeasureSpec.getSize(wSpec), n = columns(w), cw = (w - (n - 1) * Theme.S2) / n;
            for (int i = 0; i < getChildCount(); i++)
                getChildAt(i).measure(MeasureSpec.makeMeasureSpec(cw, MeasureSpec.EXACTLY),
                                      MeasureSpec.makeMeasureSpec(childH, MeasureSpec.EXACTLY));
            int lines = (getChildCount() + n - 1) / n;
            setMeasuredDimension(w, Math.max(0, lines * (childH + Theme.S2) - Theme.S2));
        }

        @Override
        protected void onLayout(boolean changed, int l, int t, int r, int b) {
            int n = columns(r - l);
            for (int i = 0; i < getChildCount(); i++) {
                View v = getChildAt(i);
                int x = i % n * (v.getMeasuredWidth() + Theme.S2), y = i / n * (childH + Theme.S2);
                v.layout(x, y, x + v.getMeasuredWidth(), y + childH);
            }
        }
    }

    /** One saved game: its picture, large, with its place and its date. Shown, not chosen: the game's menu loads it. */
    static final class SaveCard extends View {
        static final int H = 226;
        private final android.graphics.Bitmap picture;
        private final String name, when;
        private final Paint faceP = fill(0), bmpP = new Paint(Paint.FILTER_BITMAP_FLAG | Paint.ANTI_ALIAS_FLAG);
        private final TextPaint nameP = textPaint(Theme.T_BODY, Theme.BOLD, Theme.TEXT);
        private final TextPaint whenP = textPaint(Theme.T_SMALL - 2, Theme.REGULAR, Theme.TEXT_DIM);
        private final RectF r = new RectF();
        private final Path clip = new Path();

        SaveCard(Context c, android.graphics.Bitmap picture, String name, String when) {
            super(c);
            this.picture = picture;
            this.name = name;
            this.when = when;
            setContentDescription(name + ", " + when);
        }

        @Override
        protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight() - 76;
            r.set(0, 0, w, h);
            clip.reset();
            clip.addRoundRect(r, Theme.ROW_RADIUS, Theme.ROW_RADIUS, Path.Direction.CW);
            c.save();
            c.clipPath(clip);
            faceP.setColor(Theme.PANEL_HI);
            c.drawRect(r, faceP);
            if (picture != null) {
                float s = Math.max(w / picture.getWidth(), h / picture.getHeight());
                float pw = picture.getWidth() * s / 2, ph = picture.getHeight() * s / 2;
                c.drawBitmap(picture, null, new RectF(w / 2 - pw, h / 2 - ph, w / 2 + pw, h / 2 + ph), bmpP);
            } else {
                noPicture(c, r, 0);
            }
            c.restore();
            c.drawText(fit(name, nameP, w), 0, h + 34, nameP);
            c.drawText(fit(when, whenP, w), 0, h + 66, whenP);
        }
    }

    // ---- Tabs: a screen's sections, switched with L1 / R1 -------------------------------------------------------------

    /**
     * The tabs of a screen's top bar (Settings): the labels, the active one in TEXT with an ACCENT underline, the
     * others TEXT_DIM, flanked by the L1 and R1 glyphs that switch them. Not focusable; a tap on a label opens it, on a
     * glyph the previous or next one.
     */
    static final class Tabs extends View {
        interface Listener {
            void onTab(int index);
        }

        private final String[] labels;
        private final int active;
        private final Listener listener;
        private final TextPaint tp = textPaint(Theme.T_ROW, Theme.REGULAR, Theme.TEXT_DIM);
        private final TextPaint gp = textPaint(Theme.T_SMALL - 2, Theme.MEDIUM, Theme.TEXT_DIM);
        private final Paint ringP = stroke(Theme.TEXT_DIM, 2), lineP = fill(Theme.ACCENT), plateP = fill(0);
        private final float[] left, width;
        private final RectF r = new RectF();
        /** The new interface: a plate behind, the open tab in bold and its line on the plate's edge. */
        private final boolean plate = Theme.newUi;
        private final float GLYPH_W = plate ? 64 : 48, GLYPH_H = plate ? 50 : 40, GAP = plate ? 56 : Theme.S5,
                            PAD = plate ? Theme.S3 : 0;
        private static final float UNDERLINE = 4;

        Tabs(Context c, String[] labels, int active, Listener listener) {
            super(c);
            this.labels = labels;
            this.active = active;
            this.listener = listener;
            left = new float[labels.length];
            width = new float[labels.length];
            if (plate) {
                tp.setTypeface(Theme.BOLD);
                tp.setTextSize(Theme.T_ROW - 2);
                gp.setTypeface(Theme.BOLD);
                gp.setColor(Theme.TEXT);
                ringP.setColor(Theme.TEXT);
                ringP.setStrokeWidth(3);
            }
            float x = PAD + GLYPH_W + GAP - Theme.S2;
            for (int i = 0; i < labels.length; i++) {
                width[i] = tp.measureText(labels[i]);
                left[i] = x;
                x += width[i] + GAP;
            }
            setFocusable(false);
        }

        int activeForTest() {
            return active;
        }

        /** The underline's colour: the accent the screen was built with. */
        int accentForTest() {
            return lineP.getColor();
        }

        private float total() {
            int n = labels.length;
            return n == 0 ? 2 * GLYPH_W : left[n - 1] + width[n - 1] + GAP - Theme.S2 + GLYPH_W + PAD;
        }

        private boolean spread;

        /** Upright: the labels share the whole width, without a plate nor the L1 / R1 marks (the buttons still work). */
        Tabs spread() {
            spread = true;
            return this;
        }

        /** Below 1 when the labels are wider than the room given (Game settings' five tabs on a square stage). */
        private float fit = 1;

        @Override
        protected void onMeasure(int w, int h) {
            if (spread) {
                setMeasuredDimension(MeasureSpec.getSize(w), MeasureSpec.getMode(h) == MeasureSpec.EXACTLY
                                                                     ? MeasureSpec.getSize(h) : Theme.TOP_BAR_H);
                return;
            }
            int natural = Math.round(total()) + 2, width = natural;
            if (MeasureSpec.getMode(w) != MeasureSpec.UNSPECIFIED && MeasureSpec.getSize(w) < natural)
                width = MeasureSpec.getSize(w);
            fit = width / (float)natural;
            setMeasuredDimension(width, MeasureSpec.getMode(h) == MeasureSpec.EXACTLY ? MeasureSpec.getSize(h)
                                                                                      : Theme.TOP_BAR_H);
        }

        float fitForTest() {
            return fit;
        }

        private void glyph(Canvas c, float x, float cy, String g) {
            r.set(x + 1, cy - GLYPH_H / 2, x + GLYPH_W - 1, cy + GLYPH_H / 2);
            c.drawRoundRect(r, GLYPH_H / 2, GLYPH_H / 2, ringP);
            Paint.FontMetrics fm = gp.getFontMetrics();
            c.drawText(g, x + GLYPH_W / 2 - gp.measureText(g) / 2, cy - (fm.ascent + fm.descent) / 2, gp);
        }

        @Override
        protected void onDraw(Canvas c) {
            float cy = getHeight() / 2f;
            if (spread) {
                drawSpread(c, cy);
                return;
            }
            if (plate) {
                plateP.setColor(Theme.alpha(Theme.BG_BOTTOM, 0.86f));
                c.drawRoundRect(0, 0, getWidth(), getHeight(), Theme.PLATE_RADIUS, Theme.PLATE_RADIUS, plateP);
            }
            c.save();
            c.scale(fit, fit, 0, cy);
            glyph(c, PAD, cy, "L1");
            Paint.FontMetrics fm = tp.getFontMetrics();
            float base = cy - (fm.ascent + fm.descent) / 2;
            for (int i = 0; i < labels.length; i++) {
                tp.setColor(plate ? i == active ? Theme.ACCENT : Theme.TEXT : i == active ? Theme.TEXT : Theme.TEXT_DIM);
                c.drawText(labels[i], left[i], base, tp);
                if (i == active && plate) {
                    float bottom = cy + (getHeight() - cy) / fit;
                    c.drawRect(left[i] - Theme.S3, bottom - 6, left[i] + width[i] + Theme.S3, bottom, lineP);
                } else if (i == active)
                    c.drawRoundRect(left[i], base + Theme.S2, left[i] + width[i], base + Theme.S2 + UNDERLINE,
                                    UNDERLINE / 2, UNDERLINE / 2, lineP);
            }
            glyph(c, total() - GLYPH_W - PAD, cy, "R1");
            c.restore();
        }

        private void drawSpread(Canvas c, float cy) {
            float each = getWidth() / (float)Math.max(1, labels.length), size = tp.getTextSize();
            Paint.FontMetrics fm = tp.getFontMetrics();
            for (int i = 0; i < labels.length; i++) {
                tp.setColor(i == active ? Theme.ACCENT : Theme.TEXT);
                tp.setTextSize(size * Math.min(1, (each - Theme.S3) / Math.max(1, width[i])));
                c.drawText(labels[i], each * (i + 0.5f) - tp.measureText(labels[i]) / 2, cy - (fm.ascent + fm.descent) / 2, tp);
                tp.setTextSize(size);
                if (i == active)
                    c.drawRect(each * i, getHeight() - 6, each * (i + 1), getHeight(), lineP);
            }
        }

        @Override
        public boolean onTouchEvent(MotionEvent e) {
            if (e.getAction() == MotionEvent.ACTION_DOWN)
                return true;
            if (e.getAction() != MotionEvent.ACTION_UP || listener == null)
                return super.onTouchEvent(e);
            if (spread) {
                int at = Math.max(0, Math.min(labels.length - 1, (int)(e.getX() * labels.length / Math.max(1, getWidth()))));
                if (at != active)
                    listener.onTab(at);
                return true;
            }
            float x = e.getX() / fit;
            int n = labels.length;
            if (x < GLYPH_W) {
                listener.onTab((active - 1 + n) % n);
                return true;
            }
            if (x > total() - GLYPH_W) {
                listener.onTab((active + 1) % n);
                return true;
            }
            for (int i = 0; i < n; i++) {
                if (x >= left[i] - GAP / 2 && x <= left[i] + width[i] + GAP / 2) {
                    if (i != active)
                        listener.onTab(i);
                    return true;
                }
            }
            return true;
        }
    }

    // ---- Sheet: a list over the screen, from the right ------------------------------------------------------------

    /**
     * An overlay list (the library's Options): a scrim over the screen, and on the right a flat PANEL sheet with a
     * title, MenuRows and its own hints. The launcher adds the rows, keeps the focus in it while it is open, and
     * closes it on B (or a tap on the scrim: onClose).
     */
    static final class Sheet extends android.widget.FrameLayout {
        static final int W = 600;
        static final float SCRIM = 0.55f;
        final android.widget.LinearLayout rows, hints;
        private final android.widget.LinearLayout panel;
        private int textAt;

        Sheet(Context c, String title, Runnable onClose) {
            super(c);
            setBackgroundColor(Theme.alpha(0xFF000000, SCRIM));
            setClickable(true);
            setOnClickListener(v -> onClose.run());
            panel = new android.widget.LinearLayout(c);
            panel.setOrientation(android.widget.LinearLayout.VERTICAL);
            panel.setBackgroundColor(GamePalette.over(Theme.PANEL, (Theme.PANEL >>> 24) / 255.0, Theme.BG_BOTTOM));   // nothing shows through
            panel.setClickable(true);   // a tap on the sheet is not one on the scrim
            panel.setPadding(Theme.S5, Theme.MARGIN_TOP, Theme.S5, Theme.MARGIN_BOTTOM);
            android.widget.TextView t = Theme.oneLine(Theme.text(c, Theme.T_TITLE, Theme.MEDIUM, Theme.TEXT, title));
            t.setGravity(android.view.Gravity.CENTER_VERTICAL);
            android.widget.LinearLayout.LayoutParams tl =
                    new android.widget.LinearLayout.LayoutParams(LayoutParams.MATCH_PARENT, Theme.TOP_BAR_H);
            tl.bottomMargin = Theme.S4;
            panel.addView(t, tl);
            rows = new android.widget.LinearLayout(c);
            rows.setOrientation(android.widget.LinearLayout.VERTICAL);
            rows.setClipChildren(false);
            android.widget.LinearLayout.LayoutParams rl =
                    new android.widget.LinearLayout.LayoutParams(LayoutParams.MATCH_PARENT, 0, 1);
            rl.leftMargin = rl.rightMargin = Theme.S3 - Theme.S5;   // the plates 24 px from the sheet's edges
            if (Theme.newUi) {   // taller rows: a long sheet scrolls
                android.widget.ScrollView s = new android.widget.ScrollView(c);
                s.setVerticalScrollBarEnabled(false);
                s.addView(rows, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT));
                panel.addView(s, rl);
            } else {
                panel.addView(rows, rl);
            }
            textAt = panel.getChildCount() - 1;
            hints = new android.widget.LinearLayout(c);
            hints.setOrientation(android.widget.LinearLayout.HORIZONTAL);
            hints.setGravity(android.view.Gravity.CENTER_VERTICAL);
            panel.addView(hints, new android.widget.LinearLayout.LayoutParams(LayoutParams.MATCH_PARENT,
                                                                              Theme.FOOTER_H));
            addView(panel, new LayoutParams(W, LayoutParams.MATCH_PARENT, android.view.Gravity.END));
        }

        void addRow(MenuRow r) {
            rows.addView(r, new android.widget.LinearLayout.LayoutParams(LayoutParams.MATCH_PARENT, Theme.ROW_H));
        }

        /** A paragraph between the title and the rows (the update's offer), at most maxLines lines. */
        android.widget.TextView addText(String text, int maxLines) {
            android.widget.TextView t = Theme.body(getContext(), text);
            t.setMaxLines(maxLines);
            t.setEllipsize(android.text.TextUtils.TruncateAt.END);
            android.widget.LinearLayout.LayoutParams p = new android.widget.LinearLayout.LayoutParams(
                    LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT);
            p.bottomMargin = Theme.S4;
            panel.addView(t, textAt++, p);
            return t;
        }

        void addHint(Hint h) {
            android.widget.LinearLayout.LayoutParams p = new android.widget.LinearLayout.LayoutParams(
                    LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT);
            p.leftMargin = hints.getChildCount() == 0 ? 0 : Theme.S4;
            hints.addView(h, p);
        }

        java.util.List<MenuRow> rowsForTest() {
            java.util.List<MenuRow> out = new java.util.ArrayList<>();
            for (int i = 0; i < rows.getChildCount(); i++)
                out.add((MenuRow)rows.getChildAt(i));
            return out;
        }
    }

    // ---- Glide: the one focus highlight, gliding from row to row --------------------------------------------------

    /**
     * Drawn over the stage: a flat plate (ACCENT at 14 %) with a 2.5 px ACCENT outline around the focused row or
     * button, or a 4 px ACCENT ring around a focused game card's art. When the focus moves it glides from the old
     * place to the new one (Theme.ANIM_GLIDE_MS); when the target itself moves (a scroll, its focus scale) it follows
     * at once. Not focusable, lets touches through.
     */
    static final class Glide extends View implements ViewTreeObserver.OnPreDrawListener {
        /** The plate's opacity, the outline's and the ring's widths, the ring's gap to the art. */
        static final float PLATE_ALPHA = 0.14f, OUTLINE = 2.5f, RING = 4, RING_GAP = 4;
        private View target;
        private final RectF from = new RectF(), to = new RectF(), cur = new RectF(), tmp = new RectF();
        private final RectF art = new RectF();
        private float t = 1, fromRad, toRad;
        private ValueAnimator anim;
        private final Paint plateP = fill(Theme.alpha(Theme.ACCENT, PLATE_ALPHA)), lineP = stroke(Theme.newUi ? Theme.TEXT : Theme.ACCENT, Theme.newUi ? 5 : OUTLINE);
        private final Paint ringP = stroke(Theme.ACCENT, RING);

        Glide(Context c) {
            super(c);
            setFocusable(false);
            setClickable(false);
        }

        ValueAnimator animatorForTest() {
            return anim;
        }

        View targetForTest() {
            return target;
        }

        /** The plate's colour (tests: the focus contrast). */
        int plateColorForTest() {
            return plateP.getColor();
        }

        /** The outline's colour: the accent the stage was built with (tests: the game theme reaches every view). */
        int outlineColorForTest() {
            return lineP.getColor();
        }

        @Override
        protected void onAttachedToWindow() {
            super.onAttachedToWindow();
            getViewTreeObserver().addOnPreDrawListener(this);
        }

        @Override
        protected void onDetachedFromWindow() {
            getViewTreeObserver().removeOnPreDrawListener(this);
            super.onDetachedFromWindow();
        }

        /** v's drawn bounds (its scale and every scroll on the way included) in the coordinates of host. */
        private boolean rectIn(View v, View host, RectF out) {
            out.set(0, 0, v.getWidth(), v.getHeight());
            View cur = v;
            while (cur != host) {
                cur.getMatrix().mapRect(out);
                out.offset(cur.getLeft(), cur.getTop());
                if (!(cur.getParent() instanceof View))
                    return false;
                View p = (View)cur.getParent();
                out.offset(-p.getScrollX(), -p.getScrollY());
                cur = p;
            }
            return true;
        }

        /** The highlight's place for f, from its drawn bounds b: the plate, or the ring around a card's art. */
        private float place(View f, RectF b, RectF out) {
            float k = f.getWidth() > 0 ? b.width() / f.getWidth() : 1;
            if (f instanceof GameCard) {
                ((GameCard)f).artRect(art);
                float g = (RING_GAP + RING / 2) * k;
                out.set(b.left + art.left * k - g, b.top + art.top * k - g, b.left + art.right * k + g,
                        b.top + art.bottom * k + g);
                return (Theme.ART_RADIUS + RING_GAP + RING / 2) * k;
            }
            Selectable s = (Selectable)f;
            out.set(b.left + s.plateInsetX() * k, b.top + s.plateInsetY() * k, b.right - s.plateInsetX() * k,
                    b.bottom - s.plateInsetY() * k);
            return s.plateRadius(out.height() / k) * k;
        }

        /** The highlight's rectangle now: from the old place to the new one, t of the way. */
        private void lerp(RectF out) {
            out.set(from.left + (to.left - from.left) * t, from.top + (to.top - from.top) * t,
                    from.right + (to.right - from.right) * t, from.bottom + (to.bottom - from.bottom) * t);
        }

        @Override
        public boolean onPreDraw() {
            View host = (View)getParent();
            View f = host == null ? null : host.findFocus();
            if (!(f instanceof Selectable || f instanceof GameCard) || !f.isShown() || !rectIn(f, host, tmp)) {
                if (target != null) {
                    target = null;
                    invalidate();
                }
                return true;
            }
            float rad = place(f, tmp, tmp);
            if (f != target) {
                if (target == null) {
                    from.set(tmp);
                    to.set(tmp);
                    fromRad = toRad = rad;
                    t = 1;
                } else {
                    lerp(cur);
                    fromRad = fromRad + (toRad - fromRad) * t;
                    from.set(cur);
                    to.set(tmp);
                    toRad = rad;
                    t = 0;
                    if (anim != null)
                        anim.cancel();
                    anim = ValueAnimator.ofFloat(0, 1);
                    anim.setDuration(Theme.ANIM_GLIDE_MS);
                    anim.setInterpolator(new android.view.animation.DecelerateInterpolator(1.6f));
                    anim.addUpdateListener(a -> {
                        t = (float)a.getAnimatedValue();
                        invalidate();
                    });
                    anim.start();
                }
                target = f;
                invalidate();
            } else if (!tmp.equals(to)) {
                if (anim == null || !anim.isRunning()) {
                    from.set(tmp);
                    fromRad = rad;
                }
                to.set(tmp);
                toRad = rad;
                invalidate();
            }
            return true;
        }

        @Override
        protected void onDraw(Canvas c) {
            if (target == null)
                return;
            lerp(cur);
            float rad = fromRad + (toRad - fromRad) * t;
            if (target instanceof GameCard) {
                c.drawRoundRect(cur, rad, rad, ringP);
                return;
            }
            if (target instanceof Selectable && ((Selectable)target).framed())
                return;
            if (target instanceof PillButton && ((PillButton)target).primary && !((PillButton)target).dim)
                return;   // the solid Play is its own highlight
            c.drawRoundRect(cur, rad, rad, plateP);
            RectF o = new RectF(cur);
            o.inset(OUTLINE / 2, OUTLINE / 2);
            c.drawRoundRect(o, rad, rad, lineP);
        }
    }

    // ---- ArtTile: the game's title image, or a monogram -------------------------------------------------------------

    /**
     * The game's identity on Home: its title image from the XBE (TitleArt) in a rounded tile, or, without one, a monogram (the title's initials on a gradient whose hue comes from the title ID), or,
     * with no game at all, a disc.
     */
    static class ArtTile extends View {
        private android.graphics.Bitmap art;
        private String initials = "";
        private int color = Theme.ACCENT_DEEP;
        private boolean empty = true;
        private final Paint bmpP = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
        private final Paint bgP = fill(0xFF000000), lineP = stroke(Theme.alpha(Theme.TEXT, 0.10f), 2);
        private final Paint ringP = stroke(Theme.alpha(Theme.TEXT, 0.06f), 2);
        private final Paint iconP = stroke(Theme.TEXT_FAINT, 5);
        private final TextPaint monoP = textPaint(150, Theme.MEDIUM, Theme.alpha(Theme.ON_ART, 0.94f));
        private final RectF r = new RectF();
        private final Path clip = new Path();

        ArtTile(Context c) {
            super(c);
            monoP.setLetterSpacing(0.02f);
        }

        void setArt(android.graphics.Bitmap b, int color) {
            art = b;
            this.color = color;
            empty = false;
            invalidate();
        }

        void setMonogram(String initials, int color) {
            art = null;
            this.initials = initials == null ? "" : initials;
            this.color = color;
            empty = false;
            invalidate();
        }

        void setEmpty() {
            art = null;
            empty = true;
            color = Theme.LINE;
            invalidate();
        }

        boolean hasArtForTest() {
            return art != null;
        }

        @Override
        protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight(), in = 1, rad = Theme.ART_RADIUS;
            r.set(in, in, w - in, h - in);
            c.save();
            clip.reset();
            clip.addRoundRect(r, rad, rad, Path.Direction.CW);
            c.clipPath(clip);
            if (art != null) {
                bgP.setShader(null);
                bgP.setColor(0xFF000000);
                c.drawRect(r, bgP);
                float s = Math.max(r.width() / art.getWidth(), r.height() / art.getHeight());
                float dw = art.getWidth() * s, dh = art.getHeight() * s;
                RectF dst = new RectF(r.centerX() - dw / 2, r.centerY() - dh / 2, r.centerX() + dw / 2,
                                      r.centerY() + dh / 2);
                c.drawBitmap(art, null, dst, bmpP);
            } else if (!empty) {
                float[] hsv = new float[3];
                android.graphics.Color.colorToHSV(color, hsv);
                int c1 = Theme.hsv(hsv[0], 0.62f, 0.50f), c2 = Theme.hsv(hsv[0] + 34, 0.70f, 0.16f);
                bgP.setShader(new LinearGradient(r.left, r.top, r.right, r.bottom, c1, c2, Shader.TileMode.CLAMP));
                c.drawRect(r, bgP);
                bgP.setShader(null);
                for (int i = 1; i <= 5; i++)
                    c.drawCircle(r.right - r.width() * 0.12f, r.bottom - r.height() * 0.1f, r.width() * 0.17f * i,
                                 ringP);
                String s = initials.isEmpty() ? "?" : initials;
                float tw = monoP.measureText(s);
                if (tw > r.width() * 0.8f)
                    monoP.setTextSize(150 * r.width() * 0.8f / tw);
                Paint.FontMetrics fm = monoP.getFontMetrics();
                c.drawText(s, r.centerX() - monoP.measureText(s) / 2, r.centerY() - (fm.ascent + fm.descent) / 2,
                           monoP);
                monoP.setTextSize(150);
            } else {
                bgP.setShader(new LinearGradient(0, r.top, 0, r.bottom, Theme.PANEL_HI, Theme.BG_BOTTOM,
                                                 Shader.TileMode.CLAMP));
                c.drawRect(r, bgP);
                bgP.setShader(null);
                drawIcon(c, Icon.DISC, r.centerX(), r.centerY(), r.width() * 0.36f, iconP);
            }
            c.restore();
            c.drawRoundRect(r, rad, rad, lineP);
        }
    }

    // ---- PadDiagram: the device's buttons and what the game gets ----------------------------------------------------

    /**
     * A generic handheld (screen in the middle, sticks, D-pad, face buttons, shoulders, Start / Select) with, next to
     * each control, the Xbox controller button the game receives (src/input/xinput_device.c). Labels come from the
     * launcher (translated); drawn in code, no maker's art.
     */
    static final class PadDiagram extends View {
        /** Labels, in order: L1, L2, R1, R2, Select, Start, D-pad, left stick, right stick, face buttons, screen. */
        String[] labels = new String[11];
        /** The body's width, a fraction of the view's (narrower in the Controls screen's description column). */
        float bodyFrac = 0.52f;
        private final Paint bodyP = fill(Theme.opaque(Theme.PANEL)), lineP = stroke(Theme.alpha(Theme.TEXT, 0.22f), 2.5f);
        private final Paint ctlP = fill(Theme.blend(Theme.PANEL_HI, Theme.LINE, 0.65f)), ctlLine = stroke(Theme.alpha(Theme.TEXT, 0.35f), 2);
        private final Paint screenP = fill(Theme.BG_BOTTOM), accentP = stroke(Theme.alpha(Theme.ACCENT, 0.75f), 2);
        private final Paint dotP = fill(Theme.ACCENT);
        private final TextPaint keyP = textPaint(24, Theme.MEDIUM, Theme.TEXT);
        private final TextPaint labP = textPaint(Theme.T_SMALL, Theme.MEDIUM, Theme.ACCENT);
        private final TextPaint scrP = textPaint(Theme.T_SMALL, Theme.REGULAR, Theme.TEXT_FAINT);
        private final RectF r = new RectF();
        /** What the callouts take above and below the body. */
        private static final int ABOVE = 146, BELOW = 76;
        private float drawnW;

        PadDiagram(Context c) {
            super(c);
        }

        private String lab(int i) {
            return labels[i] == null ? "" : labels[i];
        }

        /** A label at (x, y), anchored left (align 0), centred (1) or right (2), with a dot and a leader line to (tx, ty). */
        private void callout(Canvas c, String s, float x, float y, int align, float tx, float ty) {
            c.drawLine(tx, ty, x, y, accentP);
            c.drawCircle(tx, ty, 5, dotP);
            float w = labP.measureText(s);
            float lx = align == 0 ? x + 12 : align == 1 ? x - w / 2 : x - w - 12;
            lx = Math.max(0, Math.min(lx, drawnW - w));
            float ly = align == 1 ? y - 14 : y + 9;
            c.drawText(s, lx, ly, labP);
        }

        private void key(Canvas c, float cx, float cy, float rad, String s) {
            c.drawCircle(cx, cy, rad, ctlP);
            c.drawCircle(cx, cy, rad, ctlLine);
            Paint.FontMetrics fm = keyP.getFontMetrics();
            c.drawText(s, cx - keyP.measureText(s) / 2, cy - (fm.ascent + fm.descent) / 2, keyP);
        }

        @Override
        protected void onDraw(Canvas c) {
            // the labels beside the body decide its width; a view too narrow or too low for them draws it all smaller
            float beside = 0;
            for (int i : new int[] { 1, 3, 6, 7, 8, 9 })
                beside = Math.max(beside, labP.measureText(lab(i)));
            beside += 44;
            float w = getWidth(), h = getHeight(), least = 2 * beside + 300;
            float k = Math.min(1, w / least);
            float bw = Math.min(Math.min(w / k * bodyFrac, w / k - 2 * beside), 640), bh = bw * 0.48f;
            k = Math.min(k, h / (ABOVE + bh + BELOW));
            c.save();
            c.scale(k, k);
            w /= k;
            h /= k;
            drawnW = w;
            float bx = (w - bw) / 2, by = Math.max(ABOVE, Math.min(h * 0.30f, h - bh - BELOW));
            // shoulders
            float sw = bw * 0.2f;
            r.set(bx + bw * 0.04f, by - 34, bx + bw * 0.04f + sw, by + 20);
            c.drawRoundRect(r, 22, 22, ctlP);
            c.drawRoundRect(r, 22, 22, ctlLine);
            r.set(bx + bw * 0.96f - sw, by - 34, bx + bw * 0.96f, by + 20);
            c.drawRoundRect(r, 22, 22, ctlP);
            c.drawRoundRect(r, 22, 22, ctlLine);
            // body and screen
            r.set(bx, by, bx + bw, by + bh);
            c.drawRoundRect(r, bh * 0.32f, bh * 0.32f, bodyP);
            c.drawRoundRect(r, bh * 0.32f, bh * 0.32f, lineP);
            float scw = bw * 0.48f, sch = bh * 0.74f;
            r.set(bx + (bw - scw) / 2, by + (bh - sch) / 2, bx + (bw + scw) / 2, by + (bh + sch) / 2);
            c.drawRoundRect(r, 14, 14, screenP);
            c.drawRoundRect(r, 14, 14, ctlLine);
            String scr = lab(10);
            int colon = scr.indexOf(':');       // « Retour : menu »: the button alone when not all of it holds
            if (colon > 0 && scrP.measureText(scr) > r.width() - 12)
                scr = scr.substring(0, colon).trim();
            scr = squeeze(scr, scrP, r.width() - 12);
            c.drawText(scr, r.centerX() - scrP.measureText(scr) / 2, r.centerY() + 8, scrP);
            float side = (bw - scw) / 2, lcx = bx + side / 2, rcx = bx + bw - side / 2;
            // left: stick above, D-pad below; right: face buttons above, stick below
            float stickR = side * 0.2f, lsy = by + bh * 0.30f, dpy = by + bh * 0.68f;
            c.drawCircle(lcx, lsy, stickR, ctlP);
            c.drawCircle(lcx, lsy, stickR, ctlLine);
            c.drawCircle(lcx, lsy, stickR * 0.55f, ctlLine);
            float d = side * 0.13f, arm = d * 2.6f;
            r.set(lcx - d, dpy - arm, lcx + d, dpy + arm);
            c.drawRoundRect(r, 6, 6, ctlP);
            r.set(lcx - arm, dpy - d, lcx + arm, dpy + d);
            c.drawRoundRect(r, 6, 6, ctlP);
            float fy = by + bh * 0.30f, fo = side * 0.2f, fr = side * 0.12f;
            keyP.setTextSize(Math.min(24, fr * 1.6f));
            key(c, rcx, fy - fo, fr, "Y");
            key(c, rcx - fo, fy, fr, "X");
            key(c, rcx + fo, fy, fr, "B");
            key(c, rcx, fy + fo, fr, "A");
            float rsy = by + bh * 0.68f;
            c.drawCircle(rcx, rsy, stickR, ctlP);
            c.drawCircle(rcx, rsy, stickR, ctlLine);
            c.drawCircle(rcx, rsy, stickR * 0.55f, ctlLine);
            // Select / Start below the screen corners
            float ssy = by + bh * 0.93f;
            r.set(bx + side - 70, ssy - 12, bx + side - 20, ssy + 12);
            c.drawRoundRect(r, 12, 12, ctlP);
            c.drawRoundRect(r, 12, 12, ctlLine);
            float selX = r.centerX();
            r.set(bx + bw - side + 20, ssy - 12, bx + bw - side + 70, ssy + 12);
            c.drawRoundRect(r, 12, 12, ctlP);
            c.drawRoundRect(r, 12, 12, ctlLine);
            float staX = r.centerX();

            // callouts: shoulders above, the rest on the sides and below
            float top = by - 34;
            callout(c, lab(0), bx + bw * 0.04f + sw * 0.5f, top - 70, bw < 400 ? 2 : 1, bx + bw * 0.04f + sw * 0.5f, top + 10);
            callout(c, lab(1), bx - 30, top - 18, 2, bx + bw * 0.04f + 10, top + 6);
            callout(c, lab(2), bx + bw * 0.96f - sw * 0.5f, top - 70, bw < 400 ? 0 : 1, bx + bw * 0.96f - sw * 0.5f, top + 10);
            callout(c, lab(3), bx + bw + 30, top - 18, 0, bx + bw * 0.96f - 10, top + 6);
            callout(c, lab(4), selX - 40, by + bh + 60, 2, selX, ssy);
            callout(c, lab(5), staX + 40, by + bh + 60, 0, staX, ssy);
            callout(c, lab(6), bx - 30, dpy, 2, lcx - arm, dpy);
            callout(c, lab(7), bx - 30, lsy, 2, lcx - stickR, lsy);
            callout(c, lab(8), bx + bw + 30, rsy, 0, rcx + stickR, rsy);
            callout(c, lab(9), bx + bw + 30, fy, 0, rcx + fo + fr, fy);
            c.restore();
        }
    }
    // ---- StateLine: a game's real state, its shape and its words (the new interface) ----------------------------------

    static final class StateLine extends View {
        private PlayState state;
        private String label = "";
        private int color;
        private final Paint markP = fill(0);
        private final TextPaint tp = textPaint(Theme.T_BODY + 5, Theme.BOLD, Theme.TEXT);

        StateLine(Context c) {
            super(c);
        }

        void set(PlayState s, String label, int color) {
            state = s;
            this.label = label;
            this.color = color;
            setContentDescription(label);
            requestLayout();
            invalidate();
        }

        String label() {
            return label;
        }

        int colorForTest() {
            return color;
        }

        @Override
        protected void onMeasure(int w, int h) {
            Paint.FontMetrics fm = tp.getFontMetrics();
            setMeasuredDimension(state == null ? 0 : Math.round(tp.measureText(label)) + 48,
                                 Math.round(fm.descent - fm.ascent) + 8);
        }

        @Override
        protected void onDraw(Canvas c) {
            if (state == null)
                return;
            float cy = getHeight() / 2f;
            ShelvesView.mark(c, markP, state, 16, cy, 15, color);
            Paint.FontMetrics fm = tp.getFontMetrics();
            tp.setColor(ShelvesView.ink(color));
            c.drawText(label, 46, cy - (fm.ascent + fm.descent) / 2, tp);
        }
    }

    // ---- Chip: a status (a dot and its label) ------------------------------------------------------------------------

    /** A status worth saying (not « Ready »): a dot in its colour and its label in TEXT_DIM. No pill. */
    static final class Chip extends View {
        private String label = "";
        private int color = Theme.ACCENT;
        private final Paint dotP = fill(Theme.ACCENT);
        private final TextPaint tp = textPaint(Theme.T_BODY, Theme.REGULAR, Theme.TEXT_DIM);

        String label() {
            return label;
        }

        int color() {
            return color;
        }

        Chip(Context c) {
            super(c);
        }

        void set(String label, int color) {
            this.label = label == null ? "" : label;
            this.color = color;
            requestLayout();
            invalidate();
        }

        @Override
        protected void onMeasure(int w, int h) {
            Paint.FontMetrics fm = tp.getFontMetrics();
            setMeasuredDimension(label.isEmpty() ? 0 : Math.round(tp.measureText(label) + 12 + Theme.S2),
                                 Math.round(fm.descent - fm.ascent) + 4);
        }

        @Override
        protected void onDraw(Canvas c) {
            if (label.isEmpty())
                return;
            float h = getHeight();
            dotP.setColor(color);
            c.drawCircle(6, h / 2, 6, dotP);
            Paint.FontMetrics fm = tp.getFontMetrics();
            c.drawText(label, 12 + Theme.S2, h / 2 - (fm.ascent + fm.descent) / 2, tp);
        }
    }

    // ---- Hint: a controller button and what it does (also a touch target) ----------------------------------------

    /** One discreet hint: the button's glyph in a 2 px TEXT_DIM outline, and its label. */
    static final class Hint extends View {
        private final String glyph;
        private String label;
        /** Larger and brighter in the new interface: they are its legend. */
        private final boolean bright = Theme.newUi;
        private final int color = bright ? Theme.TEXT : Theme.TEXT_DIM;
        private final Paint ring = stroke(color, bright ? 3 : 2);
        private final TextPaint ink = textPaint(bright ? 26 : Theme.T_SMALL - 2, bright ? Theme.BOLD : Theme.MEDIUM, color);
        private final TextPaint tp = textPaint(bright ? 30 : Theme.T_HINT, Theme.REGULAR, color);
        private final RectF r = new RectF();
        private final float D = bright ? 50 : 40;

        Hint(Context c, String glyph, String label, View.OnClickListener click) {
            super(c);
            this.glyph = glyph;
            this.label = label;
            setOnClickListener(click);
            setFocusable(false);
        }

        void setLabel(String s) {
            if (!s.equals(label)) {
                label = s;
                requestLayout();
                invalidate();
            }
        }

        String labelForTest() {
            return label;
        }

        String glyphForTest() {
            return glyph;
        }

        private float glyphW() {
            return glyph.length() <= 1 ? D : Math.max(D, ink.measureText(glyph) + 26);
        }

        @Override
        protected void onMeasure(int w, int h) {
            setMeasuredDimension(Math.round(glyphW() + 12 + tp.measureText(label) + 4), Theme.FOOTER_H);
        }

        @Override
        protected void onDraw(Canvas c) {
            float h = getHeight(), gw = glyphW();
            int col = isPressed() ? Theme.ACCENT : color;
            ring.setColor(col);
            ink.setColor(col);
            r.set(1, h / 2 - D / 2 + 1, gw - 1, h / 2 + D / 2 - 1);
            c.drawRoundRect(r, D / 2, D / 2, ring);
            Paint.FontMetrics fm = ink.getFontMetrics();
            c.drawText(glyph, gw / 2 - ink.measureText(glyph) / 2, h / 2 - (fm.ascent + fm.descent) / 2, ink);
            Paint.FontMetrics lm = tp.getFontMetrics();
            c.drawText(label, gw + 12, h / 2 - (lm.ascent + lm.descent) / 2, tp);
        }

        @Override
        protected void drawableStateChanged() {
            super.drawableStateChanged();
            invalidate();
        }
    }

    // ---- Ring: the import progress -----------------------------------------------------------------------------------

    /** A plain progress ring (the import): a LINE track, an arc in its colour, the percentage and two lines. */
    static final class Ring extends View {
        private float frac = -1;
        private String big = "", label = "", sub = "";
        private final Paint trackP = stroke(Theme.LINE, 12), arcP = stroke(Theme.ACCENT, 12);
        private final TextPaint bigP = textPaint(Theme.T_DISPLAY * 1.5f, Theme.MEDIUM, Theme.TEXT);
        private final TextPaint labelP = textPaint(Theme.T_BODY, Theme.REGULAR, Theme.TEXT_DIM);
        private final TextPaint subP = textPaint(Theme.T_SMALL, Theme.REGULAR, Theme.TEXT_DIM);
        private final RectF r = new RectF();

        Ring(Context c) {
            super(c);
        }

        /** The arc's colour. */
        void setColor(int color) {
            arcP.setColor(color);
            invalidate();
        }

        /** frac below 0: indeterminate (a turning arc). */
        void set(float frac, String big, String label, String sub) {
            this.frac = frac;
            this.big = big == null ? "" : big;
            this.label = label == null ? "" : label;
            this.sub = sub == null ? "" : sub;
            invalidate();
        }

        @Override
        protected void onDraw(Canvas c) {
            float cx = getWidth() / 2f, cy = getHeight() / 2f;
            float R = Math.min(getWidth(), getHeight()) / 2f - 24;
            r.set(cx - R, cy - R, cx + R, cy + R);
            c.drawArc(r, 0, 360, false, trackP);
            if (frac >= 0) {
                if (frac > 0.002f)
                    c.drawArc(r, -90, 360 * Math.min(1, frac), false, arcP);
            } else {
                float start = (SystemClock.uptimeMillis() % 1400) * 360f / 1400f - 90;
                c.drawArc(r, start, 80, false, arcP);
                postInvalidateOnAnimation();
            }
            Paint.FontMetrics bf = bigP.getFontMetrics();
            float by = cy - 18;
            c.drawText(big, cx - bigP.measureText(big) / 2, by, bigP);
            float ly = by - bf.descent + 58;
            String l = fit(label, labelP, R * 1.5f);
            c.drawText(l, cx - labelP.measureText(l) / 2, ly, labelP);
            String s = fit(sub, subP, R * 1.4f);
            c.drawText(s, cx - subP.measureText(s) / 2, ly + 42, subP);
        }
    }

    // ---- Meter: a thin bar (storage) ---------------------------------------------------------------------------------

    static final class Meter extends View {
        private float frac;
        private int color = Theme.ACCENT;
        private final Paint track = fill(Theme.LINE), bar = fill(Theme.ACCENT);

        Meter(Context c) {
            super(c);
        }

        void set(float frac, int color) {
            this.frac = Math.max(0, Math.min(1, frac));
            this.color = color;
            invalidate();
        }

        @Override
        protected void onDraw(Canvas c) {
            float w = getWidth(), h = getHeight();
            c.drawRoundRect(0, 0, w, h, h / 2, h / 2, track);
            bar.setColor(color);
            if (frac > 0)
                c.drawRoundRect(0, 0, Math.max(h, w * frac), h, h / 2, h / 2, bar);
        }
    }
}
