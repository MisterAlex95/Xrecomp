package fr.adserver.xrecomp;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.DashPathEffect;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.graphics.Shader;

/**
 * The new interface's panel in a game (docs/android/app-shell.md « Dual screen »): the pad's four buttons stay where
 * CompanionPanel has them, next to the thumbs; between them, everything the old panel did, and Save, Load, Fast and
 * Sound. Saving over a game and loading one are held, not tapped: both lose something. No animation, one look at the
 * game's state per second, black when nothing is drawn.
 */
final class GamePanel extends CompanionPanel {
    /** What the panel asks of the running game: a fake in the tests. */
    interface Game {
        boolean states();

        boolean fastForwards();

        boolean fastForward();

        void toggleFastForward();

        /** When slot 1..4 was saved (Unix ms), 0: empty. */
        long slotTime(int slot);

        Bitmap slotPicture(int slot);

        void slot(int slot, boolean save);

        int volume();

        void volume(int v);

        int volumeBeforeMute();

        boolean menuOpen();

        /** The picture filters this game can be drawn with. */
        String[] filters();

        /** The one on now (of filters()), and another one for this game, at once. */
        String filter();

        void filter(String name);

        /**
         * The game's last whole frame, before any filter: work runs on a worker with it, done on the UI thread with what
         * it made, null when there is no frame.
         */
        <T> void frame(java.util.function.Function<Bitmap, T> work, java.util.function.Consumer<T> done);

        /** What is pressed on the pad now. */
        PadWatch pad();

        /** The console's own buttons, on the pad the game reads. */
        TouchPad.Layout layout();

        /** What the fingers press on the bottom screen, added to the pad; it stays until the next call. */
        void touch(TouchPad.State s);

        /** How strong the game makes the pad shake now, 0..1. */
        float rumble();

        /** Pauses the game, or goes on: the menu opens or closes above. */
        void pause();

        /** The game's last picture (a saved game's, else its cover), null: its poster. */
        Bitmap picture();

        String title();

        /** What the game's own files are named after (its title ID), null: none, nothing can be kept for it. */
        String key();

        /** Width over height of the surface the game draws on, 0: there is none now. */
        float shape();

        /** Its height, px, 0: there is none now. */
        int tall();

        int hue();

        /** How long it has been played since it started. */
        long playedMs();

        /**
         * Copies a part of the game's picture (fractions of its surface) into a small bitmap, scaled on the graphics
         * chip; done is called on the UI thread, false when there was nothing to copy. Asked by the gallery's panels
         * only, one copy at a time each.
         */
        void copy(android.graphics.RectF part, Bitmap into, java.util.function.Consumer<Boolean> done);

        /** Hides parts of the game's picture above; an empty list: none any more. The copies are not affected. */
        void cover(java.util.List<CoverView.Cover> covers);
    }

    enum Page { TOOLS, SAVE, LOAD, SOUND }

    static final int SAVE = 30, LOAD = 31, FAST = 32, SOUND = 33, CLOSE = 34, QUIETER = 35, LOUDER = 36, MUTE = 37,
                     SLOT = 40, SLOTS = 4, VOLUME_STEP = 10;
    private static final float X = 290, Y = 150, TH = 210, GAP = 12, VGAP = 18,
                               BOTTOM = Y + 4 * TH + 3 * VGAP, MID = X + 330, WIDE = 660;
    /** The tools page: the game's picture, the main action, two rows of round buttons. */
    private static final float HERO_B = 484, MAIN_Y = 506, MAIN_H = 134, ROUND_Y = 662, ROUND_H = 184, ROUND = 54;

    private static final float SLOTS_Y = 216, CLOSE_H = 130, SLOT_H = (BOTTOM - CLOSE_H - 2 * VGAP - SLOTS_Y) / 2;

