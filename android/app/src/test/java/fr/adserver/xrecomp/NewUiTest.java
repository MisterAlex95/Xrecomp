package fr.adserver.xrecomp;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;
import static org.robolectric.Shadows.shadowOf;

import android.app.Application;
import android.content.pm.ActivityInfo;
import android.os.Looper;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.GraphicsMode;
import org.robolectric.shadows.ShadowEnvironment;

import java.io.File;
import java.time.Duration;
import java.util.ArrayList;
import java.util.List;

/**
 * « New interface (trial) » (docs/android/app-shell.md): the light look, the sizes a finger needs on a real screen, and
 * the upright stage; every screen drawn to build/screenshots/new-*.png for review.
 */
@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34, qualifiers = "w1920dp-h1080dp-land-mdpi")
@GraphicsMode(GraphicsMode.Mode.NATIVE)
public class NewUiTest {
    @Rule
    public final TestSupport.StockTheme stockTheme = new TestSupport.StockTheme();
    @Rule
    public TemporaryFolder tmp = new TemporaryFolder();

    private Application app;
    /** 6 inches at 16:9 (the AYN Thor's), a 5-inch handheld, a 4:3 and a square one, a phone held upright. */
    private static final String[][] SIZES = { { "thor", "w837dp-h471dp-land-367dpi" },
                                              { "5in", "w697dp-h392dp-land-441dpi" },
                                              { "4x3", "w640dp-h480dp-land-320dpi" },
                                              { "1x1", "w480dp-h480dp-land-240dpi" },
                                              { "phone", "w411dp-h914dp-port-420dpi" } };

    @Before
    public void setUp() throws Exception {
        ShadowEnvironment.addExternalDir("sdcard");
        ShadowEnvironment.setExternalStorageState("mounted");
        app = RuntimeEnvironment.getApplication();
        TestSupport.write(new File(GameStore.defaultGameDir(app), "default.xbe"),
                          TestSupport.xbe(0x4D530004, "Sample Game"));
        GameStore.setNewUi(app, true);
    }

    @After
    public void tearDown() {
        Toolchain.assetsOverride = null;
        Toolchain.nativeDirOverride = null;
        RuntimeEnvironment.setQualifiers("en-w1920dp-h1080dp-land-mdpi");
    }

    private static void idle(long ms) {
        shadowOf(Looper.getMainLooper()).idleFor(Duration.ofMillis(ms));
    }

    private LauncherActivity launch() {
        LauncherActivity a = Robolectric.buildActivity(LauncherActivity.class).setup().get();
        idle(300);
        return a;
    }

    private static <T extends View> List<T> all(View v, Class<T> k, List<T> out) {
        if (k.isInstance(v) && v.isShown())
            out.add(k.cast(v));
        if (v instanceof ViewGroup)
            for (int i = 0; i < ((ViewGroup)v).getChildCount(); i++)
                all(((ViewGroup)v).getChildAt(i), k, out);
        return out;
    }

    /** Every row, button and hint is at least 48 dp tall for real, the stage's scale counted. */
    private static void targets(LauncherActivity a, String where) {
        View root = a.getWindow().getDecorView();
        float dp = a.getResources().getDisplayMetrics().density;
        List<View> l = new ArrayList<>();
        l.addAll(all(root, Widgets.Selectable.class, new ArrayList<>()));
        l.addAll(all(root, Widgets.Hint.class, new ArrayList<>()));
        l.addAll(all(root, Widgets.Tabs.class, new ArrayList<>()));
        float scale = all(root, Widgets.Stage.class, new ArrayList<>()).get(0).getChildAt(0).getScaleY();
        assertFalse(where, l.isEmpty());
        for (View v : l)
            assertTrue(where + ": " + v.getClass().getSimpleName() + " " + v.getHeight() * scale / dp + " dp",
                       v.getHeight() * scale / dp >= 47.9f);
    }

    private void stored(String key, boolean on) {
        GameStore.prefs(app).edit().clear().putBoolean(key, on).commit();
    }

