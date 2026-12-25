package fr.adserver.xrecomp;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.robolectric.Shadows.shadowOf;

import android.app.Activity;
import android.app.Application;
import android.content.Context;
import android.graphics.Canvas;
import android.os.Looper;
import android.widget.FrameLayout;

import java.time.Duration;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.GraphicsMode;

/** The bottom screen's gallery: the choice, the swipe, the pad kept, nothing running out of sight. */
@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34, qualifiers = "w1240dp-h1080dp-land-mdpi")
@GraphicsMode(GraphicsMode.Mode.NATIVE)
public class GalleryTest {
    @Rule
    public final TestSupport.StockTheme stockTheme = new TestSupport.StockTheme();

    private static final class Probe extends PanelModule {
        final String id;
        int steps, starts, stops;
        boolean simple;

        Probe(String id, Context c, GamePanel.Game g) {
            super(c, g);
            this.id = id;
        }

        @Override
        void start() {
            starts++;
        }

        @Override
        void stop() {
            stops++;
        }

        @Override
        int stepMs(boolean simple) {
            return 100;
        }

        @Override
        boolean step(boolean simple) {
            steps++;
            this.simple = simple;
            return true;
        }

        @Override
        void draw(PanelView v, Canvas c, boolean simple, boolean dimmed) {}
    }

    /** What reaches the game's pad: the overlay, or -1 when it is let go (unplugged). */
    private static final class Pad implements CompanionPanel.Sink {
        final List<Integer> seen = new ArrayList<>();

        @Override
        public void overlay(int buttons, int analogMask) {
            seen.add(buttons);
        }

        @Override
        public void release() {
            seen.add(-1);
        }

        @Override
        public void action(int id) {}
    }

    private final List<PanelModule.Kind> were = PanelChoice.all;
    private final List<Probe> made = new ArrayList<>();
    private final Pad pad = new Pad();
    private final SecondScreenTest.FakeGame game = new SecondScreenTest.FakeGame();
    private int fps = 6000;
    private Application app;
    private FrameLayout host;

    @Before
    public void setUp() {
        app = RuntimeEnvironment.getApplication();
        PanelChoice.all = new ArrayList<>();
        for (String id : new String[] { "a", "b", "c", "d" })
            PanelChoice.all.add(new PanelModule.Kind(id, R.string.PANEL_SOUND, R.string.PANEL_SOUND, (c, g) -> {
                Probe p = new Probe(id, c, g);
                made.add(p);
                return p;
            }));
    }

    @After
    public void tearDown() {
        PanelChoice.all = were;
    }

    private static void idle(long ms) {
        shadowOf(Looper.getMainLooper()).idleFor(Duration.ofMillis(ms));
    }

    private Gallery show() {
        Activity act = Robolectric.buildActivity(Activity.class).setup().get();
        host = new FrameLayout(act);
        act.setContentView(host);
        Gallery g = new Gallery(act, pad, () -> new int[] { fps, 100 }, game);
        host.addView(g, new FrameLayout.LayoutParams(1240, 1080));
        idle(0);
        PanelTesting.layout(g);
        return g;
    }

    private void swipe(Gallery g, float y, float from, float to) {
        PanelTesting t = new PanelTesting(g);
        t.press(0, new float[] { from, y });
        for (int i = 1; i <= 4; i++)
            t.move(0, new float[] { from + (to - from) * i / 4, y });
        t.lift(0);
        PanelTesting.layout(g);
    }

    @Test
    public void choice() {
        assertEquals("the first ones until he chooses", 3, PanelChoice.chosen(app).size());
        List<PanelModule.Kind> l = PanelChoice.chosen(app);
        PanelModule.Kind a = PanelChoice.kind("a"), d = PanelChoice.kind("d");
        assertFalse("three at most", PanelChoice.toggle(l, d));
        assertTrue(PanelChoice.toggle(l, a));
        assertTrue(PanelChoice.toggle(l, d));
        assertTrue(PanelChoice.move(l, d, -1));
        assertFalse(PanelChoice.move(l, a, 1));
        PanelChoice.save(app, l);
        StringBuilder sb = new StringBuilder();
        for (PanelModule.Kind k : PanelChoice.chosen(app))
            sb.append(k.id);
        assertEquals("bdc", sb.toString());
        l.clear();
        PanelChoice.save(app, l);
        assertEquals("none at all is a choice", 0, PanelChoice.chosen(app).size());
        assertEquals("one that is gone", 1, PanelChoice.parse("zz,b,b").size());
        assertNull(PanelChoice.kind("zz"));
    }