    private final Game game;
    private final Bitmap[] pictures = new Bitmap[SLOTS + 1];
    private final RectF box = new RectF();
    private final Path slotClip = new Path();
    private Page page = Page.TOOLS;
    private boolean perf, paused, states;
    private final Poster poster = new Poster();
    private final Path clip = new Path();
    private final RectF hero = new RectF(X, Y, X + WIDE, HERO_B);
    private final Paint shade = new Paint(), dash = new Paint(Paint.ANTI_ALIAS_FLAG);
    private Bitmap picture;
    private String title = "", played = "";
    private int hue;

    GamePanel(Context c, Sink sink, Stats stats, Game game) {
        super(c, sink, stats, false);
        this.game = game;
        float half = (BOTTOM - Y - VGAP) / 2;   // the pad's columns take the whole height
        for (int id : new int[] { BACK, WHITE })
            button(id).r.bottom = Y + half;
        for (int id : new int[] { START, BLACK }) {
            button(id).r.top = Y + half + VGAP;
            button(id).r.bottom = BOTTOM;
        }
        clip.addRoundRect(hero, 48, 48, Path.Direction.CW);
        shade.setShader(new LinearGradient(0, Y + 90, 0, HERO_B, 0x00000000, 0xD8000000, Shader.TileMode.CLAMP));
        dash.setStyle(Paint.Style.STROKE);
        dash.setStrokeWidth(4);
        dash.setPathEffect(new DashPathEffect(new float[] { 16, 14 }, 0));
        show(Page.TOOLS);
    }

    Page page() {
        return page;
    }

    /** « 48 min », « 1 h 05 ». */
    static String minutes(Context c, long ms) {
        long m = Math.max(0, ms) / 60_000;
        return m < 60 ? c.getString(R.string.PANEL_MINUTES, m) : fmt("%d h %02d", m / 60, m % 60);
    }

    private String s(int id) {
        return getContext().getString(id);
    }

    /** A round button of the tools page: its place in the two rows of four. */
    private Button round(int id, Kind k, int at, Widgets.Icon icon, int label) {
        float w = (WIDE + GAP) / 4, l = X + at % 4 * w, t = ROUND_Y + at / 4 * (ROUND_H + VGAP);
        Button b = tile(id, k, l, t, w - GAP, ROUND_H, icon, s(label), null);
        buttons.add(b);
        return b;
    }

    private Button main(int id, float l, float w, Widgets.Icon icon, int label) {
        Button b = tile(id, Kind.TAP, l, MAIN_Y, w, MAIN_H, icon, s(label), null);
        buttons.add(b);
        return b;
    }

