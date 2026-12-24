package fr.adserver.xrecomp;

import android.content.Context;
import android.graphics.Canvas;

/**
 * The settings on the second screen (the new interface): the row the pad is on, its value with a button on each side,
 * what it does in full, and the before / after picture where the screen has one. The rows stay on the main screen.
 */
final class ExplainPanel extends BoardPanel {
    static final int LESS = 1, MORE = 2;
    private static final float PIC_W = 800;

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
            c.drawText(fit(title, W - 120), 60, 104, text);
            return;
        }
        words(50, Theme.TEXT);
        c.drawText(fit(title, W - 120), 60, 104, text);
        boolean steps = button(LESS).enabled;
        float y = 150;
        if (steps || !value.isEmpty()) {
            words(46, Theme.ACCENT);
            if (steps) {
                fill.setColor(Theme.PANEL);
                c.drawRoundRect(60, 150, 1180, 270, 60, 60, fill);
                for (Button b : buttons) {
                    fill.setColor(isHeld(b) ? Theme.ACCENT_DEEP : Theme.PANEL_HI);
                    c.drawRoundRect(b.r, 60, 60, fill);
                    words(64, Theme.TEXT);
                    c.drawText(b.label, b.r.centerX() - text.measureText(b.label) / 2, b.r.centerY() + 21, text);
                }
                words(46, Theme.ACCENT);
                String v = fit(value, 780);
                c.drawText(v, W / 2 - text.measureText(v) / 2, 226, text);
                y = 310;
            } else {
                c.drawText(fit(value, W - 120), 60, 176, text);
                y = 216;
            }
        }
        if (compare != null && compare.getWidth() > 0) {
            drawn = compare.afterForTest();
            float s = PIC_W / compare.getWidth(), h = compare.getHeight() * s;
            if (h > 480) {
                s *= 480 / h;
                h = 480;
            }
            c.save();
            c.translate(60, y);
            c.scale(s, s);
            compare.draw(c);
            c.restore();
            y += h + 14;
        }
        float room = STRIP_Y - 60 - y;
        y = paragraph(c, what, 60, y, W - 120, 42, Theme.TEXT, (int)(room / 58));
        room = STRIP_Y - 60 - y;
        paragraph(c, extra, 60, y + 18, W - 120, 36, extraColor, (int)((room - 18) / 50));
        drawStrip(c);
    }
}
