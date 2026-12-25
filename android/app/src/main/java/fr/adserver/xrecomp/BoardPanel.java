package fr.adserver.xrecomp;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.text.Layout;
import android.text.StaticLayout;
import android.text.TextUtils;

/**
 * What the new interface's second-screen panels share: tiles (an icon, a name, a line under it), a pill, a paragraph,
 * and the line of the game being prepared at the bottom. Dark or light as the launcher is; always dark in a game.
 */
abstract class BoardPanel extends PanelView {
    static final long DIM_MS = 30_000;
    static final float STRIP_Y = 1000;
    static final android.graphics.Typeface BOLD =
        android.graphics.Typeface.create("sans-serif", android.graphics.Typeface.BOLD);
    /** White words on a game's picture, whatever the look. */
    private static final int SCRIM = 0xFF000000;

    private final Poster poster = new Poster();
    private final Paint fade = new Paint();
    private final RectF hero = new RectF();
    private float fadeTop = -1, fadeBottom;
    private int fadeColor;

    private final Paint mark = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF inner = new RectF();
    private final Path clip = new Path();
    private final Paint picture = new Paint(Paint.FILTER_BITMAP_FLAG | Paint.ANTI_ALIAS_FLAG);
    private String preparing;

    BoardPanel(Context c, long dimAfterMs) {
        super(c, dimAfterMs);
    }

    static Button tile(int id, Kind kind, float l, float t, float w, float h, Widgets.Icon glyph, String label,
                       String sub) {
        Button b = new Button(id, kind, l, t, l + w, t + h, null, label, sub);
        b.glyph = glyph;
        return b;
    }

    /** « Name: 42 %, … », or null: nothing is being prepared. */
    void preparing(String line) {
        if (!java.util.Objects.equals(line, preparing)) {
            preparing = line;
            invalidate();
        }
    }

    String preparingForTest() {
        return preparing;
    }

    protected void drawStrip(Canvas c) {
        if (preparing == null)
            return;
        ShelvesView.mark(c, mark, PlayState.PREPARING, 78, STRIP_Y - 12, 18, Theme.ACCENT);
        words(34, Theme.TEXT);
        c.drawText(fit(preparing, 1060), 116, STRIP_Y, text);
    }

    /** The panel's own ground: the look's dark tint (or light one), black while dimmed. */
    protected void ground(Canvas c) {
        c.drawRect(-200, -200, W + 200, H + 200, solid(Theme.BG_BOTTOM));
    }

    private Paint solid(int color) {
        fill.setColor(color);
        return fill;
    }

    /** The game's picture over the whole width down to bottom, melting into the ground from top on. */
    protected void backdrop(Canvas c, Bitmap art, int hue, String initials, float top, float bottom) {
        hero.set(-10, -10, W + 10, bottom);
        c.save();
        c.clipRect(hero);
        poster.fill(c, hero, art, hue, initials);
        c.restore();
        int g = Theme.BG_BOTTOM;
        if (fadeTop != top || fadeBottom != bottom || fadeColor != g) {
            fadeTop = top;
            fadeBottom = bottom;
            fadeColor = g;
            fade.setShader(new android.graphics.LinearGradient(0, top, 0, bottom,
                new int[] { Theme.alpha(g, 0), Theme.alpha(g, 0.8f), g }, new float[] { 0, 0.55f, 1 },
                android.graphics.Shader.TileMode.CLAMP));
        }
        c.drawRect(-10, top, W + 10, bottom + 1, fade);
    }

    protected void drawMark(Canvas c, float x, float y, float r) {
        ShelvesView.mark(c, mark, PlayState.PREPARING, x, y, r, Theme.WARN);
    }

    /** The line of the game being prepared, as a dark pill over the picture. */
    protected void drawChip(Canvas c, float y) {
        if (preparing == null)
            return;
        words(34, Theme.ON_ART);
        String s = fit(preparing, 1000);
        float w = text.measureText(s);
        fill.setColor(Theme.alpha(SCRIM, 0.72f));
        c.drawRoundRect(60, y, 60 + w + 118, y + 84, 42, 42, fill);
        ShelvesView.mark(c, mark, PlayState.PREPARING, 108, y + 42, 18, 0xFF52E58C);
        c.drawText(s, 144, y + 54, text);
    }

    protected void bold(float size, int color) {
        words(size, color);
        text.setTypeface(BOLD);
    }

    /** Words centred on x, no wider than w. */
    protected void centred(Canvas c, String s, float x, float y, float w) {
        text.setTextAlign(Paint.Align.CENTER);
        c.drawText(fit(s, w), x, y, text);
    }

    /** Big words made smaller until they hold in w. */
    protected void sized(Canvas c, String s, float x, float y, float w, float size, int color, boolean middle) {
        bold(size, color);
        while (size > 40 && text.measureText(s) > w)
            text.setTextSize(size -= 4);
        if (middle)
            centred(c, s, x, y, w);
        else
            c.drawText(fit(s, w), x, y, text);
    }

