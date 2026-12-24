package fr.adserver.xrecomp;

import android.os.PowerManager;

import java.util.Arrays;

/**
 * What a panel of the gallery may cost (docs/android/app-shell.md « The gallery »): one sample a second, nothing else.
 * A game slower than it was goes down one step, the simple panel then none; when that does not give the speed back, the
 * panel was not the cause: it returns, and the new speed is the one to keep. A warm device or the battery saver ask for
 * the simple panel, a hot one for none, until it has cooled for a while.
 */
final class PanelBudget {
    enum Level { FULL, SIMPLE, OFF }

    /** Below this part of its usual speed the game is slowed down. */
    static final float SLOW = 0.93f;
    /** Seconds: slow before a step down, watched after it, cool before the panel comes back; samples of a usual speed. */
    static final int SLOW_S = 5, WATCH_S = 5, COOL_S = 30, USUAL = 9;

    private final float[] last = new float[USUAL];
    private int samples, slow, cool;
    private float usual;
    private Level speed = Level.FULL, heat = Level.FULL;

    /** Another panel is shown: what the last one cost says nothing about it. The game's usual speed stays. */
    void reset() {
        speed = Level.FULL;
        slow = 0;
    }

    Level level() {
        return speed.ordinal() > heat.ordinal() ? speed : heat;
    }

    /** The panel rests because of the heat, not of the game's speed. */
    boolean hot() {
        return heat.ordinal() >= speed.ordinal() && heat != Level.FULL;
    }

    /** The game's usual speed, 0 when not known yet. */
    float usual() {
        return usual;
    }

    /**
     * One second of the game. fps: 0 when unknown or meaningless (paused, sped up); panel: one is running (or kept off
     * by this budget), false on the page of tools, which costs nothing.
     */
    void second(float fps, boolean panel, int thermal, boolean saver) {
        heat(thermal, saver);
        if (fps <= 0)
            return;
        if (!panel) {
            learn(fps);
            slow = 0;
            return;
        }
        if (usual <= 0 || fps >= usual * SLOW) {
            slow = 0;
            if (speed == Level.FULL || usual <= 0)
                learn(fps);
            return;
        }
        if (++slow < (speed == Level.FULL ? SLOW_S : WATCH_S))
            return;
        slow = 0;
        if (speed != Level.OFF) {
            speed = Level.values()[speed.ordinal() + 1];
            return;
        }
        // As slow without the panel: the game itself, in a heavier place.
        speed = Level.FULL;
        samples = 0;
        usual = 0;
        learn(fps);
    }

    private void heat(int thermal, boolean saver) {
        Level want = thermal >= PowerManager.THERMAL_STATUS_SEVERE ? Level.OFF
                     : thermal >= PowerManager.THERMAL_STATUS_MODERATE || saver ? Level.SIMPLE : Level.FULL;
        if (want.ordinal() >= heat.ordinal()) {
            heat = want;
            cool = 0;
        } else if (++cool >= COOL_S) {
            heat = want;
            cool = 0;
        }
    }

    /** The usual speed: the middle one of the last seconds, so that a loading screen or a hitch does not count. */
    private void learn(float fps) {
        last[samples++ % USUAL] = fps;
        int n = Math.min(samples, USUAL);
        if (n < 3)
            return;
        float[] s = Arrays.copyOf(last, n);
        Arrays.sort(s);
        usual = s[n / 2];
    }
}