    /** On for a new player, and after an update over an app whose settings never named it. */
    @Test
    public void onByDefault() {
        GameStore.prefs(app).edit().clear().commit();
        launch();
        assertTrue("fresh install", Theme.newUi);
        stored(GameStore.KEY_AUTO_START, false);
        LauncherActivity a = launch();
        assertTrue("updated, never chosen", Theme.newUi);
        a.goForTest(LauncherActivity.Screen.SETTINGS);
        idle(300);
        assertFalse("looking at the settings chooses nothing", GameStore.prefs(app).contains(GameStore.KEY_NEW_UI));
    }

    /** A player's own « No » stays through an update, and the setting brings the new interface back. */
    @Test
    public void ownNoStays() {
        stored(GameStore.KEY_NEW_UI, false);
        LauncherActivity a = launch();
        assertFalse(Theme.newUi);
        a.goForTest(LauncherActivity.Screen.SETTINGS);
        idle(300);
        step(a, R.string.NEW_UI);
        assertTrue(Theme.newUi);
        step(a, R.string.NEW_UI);
        assertFalse(Theme.newUi);
        launch();
        assertFalse("kept at the next start", Theme.newUi);
    }

    /** No game and no folder chosen yet: the first start opens, in both languages and both ways up. */
    @Test
    public void firstStartWithNothing() throws Exception {
        GameStore.prefs(app).edit().clear().commit();
        assertTrue(new File(GameStore.defaultGameDir(app), "default.xbe").delete());
        for (String q : new String[] { "en-w1920dp-h1080dp-land-mdpi", "fr-w411dp-h914dp-port-420dpi" }) {
            RuntimeEnvironment.setQualifiers(q);
            LauncherActivity a = launch();
            assertTrue(q, Theme.newUi);
            assertFalse(q, all(a.getWindow().getDecorView(), Widgets.Selectable.class, new ArrayList<>()).isEmpty());
            TestSupport.screenshot(a.getWindow().getDecorView(), "new-first-start-" + q.substring(0, 2));
            targets(a, "first start " + q);
        }
    }

    @Test
    public void offNothingChanges() {
        GameStore.setNewUi(app, false);
        GameStore.setLook(app, GameStore.Look.LIGHT);
        RuntimeEnvironment.setQualifiers("w697dp-h392dp-land-441dpi");
        LauncherActivity a = launch();
        assertFalse(Theme.newUi);
        assertEquals(88, Theme.ROW_H);
        assertEquals(24, Theme.T_SMALL, 0);
        assertFalse("the light look comes with the new interface", GameStore.light(app));
        assertEquals(ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE, a.getRequestedOrientation());
    }

    @Test
    public void screens() throws Exception {
        LauncherActivity.Screen[] shown = { LauncherActivity.Screen.HOME, LauncherActivity.Screen.SETTINGS,
                                            LauncherActivity.Screen.CONTROLS, LauncherActivity.Screen.GAME_DATA,
                                            LauncherActivity.Screen.STORAGE, LauncherActivity.Screen.SOURCE,
                                            LauncherActivity.Screen.ABOUT, LauncherActivity.Screen.HELP,
                                            LauncherActivity.Screen.GAME_SETTINGS };
        for (String[] size : SIZES) {
            boolean light = !size[0].equals("thor") && !size[0].equals("1x1");
            GameStore.setLook(app, light ? GameStore.Look.LIGHT : GameStore.Look.DARK);
            RuntimeEnvironment.setQualifiers((light ? "en-" : "fr-") + size[1]);
            LauncherActivity a = launch();
            for (LauncherActivity.Screen s : shown) {
                if (a.screenForTest() != s)
                    a.goForTest(s);
                idle(400);
                a.forceFocusForTest();
                idle(400);
                TestSupport.screenshot(a.getWindow().getDecorView(),
                                       "new-" + s.name().toLowerCase(java.util.Locale.ROOT) + "-" + size[0]);
                targets(a, s + " " + size[0]);
            }
        }
    }

