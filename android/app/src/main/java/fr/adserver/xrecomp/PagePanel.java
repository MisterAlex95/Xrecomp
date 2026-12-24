package fr.adserver.xrecomp;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Path;
import android.graphics.RectF;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/**
 * A game on the second screen (the new interface): its picture, its state, the page's main button, and a tile for each
 * thing its page offers (settings, controls, saves, cheats…). Also the library's grid and a Prepare that failed.
 */
final class PagePanel extends BoardPanel {
    static final int PLAY = 1, TILE = 100, MOST = 8;
    private static final float TILES_Y = 344, GAP = 20, TALLEST = 200;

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
    private final Poster poster = new Poster();
    private final RectF art = new RectF(60, 60, 380, 300);
    private final Path artClip = new Path();
    private String title = "", status = "";
    private int statusColor, hue;
    private float down;
    private Bitmap picture;
    private List<Tile> tiles = Collections.emptyList();

    PagePanel(Context c, Runnable play) {
        super(c, DIM_MS);
        this.play = play;
        artClip.addRoundRect(art, 24, 24, Path.Direction.CW);
        buttons.add(new Button(PLAY, Kind.TAP, 420, 190, 860, 300, null, "", null));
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

    @Override
    void preparing(String line) {
        super.preparing(line);
        place();
    }

    /** The tiles fill the height left under the picture (less the preparing line); few of them: the whole is centred. */
    private void place() {
        int n = tiles.size(), rows = (n + 1) / 2;
        float bottom = preparingForTest() == null ? H - 44 : STRIP_Y - 58, room = bottom - TILES_Y;
        float h = rows == 0 ? 0 : Math.min(TALLEST, (room - GAP * (rows - 1)) / rows);
        down = rows == 0 ? 0 : (room - rows * h - GAP * (rows - 1)) / 2;
        button(PLAY).r.set(420, 190 + down, 860, 300 + down);
        for (int i = 0; i < n; i++) {
            float l = 60 + i % 2 * 570, t = TILES_Y + down + i / 2 * (h + GAP);
            boolean last = i == n - 1 && i % 2 == 0;   // alone on its row: the whole width
            button(TILE + i).r.set(l, t, last ? W - 60 : l + 550, t + h);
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
            c.drawText(fit(title, 760), 420, 128 + down, text);
            return;
        }
        c.save();
        c.translate(0, down);
        String name = title.isEmpty() ? getContext().getString(R.string.PANEL_NO_GAME) : title;
        if (!title.isEmpty()) {
            c.save();
            c.clipPath(artClip);
            poster.draw(c, art, picture, hue, TitleArt.initials(title));
            c.restore();
        }
        float x = title.isEmpty() ? 60 : 420;
        words(52, Theme.TEXT);
        c.drawText(fit(name, W - 60 - x), x, 110, text);
        words(34, statusColor);
        c.drawText(fit(status, W - 60 - x), x, 162, text);
        c.restore();
        for (Button b : buttons)
            if (b.id != PLAY)
                drawTile(c, b);
            else if (b.enabled)
                drawPrimary(c, b);
        drawStrip(c);
    }
}
