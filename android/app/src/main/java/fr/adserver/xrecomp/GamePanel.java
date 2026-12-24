package fr.adserver.xrecomp;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RectF;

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
    }

    enum Page { TOOLS, SAVE, LOAD, SOUND }

    static final int SAVE = 30, LOAD = 31, FAST = 32, SOUND = 33, CLOSE = 34, QUIETER = 35, LOUDER = 36, MUTE = 37,
                     SLOT = 40, SLOTS = 4, VOLUME_STEP = 10;
    private static final float X = 290, Y = 150, TW = 206, TH = 210, GAP = 21, VGAP = 18,
                               BOTTOM = Y + 4 * TH + 3 * VGAP;

    private static final float SLOTS_Y = 216, CLOSE_H = 130, SLOT_H = (BOTTOM - CLOSE_H - 2 * VGAP - SLOTS_Y) / 2;

    private final Game game;
    private final Bitmap[] pictures = new Bitmap[SLOTS + 1];
    private final RectF box = new RectF();
    private Page page = Page.TOOLS;
    private boolean perf, paused, states;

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
        show(Page.TOOLS);
    }

    Page page() {
        return page;
    }

    private String s(int id) {
        return getContext().getString(id);
    }

    private Button cell(int id, Kind k, int col, int row, int span, Widgets.Icon icon, int label, String sub) {
        Button b = tile(id, k, X + col * (TW + GAP), Y + row * (TH + VGAP), TW * span + GAP * (span - 1), TH, icon,
                        s(label), sub);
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
            String no = states ? null : s(R.string.PANEL_NOT_HERE);
            cell(SAVE, Kind.TAP, 0, 0, 1, Widgets.Icon.COPY, R.string.PANEL_SAVE, no).enabled = states;
            cell(LOAD, Kind.TAP, 1, 0, 1, Widgets.Icon.RESET, R.string.PANEL_LOAD, no).enabled = states;
            boolean fast = game.fastForwards();
            cell(FAST, Kind.TAP, 2, 0, 1, Widgets.Icon.ARROW, R.string.PANEL_FAST,
                 fast ? null : s(R.string.PANEL_NOT_HERE)).enabled = fast;
            cell(SCREENSHOT, Kind.TAP, 0, 1, 1, Widgets.Icon.CAMERA, R.string.PANEL_SCREENSHOT, null);
            cell(SOUND, Kind.TAP, 1, 1, 1, Widgets.Icon.SOUND, R.string.PANEL_SOUND, null);
            cell(MENU, Kind.TAP, 2, 1, 1, Widgets.Icon.SORT, R.string.PANEL_MENU, null);
            cell(LAUNCHER, Kind.TAP, 0, 2, 1, Widgets.Icon.HOME, R.string.PANEL_LAUNCHER, null);
            cell(PERF, Kind.TOGGLE, 1, 2, 1, Widgets.Icon.BARS, R.string.PANEL_PERF, null).on = perf;
            cell(SHARE_LOG, Kind.TAP, 2, 2, 1, Widgets.Icon.SHARE, R.string.PANEL_LOG, null);
            cell(QUIT, Kind.HOLD, 0, 3, 3, Widgets.Icon.POWER, R.string.PANEL_QUIT, s(R.string.PANEL_HOLD)).danger = true;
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
                Button b = new Button(SLOT + i, full ? Kind.HOLD : Kind.TAP, l, t, l + 320, t + SLOT_H, null,
                                      getContext().getString(R.string.PANEL_SLOT, i),
                                      full ? GameMenu.slotTime(getContext(), when, now) : s(R.string.MENU_STATE_EMPTY));
                b.enabled = save || full;
                b.danger = true;
                buttons.add(b);
            }
            close();
            break;
        case SOUND:
            cell(QUIETER, Kind.TAP, 0, 1, 1, null, R.string.PANEL_SOUND, null).label = "−";
            cell(MUTE, Kind.TAP, 1, 1, 1, Widgets.Icon.SOUND, R.string.PANEL_MUTE, null);
            cell(LOUDER, Kind.TAP, 2, 1, 1, null, R.string.PANEL_SOUND, null).label = "+";
            close();
            values();
            break;
        }
        invalidate();
    }

    private void close() {
        Button b = tile(CLOSE, Kind.TAP, X, BOTTOM - CLOSE_H, 660, CLOSE_H, Widgets.Icon.BACK, s(R.string.PANEL_CLOSE), null);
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
        if (b != null && !vol.equals(b.hint)) {
            b.hint = vol;
            changed = true;
        }
        b = button(MUTE);
        String mute = s(v == 0 ? R.string.PANEL_UNMUTE : R.string.PANEL_MUTE);
        if (b != null && (!mute.equals(b.label) || !vol.equals(b.hint))) {
            b.label = mute;
            b.hint = vol;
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
        if (dimmed) {
            stroke.setStrokeWidth(2);
            stroke.setColor(Theme.alpha(Theme.TEXT_FAINT, 0.32f));
            c.drawRoundRect(b.r, 28, 28, stroke);
        } else if (b.id > SLOT && b.id <= SLOT + SLOTS) {
            drawSlot(c, b);
        } else {
            drawTile(c, b);
        }
    }

    @Override
    protected void drawFigures(Canvas c) {
        if (page == Page.SAVE || page == Page.LOAD) {
            words(36, Theme.TEXT);
            text.setTextAlign(Paint.Align.CENTER);
            c.drawText(fit(s(page == Page.SAVE ? R.string.PANEL_SAVE_IN : R.string.PANEL_LOAD_FROM), 660), W / 2, 190, text);
        } else if (page == Page.SOUND) {
            words(72, Theme.TEXT);
            text.setTextAlign(Paint.Align.CENTER);
            c.drawText(game.volume() + " %", W / 2, 290, text);
        }
    }

    /** A slot: its picture, its number, when it was saved (held: what it is about to do). */
    private void drawSlot(Canvas c, Button b) {
        drawPlate(c, b);
        Bitmap p = pictures[b.id - SLOT];
        box.set(b.r.left + 10, b.r.top + 10, b.r.right - 10, b.r.bottom - 92);
        if (p != null) {
            float w = Math.min(box.width(), box.height() * p.getWidth() / p.getHeight());
            box.set(box.centerX() - w / 2, box.top, box.centerX() + w / 2, box.bottom);
            picture(c, p, box);
        }
        float a = b.enabled ? 1 : 0.4f;
        words(32, Theme.alpha(Theme.TEXT, a));
        text.setTextAlign(Paint.Align.CENTER);
        c.drawText(fit(b.label, b.r.width() - 20), b.r.centerX(), b.r.bottom - 52, text);
        words(26, Theme.alpha(Theme.TEXT_DIM, a));
        text.setTypeface(Theme.REGULAR);
        text.setTextAlign(Paint.Align.CENTER);
        boolean full = b.kind == Kind.HOLD;
        String sub = full && isHeld(b) ? s(page == Page.SAVE ? R.string.PANEL_HOLD_REPLACE : R.string.PANEL_HOLD_LOAD) : b.hint;
        c.drawText(fit(sub, b.r.width() - 20), b.r.centerX(), b.r.bottom - 18, text);
    }
}
