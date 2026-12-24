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

import java.util.Collections;
import java.util.List;
import java.util.function.IntConsumer;

/**
 * The library on the second screen, with the new interface: the selected game and its action, a plan of the rows, each
 * with its first game's picture (a tap goes to one), and the game being prepared.
 */
final class RowsPanel extends BoardPanel {
    static final int PLAY = 1, ROW = 100, MOST = 8;
    private static final float TOP = 212, STEP = 212, TALLEST = 410;

    /** What a row shows of itself: its first game. */
    static final class Face {
        final Bitmap art;
        final int hue;
        final String initials;

        Face(Bitmap art, int hue, String initials) {
            this.art = art;
            this.hue = hue;
            this.initials = initials;
        }
    }

    private final Runnable play;
    private final IntConsumer pick;
    private final Poster poster = new Poster();
    private final RectF pic = new RectF(), tmp = new RectF();
    private final Path clip = new Path();
    private String title = "", status = "";
    private int statusColor, current;
    private float cell;
    private List<String> names = Collections.emptyList(), counts = Collections.emptyList();
    private List<Face> faces = Collections.emptyList();

    RowsPanel(Context c, Runnable play, IntConsumer pick) {
        super(c, LauncherPanel.DIM_MS);
        this.play = play;
        this.pick = pick;
        Button b = new Button(PLAY, Kind.TAP, 800, 52, 1180, 182, null, "", null);
        b.accent = true;
        buttons.add(b);
    }

    void game(String title, String status, int statusColor, Bitmap art, int hue, String action) {
        this.title = title;
        this.status = status;
        this.statusColor = statusColor;
        Button b = button(PLAY);
        b.enabled = action != null;
        b.label = action == null ? "" : action;
        invalidate();
    }

    /** The rows' names, what they hold and their faces; more than fit: those around the current one. */
    void rows(List<String> names, List<String> counts, List<Face> faces, int current) {
        this.names = names;
        this.counts = counts;
        this.faces = faces;
        this.current = current;
        place();
        invalidate();
    }

    @Override
    void preparing(String line) {
        super.preparing(line);
        place();   // its card takes the last line of rows
    }

    private void place() {
        int most = preparingForTest() == null ? MOST : MOST - 2;
        int lines = Math.max(1, (Math.min(most, names.size()) + 1) / 2);
        cell = Math.min(TALLEST, (TOP + (preparingForTest() == null ? 4 : 3) * STEP - 16 * lines - TOP) / lines);
        int first = Math.max(0, Math.min(current - 3, names.size() - most + 1)) / 2 * 2;
        buttons.removeIf(b -> b.id >= ROW);
        for (int i = first; i < Math.min(names.size(), first + most); i++) {
            int k = i - first;
            float x = 60 + k % 2 * 570, y = TOP + k / 2 * (cell + 16);
            buttons.add(new Button(ROW + i, Kind.TAP, x, y, x + 550, y + cell, null, names.get(i), null));
        }
    }

    String titleForTest() {
        return title;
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
        if (dimmed) {   // the row's name alone, faint: pure black elsewhere (burn-in)
            if (current < names.size()) {
                words(40, Theme.alpha(dimInk(Theme.TEXT), 0.28f));
                c.drawText(fit(names.get(current), 700), 60, 360, text);
            }
            return;
        }
        ground(c);
        boolean can = button(PLAY).enabled;
        float room = can ? 700 : W - 120;
        sized(c, title, 60, 112, room, 58, Theme.TEXT, false);
        words(36, statusColor);
        c.drawText(fit(status, room), 60, 166, text);
        if (can)
            drawPill(c, button(PLAY), 46);
        for (Button b : buttons)
            if (b.id >= ROW)
                row(c, b, b.id - ROW);
        if (preparingForTest() != null)
            card(c);
    }

    private void row(Canvas c, Button b, int i) {
        RectF r = b.r;
        fill.setColor(isHeld(b) ? Theme.ACCENT_DEEP : Theme.PANEL_HI);
        c.drawRoundRect(r, 36, 36, fill);
        Face f = i < faces.size() ? faces.get(i) : null;
        float w = f == null || r.height() > 300 ? 490 : 296;
        if (f != null) {
            if (r.height() > 300)   // few rows: the picture above the words
                pic.set(r.left + 24, r.top + 24, r.right - 24, r.bottom - 150);
            else
                pic.set(r.right - 218, r.top + 24, r.right - 24, r.bottom - 24);
            clip.reset();
            clip.addRoundRect(pic, 20, 20, Path.Direction.CW);
            c.save();
            c.clipPath(clip);
            poster.fill(c, pic, f.art, f.hue, f.initials);
            c.restore();
        }
        if (i == current) {
            stroke.setStrokeWidth(7);
            stroke.setColor(Theme.ACCENT);
            tmp.set(r);
            tmp.inset(3.5f, 3.5f);
            c.drawRoundRect(tmp, 33, 33, stroke);
        }
        bold(42, Theme.TEXT);
        StaticLayout l = StaticLayout.Builder.obtain(names.get(i), 0, names.get(i).length(), text, (int)w)
                .setMaxLines(2).setEllipsize(TextUtils.TruncateAt.END)
                .setAlignment(Layout.Alignment.ALIGN_NORMAL).build();
        float top = r.height() > 300 ? r.bottom - 38 - l.getHeight() - 38 - 14 : r.centerY() - (l.getHeight() + 46) / 2;
        c.save();
        c.translate(r.left + 30, top);
        l.draw(c);
        c.restore();
        words(34, Theme.TEXT_DIM);
        text.setTypeface(Theme.REGULAR);
        c.drawText(fit(counts.get(i), w), r.left + 30, top + l.getHeight() + 38, text);
    }

    /** « Name · step · time » of the game being prepared, in its own card. */
    private void card(Canvas c) {
        String s = preparingForTest(), head = s, line = "";
        int cut = s.indexOf(" · ");
        if (cut > 0) {
            head = s.substring(0, cut);
            line = s.substring(cut + 3);
        }
        tmp.set(62, TOP + 3 * STEP + 2, W - 62, TOP + 3 * STEP + 184);
        stroke.setStrokeWidth(4);
        stroke.setColor(Theme.LINE);
        c.drawRoundRect(tmp, 36, 36, stroke);
        drawMark(c, 140, tmp.centerY(), 32);
        bold(42, Theme.TEXT);
        c.drawText(fit(head, 920), 212, tmp.centerY() - 8, text);
        words(34, Theme.TEXT_DIM);
        text.setTypeface(Theme.REGULAR);
        c.drawText(fit(line, 920), 212, tmp.centerY() + 42, text);
    }
}
