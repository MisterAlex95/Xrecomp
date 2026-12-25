package fr.adserver.xrecomp;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.DashPathEffect;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/**
 * Detached parts: parts of the game's picture, circled with a finger, shown large and live, the first one the largest;
 * one dragged onto another takes its place. Above, each can be blurred or covered while the panel is there. Thirty
 * copies a second of each, fifteen in the simple one, scaled on the graphics chip; none before a part is chosen, nor
 * while the game is paused.
 */
final class PartsPanel extends PanelModule {
    static final PanelModule.Kind KIND =
            new PanelModule.Kind("parts", R.string.PANEL_PARTS, R.string.PANEL_PARTS_DETAIL, PartsPanel::new);

    static final int STEP_MS = 33, SIMPLE_MS = 66, REST_MS = 250;
    private static final long PREVIEW_MS = 1000, BLUR_MS = 250, CHOSEN_MS = 8000;
    /** The most pixels of all the copies together: enough for the tiles, little to bring back. */
    private static final int PIXELS = 480_000;
    /** How far a finger goes before it drags. */
    private static final float DRAG = 40;
    private static final int ABOVE = 1, CHANGE = 2, REMOVE = 3, CLOSE = 4;
    private static final RectF WHOLE = new RectF(0, 0, 1, 1), EMPTY = new RectF(50, 50, 1190, 750), PREVIEW = new RectF(50, 160, 1190, 850),
                               CARD = new RectF(50, 790, 1190, 1020), SIDE = new RectF(780, 50, 1190, 750);
    /** The places of the parts; the last one is the card's. */
    private static final RectF[] TILES = { new RectF(50, 50, 750, 750), new RectF(780, 50, 1190, 385), new RectF(780, 415, 1190, 750), CARD };

    /** One part and its copies: what is drawn, and what the next one goes into, never the same. */
    private static final class Part {
        final PanelZones.Zone zone;
        Bitmap front, back;
        boolean pending;

        Part(PanelZones.Zone zone) {
            this.zone = zone;
        }
    }