    /** An action as a round button, its name (two lines at most) under it. Held down: a ring fills. */
    protected void drawRound(Canvas c, Button b, float radius) {
        float x = b.r.centerX(), y = b.r.top + radius + 10, a = b.enabled ? 1 : 0.4f;
        boolean lit = b.on || isHeld(b) && b.kind != Kind.HOLD;
        int ink = Theme.alpha(b.on ? Theme.BG_BOTTOM : b.danger ? Theme.ERROR : Theme.TEXT, a);
        fill.setColor(Theme.alpha(b.on ? Theme.ACCENT : lit ? Theme.ACCENT_DEEP : Theme.PANEL_HI, a));
        c.drawCircle(x, y, radius, fill);
        float hf = holdFraction(b);
        if (hf > 0) {
            stroke.setColor(b.danger ? Theme.ERROR : Theme.ACCENT);
            stroke.setStrokeWidth(10);
            c.drawArc(x - radius, y - radius, x + radius, y + radius, -90, 360 * hf, false, stroke);
        }
        stroke.setColor(ink);
        stroke.setStrokeWidth(5);
        if (b.glyph != null)
            icon(c, b.glyph, x, y);
        float size = 28;
        words(size, Theme.alpha(b.danger ? Theme.ERROR : Theme.TEXT, a));
        for (String w : b.label.split(" "))   // a word is never cut in two
            while (size > 18 && text.measureText(w) > b.r.width() - 2)
                text.setTextSize(--size);
        StaticLayout l = StaticLayout.Builder.obtain(b.label, 0, b.label.length(), text, (int)b.r.width())
                .setMaxLines(2).setEllipsize(TextUtils.TruncateAt.END)
                .setAlignment(Layout.Alignment.ALIGN_CENTER).build();
        c.save();
        c.translate(b.r.left, y + radius + 10);
        l.draw(c);
        c.restore();
        if (b.hint != null && !b.hint.isEmpty() && l.getLineCount() == 1) {
            words(24, Theme.alpha(Theme.TEXT_DIM, a));
            text.setTypeface(Theme.REGULAR);
            if (text.measureText(b.hint) <= b.r.width())   // a detail: the main screen has it too
                centred(c, b.hint, x, y + radius + 10 + l.getHeight() + 24, b.r.width());
        }
    }

    /** A pill: the accent one is the panel's main action. */
    protected void drawPill(Canvas c, Button b, float size) {
        float r = Math.min(b.r.height() / 2, 85), a = b.enabled ? 1 : 0.4f;
        boolean held = isHeld(b) && b.kind != Kind.HOLD;
        fill.setColor(Theme.alpha(held ? Theme.TEXT : b.accent ? Theme.ACCENT : Theme.PANEL_HI, a));
        c.drawRoundRect(b.r, r, r, fill);
        float hf = holdFraction(b);
        if (hf > 0) {
            c.save();
            c.clipRect(b.r.left, b.r.top, b.r.left + b.r.width() * hf, b.r.bottom);
            fill.setColor(b.danger ? Theme.ERROR : Theme.ACCENT_DEEP);
            c.drawRoundRect(b.r, r, r, fill);
            c.restore();
        }
        int ink = Theme.alpha(held || b.accent ? Theme.BG_BOTTOM : Theme.TEXT, a);
        boolean sub = b.hint != null && !b.hint.isEmpty();
        float gap = b.glyph == null ? 0 : 84;
        bold(size, ink);
        while (size > 28 && text.measureText(b.label) > b.r.width() - 56 - gap)
            text.setTextSize(--size);
        String s = fit(b.label, b.r.width() - 56 - gap);
        float w = text.measureText(s) + gap, x = b.r.centerX() - w / 2, y = b.r.centerY() + size * 0.35f - (sub ? 18 : 0);
        c.drawText(s, x + gap, y, text);
        if (b.glyph != null) {
            stroke.setColor(ink);
            stroke.setStrokeWidth(6);
            icon(c, b.glyph, x + 29, b.r.centerY());
        }
        if (sub) {
            words(26, Theme.alpha(held || b.accent ? Theme.BG_BOTTOM : Theme.TEXT_DIM, a));
            text.setTypeface(Theme.REGULAR);
            c.drawText(fit(b.hint, b.r.width() - 70 - gap), x + gap, y + 36, text);
        }
    }

    protected void words(float size, int color) {
        text.setTypeface(Theme.MEDIUM);
        text.setTextAlign(Paint.Align.LEFT);
        text.setTextSize(size);
        text.setColor(color);
    }

    /** A paragraph from the top y; returns its bottom. */
    protected float paragraph(Canvas c, String s, float x, float y, float w, float size, int color, int lines) {
        if (s == null || s.isEmpty() || lines <= 0)
            return y;
        words(size, color);
        text.setTypeface(Theme.REGULAR);
        StaticLayout l = StaticLayout.Builder.obtain(s, 0, s.length(), text, (int)w).setMaxLines(lines)
                .setEllipsize(TextUtils.TruncateAt.END).setLineSpacing(0, 1.15f)
                .setAlignment(Layout.Alignment.ALIGN_NORMAL).build();
        c.save();
        c.translate(x, y);
        l.draw(c);
        c.restore();
        return y + l.getHeight();
    }