    /** The pad's buttons stay (one may be held); the middle is made again. */
    private void show(Page p) {
        page = p;
        buttons.removeIf(b -> b.kind != Kind.PAD);
        switch (p) {
        case TOOLS:
            states = game.states();
            boolean fast = game.fastForwards();
            picture = game.picture();
            title = game.title();
            hue = game.hue();
            // Saving is what the panel is for; a game that cannot: its menu.
            main(states ? SAVE : MENU, X, 380, states ? Widgets.Icon.SAVE : Widgets.Icon.SORT,
                 states ? R.string.PANEL_SAVE : R.string.PANEL_MENU).accent = true;
            Button b = main(states ? LOAD : SAVE, X + 380 + GAP, WIDE - 380 - GAP, null,
                            states ? R.string.PANEL_LOAD : R.string.PANEL_SAVE);
            missing(b, states);
            missing(round(FAST, Kind.TAP, 0, Widgets.Icon.FAST, R.string.PANEL_FAST), fast);
            round(SCREENSHOT, Kind.TAP, 1, Widgets.Icon.CAMERA, R.string.PANEL_SCREENSHOT);
            round(SOUND, Kind.TAP, 2, Widgets.Icon.SOUND, R.string.PANEL_SOUND);
            if (states)
                round(MENU, Kind.TAP, 3, Widgets.Icon.SORT, R.string.PANEL_MENU);
            else
                missing(round(LOAD, Kind.TAP, 3, Widgets.Icon.LOAD, R.string.PANEL_LOAD), false);
            round(LAUNCHER, Kind.TAP, 4, Widgets.Icon.HOME, R.string.PANEL_LAUNCHER);
            round(PERF, Kind.TOGGLE, 5, Widgets.Icon.BARS, R.string.PANEL_PERF).on = perf;
            round(SHARE_LOG, Kind.TAP, 6, Widgets.Icon.SHARE, R.string.PANEL_LOG);
            b = round(QUIT, Kind.HOLD, 7, Widgets.Icon.POWER, R.string.PANEL_QUIT);
            b.danger = true;
            b.hint = s(R.string.PANEL_HOLD_SHORT);
            values();
            break;
        case SAVE:
        case LOAD:
            long now = System.currentTimeMillis();
            for (int i = 1; i <= SLOTS; i++) {
                long when = game.slotTime(i);
                boolean save = p == Page.SAVE, full = when > 0;
                pictures[i] = full ? game.slotPicture(i) : null;
                float l = X + (i - 1) % 2 * 340, t = SLOTS_Y + (i - 1) / 2 * (SLOT_H + VGAP);
                b = new Button(SLOT + i, full ? Kind.HOLD : Kind.TAP, l, t, l + 320, t + SLOT_H, null,
                                      getContext().getString(R.string.PANEL_SLOT, i),
                                      full ? GameMenu.slotTime(getContext(), when, now) : s(R.string.MENU_STATE_EMPTY));
                b.enabled = save || full;
                b.danger = true;
                buttons.add(b);
            }
            close();
            break;
        case SOUND:
            float t = 560, h = 200;
            buttons.add(tile(QUIETER, Kind.TAP, X, t, h, h, null, "−", null));
            buttons.add(tile(MUTE, Kind.TAP, X + h + 18, t + 35, WIDE - 2 * h - 36, h - 70, null, s(R.string.PANEL_MUTE), null));
            buttons.add(tile(LOUDER, Kind.TAP, X + WIDE - h, t, h, h, null, "+", null));
            close();
            values();
            break;
        }
        invalidate();
    }

    private void missing(Button b, boolean there) {
        b.enabled = there;
        if (!there)
            b.hint = s(R.string.PANEL_NOT_HERE);
    }

    private void close() {
        Button b = tile(CLOSE, Kind.TAP, X, BOTTOM - CLOSE_H, WIDE, CLOSE_H, Widgets.Icon.BACK, s(R.string.PANEL_CLOSE), null);
        buttons.add(b);
    }

    /** What the game says now, on the tiles; true when something changed. */
    private boolean values() {
        boolean changed = false;
        boolean open = game.menuOpen();
        if (open != paused) {
            paused = open;
            changed = true;
        }
        int v = game.volume();
        Button b = button(FAST);
        if (b != null && b.on != game.fastForward()) {
            b.on = !b.on;
            changed = true;
        }
        b = button(SOUND);
        String vol = v + " %";
        String min = minutes(getContext(), game.playedMs());
        if (!min.equals(played)) {
            played = min;
            changed = true;
        }
        if (b != null && !vol.equals(b.hint)) {
            b.hint = vol;
            changed = true;
        }
        b = button(MUTE);
        String mute = s(v == 0 ? R.string.PANEL_UNMUTE : R.string.PANEL_MUTE);
        if (b != null && !mute.equals(b.label)) {
            b.label = mute;
            changed = true;
        }
        b = button(MENU);
        if (b != null && b.on != open) {
            b.on = open;
            changed = true;
        }
        return changed;
    }

    @Override
    protected boolean onTick() {
        if (page == Page.TOOLS && game.states() != states)   // the runtime says it once the game has started
            show(Page.TOOLS);
        boolean mine = values();   // both are asked, whatever the first says
        return super.onTick() || mine;
    }

    @Override
    boolean perfOn() {
        return perf;
    }