    private final PanelView.Button above, change, remove, close;
    private final Paint art = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG), line = new Paint(Paint.ANTI_ALIAS_FLAG),
                        fill = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Path ink = new Path(), clip = new Path();
    private final RectF box = new RectF(), round = new RectF();
    private final List<Part> parts = new ArrayList<>();
    /** The whole picture, to circle on. */
    private final Part whole = new Part(new PanelZones.Zone(WHOLE, PanelZones.SEEN));
    private float shape;
    /** Circling: the part it replaces, parts.size() for a new one, -1 when not. */
    private int choosing = -1;
    /** The part whose buttons are shown, -1 for none, and since when. */
    private int chosen = -1;
    private long chosenAt, previewAt, blurredAt;
    private boolean running;
    /** A copy has come that is not drawn yet. */
    private boolean fresh;
    /** The one finger that counts, what it went down on, where it is. */
    private int finger = -1, downPart = -1;
    private PanelView.Button downButton;
    private boolean downAdd, circling, dragging;
    private float downX, downY, x, y;

    PartsPanel(Context c, GamePanel.Game game) {
        super(c, game);
        above = button(ABOVE, 50, 790, 550, 1020, R.string.PARTS_ABOVE);
        change = button(CHANGE, 570, 790, 870, 1020, R.string.PARTS_CHANGE);
        remove = button(REMOVE, 890, 790, 1190, 1020, R.string.PARTS_REMOVE);
        close = button(CLOSE, 890, 900, 1190, 1030, R.string.PANEL_CLOSE);
        line.setStyle(Paint.Style.STROKE);
        line.setStrokeCap(Paint.Cap.ROUND);
        line.setStrokeJoin(Paint.Join.ROUND);
        look();
    }

    private PanelView.Button button(int id, float l, float t, float r, float b, int label) {
        return new PanelView.Button(id, PanelView.Kind.TAP, l, t, r, b, null, context.getString(label), null);
    }

    /** The surface may have changed shape (the device was turned): its own parts then. True when they changed. */
    private boolean look() {
        float s = game.shape();
        if (s <= 0 || shape > 0 && PanelZones.shape(s) == PanelZones.shape(shape))
            return false;
        shape = s;
        parts.clear();
        for (PanelZones.Zone z : PanelZones.load(context, game.key(), s))
            parts.add(new Part(z));
        choosing = chosen = finger = -1;
        circling = dragging = false;
        cover();
        return true;
    }

    List<PanelZones.Zone> zones() {
        List<PanelZones.Zone> l = new ArrayList<>();
        for (Part p : parts)
            l.add(p.zone);
        return l;
    }

    boolean choosing() {
        return choosing >= 0;
    }

    int chosen() {
        return chosen;
    }

    @Override
    void start() {
        running = true;
        cover();
    }

    @Override
    void stop() {
        running = false;
        cover();   // the parts are nowhere else then
    }

    /** It is the game's picture: as long as the game is there. */
    @Override
    long dimMs() {
        return parts.isEmpty() ? super.dimMs() : Long.MAX_VALUE;
    }

    @Override
    int stepMs(boolean simple) {
        return parts.isEmpty() || choosing() ? REST_MS : simple ? SIMPLE_MS : STEP_MS;
    }

    @Override
    boolean step(boolean simple) {
        long now = PanelView.clock.now();
        boolean changed = look();
        if (chosen >= 0 && now - chosenAt >= CHOSEN_MS) {
            chosen = -1;
            changed = true;
        }
        if (choosing()) {
            if (!circling && now - previewAt >= PREVIEW_MS)
                preview();
            return changed;
        }
        float all = 0;
        for (int i = 0; i < parts.size(); i++) {
            place(parts.get(i).zone.at, TILES[i], box);
            all += box.width() * box.height();
        }
        float scale = (float)Math.sqrt(Math.min(1, PIXELS / Math.max(1, all)));
        if (!pending())   // a round at a time: they are drawn together
            for (int i = 0; i < parts.size(); i++)
                copy(parts.get(i), TILES[i], scale);
        if (now - blurredAt >= (simple ? 4 * BLUR_MS : BLUR_MS)) {
            blurredAt = now;
            for (Part p : parts)
                if (p.zone.above == PanelZones.BLURRED) {
                    cover();
                    break;
                }
        }
        return changed;
    }

    private boolean pending() {
        for (Part p : parts)
            if (p.pending)
                return true;
        return whole.pending;
    }

    private void preview() {
        previewAt = PanelView.clock.now();
        place(WHOLE, PREVIEW, box);
        copy(whole, PREVIEW, (float)Math.sqrt(Math.min(1, PIXELS / (box.width() * box.height()))));
    }

    /** The part at the size it has in the tile, but never more pixels than the picture has there; drawn when it is there. */
    private void copy(Part p, RectF tile, float scale) {
        if (p.pending || shape <= 0)
            return;
        place(p.zone.at, tile, box);
        int tall = game.tall();
        if (tall > 0)
            scale = Math.min(scale, p.zone.at.height() * tall / box.height());
        int w = Math.max(1, Math.round(box.width() * scale)), h = Math.max(1, Math.round(box.height() * scale));
        if (p.back == null || p.back.getWidth() != w || p.back.getHeight() != h)
            p.back = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888);
        p.pending = true;
        game.copy(p.zone.at, p.back, ok -> {
            p.pending = false;
            if (ok) {
                Bitmap b = p.front;
                p.front = p.back;
                p.back = b;
                fresh = true;
            }
            if (!fresh || redraw == null || pending())
                return;   // drawn once, when they are all there
            fresh = false;
            redraw.run();
        });
    }

    /** Hides above what is to be hidden there, or nothing any more. */
    private void cover() {
        List<CoverView.Cover> l = new ArrayList<>();
        if (running)
            for (Part p : parts)
                if (p.zone.above == PanelZones.COVERED || p.zone.above == PanelZones.BLURRED && p.front != null)
                    l.add(new CoverView.Cover(p.zone.at, p.zone.above == PanelZones.COVERED ? null : blur(p.front)));
        game.cover(l);
    }

    /** In two steps: straight to a few pixels, most of the part would not count. */
    private static Bitmap blur(Bitmap b) {
        boolean wide = b.getWidth() >= b.getHeight();
        int w = wide ? 10 : 6, h = wide ? 6 : 10;
        return Bitmap.createScaledBitmap(Bitmap.createScaledBitmap(b, w * 6, h * 6, true), w, h, true);
    }

    /** The largest place in the tile with the part's own shape. */
    private void place(RectF part, RectF tile, RectF out) {
        float ratio = part.width() * shape / part.height(), w = Math.min(tile.width(), tile.height() * ratio), h = w / ratio;
        out.set(tile.centerX() - w / 2, tile.centerY() - h / 2, tile.centerX() + w / 2, tile.centerY() + h / 2);
    }

    private void circle(int i) {
        choosing = i;
        chosen = -1;
        circling = false;
        ink.reset();
        if (i >= 0)
            preview();
    }

    private void keep() {
        PanelZones.save(context, game.key(), shape, zones());
        cover();
    }

    private void action(int id) {
        PanelZones.Zone z = chosen >= 0 && chosen < parts.size() ? parts.get(chosen).zone : null;
        chosenAt = PanelView.clock.now();
        if (id == CLOSE) {
            circle(-1);
        } else if (z == null) {
            return;
        } else if (id == ABOVE) {
            z.above = (z.above + 1) % 3;
            keep();
        } else if (id == CHANGE) {
            circle(chosen);
        } else {
            parts.remove(chosen);
            chosen = -1;
            keep();
        }
    }

    // ---- Touch: one finger -------------------------------------------------------------------------------------------

    private PanelView.Button buttonAt(float x, float y) {
        if (choosing())
            return close.r.contains(x, y) ? close : null;
        if (chosen >= 0)
            for (PanelView.Button b : new PanelView.Button[] { above, change, remove })
                if (b.r.contains(x, y))
                    return b;
        return null;
    }

    private int partAt(float x, float y) {
        for (int i = 0; i < parts.size() && !choosing(); i++)
            if (TILES[i].contains(x, y))
                return i;
        return -1;
    }

    /** Where another one can be added, null when there is no room. */
    private RectF add() {
        int n = parts.size();
        return n >= PanelZones.MAX || n == 3 && chosen >= 0 ? null : n == 0 ? EMPTY : n == 1 ? SIDE : TILES[n];
    }

    @Override
    boolean touch(int pointer, float px, float py, boolean down) {
        if (finger >= 0 && finger != pointer)
            return false;
        if (finger < 0) {
            if (!down || shape <= 0)
                return false;
            press(pointer, px, py);
            return true;
        }
        if (Float.isNaN(px)) {
            finger = -1;
            circling = dragging = false;
            return true;
        }
        x = px;
        y = py;
        if (circling) {
            place(WHOLE, PREVIEW, box);
            ink.lineTo(Math.max(box.left, Math.min(box.right, x)), Math.max(box.top, Math.min(box.bottom, y)));
        } else if (downPart >= 0 && Math.hypot(x - downX, y - downY) > DRAG) {
            dragging = true;
        }
        if (!down)
            lift();
        return true;
    }

    private void press(int pointer, float px, float py) {
        finger = pointer;
        x = downX = px;
        y = downY = py;
        dragging = circling = false;
        downButton = buttonAt(x, y);
        downPart = downButton == null ? partAt(x, y) : -1;
        RectF a = add();
        downAdd = downButton == null && downPart < 0 && !choosing() && a != null && a.contains(x, y);
        place(WHOLE, PREVIEW, box);
        if (downButton == null && choosing() && whole.front != null && box.contains(x, y)) {
            circling = true;
            ink.reset();
            ink.moveTo(x, y);
        }
    }

    private void lift() {
        finger = -1;
        boolean circled = circling, dragged = dragging;
        circling = dragging = false;
        if (circled) {
            place(WHOLE, PREVIEW, box);
            ink.computeBounds(round, true);
            RectF r = PanelZones.clean(new RectF((round.left - box.left) / box.width(), (round.top - box.top) / box.height(),
                                                 (round.right - box.left) / box.width(), (round.bottom - box.top) / box.height()));
            ink.reset();
            if (r == null)
                return;   // a slip of the finger
            Part p = new Part(new PanelZones.Zone(r, choosing < parts.size() ? parts.get(choosing).zone.above : PanelZones.SEEN));
            if (choosing < parts.size())
                parts.set(choosing, p);
            else
                parts.add(p);
            choosing = -1;
            keep();
        } else if (downButton != null) {
            if (downButton == buttonAt(x, y))
                action(downButton.id);
        } else if (dragged) {
            int to = partAt(x, y);
            if (to >= 0 && to != downPart) {
                Collections.swap(parts, downPart, to);
                chosen = -1;
                keep();
            }
        } else if (downPart >= 0) {
            chosen = chosen == downPart ? -1 : downPart;
            chosenAt = PanelView.clock.now();
        } else if (downAdd && add() != null && add().contains(x, y)) {
            circle(parts.size());
        } else {
            chosen = -1;
        }
    }

    // ---- Drawing -----------------------------------------------------------------------------------------------------

    @Override
    void draw(PanelView v, Canvas c, boolean simple, boolean dimmed) {
        line.setPathEffect(null);
        if (choosing()) {
            place(WHOLE, PREVIEW, box);
            picture(c, whole);
            if (circling) {
                ink.computeBounds(round, true);
                dashes(Theme.TEXT, 4);
                c.drawRect(round, line);
                line.setPathEffect(null);
                line.setStrokeWidth(10);
                line.setColor(Theme.ACCENT);
                c.drawPath(ink, line);
            }
            words(v, c, 60, 950, 790, false);
            v.drawButton(c, close, false);
            return;
        }
        if (dimmed) {   // only without a part
            line.setStrokeWidth(2);
            line.setColor(Theme.alpha(Theme.TEXT_FAINT, 0.32f));
            c.drawRoundRect(EMPTY, 48, 48, line);
            return;
        }
        RectF add = add();
        if (add != null)
            add(v, c, add);
        for (int i = 0; i < parts.size(); i++)
            if (!dragging || i != downPart)
                tile(c, i, 0, 0);
        if (chosen >= 0) {
            above.hint = context.getString(parts.get(chosen).zone.above == PanelZones.SEEN ? R.string.PARTS_SEEN
                                           : parts.get(chosen).zone.above == PanelZones.BLURRED ? R.string.PARTS_BLURRED : R.string.PARTS_COVERED);
            fill.setColor(0xFF000000);
            c.drawRect(CARD, fill);
            v.drawButton(c, above, false);
            v.drawButton(c, change, false);
            v.drawButton(c, remove, false);
        } else if (parts.size() < 3) {
            fill.setColor(Theme.PANEL);
            c.drawRoundRect(CARD, 48, 48, fill);
            words(v, c, 90, 865, CARD.width() - 80, true);
        }
        if (dragging) {
            int to = partAt(x, y);
            if (to >= 0 && to != downPart)
                frame(c, TILES[to]);
            tile(c, downPart, x - downX, y - downY);
        }
    }

    private void add(PanelView v, Canvas c, RectF r) {
        fill.setColor(Theme.PANEL);
        c.drawRoundRect(r, 48, 48, fill);
        dashes(Theme.TEXT_DIM, 4);
        c.drawRoundRect(r, 48, 48, line);
        line.setPathEffect(null);
        float k = Math.min(1, r.height() / 700 + 0.25f), px = r.centerX(), py = r.centerY() - 50 * k;
        line.setStrokeWidth(14 * k);
        line.setColor(Theme.ACCENT);
        c.drawLine(px - 70 * k, py, px + 70 * k, py, line);
        c.drawLine(px, py - 70 * k, px, py + 70 * k, line);
        v.text.setTextAlign(Paint.Align.CENTER);
        v.text.setTypeface(Theme.BOLD);
        v.text.setTextSize(Math.max(36, 54 * k));
        v.text.setColor(Theme.TEXT);
        v.drawFit(c, context.getString(R.string.PARTS_DETACH), px, py + 160 * k, r.width() - 40);
    }

    private void tile(Canvas c, int i, float dx, float dy) {
        RectF r = TILES[i];
        c.save();
        c.translate(dx, dy);
        fill.setColor(Theme.PANEL);
        c.drawRoundRect(r, 40, 40, fill);
        place(parts.get(i).zone.at, r, box);
        clip.reset();
        clip.addRoundRect(r, 40, 40, Path.Direction.CW);
        c.save();
        c.clipPath(clip);
        if (parts.get(i).front != null)
            c.drawBitmap(parts.get(i).front, null, box, art);
        c.restore();
        if (i == chosen)
            frame(c, r);
        c.restore();
    }

    private void frame(Canvas c, RectF r) {
        line.setPathEffect(null);
        line.setStrokeWidth(12);
        line.setColor(Theme.ACCENT);
        c.drawRoundRect(r, 40, 40, line);
    }

    /** What to do, and what it gives. */
    private void words(PanelView v, Canvas c, float x, float y, float width, boolean third) {
        v.text.setTextAlign(Paint.Align.LEFT);
        v.text.setTypeface(Theme.BOLD);
        v.text.setTextSize(44);
        v.text.setColor(Theme.TEXT);
        v.drawFit(c, context.getString(R.string.PARTS_CIRCLE), x, y, width);
        v.text.setTypeface(Theme.MEDIUM);
        v.text.setTextSize(36);
        v.text.setColor(Theme.TEXT_DIM);
        v.drawFit(c, context.getString(R.string.PARTS_LIVE), x, y + 60, width);
        if (third)
            v.drawFit(c, context.getString(R.string.PARTS_TOUCH), x, y + 112, width);
    }

    private void dashes(int colour, float width) {
        line.setPathEffect(new DashPathEffect(new float[] { 22, 18 }, 0));
        line.setStrokeWidth(width);
        line.setColor(colour);
    }

    /** The last copy in box, round corners; a plain tile before the first. */
    private void picture(Canvas c, Part p) {
        fill.setColor(Theme.PANEL);
        c.drawRoundRect(box, 40, 40, fill);
        if (p.front == null)
            return;
        clip.reset();
        clip.addRoundRect(box, 40, 40, Path.Direction.CW);
        c.save();
        c.clipPath(clip);
        c.drawBitmap(p.front, null, box, art);
        c.restore();
    }
}