    protected void picture(Canvas c, Bitmap b, RectF box) {
        clip.reset();
        clip.addRoundRect(box, 18, 18, Path.Direction.CW);
        c.save();
        c.clipPath(clip);
        c.drawBitmap(b, null, box, picture);
        c.restore();
    }

    /** The main action: a filled pill. */
    protected void drawPrimary(Canvas c, Button b) {
        float r = b.r.height() / 2;
        fill.setColor(isHeld(b) ? Theme.TEXT : Theme.ACCENT);
        c.drawRoundRect(b.r, r, r, fill);
        words(40, Theme.BG_BOTTOM);
        String s = fit(b.label, b.r.width() - 56);
        c.drawText(s, b.r.centerX() - text.measureText(s) / 2, b.r.centerY() + 14, text);
    }

    /** A tile's plate: held, on, or filling while it is held down. */
    protected void drawPlate(Canvas c, Button b) {
        RectF r = b.r;
        boolean held = isHeld(b), hold = b.kind == Kind.HOLD;
        float a = b.enabled ? 1 : 0.4f;
        fill.setColor(Theme.alpha(held && !hold ? Theme.ACCENT_DEEP : b.on ? Theme.ACCENT_FACE : Theme.PANEL_HI, a));
        c.drawRoundRect(r, 28, 28, fill);
        float hf = holdFraction(b);
        if (hf > 0) {
            fill.setColor(Theme.alpha(b.danger ? Theme.ERROR : Theme.ACCENT, 0.4f));
            c.save();
            c.clipRect(r.left, r.top, r.left + r.width() * hf, r.bottom);
            c.drawRoundRect(r, 28, 28, fill);
            c.restore();
        }
        if (b.on) {
            stroke.setStrokeWidth(4);
            stroke.setColor(Theme.ACCENT);
            inner.set(r);
            inner.inset(2, 2);
            c.drawRoundRect(inner, 26, 26, stroke);
        }
    }

    /** A tile: the icon at the left of its name and line, or over its name when the tile is narrow. */
    protected void drawTile(Canvas c, Button b) {
        drawPlate(c, b);
        RectF r = b.r;
        float a = b.enabled ? 1 : 0.4f;
        int ink = Theme.alpha(b.on ? Theme.ACCENT : Theme.TEXT, a), quiet = Theme.alpha(Theme.TEXT_DIM, a);
        boolean sub = b.hint != null && !b.hint.isEmpty();
        stroke.setColor(ink);
        stroke.setStrokeWidth(5);
        if (r.width() > 400) {
            float x = r.left + 32;
            if (b.glyph != null) {
                Widgets.drawIcon(c, b.glyph, x + 26, r.centerY(), 52, stroke);
                x += 84;
            }
            words(38, ink);
            c.drawText(fit(b.label, r.right - 24 - x), x, r.centerY() + (sub ? -4 : 13), text);
            if (sub) {
                words(30, quiet);
                text.setTypeface(Theme.REGULAR);
                c.drawText(fit(b.hint, r.right - 24 - x), x, r.centerY() + 38, text);
            }
            return;
        }
        float cy = r.centerY() - (b.glyph == null ? 0 : sub ? 38 : 26);
        if (b.glyph != null)
            icon(c, b.glyph, r.centerX(), cy);
        words(b.label.length() == 1 ? 72 : b.label.length() > 10 ? 29 : 33, ink);
        text.setTextAlign(Paint.Align.CENTER);
        float y = b.glyph == null ? cy + (b.label.length() == 1 ? 24 : sub ? -4 : 12) : cy + 66;
        c.drawText(fit(b.label, r.width() - 16), r.centerX(), y, text);
        if (sub) {
            words(26, quiet);
            text.setTextAlign(Paint.Align.CENTER);
            text.setTypeface(Theme.REGULAR);
            c.drawText(fit(b.hint, r.width() - 16), r.centerX(), y + 36, text);
        }
    }

    private void icon(Canvas c, Widgets.Icon i, float x, float y) {
        PanelIcons.Icon p = null;
        switch (i) {
        case CAMERA: p = PanelIcons.Icon.CAMERA; break;
        case SHARE: p = PanelIcons.Icon.SHARE; break;
        case HOME: p = PanelIcons.Icon.HOME; break;
        case POWER: p = PanelIcons.Icon.POWER; break;
        case BARS: p = PanelIcons.Icon.BARS; break;
        case SCREEN: p = PanelIcons.Icon.SCREEN; break;
        default: break;
        }
        if (p != null)
            PanelIcons.draw(c, p, x, y, 58, stroke);
        else
            Widgets.drawIcon(c, i, x, y, 58, stroke);
    }
}
