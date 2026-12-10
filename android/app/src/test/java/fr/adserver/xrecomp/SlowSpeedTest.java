package fr.adserver.xrecomp;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import org.junit.Test;

/**
 * XRECOMP-13: when SlowNote says that an unprepared game runs far below speed (SlowSpeed): never during the start's
 * warm-up, never at or above half speed, only after a whole streak below it (a missing reading or a fast one starts it
 * again), with the streak's mean, once per run.
 */
public class SlowSpeedTest {
    /** Feeds pct every second from t0 to t1 (inclusive); the first value shown, or -1. */
    private static int feed(SlowSpeed s, long t0, long t1, int pct) {
        int shown = -1;
        for (long t = t0; t <= t1; t += 1000) {
            int r = s.update(t, pct);
            if (r > 0 && shown < 0)
                shown = r;
        }
        return shown;
    }

    @Test
    public void aSlowGameIsToldOnceAfterTheWarmUpAndAStreak() {
        SlowSpeed s = new SlowSpeed();
        assertEquals(-1, feed(s, 0, SlowSpeed.WARMUP_MS - 1000, 7));   // the start: not yet
        long streak0 = SlowSpeed.WARMUP_MS;
        assertEquals(-1, feed(s, streak0, streak0 + SlowSpeed.STREAK_MS - 1000, 7));
        assertFalse(s.said());
        assertEquals(7, s.update(streak0 + SlowSpeed.STREAK_MS, 7));
        assertTrue(s.said());
        assertEquals(-1, feed(s, streak0 + SlowSpeed.STREAK_MS + 1000, 200_000, 3));   // once per run
    }

    @Test
    public void aGameAtHalfSpeedOrMoreIsNeverTold() {
        SlowSpeed s = new SlowSpeed();
        assertEquals(-1, feed(s, 0, 600_000, SlowSpeed.THRESHOLD_PCT));
        assertEquals(-1, feed(s, 600_000, 1_200_000, 100));
        assertFalse(s.said());
    }

    @Test
    public void aBreakStartsTheStreakAgain() {
        SlowSpeed s = new SlowSpeed();
        long t = SlowSpeed.WARMUP_MS;
        feed(s, 0, t - 1000, 20);
        assertEquals(-1, feed(s, t, t + SlowSpeed.STREAK_MS - 2000, 20));
        assertEquals(-1, s.update(t + SlowSpeed.STREAK_MS - 1000, -1));   // the menu held the game
        long t2 = t + SlowSpeed.STREAK_MS;
        assertEquals(-1, feed(s, t2, t2 + SlowSpeed.STREAK_MS - 2000, 20));
        assertEquals(-1, s.update(t2 + SlowSpeed.STREAK_MS - 1000, 80));   // a fast moment
        long t3 = t2 + SlowSpeed.STREAK_MS;
        assertEquals(-1, feed(s, t3, t3 + SlowSpeed.STREAK_MS - 1000, 20));
        assertEquals(20, s.update(t3 + SlowSpeed.STREAK_MS, 20));
    }

    @Test
    public void theWarmUpCountsFromTheFirstReading() {
        SlowSpeed s = new SlowSpeed();
        assertEquals(-1, feed(s, 0, 60_000, -1));   // held from the start: no readings, no warm-up spent
        long t = 61_000 + SlowSpeed.WARMUP_MS;
        assertEquals(-1, feed(s, 61_000, t - 1000, 5));
        assertEquals(-1, feed(s, t, t + SlowSpeed.STREAK_MS - 1000, 5));
        assertEquals(5, s.update(t + SlowSpeed.STREAK_MS, 5));
    }

    @Test
    public void theMeanOfTheStreakIsShownWithinBounds() {
        SlowSpeed s = new SlowSpeed();
        long t = SlowSpeed.WARMUP_MS;
        feed(s, 0, t - 1000, 0);
        int shown = -1;
        for (long u = t; u <= t + SlowSpeed.STREAK_MS && shown < 0; u += 1000) {
            int r = s.update(u, (int) ((u / 1000) % 2 == 0 ? 0 : 1));
            if (r > 0)
                shown = r;
        }
        assertEquals(1, shown);   // a mean of 0 % still says « 1 % », never « 0 % »
    }
}
