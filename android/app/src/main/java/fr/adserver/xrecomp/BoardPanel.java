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