    @Override
    protected void onAction(Button b) {
        switch (b.id) {
        case SAVE:
            show(Page.SAVE);
            break;
        case LOAD:
            show(Page.LOAD);
            break;
        case SOUND:
            show(Page.SOUND);
            break;
        case CLOSE:
            show(Page.TOOLS);
            break;
        case FAST:
            game.toggleFastForward();
            values();
            break;
        case QUIETER:
        case LOUDER:
            game.volume(Math.max(0, Math.min(100, game.volume() + (b.id == LOUDER ? VOLUME_STEP : -VOLUME_STEP))));
            values();
            break;
        case MUTE:
            game.volume(game.volume() == 0 ? game.volumeBeforeMute() : 0);
            values();
            break;
        case PERF:
            perf = !b.on;
            super.onAction(b);
            break;
        default:
            if (b.id > SLOT && b.id <= SLOT + SLOTS) {
                boolean save = page == Page.SAVE;
                show(Page.TOOLS);
                game.slot(b.id - SLOT, save);
                picture = game.picture();
            } else {
                super.onAction(b);
            }
            break;
        }
        invalidate();
    }

    @Override
    protected String speedText(String fps, int draws) {
        return paused ? s(R.string.PANEL_PAUSED) : perf ? getContext().getString(R.string.PANEL_DRAWS, fps, draws) : fps;
    }

    @Override
    protected String heatText(String heat, float temp) {
        return perf && !Float.isNaN(temp) ? fmt("%.0f", temp) + " °C · " + heat : heat;
    }

    @Override
    protected void drawTool(Canvas c, Button b, boolean dimmed) {
        boolean slot = b.id > SLOT && b.id <= SLOT + SLOTS, step = b.id == QUIETER || b.id == LOUDER;
        boolean pill = b.accent || b.id == MUTE || b.id == CLOSE || b.r.top == MAIN_Y;
        if (dimmed) {
            stroke.setStrokeWidth(2);
            stroke.setColor(Theme.alpha(Theme.TEXT_FAINT, 0.32f));
            if (slot || pill)
                c.drawRoundRect(b.r, 60, 60, stroke);
            else
                c.drawCircle(b.r.centerX(), step ? b.r.centerY() : b.r.top + ROUND + 10, step ? 100 : ROUND, stroke);
        } else if (slot) {
            drawSlot(c, b);
        } else if (step) {
            fill.setColor(isHeld(b) ? Theme.ACCENT_DEEP : Theme.PANEL_HI);
            c.drawCircle(b.r.centerX(), b.r.centerY(), 100, fill);
            bold(110, Theme.TEXT);
            centred(c, b.label, b.r.centerX(), b.r.centerY() + 38, 200);
        } else if (pill) {
            drawPill(c, b, b.accent ? 50 : 40);
        } else {
            drawRound(c, b, ROUND);
        }
    }

    /** The pad's buttons in their own colours: White is white, Black is black. */
    @Override
    protected void drawPad(Canvas c, Button b, boolean dimmed) {
        RectF r = b.r;
        if (dimmed) {
            stroke.setStrokeWidth(2);
            stroke.setColor(Theme.alpha(Theme.TEXT_FAINT, 0.32f));
            c.drawRoundRect(r, 60, 60, stroke);
            return;
        }
        boolean held = isHeld(b), white = b.id == WHITE;
        fill.setColor(held ? Theme.ACCENT : white ? 0xFFECE7DA : b.id == BLACK ? 0xFF1A1A1A : Theme.PANEL_HI);
        c.drawRoundRect(r, 60, 60, fill);
        if (!held && !white) {
            stroke.setStrokeWidth(4);
            stroke.setColor(Theme.LINE);
            c.drawRoundRect(r, 60, 60, stroke);
        }
        int ink = held || white ? 0xFF101513 : Theme.TEXT;
        bold(50, ink);
        centred(c, b.label, r.centerX(), r.centerY() + 6, r.width() - 24);
        words(28, held || white ? 0xFF4A4A44 : Theme.TEXT_DIM);
        centred(c, b.hint, r.centerX(), r.centerY() + 52, r.width() - 24);
    }

