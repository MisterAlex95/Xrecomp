package fr.adserver.xrecomp;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.robolectric.Shadows.shadowOf;

import android.app.Activity;
import android.os.Looper;
import android.view.KeyEvent;
import android.view.View;

import org.junit.After;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.GraphicsMode;

import java.time.Duration;
import java.util.EnumSet;
import java.util.List;

/** The in-game menu as a band at the bottom (the new interface): the drawer's actions, all of them, side by side. */
@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34, qualifiers = "en-w1920dp-h1080dp-land-mdpi")
@GraphicsMode(GraphicsMode.Mode.NATIVE)
public class GameMenuBandTest {
    @Rule
    public final TestSupport.StockTheme stockTheme = new TestSupport.StockTheme();

    private Activity activity;
    private GameMenuTest.FakeHost host;
    private GameMenu menu;

    @After
    public void tearDown() {
        RuntimeEnvironment.setQualifiers("en-w1920dp-h1080dp-land-mdpi");
    }

    private void build(boolean band) {
        activity = Robolectric.buildActivity(Activity.class).setup().get();
        GameStore.setNewUi(activity, band);
        activity.setContentView(new GameMenuTest.FakeGame(activity));
        host = new GameMenuTest.FakeHost();
        host.states = true;
        long now = System.currentTimeMillis();
        for (int slot : new int[] { 0, 1, 2 }) {
            host.times[slot] = now - slot * 5_000_000L;
            int[] t = new int[2 + 160 * 120];
            t[0] = 160;
            t[1] = 120;
            for (int i = 0; i < 160 * 120; i++)
                t[2 + i] = Theme.hsv(40 + slot * 90 + (i / 160 > 80 ? 30 : 0), 0.5f, i / 160 > 80 ? 0.4f : 0.8f);
            host.thumbs[slot] = t;
        }
        menu = new GameMenu(activity, host);
        menu.saver = Runnable::run;
        menu.setAnimate(false);
        menu.attach();
        menu.onStart();
        idle();
    }

    private static void idle() {
        shadowOf(Looper.getMainLooper()).idleFor(Duration.ofMillis(60));
    }

    private void press(int k) {
        menu.dispatchKey(new KeyEvent(KeyEvent.ACTION_DOWN, k));
        menu.dispatchKey(new KeyEvent(KeyEvent.ACTION_UP, k));
        idle();
    }

    private EnumSet<GameMenu.Item> items() {
        EnumSet<GameMenu.Item> s = EnumSet.noneOf(GameMenu.Item.class);
        for (GameMenu.Item i : GameMenu.Item.values())
            if (menu.row(i) != null)
                s.add(i);
        return s;
    }

    /** Nothing of the drawer is missing, on its main page nor on its settings. */
    @Test
    public void everyActionOfTheDrawer() {
        build(false);
        menu.open("Back");
        EnumSet<GameMenu.Item> main = items();
        menu.row(GameMenu.Item.SETTINGS).performClick();
        EnumSet<GameMenu.Item> settings = items();
        build(true);
        menu.open("Back");
        assertEquals(main, items());
        menu.row(GameMenu.Item.SETTINGS).performClick();
        assertEquals(settings, items());
    }

    @Test
    public void leftAndRight() {
        build(true);
        menu.open("Back");
        idle();
        assertSame(menu.row(GameMenu.Item.RESUME), menu.focusedRow());
        press(KeyEvent.KEYCODE_DPAD_DOWN);
        assertSame("one line: up and down do nothing", menu.row(GameMenu.Item.RESUME), menu.focusedRow());
        press(KeyEvent.KEYCODE_DPAD_RIGHT);
        assertSame(menu.row(GameMenu.Item.STATE_SAVE), menu.focusedRow());
        menu.joystick(1, 0, 0, 0);
        menu.joystick(0, 0, 0, 0);
        assertSame(menu.row(GameMenu.Item.STATE_LOAD), menu.focusedRow());
        press(KeyEvent.KEYCODE_DPAD_RIGHT);
        press(KeyEvent.KEYCODE_BUTTON_A);
        assertTrue("A turns fast-forward on", host.ff);
        // the last action comes into sight, and asks twice
        for (int i = 0; i < 12; i++)
            press(KeyEvent.KEYCODE_DPAD_RIGHT);
        Widgets.MenuRow quit = menu.row(GameMenu.Item.QUIT);
        assertSame(quit, menu.focusedRow());
        int[] at = new int[2];
        quit.getLocationInWindow(at);
        assertTrue(at[0] + quit.getWidth() <= menu.root.getWidth());
        press(KeyEvent.KEYCODE_BUTTON_A);
        assertEquals(0, host.quits);
        assertTrue(menu.quitArmed());
        press(KeyEvent.KEYCODE_DPAD_LEFT);
        assertFalse(menu.quitArmed());
        press(KeyEvent.KEYCODE_BUTTON_B);
        assertFalse(menu.isOpen());
        assertEquals(View.GONE, menu.drawer.getVisibility());
    }

    /** A setting's page is a list: left and right step its value, as in the drawer. */
    @Test
    public void settingsStep() {
        build(true);
        menu.open("Back");
        menu.row(GameMenu.Item.SETTINGS).performClick();
        idle();
        menu.row(GameMenu.Item.VOLUME).requestFocusFromTouch();
        press(KeyEvent.KEYCODE_DPAD_LEFT);
        assertEquals(90, menu.volume());
        press(KeyEvent.KEYCODE_BUTTON_B);
        assertSame(menu.row(GameMenu.Item.SETTINGS), menu.focusedRow());
    }

    @Test
    public void savesWithTheirPictures() {
        build(true);
        menu.open("Back");
        menu.row(GameMenu.Item.STATE_LOAD).performClick();
        idle();
        List<Widgets.MenuRow> l = menu.rowsForTest();
        assertEquals(6, l.size());
        assertNotNull(l.get(0).thumb);
        assertTrue("large", l.get(0).getWidth() >= 340 && l.get(0).getHeight() >= 300);
        press(KeyEvent.KEYCODE_DPAD_RIGHT);
        press(KeyEvent.KEYCODE_BUTTON_A);
        assertEquals(List.of(1), host.loaded);
        assertFalse(menu.isOpen());
    }

    @Test
    public void screens() throws Exception {
        String[][] sizes = { { "thor", "fr-w837dp-h471dp-land-367dpi" }, { "5in", "en-w697dp-h392dp-land-441dpi" },
                             { "4x3", "fr-w640dp-h480dp-land-320dpi" }, { "1x1", "fr-w480dp-h480dp-land-240dpi" } };
        for (String[] s : sizes) {
            RuntimeEnvironment.setQualifiers(s[1]);
            build(true);
            menu.open("Back");
            idle();
            TestSupport.screenshot(activity.getWindow().getDecorView(), "band-" + s[0]);
            menu.row(GameMenu.Item.STATE_LOAD).performClick();
            idle();
            TestSupport.screenshot(activity.getWindow().getDecorView(), "band-" + s[0] + "-saves");
            press(KeyEvent.KEYCODE_BUTTON_B);
            menu.row(GameMenu.Item.SETTINGS).performClick();
            idle();
            TestSupport.screenshot(activity.getWindow().getDecorView(), "band-" + s[0] + "-settings");
        }
    }
}