    /** The setting turns it on and off on the spot; the appearance too; turning the device lays it out upright. */
    @Test
    public void changesAtOnce() {
        GameStore.setNewUi(app, false);
        LauncherActivity a = launch();
        a.goForTest(LauncherActivity.Screen.SETTINGS);
        idle(300);
        step(a, R.string.NEW_UI);
        assertTrue(GameStore.newUi(app));
        assertTrue(Theme.newUi);
        assertEquals(ActivityInfo.SCREEN_ORIENTATION_FULL_USER, a.getRequestedOrientation());
        assertEquals(LauncherActivity.Screen.SETTINGS, a.screenForTest());
        step(a, R.string.LOOK);
        assertEquals(GameStore.Look.LIGHT, GameStore.look(app));
        assertTrue("dark text on light", GamePalette.luminance(Theme.TEXT) < 0.1);
        RuntimeEnvironment.setQualifiers("w411dp-h914dp-port-420dpi");
        a.onConfigurationChanged(app.getResources().getConfiguration());
        idle(300);
        assertEquals(LauncherActivity.Screen.SETTINGS, a.screenForTest());
        RuntimeEnvironment.setQualifiers("w1920dp-h1080dp-land-mdpi");
        a.onConfigurationChanged(app.getResources().getConfiguration());
        idle(300);
        step(a, R.string.NEW_UI);
        assertFalse(Theme.newUi);
        assertEquals("the stock colours again", GamePalette.STOCK[GamePalette.OK], Theme.OK);
    }

