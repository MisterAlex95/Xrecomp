package fr.adserver.xrecomp;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/**
 * A game on the second screen (the new interface): its picture, its state, the page's main button, and a tile for each
 * thing its page offers (settings, controls, saves, cheats…). Also the library's grid and a Prepare that failed.
 */
final class PagePanel extends BoardPanel {
    static final int PLAY = 1, TILE = 100, MOST = 8;
    private static final int PILLS = 3;
    private static final float GAP = 16;

    /** One tile: what it is called on the page, and what it does there. */
    static final class Tile {
        final Widgets.Icon icon;
        final String name, sub;
        final Runnable run;

        Tile(Widgets.Icon icon, String name, String sub, Runnable run) {
            this.icon = icon;
            this.name = name;
            this.sub = sub;
            this.run = run;
        }
    }

    private final Runnable play;
    private String title = "", status = "";
    private int statusColor, hue;
    private Bitmap picture;
    private List<Tile> tiles = Collections.emptyList();

    PagePanel(Context c, Runnable play) {
        super(c, DIM_MS);
        this.play = play;
        Button b = new Button(PLAY, Kind.TAP, 60, 624, W - 60, 774, null, "", null);
        b.accent = true;
        buttons.add(b);
    }

    void game(String title, String status, int statusColor, Bitmap picture, int hue, String action) {
        this.title = title;
        this.status = status;
        this.statusColor = statusColor;
        this.picture = picture;
        this.hue = hue;
        Button b = button(PLAY);
        b.enabled = action != null;
        b.label = action == null ? "" : action;
        invalidate();
    }

    void art(Bitmap b) {
        picture = b;
        invalidate();
    }

    void tiles(List<Tile> l) {
        tiles = new ArrayList<>(l.subList(0, Math.min(MOST, l.size())));
        buttons.removeIf(b -> b.id >= TILE);
        for (int i = 0; i < tiles.size(); i++) {
            Tile t = tiles.get(i);
            buttons.add(tile(TILE + i, Kind.TAP, 0, 0, 1, 1, t.icon, t.name, t.sub));
        }
        place();
        invalidate();
    }

    /** A row of round buttons under the main one; three or fewer (a grid, a failure): pills. */
    private void place() {
        int n = tiles.size();
        float w = n == 0 ? 0 : (W - 120 + GAP) / n;
        for (int i = 0; i < n; i++) {
            float l = 60 + i * w;
            button(TILE + i).r.set(l, n > PILLS ? 806 : 850, l + w - GAP, n > PILLS ? 1050 : 980);
        }
    }

    String titleForTest() {
        return title;
    }

    String statusForTest() {
        return status;
    }

    List<Tile> tilesForTest() {
        return tiles;
    }

    @Override
    protected void onAction(Button b) {
        if (b.id == PLAY)
            play.run();
        else if (b.id >= TILE)
            tiles.get(b.id - TILE).run.run();
    }

    @Override
    protected void drawPanel(Canvas c, boolean dimmed) {
        if (dimmed) {   // the name alone, faint, on black (burn-in)
            words(44, Theme.alpha(dimInk(Theme.TEXT), 0.28f));
            c.drawText(fit(title, W - 120), 60, 510, text);
            return;
        }
        ground(c);
        if (!title.isEmpty())
            backdrop(c, picture, hue, TitleArt.initials(title), 220, 640);
        sized(c, title.isEmpty() ? getContext().getString(R.string.PANEL_NO_GAME) : title, 60, 520, W - 120, 92,
              Theme.TEXT, false);
        words(40, statusColor);
        c.drawText(fit(status, W - 120), 60, 584, text);
        for (Button b : buttons)
            if (b.id == PLAY ? b.enabled : tiles.size() <= PILLS)
                drawPill(c, b, b.id == PLAY ? 60 : 38);
            else if (b.id != PLAY)
                drawRound(c, b, 58);
        drawChip(c, 48);
    }
}