    @Test
    public void swipeKeepsThePadPluggedAndRunsOneAtATime() {
        Gallery g = show();
        assertEquals(4, g.pages());
        assertSame(g.tools, g.shown());
        swipe(g, 600, 1000, 300);
        assertEquals("not from the middle", 0, g.page());
        swipe(g, 60, 700, 640);
        assertEquals("too short", 0, g.page());
        swipe(g, 60, 1000, 300);
        assertEquals(1, g.page());
        assertFalse("never unplugged", pad.seen.contains(-1));
        idle(1050);
        Probe a = made.get(0);
        assertEquals("a", a.id);
        assertTrue(a.steps > 5);
        swipe(g, 60, 1000, 300);
        assertEquals(1, a.stops);
        int steps = a.steps;
        idle(2000);
        assertEquals("hidden, it does nothing", steps, a.steps);
        assertTrue(made.get(1).steps > 5);
        swipe(g, 60, 300, 1000);
        swipe(g, 60, 300, 1000);
        assertSame(g.tools, g.shown());
        swipe(g, 60, 300, 1000);
        assertEquals("round to the last", 3, g.page());
        host.removeAllViews();
        assertEquals("gone: the pad is let go", -1, (int)pad.seen.get(pad.seen.size() - 1));
        for (Probe p : made)
            assertEquals(p.starts, p.stops);
    }

    /** A pad button held on the tools: a second finger at the top changes nothing. */
    @Test
    public void aHeldButtonStays() {
        Gallery g = show();
        PanelTesting t = new PanelTesting(g);
        t.press(1, PanelTesting.centre(g.tools.button(CompanionPanel.BLACK)));
        t.press(2, new float[] { 1000, 60 });
        t.move(2, new float[] { 300, 60 });
        assertEquals(0, g.page());
        assertTrue(g.tools.padState()[1] != 0);
    }

    @Test
    public void pausedDimmedOrSlowItRests() {
        Gallery g = show();
        idle(10_000);
        g.go(1);
        PanelTesting.layout(g);
        idle(1000);
        Probe a = made.get(0);
        ModuleView v = (ModuleView)g.shown();
        assertTrue(v.running());
        game.open = true;
        idle(1100);
        assertFalse("the game is paused", v.running());
        game.open = false;
        new PanelTesting(g).tap(new float[] { 600, 600 });
        assertTrue(v.running());
        fps = 4000;
        idle(6500);
        assertEquals(PanelBudget.Level.SIMPLE, g.budgetForTest().level());
        assertTrue(a.simple);
        new PanelTesting(g).tap(new float[] { 600, 600 });
        idle(5000);
        assertEquals(PanelBudget.Level.OFF, g.budgetForTest().level());
        idle(1000);
        assertFalse(v.running());
        assertEquals(a.starts, a.stops);
        fps = 6000;
        idle(1000);
        new PanelTesting(g).tap(new float[] { 600, 600 });
        assertTrue("a touch tries again", v.running());
        idle(12_000);
        assertTrue(v.isDimmed());
        assertFalse(v.running());
    }

    /** The real panel, alone in the gallery. */
    private Gallery only(PanelModule.Kind k) {
        PanelChoice.all = new ArrayList<>(Collections.singletonList(k));
        Gallery g = show();
        g.go(1);
        PanelTesting.layout(g);
        return g;
    }

    private static void shot(Gallery g, String name) throws Exception {
        idle(3500);   // the dots are gone
        TestSupport.screenshot(g, "gallery-" + name);
    }

    @Test
    public void ambience() throws Exception {
        for (String lang : new String[] { "en", "fr" }) {
            TestSupport.device(lang + "-w1240dp-h1080dp-land-mdpi");
            shadowOf(app.getSystemService(android.os.BatteryManager.class))
                .setIntProperty(android.os.BatteryManager.BATTERY_PROPERTY_CAPACITY, 62);
            game.frame = sunset();
            game.copies = 0;
            Gallery g = only(AmbiencePanel.KIND);
            AmbiencePanel p = (AmbiencePanel)((ModuleView)g.shown()).module();
            idle(4100);
            assertTrue("four copies a second: " + game.copies, game.copies >= 12 && game.copies <= 18);
            int[] lights = p.lightsForTest();
            assertTrue("warm on the right", android.graphics.Color.red(lights[1]) > android.graphics.Color.blue(lights[1]));
            assertTrue("cold on the left", android.graphics.Color.blue(lights[0]) > android.graphics.Color.red(lights[0]));
            shot(g, "ambience-" + lang);
            game.open = true;
            idle(1100);
            int copies = game.copies;
            idle(3000);
            assertEquals("paused: nothing is copied", copies, game.copies);
            game.open = false;
            idle(1100);
            assertTrue(game.copies > copies);
            g.budgetForTest().second(60, true, android.os.PowerManager.THERMAL_STATUS_MODERATE, false);
            idle(1100);
        }
    }

