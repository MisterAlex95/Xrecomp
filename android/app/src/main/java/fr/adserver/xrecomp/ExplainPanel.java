package fr.adserver.xrecomp;

import android.content.Context;
import android.graphics.Canvas;

/**
 * The settings on the second screen (the new interface): the row the pad is on, its value with a button on each side,
 * what it does in full, and the before / after picture where the screen has one. The rows stay on the main screen.
 */
final class ExplainPanel extends BoardPanel {
    static final int LESS = 1, MORE = 2;
    private static final float PIC_H = 640, VALUE_W = 660;

    /** Changes the row's value by one step, as left and right do on the main screen. */
    interface Step {
        void by(int d);
    }

    private final Step step;
    private String title = "", value = "", what = "", extra = "";
    private int extraColor;
    private CompareView compare;
    private CompareView.Look drawn;

    ExplainPanel(Context c, Step step) {
        super(c, DIM_MS);
        this.step = step;
        buttons.add(new Button(LESS, Kind.TAP, 60, 150, 210, 270, null, "−", null));
        buttons.add(new Button(MORE, Kind.TAP, 1030, 150, 1180, 270, null, "+", null));
    }

    void set(String title, String value, boolean steps, String what, String extra, int extraColor, CompareView compare) {
        boolean other = !title.equals(this.title) || !this.value.equals(value == null ? "" : value);
        this.title = title;
        this.value = value == null ? "" : value;
        this.what = what == null ? "" : what;
        this.extra = extra == null ? "" : extra;
        this.extraColor = extraColor;
        this.compare = compare;
        button(LESS).enabled = button(MORE).enabled = steps;
        float r = compare != null ? 62 : 130, cy = compare != null ? PIC_H + 190 : 420;
        button(LESS).r.set(60, cy - r, 60 + 2 * r, cy + r);
        button(MORE).r.set(W - 60 - 2 * r, cy - r, W - 60, cy + r);
        if (other)
            wake();   // the player is reading: another row, another value
        invalidate();
    }

    String titleForTest() {
        return title;
    }

    String valueForTest() {
        return value;
    }

    String whatForTest() {
        return what;
    }

    boolean compareForTest() {
        return compare != null;
    }

    @Override
    protected void onAction(Button b) {
        step.by(b.id == LESS ? -1 : 1);
    }

    @Override
    protected boolean onTick() {   // the picture's « after » changed, or its picture came
        return compare != null && !compare.afterForTest().equals(drawn);
    }

    @Override
    protected void drawPanel(Canvas c, boolean dimmed) {
        if (dimmed) {
            words(44, Theme.alpha(dimInk(Theme.TEXT), 0.28f));
            c.drawText(fit(title, W - 120), 60, 150, text);
            return;
        }
        ground(c);
        boolean steps = button(LESS).enabled, pic = compare != null && compare.getWidth() > 0;
        float y = 150;
        if (pic) {   // the picture over the whole width, its caption under it
            drawn = compare.afterForTest();
            float s = W / compare.getWidth();
            c.save();
            c.translate(0, PIC_H - compare.pictureHeight() * s);     // its bottom edge, and the names there, on ours
            c.scale(s, s);
            compare.draw(c);
            c.restore();
            fill.setColor(Theme.BG_BOTTOM);
            c.drawRect(0, PIC_H, W, H, fill);
            words(26, Theme.TEXT_DIM);
            text.setTypeface(Theme.REGULAR);
            c.drawText(fit(compare.captionText(), W - 120), 60, PIC_H + 42, text);
            y = PIC_H + 106;
        }
        sized(c, title, 60, y, W - 120, pic ? 52 : 76, Theme.TEXT, false);
        float mid = button(LESS).r.centerY();
        if (steps) {
            for (Button b : buttons) {
                if (!b.enabled)
                    continue;
                float r = b.r.height() / 2;
                fill.setColor(isHeld(b) ? Theme.ACCENT_DEEP : Theme.PANEL_HI);
                c.drawCircle(b.r.centerX(), mid, r, fill);
                bold(r * 1.1f, Theme.TEXT);
                centred(c, b.label, b.r.centerX(), mid + r * 0.38f, r * 2);
            }
            sized(c, value, W / 2, mid + (pic ? 26 : 66), VALUE_W, pic ? 78 : 200, Theme.ACCENT, true);
        } else if (!value.isEmpty()) {
            sized(c, value, 60, mid + (pic ? 26 : 66), W - 120, pic ? 78 : 170, Theme.ACCENT, false);
        }
        y = steps || !value.isEmpty() ? button(LESS).r.bottom + (pic ? 24 : 70) : y + 60;
        float size = pic ? 34 : 50, line = size * 1.4f, bottom = pic || preparingForTest() == null ? H - 40 : H - 150;
        y = paragraph(c, what, 60, y, W - 120, size, Theme.TEXT, (int)((bottom - y) / line));
        paragraph(c, extra, 60, y + 18, W - 120, size - 6, extraColor, (int)((bottom - y - 18) / line));
        drawChip(c, pic ? 40 : H - 124);
    }
}