    @Override
    protected void drawFigures(Canvas c) {
        if (page == Page.TOOLS) {
            c.save();
            c.clipPath(clip);
            poster.fill(c, hero, picture, hue, TitleArt.initials(title));
            c.drawRect(hero, shade);
            c.restore();
            bold(96, Theme.ON_ART);
            c.drawText(fit(played, WIDE - 80), X + 40, HERO_B - 86, text);
            words(34, 0xFFD8DAD3);
            c.drawText(fit(paused ? s(R.string.PANEL_PAUSED) : title, WIDE - 80), X + 40, HERO_B - 34, text);
        } else if (page == Page.SAVE || page == Page.LOAD) {
            sized(c, s(page == Page.SAVE ? R.string.PANEL_SAVE_IN : R.string.PANEL_LOAD_FROM), MID, 194, WIDE, 40,
                  Theme.TEXT, true);
        } else {
            sized(c, game.volume() + " %", MID, 400, WIDE, 210, Theme.TEXT, true);
            fill.setColor(Theme.PANEL_HI);
            c.drawRoundRect(X, 470, X + WIDE, 494, 12, 12, fill);
            fill.setColor(Theme.ACCENT);
            c.drawRoundRect(X, 470, X + Math.max(24, WIDE * game.volume() / 100f), 494, 12, 12, fill);
        }
    }

    /** A slot: its picture over the whole of it, its number and when it was saved (without one: a stand-in); empty: a dashed frame and « + ». */
    private void drawSlot(Canvas c, Button b) {
        Bitmap p = pictures[b.id - SLOT];
        boolean full = b.kind == Kind.HOLD;
        float a = b.enabled ? 1 : 0.4f;
        box.set(b.r);
        if (p != null) {
            slotClip.reset();
            slotClip.addRoundRect(box, 40, 40, Path.Direction.CW);
            c.save();
            c.clipPath(slotClip);
            poster.fill(c, box, p, 0, "");
            fill.setColor(0xB4000000);
            c.drawRect(box.left, box.bottom - 104, box.right, box.bottom, fill);
            float hf = holdFraction(b);
            if (hf > 0) {
                fill.setColor(Theme.alpha(Theme.ERROR, 0.6f));
                c.drawRect(box.left, box.top, box.left + box.width() * hf, box.bottom, fill);
            }
            c.restore();
        } else {
            fill.setColor(Theme.alpha(isHeld(b) ? Theme.ACCENT_DEEP : Theme.PANEL, a));
            c.drawRoundRect(box, 40, 40, fill);
            if (full) {   // saved without a picture (an older version's): not an empty slot
                box.bottom -= 104;
                box.inset(16, 16);
                Widgets.noPicture(c, box, 26);
                float hf = holdFraction(b);
                if (hf > 0) {
                    fill.setColor(Theme.alpha(Theme.ERROR, 0.6f));
                    c.drawRoundRect(box.left, box.top, box.left + box.width() * hf, box.bottom, 26, 26, fill);
                }
            } else {
                dash.setColor(Theme.alpha(Theme.TEXT_DIM, a));
                box.inset(3, 3);
                c.drawRoundRect(box, 37, 37, dash);
            }
            if (page == Page.SAVE && !full) {
                words(96, Theme.ACCENT);
                centred(c, "+", b.r.centerX(), b.r.centerY() - 10, 200);
            }
        }
        words(34, p != null ? Theme.ON_ART : Theme.alpha(Theme.TEXT, a));
        centred(c, b.label, b.r.centerX(), b.r.bottom - 58, b.r.width() - 30);
        words(28, p != null ? 0xFFD8DAD3 : Theme.alpha(Theme.TEXT_DIM, a));
        String sub = full && isHeld(b) ? s(page == Page.SAVE ? R.string.PANEL_HOLD_REPLACE : R.string.PANEL_HOLD_LOAD) : b.hint;
        centred(c, sub, b.r.centerX(), b.r.bottom - 22, b.r.width() - 30);
    }
}