    @Test
    public void disc() throws Exception {
        for (String lang : new String[] { "en", "fr" }) {
            TestSupport.device(lang + "-w1240dp-h1080dp-land-mdpi");
            Gallery g = only(DiscPanel.KIND);
            DiscPanel d = (DiscPanel)((ModuleView)g.shown()).module();
            float was = d.angleForTest();
            idle(1000);
            assertTrue("it turns", d.angleForTest() > was + 10);
            shot(g, "disc-" + lang);
            new PanelTesting(g).tap(new float[] { 60, 900 });
            assertFalse("beside the disc", game.open);
            new PanelTesting(g).tap(new float[] { 620, 200 });
            assertTrue("paused", game.open);
            float at = d.angleForTest();
            idle(2000);
            assertEquals("a paused game's disc stands still", at, d.angleForTest(), 0.01f);
            TestSupport.screenshot(g, "gallery-disc-paused-" + lang);
            new PanelTesting(g).tap(new float[] { 620, 200 });
            assertFalse("it goes on", game.open);
        }
    }

    @Test
    public void pad() throws Exception {
        for (String lang : new String[] { "en", "fr" }) {
            TestSupport.device(lang + "-w1240dp-h1080dp-land-mdpi");
            game.pad.clear();
            Gallery g = only(PadPanel.KIND);
            PadPanel p = (PadPanel)((ModuleView)g.shown()).module();
            assertEquals(app.getString(R.string.PAD_NOTHING), p.words(game.pad.held()));
            idle(1000);
            assertFalse("nothing pressed, nothing drawn", p.step(false));
            game.pad.key(new android.view.KeyEvent(android.view.KeyEvent.ACTION_DOWN, android.view.KeyEvent.KEYCODE_BUTTON_A));
            game.pad.lx = 0.7f;
            game.pad.ly = -0.7f;
            game.pad.rt = 0.77f;
            assertEquals(app.getString(R.string.PAD_AND, "A", app.getString(R.string.PAD_R2)), p.words(game.pad.held()));
            shot(g, "pad-" + lang);
            game.pad.key(new android.view.KeyEvent(android.view.KeyEvent.ACTION_UP, android.view.KeyEvent.KEYCODE_BUTTON_A));
            assertEquals(PadWatch.R2, game.pad.held());
        }
    }

    @Test
    public void filters() throws Exception {
        for (String lang : new String[] { "en", "fr" }) {
            TestSupport.device(lang + "-w1240dp-h1080dp-land-mdpi");
            game.filter = "none";
            game.frames = 0;
            Gallery g = only(FiltersPanel.KIND);
            FiltersPanel p = (FiltersPanel)((ModuleView)g.shown()).module();
            idle(1000);
            new PanelTesting(g).tap(new float[] { 300, 800 });
            assertEquals("neon", game.filter);
            shot(g, "filters-" + lang);
            assertEquals("one frame, not one a second", 1, game.frames);
            swipe(g, 500, 900, 300);
            assertEquals(1, p.page());
            assertEquals("a swipe chooses nothing", "neon", game.filter);
            shot(g, "filters-more-" + lang);
            swipe(g, 500, 900, 300);
            assertEquals(2, p.page());
            new PanelTesting(g).tap(new float[] { 900, 800 });
            assertEquals("no filter there", "neon", game.filter);
            swipe(g, 500, 900, 300);
            new PanelTesting(g).tap(new float[] { 300, 300 });
            assertEquals("none", game.filter);
        }
    }

    /** The three of the drawing: right after Normal, and the colours the shader makes (tests/fb_present_sdl). */
    @Test
    public void theColourFilters() {
        assertArrayEquals(new String[] { "none", "film", "neon", "pocket" }, java.util.Arrays.copyOf(FilterPictures.of(Console.XBOX), 4));
        int[][] want = { { 161, 161, 161 }, { 255, 118, 211 }, { 157, 202, 125 } };
        for (int i = 0; i < 3; i++) {
            float[] c = { 1, 122 / 255f, 77 / 255f };
            FilterPictures.colours(c, FilterPictures.matrix(FilterPictures.ALL[1 + i]));
            for (int k = 0; k < 3; k++)
                assertEquals(want[i][k], c[k] * 255, 1);
        }
    }

