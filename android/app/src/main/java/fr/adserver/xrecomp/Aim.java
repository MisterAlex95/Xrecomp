package fr.adserver.xrecomp;

/**
 * A finger sliding on the touch surface, as a stick: how fast it goes is how far the stick is pushed, a finger that
 * stops lets it go. Pure Java. Distances are on PanelView's grid.
 */
final class Aim {
    static final int SLOWEST = 1, FASTEST = 10, SPEED = 5, STEP_MS = 16;
    private static final int FULL = 32767;
    /** Games ignore a stick pushed less than about this: the slowest move starts there. */
    private static final float START = 0.22f;
    /** Below this it is a finger that trembles, or the end of a move. */
    private static final float STILL = 0.015f;
    /** The speed that pushes the stick fully at sensitivity 1, grid units a millisecond. */
    private static final float SLOW = 7.5f;

    /** The stick now, -32767..32767, Y up. */
    int x, y;
    private float dx, dy, vx, vy;

    void move(float byX, float byY) {
        dx += byX;
        dy += byY;
    }

    void release() {
        x = y = 0;
        dx = dy = vx = vy = 0;
    }

    /** One step, ms after the last one; true when the stick moved. */
    boolean step(float ms, int speed) {
        float full = SLOW / Math.max(SLOWEST, Math.min(FASTEST, speed)) * Math.max(1, ms);
        vx = (vx + dx / full) / 2;   // half of the last step: a screen does not tell a finger at an even pace
        vy = (vy + dy / full) / 2;
        dx = dy = 0;
        float v = (float)Math.hypot(vx, vy), k = v < STILL ? 0 : (START + (1 - START) * Math.min(1, v)) / v * FULL;
        int nx = Math.round(vx * k), ny = Math.round(-vy * k);
        boolean changed = nx != x || ny != y;
        x = nx;
        y = ny;
        return changed;
    }

    boolean still() {
        return x == 0 && y == 0;
    }
}
