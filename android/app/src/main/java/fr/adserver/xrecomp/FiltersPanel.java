package fr.adserver.xrecomp;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;

/**
 * Filters: the middle of the game's picture through each picture filter; a touch puts it on at once, for this game, as
 * the menu's own row does. A still picture, taken when the panel opens and again now and then, worked out off the UI
 * thread; the simple one keeps the first.
 */
final class FiltersPanel extends PanelModule {
    static final PanelModule.Kind KIND =
            new PanelModule.Kind("filters", R.string.PANEL_FILTERS, R.string.PANEL_FILTERS_DETAIL, FiltersPanel::new);

    private static final int W = 545, H = 390, EACH = 4;
    private static final long AGAIN_MS = 20_000;

    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final String[] all;
    private final Bitmap[] pictures;
    private final Path clip = new Path();
    private final RectF box = new RectF();
    private int page;
    private boolean working, wanted = true;
    private long at;
    private float downX = -1, downY;
    /** Goes up when the panel goes: what a worker brings then is dropped. */
    private volatile int turn;

    FiltersPanel(Context c, GamePanel.Game game) {
        super(c, game);
        all = game.filters();
        pictures = new Bitmap[all.length];
        String now = game.filter();
        for (int i = 0; i < all.length; i++)
            if (all[i].equals(now))
                page = i / EACH;
    }

    private int pages() {
        return (all.length + EACH - 1) / EACH;
    }

    int page() {
        return page;
    }

    @Override
    void stop() {
        turn++;
        working = false;
        wanted = true;
    }

    @Override
    boolean step(boolean simple) {
        long now = PanelView.clock.now();
        if (!working && (wanted || !simple && now - at >= AGAIN_MS)) {
            working = true;
            wanted = false;
            at = now;
            int mine = turn, from = page * EACH;
            game.frame(f -> make(f, from), made -> {
                if (mine != turn)
                    return;
                working = false;
                if (made == null) {
                    wanted = true;   // no frame yet: at the next second
                    return;
                }
                System.arraycopy(made, 0, pictures, from, made.length);
                if (redraw != null)
                    redraw.run();
            });
        }
        return false;
    }

    /** On a worker: one page of pictures. */
    private Bitmap[] make(Bitmap f, int from) {
        int w = f.getWidth(), h = f.getHeight();
        int[] px = new int[w * h];
        f.getPixels(px, 0, w, 0, 0, w, h);
        FilterPictures p = new FilterPictures(px, w, h, 1080);
        Bitmap[] out = new Bitmap[Math.min(EACH, all.length - from)];
        for (int i = 0; i < out.length; i++)
            out[i] = Bitmap.createBitmap(p.middle(all[from + i], W, H), W, H, Bitmap.Config.ARGB_8888);
        return out;
    }

    private static void place(int i, RectF r) {
        float x = 60 + i % 2 * 575, y = 60 + i / 2 * 500;
        r.set(x, y, x + W, y + H);
    }

    @Override
    boolean touch(int pointer, float x, float y, boolean down) {
        if (down) {
            if (downX < 0) {
                downX = x;
                downY = y;
            }
            return false;
        }
        float dx = x - downX, fromX = downX, fromY = downY;
        downX = -1;
        if (fromX < 0)
            return false;
        if (Math.abs(dx) > Gallery.SWIPE) {   // the other filters
            page = Math.floorMod(page + (dx < 0 ? 1 : -1), pages());
            wanted = pictures[page * EACH] == null;
            step(true);
            return true;
        }
        for (int i = 0; i < EACH && page * EACH + i < all.length; i++) {
            place(i, box);
            box.bottom += 80;   // its name too
            if (box.contains(x, y) && box.contains(fromX, fromY)) {
                game.filter(all[page * EACH + i]);
                return true;
            }
        }
        return false;
    }

    @Override
    void draw(PanelView v, Canvas c, boolean simple, boolean dimmed) {
        String now = game.filter();
        v.text.setTextAlign(Paint.Align.CENTER);
        v.text.setTypeface(Theme.BOLD);
        for (int i = 0; i < EACH && page * EACH + i < all.length; i++) {
            String f = all[page * EACH + i];
            Bitmap b = pictures[page * EACH + i];
            boolean on = f.equals(now);
            place(i, box);
            if (dimmed) {
                v.stroke.setStrokeWidth(on ? 5 : 2);
                v.stroke.setColor(Theme.alpha(on ? Theme.ACCENT : Theme.TEXT_FAINT, 0.4f));
                c.drawRoundRect(box, 28, 28, v.stroke);
                continue;
            }
            paint.setColor(Theme.PANEL);
            c.drawRoundRect(box, 28, 28, paint);
            if (b != null) {
                clip.reset();
                clip.addRoundRect(box, 28, 28, Path.Direction.CW);
                c.save();
                c.clipPath(clip);
                paint.setColor(0xFF000000);
                c.drawBitmap(b, null, box, paint);
                c.restore();
            }
            if (on) {
                v.stroke.setStrokeWidth(12);
                v.stroke.setColor(Theme.ACCENT);
                c.drawRoundRect(box, 28, 28, v.stroke);
            }
            v.text.setTextSize(44);
            v.text.setTextSize(44 * Math.max(0.6f, Math.min(1, W / v.text.measureText(name(f)))));   // the whole name
            v.text.setColor(on ? Theme.ACCENT : Theme.TEXT);
            v.drawFit(c, name(f), box.centerX(), box.bottom + 62, W);
        }
        if (dimmed)
            return;
        for (int i = 0; i < pages(); i++) {
            v.fill.setColor(i == page ? Theme.TEXT : Theme.alpha(Theme.TEXT, 0.35f));
            c.drawCircle(PanelView.W / 2 + (i - (pages() - 1) / 2f) * 34, 1052, i == page ? 9 : 7, v.fill);
        }
    }

    /** As the settings call it. */
    String name(String filter) {
        RecompConfig.Option o = GameMenu.shaderOption();
        if (o != null && !filter.equals(FilterPictures.NONE))
            for (RecompConfig.Choice ch : o.choices)
                if (filter.equals(GameMenu.firstValue(ch)))
                    return context.getString(ch.label);
        return context.getString(R.string.FILTER_NONE);
    }
}