    private void step(LauncherActivity a, int title) {
        for (Widgets.MenuRow r : all(a.getWindow().getDecorView(), Widgets.MenuRow.class, new ArrayList<>()))
            if (app.getString(title).equals(r.title)) {
                r.requestFocusFromTouch();
                a.dispatchKeyEvent(new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_DPAD_RIGHT));
                a.dispatchKeyEvent(new KeyEvent(KeyEvent.ACTION_UP, KeyEvent.KEYCODE_DPAD_RIGHT));
                idle(400);
                return;
            }
        assertNotNull("no row " + app.getString(title), null);
    }

    /** Every pair the interface reads is legible in the light look, stock and for any hue. */
    @Test
    public void lightIsLegible() {
        List<int[]> sets = new ArrayList<>();
        sets.add(GamePalette.STOCK);
        for (int h = 0; h < 360; h += 20)
            sets.add(GamePalette.tokens(h, (h + 90) % 360, Double.NaN));
        for (int[] dark : sets) {
            int[] t = GamePalette.light(dark);
            for (int bg : new int[] { GamePalette.BG_TOP, GamePalette.BG_BOTTOM, GamePalette.PANEL_HI })
                for (int fg : new int[] { GamePalette.TEXT, GamePalette.TEXT_DIM, GamePalette.ACCENT, GamePalette.OK,
                                          GamePalette.WARN, GamePalette.ERROR })
                    assertTrue(GamePalette.NAMES[fg] + " on " + GamePalette.NAMES[bg] + " "
                               + GamePalette.contrast(t[fg], t[bg]), GamePalette.contrast(t[fg], t[bg]) >= 4.5);
            assertTrue(GamePalette.contrast(t[GamePalette.GLYPH_INK], t[GamePalette.ACCENT]) >= 4.5);
            assertTrue(GamePalette.contrast(t[GamePalette.ACCENT], t[GamePalette.ACCENT_FACE]) >= 4.5);
        }
    }

    /** A value a little too long for its tile is narrowed, not cut; a much longer one is cut inside the tile. */
    @Test
    public void squeezeStaysInside() {
        android.graphics.Paint p = new android.graphics.Paint();
        p.setTextSize(34);
        float full = p.measureText("Comme Android");
        assertEquals("Comme Android", Widgets.squeeze("Comme Android", p, full * 0.9f));
        assertTrue(p.measureText("Comme Android") <= full * 0.9f);
        String cut = Widgets.squeeze("Comme Android", p, full * 0.4f);
        assertTrue(cut.endsWith("\u2026") && p.measureText(cut) <= full * 0.4f);
        assertEquals("Oui", Widgets.squeeze("Oui", p, full));
        assertEquals(1, p.getTextScaleX(), 0);
    }

    /** A long help text narrows its size until its column holds in its height; a short one keeps it. */
    @Test
    public void aLongHelpTextHoldsInItsColumn() {
        StringBuilder text = new StringBuilder();
        for (int i = 0; i < 60; i++)
            text.append("Lissage des contours. ");
        assertTrue("a long text is not cut", helpHeight(text.toString(), 640, true) <= 640);
        assertEquals("a short one keeps its size", 26f, helpSize, 0.01f);
    }

    private float helpSize;

    private int helpHeight(String longText, int room, boolean alsoShort) {
        android.content.Context c = org.robolectric.RuntimeEnvironment.getApplication();
        boolean was = Theme.newUi;
        Theme.newUi = true;
        try {
            int ws = android.view.View.MeasureSpec.makeMeasureSpec(560, android.view.View.MeasureSpec.EXACTLY);
            int hs = android.view.View.MeasureSpec.makeMeasureSpec(room, android.view.View.MeasureSpec.EXACTLY);
            android.widget.TextView[] t = new android.widget.TextView[2];
            for (int i = 0; i < 2; i++) {
                Widgets.FitColumn col = new Widgets.FitColumn(c);
                t[i] = Theme.text(c, 26, Theme.REGULAR, Theme.TEXT_DIM, i == 0 ? longText : "Court.");
                col.addView(t[i], new android.widget.LinearLayout.LayoutParams(-1, -2));
                col.measure(ws, hs);
            }
            helpSize = t[1].getTextSize();
            assertTrue("smaller than the size it was given", t[0].getTextSize() < 26);
            return t[0].getLayout().getHeight();
        } finally {
            Theme.newUi = was;
        }
    }

    /** A footer note too long for one line takes two smaller ones; the next, shorter, goes back to one. */
    @Test
    public void aLongFooterNoteTakesTwoLines() {
        android.content.Context c = org.robolectric.RuntimeEnvironment.getApplication();
        boolean was = Theme.newUi;
        Theme.newUi = true;
        try {
            android.widget.TextView n = Theme.oneLine(Theme.styled(new Widgets.NoteText(c), Theme.T_BODY, Theme.REGULAR,
                                                                   Theme.TEXT_DIM));
            String full = "Enregistr\u00e9. Appliqu\u00e9 au prochain lancement du jeu.";
            int ws = android.view.View.MeasureSpec.makeMeasureSpec((int)(n.getPaint().measureText(full) * 0.7f),
                                                                   android.view.View.MeasureSpec.AT_MOST);
            int hs = android.view.View.MeasureSpec.makeMeasureSpec(96, android.view.View.MeasureSpec.EXACTLY);
            n.setLayoutParams(new android.widget.LinearLayout.LayoutParams(-2, -1));
            n.setText(full);
            n.measure(ws, hs);
            assertEquals(2, n.getLineCount());
            assertEquals("not cut", 0, n.getLayout().getEllipsisCount(1));
            n.setText("Oui");
            n.measure(ws, hs);
            assertEquals(1, n.getLineCount());
            assertEquals(Theme.T_BODY, n.getTextSize(), 0.01f);
        } finally {
            Theme.newUi = was;
        }
    }

    /** The large before / after picture has no caption under it: the second screen shows it down to its bottom edge. */
    @Test
    public void theLargePictureHasNoCaptionUnderIt() {
        CompareView v = new CompareView(org.robolectric.RuntimeEnvironment.getApplication());
        v.layout(0, 0, 800, 500);
        assertEquals(500 - CompareView.CAPTION_H, v.pictureHeight());
        v.setHead("Sample Game");
        assertEquals(500, v.pictureHeight());
    }
}
