package fr.adserver.xrecomp;

/**
 * When to say that an unprepared console game runs far below speed (XRECOMP-13, SlowNote): fed the game's speed in
 * percent of full speed about once a second (MenuNative.nativeSpeedPercent, the perf line's live figures; -1 when
 * there are none: the game held by the menu or in the background, or not started yet). After {@link #WARMUP_MS} of
 * readings (a start's disc loads and shader compiles are slow on any device), a speed under {@link #THRESHOLD_PCT}
 * for {@link #STREAK_MS} without a break says it, once per run, with the streak's mean. A missing reading or one at or
 * above the threshold starts the streak again. No Android: plain Java for the unit tests.
 */
final class SlowSpeed {
    static final int THRESHOLD_PCT = 50;
    static final long WARMUP_MS = 15_000, STREAK_MS = 10_000;

    private long first = -1, streakStart = -1;
    private long sum;
    private int count;
    private boolean said;

    /** The speed to show now (1..THRESHOLD_PCT - 1), or -1: nothing to say (yet, or any more). */
    int update(long nowMs, int pct) {
        if (said)
            return -1;
        if (pct < 0) {
            streakStart = -1;
            return -1;
        }
        if (first < 0)
            first = nowMs;
        if (pct >= THRESHOLD_PCT || nowMs - first < WARMUP_MS) {
            streakStart = -1;
            return -1;
        }
        if (streakStart < 0) {
            streakStart = nowMs;
            sum = 0;
            count = 0;
        }
        sum += pct;
        count++;
        if (nowMs - streakStart < STREAK_MS)
            return -1;
        said = true;
        return (int) Math.max(1, Math.min(THRESHOLD_PCT - 1, Math.round((double) sum / count)));
    }

    /** True once said: the poll can stop. */
    boolean said() {
        return said;
    }
}
