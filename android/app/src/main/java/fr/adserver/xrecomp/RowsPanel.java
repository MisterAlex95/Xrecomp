package fr.adserver.xrecomp;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;

import java.util.Collections;
import java.util.List;
import java.util.function.IntConsumer;

/**
 * The library on the second screen, with the new interface: the selected game and its action, a plan of the rows (a
 * tap goes to one), and the game being prepared. The other screens keep LauncherPanel.
 */
final class RowsPanel extends PanelView {
    static final int PLAY = 1, ROW = 100, MOST = 8;

    private final Runnable play;
    private final IntConsumer pick;
    private final Poster poster = new Poster();
    private final Paint mark = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF artBox = new RectF(60, 60, 260, 210), tmp = new RectF();
    private final Path clip = new Path();
    private String title = "", status = "", preparing;
    private int statusColor, hue, current, first;
    private Bitmap art;
    private List<String> names = Collections.emptyList(), counts = Collections.emptyList();

    RowsPanel(Context c, Runnable play, IntConsumer pick) {
        super(c, LauncherPanel.DIM_MS);
        this.play = play;
        this.pick = pick;
        clip.addRoundRect(artBox, Theme.ART_RADIUS, Theme.ART_RADIUS, Path.Direction.CW);
        Button b = new Button(PLAY, Kind.TAP, 820, 80, 1180, 196, null, "", null);
        b.accent = true;
        buttons.add(b);
    }

    void game(String title, String status, int statusColor, Bitmap art, int hue, String action) {
        this.title = title;
        this.status = status;
        this.statusColor = statusColor;
        this.art = art;
        this.hue = hue;
        Button b = button(PLAY);
        b.enabled = action != null;
        b.label = action == null ? "" : action;
        invalidate();
    }

    /** The rows' names and what they hold; more than fit: those around the current one. */
    void rows(List<String> names, List<String> counts, int current) {
        this.names = names;
        this.counts = counts;
        this.current = current;
        first = Math.max(0, Math.min(current - 3, names.size() - MOST)) / 2 * 2;
        buttons.removeIf(b -> b.id >= ROW);
        for (int i = first; i < Math.min(names.size(), first + MOST); i++) {
            int k = i - first;
            float x = 60 + k % 2 * 570, y = 290 + k / 2 * 160;
            buttons.add(new Button(ROW + i, Kind.TAP, x, y, x + 550, y + 144, null, names.get(i), null));
        }
        invalidate();
    }

    /** « Name: 42 %, … », or null: nothing is being prepared. */
    void preparing(String line) {
        if (!java.util.Objects.equals(line, preparing)) {
            preparing = line;
            invalidate();
        }
    }

    String titleForTest() {
        return title;
    }

    String preparingForTest() {
        return preparing;
    }

    @Override
    protected void onAction(Button b) {
        if (b.id == PLAY)
            play.run();
        else if (b.id >= ROW)
            pick.accept(b.id - ROW);
    }

    @Override
    protected void drawPanel(Canvas c, boolean dimmed) {
        text.setTextAlign(Paint.Align.LEFT);
        text.setTypeface(Theme.MEDIUM);
        if (dimmed) {   // the row's name alone, faint: pure black elsewhere (burn-in)
            if (current < names.size()) {
                text.setTextSize(40);
                text.setColor(Theme.alpha(dimInk(Theme.TEXT), 0.28f));
                c.drawText(Widgets.fit(names.get(current), text, 700), 60, 360, text);
            }
            return;
        }
        c.save();
        c.clipPath(clip);
        poster.draw(c, artBox, art, hue, TitleArt.initials(title));
        c.restore();
        float room = button(PLAY).enabled ? 510 : 900;
        text.setTextSize(48);
        text.setColor(Theme.TEXT);
        c.drawText(Widgets.fit(title, text, room), 290, 128, text);
        text.setTextSize(34);
        text.setColor(statusColor);
        c.drawText(Widgets.fit(status, text, room), 290, 180, text);
        if (button(PLAY).enabled)
            pill(c, button(PLAY));
        for (Button b : buttons)
            if (b.id >= ROW)
                row(c, b, b.id - ROW);
        if (preparing != null) {
            mark.setAntiAlias(true);
            ShelvesView.mark(c, mark, PlayState.PREPARING, 78, 996, 18, Theme.ACCENT);
            text.setTextSize(34);
            text.setColor(Theme.TEXT);
            c.drawText(Widgets.fit(preparing, text, 1060), 116, 1008, text);
        }
    }

    private void pill(Canvas c, Button b) {
        fill.setColor(isHeld(b) ? Theme.TEXT : Theme.ACCENT);
        c.drawRoundRect(b.r, 58, 58, fill);
        text.setTextSize(38);
        text.setColor(Theme.BG_BOTTOM);
        String s = Widgets.fit(b.label, text, b.r.width() - 48);
        c.drawText(s, b.r.centerX() - text.measureText(s) / 2, b.r.centerY() + 13, text);
    }

    private void row(Canvas c, Button b, int i) {
        fill.setColor(isHeld(b) ? Theme.alpha(Theme.ACCENT, 0.3f) : Theme.PANEL);
        c.drawRoundRect(b.r, 24, 24, fill);
        if (i == current) {
            stroke.setStrokeWidth(5);
            stroke.setColor(Theme.ACCENT);
            tmp.set(b.r);
            tmp.inset(2.5f, 2.5f);
            c.drawRoundRect(tmp, 22, 22, stroke);
        }
        text.setTextSize(42);
        text.setColor(Theme.TEXT);
        c.drawText(Widgets.fit(names.get(i), text, 490), b.r.left + 30, b.r.top + 64, text);
        text.setTextSize(34);
        text.setColor(Theme.TEXT_DIM);
        c.drawText(counts.get(i), b.r.left + 30, b.r.top + 112, text);
    }
}