    /** The Xbox's presenter draws no pixel grid: the panel must not offer one. */
    @Test
    public void anXboxGameHasNoLcdGrid() {
        assertFalse(java.util.Arrays.asList(FilterPictures.of(Console.XBOX)).contains("lcd"));
        assertFalse(java.util.Arrays.asList(FilterPictures.of(null)).contains("lcd"));
        assertArrayEquals(FilterPictures.ALL, FilterPictures.of(Console.GBA));
        game.console = Console.XBOX;
        game.filter = "none";
        Gallery g = only(FiltersPanel.KIND);
        idle(1000);
        swipe(g, 500, 900, 300);
        idle(1000);
        new PanelTesting(g).tap(new float[] { 300, 800 });
        assertEquals("what comes after takes its place", "sharp", game.filter);
    }

    /** Each filter on its own, large, for the list; and every one of the settings' is there. */
    @Test
    public void everyFilterHasItsPicture() throws Exception {
        List<String> names = new ArrayList<>();
        for (RecompConfig.Choice c : GameMenu.shaderOption().choices)
            names.add(c == GameMenu.shaderOption().choices[0] ? "none" : GameMenu.firstValue(c));
        assertEquals(new java.util.HashSet<>(names), new java.util.HashSet<>(java.util.Arrays.asList(FilterPictures.ALL)));
        android.graphics.Bitmap f = GamePageTest.scene(640, 480, 250);
        int[] px = new int[640 * 480];
        f.getPixels(px, 0, 640, 0, 0, 640, 480);
        FilterPictures p = new FilterPictures(px, 640, 480, 1080);
        int[] plain = p.middle("none", 545, 390);
        for (String n : FilterPictures.ALL) {
            int[] o = p.middle(n, 545, 390);
            assertEquals(n, n.equals("none"), java.util.Arrays.equals(plain, o));
        }
    }

    @Test
    public void ambienceIsLegibleOnAnyPicture() {
        for (int colour : new int[] { 0xFFFFFFFF, 0xFFFFFF00, 0xFF00FFFF, 0xFFFF00FF, 0xFF000000 }) {
            game.frame = android.graphics.Bitmap.createBitmap(320, 180, android.graphics.Bitmap.Config.ARGB_8888);
            game.frame.eraseColor(colour);
            Gallery g = only(AmbiencePanel.KIND);
            idle(9000);
            android.graphics.Bitmap b = android.graphics.Bitmap.createBitmap(1240, 1080, android.graphics.Bitmap.Config.ARGB_8888);
            g.draw(new Canvas(b));
            for (int x = 360; x <= 880; x += 20)
                for (int y : new int[] { 440, 590, 660 }) {   // above, between and under the words
                    double k = GamePalette.contrast(Theme.ON_ART, b.getPixel(x, y));
                    assertTrue(GamePalette.hex(colour) + " " + x + "," + y + " " + k, k >= 4.5);
                }
        }
    }

    @Test
    public void ambienceSaysWhatIsLeft() {
        AmbiencePanel p = new AmbiencePanel(app, game);
        assertEquals("the device does not say", 0, p.minutesLeft(0, 500_000));
        assertEquals(0, p.minutesLeft(3_000_000, Integer.MIN_VALUE));
        assertEquals("milliamps, not microamps", 0, p.minutesLeft(3_000_000, -1200));
        assertEquals(130, p.minutesLeft(2_600_000, -1_200_000));
        assertEquals("one hungry second changes little", 120, p.minutesLeft(2_600_000, -2_000_000));
    }

    /** A picture blue on the left and orange on the right. */
    private static android.graphics.Bitmap sunset() {
        android.graphics.Bitmap b = android.graphics.Bitmap.createBitmap(1920, 1080, android.graphics.Bitmap.Config.ARGB_8888);
        android.graphics.Paint p = new android.graphics.Paint();
        p.setShader(new android.graphics.LinearGradient(0, 0, 1920, 0, new int[] { 0xFF5A3F9A, 0xFF1F5A54, 0xFFD9626B, 0xFFFFB36A }, null,
                                                       android.graphics.Shader.TileMode.CLAMP));
        new Canvas(b).drawPaint(p);
        return b;
    }

    @Test
    public void withoutPanelsNothingChanges() {
        PanelChoice.save(app, Collections.emptyList());
        Gallery g = show();
        swipe(g, 60, 1000, 300);
        assertEquals(0, g.page());
        assertFalse(g.dotsForTest());
        assertTrue(made.isEmpty());
    }
}
