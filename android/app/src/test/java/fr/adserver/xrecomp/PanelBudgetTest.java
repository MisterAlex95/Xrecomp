package fr.adserver.xrecomp;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import android.os.PowerManager;

import fr.adserver.xrecomp.PanelBudget.Level;

import org.junit.Test;

/** The gallery's budget: the game's speed first, then the heat. */
public class PanelBudgetTest {
    private final PanelBudget b = new PanelBudget();

    private void seconds(int n, float fps, boolean panel) {
        for (int i = 0; i < n; i++)
            b.second(fps, panel, PowerManager.THERMAL_STATUS_NONE, false);
    }

    private void heat(int n, int thermal, boolean saver) {
        for (int i = 0; i < n; i++)
            b.second(60, true, thermal, saver);
    }

    @Test
    public void aSlowedGameGetsItsSpeedBack() {
        seconds(10, 60, false);
        assertEquals(60, b.usual(), 0.1);
        seconds(PanelBudget.SLOW_S - 1, 50, true);
        assertEquals("a hitch", Level.FULL, b.level());
        seconds(1, 60, true);
        seconds(PanelBudget.SLOW_S, 50, true);
        assertEquals(Level.SIMPLE, b.level());
        seconds(60, 60, true);
        assertEquals("simple is enough: it stays so", Level.SIMPLE, b.level());
        seconds(PanelBudget.WATCH_S, 50, true);
        assertEquals(Level.OFF, b.level());
        seconds(60, 60, true);
        assertEquals("the panel was the cause: it stays off", Level.OFF, b.level());
        assertFalse(b.hot());
        b.reset();
        assertEquals("another panel, or a touch", Level.FULL, b.level());
        assertEquals("the speed to keep is known", 60, b.usual(), 0.1);
    }

    @Test
    public void aSlowPlaceOfTheGameIsNotThePanel() {
        seconds(10, 60, false);
        seconds(PanelBudget.SLOW_S + 2 * PanelBudget.WATCH_S, 30, true);
        assertEquals("as slow without it: it comes back", Level.FULL, b.level());
        seconds(30, 30, true);
        assertEquals(Level.FULL, b.level());
        assertEquals(30, b.usual(), 0.1);
    }

    @Test
    public void pausedOrUnknownDoesNotCount() {
        seconds(10, 60, false);
        seconds(100, 0, true);
        assertEquals(Level.FULL, b.level());
        assertEquals(60, b.usual(), 0.1);
    }

    @Test
    public void withoutAUsualSpeedItLearnsFirst() {
        seconds(20, 45, true);
        assertEquals(Level.FULL, b.level());
        assertEquals(45, b.usual(), 0.1);
    }

    @Test
    public void heatAndBatterySaver() {
        heat(1, PowerManager.THERMAL_STATUS_LIGHT, false);
        assertEquals(Level.FULL, b.level());
        heat(1, PowerManager.THERMAL_STATUS_MODERATE, false);
        assertEquals(Level.SIMPLE, b.level());
        heat(1, PowerManager.THERMAL_STATUS_SEVERE, false);
        assertEquals(Level.OFF, b.level());
        assertTrue(b.hot());
        b.reset();
        assertEquals("a touch does not cool the device", Level.OFF, b.level());
        heat(PanelBudget.COOL_S - 1, PowerManager.THERMAL_STATUS_NONE, false);
        assertEquals(Level.OFF, b.level());
        heat(1, PowerManager.THERMAL_STATUS_NONE, false);
        assertEquals(Level.FULL, b.level());
        heat(1, PowerManager.THERMAL_STATUS_NONE, true);
        assertEquals("the battery saver", Level.SIMPLE, b.level());
    }
}
