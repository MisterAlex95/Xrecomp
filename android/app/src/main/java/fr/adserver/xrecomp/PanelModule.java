package fr.adserver.xrecomp;

import android.content.Context;
import android.graphics.Canvas;

/**
 * One panel of the bottom screen's gallery (docs/android/app-shell.md « The gallery »). It draws on PanelView's grid,
 * 1240 x 1080, over the whole screen. Every panel gets the same things from the game (GamePanel.Game), whatever the
 * console. It exists only while it is shown: made when the player comes to it, dropped when he leaves.
 */
abstract class PanelModule {
    /** What makes one, with its name and what it does for the Settings. id: kept in the player's choice, never changed. */
    static final class Kind {
        interface Maker {
            PanelModule make(Context c, GamePanel.Game game);
        }

        final String id;
        final int label, detail;
        final Maker maker;

        Kind(String id, int label, int detail, Maker maker) {
            this.id = id;
            this.label = label;
            this.detail = detail;
            this.maker = maker;
        }
    }

    protected final Context context;
    protected final GamePanel.Game game;
    /** Draws the panel again, for what comes between two steps; set while it is shown. */
    Runnable redraw;

    /** Goes to the page of tools; set while it is shown. */
    Runnable tools;

    PanelModule(Context context, GamePanel.Game game) {
        this.context = context;
        this.game = game;
    }

    /** Shown, before the first step. */
    void start() {}

    /** Gone, or resting: nothing may go on after this. start() may follow. */
    void stop() {}

    /** Between two steps, ms; 0: once a second is enough. */
    int stepMs(boolean simple) {
        return 0;
    }

    /** Every finger is let go: the menu opens, or the screen goes. */
    void release() {}

    /** Whether the touch that lights a dimmed panel does nothing else. */
    boolean wakesOnly() {
        return true;
    }

    /** Whether its steps stop while the screen is dimmed. */
    boolean restsDimmed() {
        return true;
    }

    /** How far down from the top edge a swipe changes the panel. */
    float strip() {
        return Gallery.STRIP;
    }

    /** Looks at the game again; true when there is something new to draw. */
    abstract boolean step(boolean simple);

    /** dimmed: nobody touched the screen for a while, only faint shapes on black. */
    abstract void draw(PanelView v, Canvas c, boolean simple, boolean dimmed);

    /** Without a touch for this long, it is drawn dimmed. */
    long dimMs() {
        return CompanionPanel.GAME_DIM_MS;
    }

    /** A finger came down, moved or left (down false), on the grid; true: it is drawn again. A touch taken back leaves at
     * NaN: on nothing. */
    boolean touch(int pointer, float x, float y, boolean down) {
        return false;
    }
}
