package fr.adserver.xrecomp;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertSame;
import static org.junit.Assert.assertTrue;
import static org.robolectric.Shadows.shadowOf;

import java.io.File;
import android.graphics.Bitmap;
import android.app.Activity;
import android.app.Application;
import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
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

    /** Circles a part on the picture there is to circle on: 1140 x 641 at 50, 184. */
    private static void circle(PanelTesting t, float l, float top, float r, float b) {
        idle(100);
        t.press(1, new float[] { (l + r) / 2, top });
        for (float[] at : new float[][] { { l, (top + b) / 2 }, { (l + r) / 2, b }, { r, (top + b) / 2 }, { (l + r) / 2, top } })
            t.move(1, at);
        t.lift(1);
        idle(100);
    }

    @Test
    public void parts() throws Exception {
        for (String lang : new String[] { "en", "fr" }) {
            TestSupport.device(lang + "-w1240dp-h1080dp-land-mdpi");
            game.key = "5852000" + lang;
            Gallery g = only(PartsPanel.KIND);
            PartsPanel p = (PartsPanel)((ModuleView)g.shown()).module();
            PanelTesting t = new PanelTesting(g);
            game.copies = 0;
            idle(2000);
            assertEquals("nothing is copied before a part is chosen", 0, game.copies);
            shot(g, "parts-none-" + lang);
            t.tap(new float[] { 620, 400 });
            assertTrue(p.choosing());
            idle(100);
            t.press(1, new float[] { 300, 200 });
            for (float[] at : new float[][] { { 100, 250 }, { 120, 420 }, { 420, 430 }, { 430, 230 } })
                t.move(1, at);
            assertTrue("not before the finger is lifted", p.zones().isEmpty());
            shot(g, "parts-choose-" + lang);
            t.lift(1);
            assertFalse(p.choosing());
            android.graphics.RectF z = p.zones().get(0).at;
            assertEquals((100 - 50) / 1140f, z.left, 0.01f);
            assertEquals((430 - 50) / 1140f, z.right, 0.01f);
            assertEquals((430 - 184) / 641f, z.bottom, 0.01f);
            game.copies = 0;
            idle(1000);
            assertTrue("thirty a second: " + game.copies, game.copies >= 25 && game.copies <= 31);
            t.tap(new float[] { 985, 400 });
            circle(t, 500, 300, 800, 500);
            shot(g, "parts-" + lang);
            t.tap(new float[] { 400, 400 });
            shot(g, "parts-buttons-" + lang);
            t.tap(new float[] { 400, 400 });
            t.tap(new float[] { 985, 600 });
            circle(t, 700, 300, 800, 500);
            shot(g, "parts-three-" + lang);
            t.tap(new float[] { 600, 900 });
            circle(t, 200, 600, 1000, 800);
            assertEquals(4, p.zones().size());
            shot(g, "parts-four-" + lang);
            g.budgetForTest().second(60, true, android.os.PowerManager.THERMAL_STATUS_MODERATE, false);
            idle(1100);
            game.copies = 0;
            idle(1000);
            assertTrue("fifteen of each in the simple one: " + game.copies, game.copies >= 4 * 12 && game.copies <= 4 * 16);
            game.open = true;
            idle(1100);
            game.copies = 0;
            idle(1000);
            assertEquals("none while paused", 0, game.copies);
            game.open = false;
            host.removeView(g);
            idle(1100);
            assertEquals("none once gone", 0, game.copies);
        }
    }

    /** Without a part it dims like the others; with one, chosen since it was opened, it is part of the game. */
    @Test
    public void partsDoNotDim() throws Exception {
        Gallery g = only(PartsPanel.KIND);
        PanelView v = (PanelView)g.shown();
        PanelTesting t = new PanelTesting(g);
        idle(60_000);
        assertTrue(v.isDimmed());
        t.tap(new float[] { 620, 400 });   // wakes it only
        t.tap(new float[] { 620, 400 });
        idle(100);
        circle(t, 100, 250, 430, 430);
        assertEquals(1, ((PartsPanel)((ModuleView)v).module()).zones().size());
        idle(60_000);
        assertFalse(v.isDimmed());
        game.copies = 0;
        idle(1000);
        assertTrue("still live: " + game.copies, game.copies >= 25);
    }

    /** A small part has few pixels: no more are copied, it is made large when drawn. A large one stops at the budget. */
    @Test
    public void partsAreCopiedAtTheirOwnSize() {
        game.key = "58520177";
        float shape = game.shape();
        for (float[] z : new float[][] { { 0.15f, 0.2f }, { 0.9f, 0.9f } }) {
            List<PanelZones.Zone> one = new ArrayList<>();
            one.add(new PanelZones.Zone(new android.graphics.RectF(0.05f, 0.05f, 0.05f + z[0], 0.05f + z[1]), PanelZones.SEEN));
            PanelZones.save(app, game.key, shape, one);
            Gallery g = only(PartsPanel.KIND);
            idle(200);
            float own = z[0] * game.frame.getWidth() * z[1] * game.frame.getHeight();
            assertTrue(game.copied + " of " + own, game.copied <= own * 1.02f && game.copied <= 480_000 * 1.02f);
            assertTrue("not less either: " + game.copied, game.copied >= Math.min(own, 200_000) * 0.95f);
            host.removeView(g);
        }
    }

    /** Kept for this game and this shape of picture; a slip of the finger is no part; removed, it is forgotten. */
    @Test
    public void partsAreKeptPerGame() {
        Gallery g = only(PartsPanel.KIND);
        PartsPanel p = (PartsPanel)((ModuleView)g.shown()).module();
        PanelTesting t = new PanelTesting(g);
        t.tap(new float[] { 620, 400 });
        idle(100);
        t.press(1, new float[] { 500, 500 });
        t.move(1, new float[] { 505, 505 });
        t.lift(1);
        assertTrue("still asking", p.choosing() && p.zones().isEmpty());
        circle(t, 500, 500, 900, 700);
        android.graphics.RectF z = p.zones().get(0).at;
        assertEquals(z.left, new PartsPanel(app, game).zones().get(0).at.left, 0.001f);
        game.key = "58520002";
        assertTrue("another game", new PartsPanel(app, game).zones().isEmpty());
        game.key = "58520001";
        android.graphics.Bitmap wide = game.frame;
        game.frame = GamePageTest.scene(1080, 1920, 250);
        assertTrue("the device upright", new PartsPanel(app, game).zones().isEmpty());
        game.frame = wide;
        t.tap(new float[] { 400, 400 });
        assertEquals(0, p.chosen());
        t.tap(new float[] { 720, 900 });
        assertTrue("another one", p.choosing());
        t.tap(new float[] { 1040, 960 });
        assertFalse(p.choosing());
        assertSame("closed: the part stays", z, p.zones().get(0).at);
        t.tap(new float[] { 400, 400 });
        t.tap(new float[] { 1040, 900 });
        assertTrue(p.zones().isEmpty());
        assertTrue(new PartsPanel(app, game).zones().isEmpty());
    }

    /** One part dragged onto another takes its place, for good; dropped elsewhere it goes back. */
    @Test
    public void partsMove() throws Exception {
        Gallery g = only(PartsPanel.KIND);
        PartsPanel p = (PartsPanel)((ModuleView)g.shown()).module();
        PanelTesting t = new PanelTesting(g);
        t.tap(new float[] { 620, 400 });
        circle(t, 100, 200, 300, 400);
        t.tap(new float[] { 985, 400 });
        circle(t, 700, 500, 900, 700);
        PanelZones.Zone first = p.zones().get(0), second = p.zones().get(1);
        t.press(1, new float[] { 985, 200 });
        t.move(1, new float[] { 900, 220 });
        t.move(1, new float[] { 500, 400 });
        shot(g, "parts-move");
        t.lift(1);
        assertSame(second, p.zones().get(0));
        assertSame(first, p.zones().get(1));
        assertEquals("a drag chooses nothing", -1, p.chosen());
        assertEquals(second.at.left, new PartsPanel(app, game).zones().get(0).at.left, 0.001f);
        t.press(1, new float[] { 400, 400 });
        t.move(1, new float[] { 600, 950 });
        t.lift(1);
        assertSame(second, p.zones().get(0));
        t.press(1, new float[] { 400, 400 });
        t.move(1, new float[] { 900, 200 });
        t.cancel();
        assertSame("taken back", second, p.zones().get(0));
    }

    /** Above: shown, blurred, covered, and back; only while the panel is there, or the part would be nowhere. */
    @Test
    public void partsAreHiddenAbove() {
        Gallery g = only(PartsPanel.KIND);
        PartsPanel p = (PartsPanel)((ModuleView)g.shown()).module();
        PanelTesting t = new PanelTesting(g);
        t.tap(new float[] { 620, 400 });
        circle(t, 100, 200, 300, 400);
        idle(600);   // its first copy, what the blur is made of
        assertTrue(game.covers.isEmpty());
        t.tap(new float[] { 400, 400 });
        t.tap(new float[] { 300, 900 });
        assertEquals(1, game.covers.size());
        assertTrue("a few pixels", game.covers.get(0).blur.getWidth() <= 10);
        assertSame(p.zones().get(0).at, game.covers.get(0).at);
        t.tap(new float[] { 300, 900 });
        assertNull(game.covers.get(0).blur);
        assertEquals("kept", PanelZones.COVERED, new PartsPanel(app, game).zones().get(0).above);
        g.go(0);
        idle(100);
        assertTrue("the tools: the part is seen again", game.covers.isEmpty());
        g.go(1);
        idle(1100);
        assertEquals(1, game.covers.size());
        game.open = true;
        idle(1100);
        assertTrue("paused", game.covers.isEmpty());
        game.open = false;
        idle(1100);
        assertEquals(1, game.covers.size());
        host.removeView(g);
        assertTrue("the panel is gone", game.covers.isEmpty());
    }

    /** What covers is where the part is, whatever the size, and nothing else is touched. */
    @Test
    public void theCoverIsOnThePart() {
        CoverView v = new CoverView(app);
        v.layout(0, 0, 400, 200);
        android.graphics.Bitmap red = android.graphics.Bitmap.createBitmap(10, 6, android.graphics.Bitmap.Config.ARGB_8888);
        red.eraseColor(0xFFFF0000);
        v.show(java.util.Arrays.asList(new CoverView.Cover(new android.graphics.RectF(0, 0, 0.25f, 0.5f), null),
                                       new CoverView.Cover(new android.graphics.RectF(0.5f, 0.5f, 1, 1), red)));
        android.graphics.Bitmap b = android.graphics.Bitmap.createBitmap(400, 200, android.graphics.Bitmap.Config.ARGB_8888);
        v.draw(new Canvas(b));
        assertEquals(0xFF101513, b.getPixel(50, 50));
        assertEquals(0xFFFF0000, b.getPixel(300, 150));
        assertEquals(0, b.getPixel(150, 50));
        assertEquals(0, b.getPixel(150, 150));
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

    // ---- Touch surface -----------------------------------------------------------------------------------------------

    @Test
    public void surface() throws Exception {
        for (String lang : new String[] { "en", "fr" }) {
            TestSupport.device(lang + "-w1240dp-h1080dp-land-mdpi");
            Gallery g = only(SurfacePanel.KIND);
            PanelTesting t = new PanelTesting(g);
            shot(g, "surface-" + lang);
            t.press(1, new float[] { 300, 500 });
            for (int i = 1; i <= 12; i++) {
                t.move(1, new float[] { 300 + 30 * i, 500 - 15 * i });
                idle(16);
            }
            assertTrue("to the right: " + game.touch, game.touch.rx > 15000);
            assertTrue("and up: " + game.touch, game.touch.ry > 5000);
            t.press(2, new float[] { 180, 870 });   // Black, with another finger
            assertEquals(1 << TouchPad.AN_BLACK, game.touch.analogMask);
            assertTrue("still looking", game.touch.rx > 0);
            shot(g, "surface-held-" + lang);
            idle(300);
            assertEquals("a finger that stops lets the stick go", 0, game.touch.rx);
            assertEquals(1 << TouchPad.AN_BLACK, game.touch.analogMask);
            t.lift(2);
            t.lift(1);
            assertEquals(new TouchPad.State(), game.touch);
            t.tap(new float[] { 1125, 625 });
            t.tap(new float[] { 830, 410 });
            assertEquals(Aim.SPEED + ("en".equals(lang) ? 1 : 2), SurfacePanel.speed(app));   // kept
            shot(g, "surface-speed-" + lang);
            host.removeView(g);
        }
    }

    /** Whatever ends it, nothing stays pressed; the first touch of a dimmed one plays; no work without a finger. */
    @Test
    public void theSurfaceLetsGo() {
        Gallery g = only(SurfacePanel.KIND);
        PanelTesting t = new PanelTesting(g);
        TouchPad.State none = new TouchPad.State();
        float[] white = { 470, 870 };
        t.press(1, white);
        assertEquals(1 << TouchPad.AN_WHITE, game.touch.analogMask);
        g.releaseAll();
        assertEquals("the menu opens", none, game.touch);
        t.lift(1);
        t.press(1, white);
        t.cancel();
        assertEquals("taken back", none, game.touch);
        idle(70_000);
        assertTrue(((PanelView)g.shown()).isDimmed());
        t.press(1, white);
        assertEquals("dimmed", 1 << TouchPad.AN_WHITE, game.touch.analogMask);
        game.open = true;
        idle(1100);
        assertEquals("paused", none, game.touch);
        game.open = false;
        t.lift(1);
        idle(1100);
        t.press(1, white);
        g.go(0);
        assertEquals("another page", none, game.touch);
    }

    /** A game without a second stick keeps the buttons; every console has four of its own. */
    @Test
    public void theSurfaceOfEachConsole() throws Exception {
        for (TouchPad.Layout l : TouchPad.Layout.values()) {
            game.layout = l;
            Gallery g = only(SurfacePanel.KIND);
            PanelTesting t = new PanelTesting(g);
            t.press(1, new float[] { 300, 400 });
            t.move(1, new float[] { 500, 400 });
            idle(16);
            assertEquals(l.name(), l != TouchPad.Layout.GBA && l != TouchPad.Layout.PS1, game.touch.rx > 0);
            t.lift(1);
            for (int i = 0; i < SurfacePanel.PLACES; i++) {
                t.press(1, new float[] { 185 + 290 * i, 870 });
                assertFalse(l + " " + i, game.touch.equals(new TouchPad.State()));
                t.lift(1);
            }
            assertEquals(new TouchPad.State(), game.touch);
            if (l == TouchPad.Layout.GBA)
                shot(g, "surface-gba");
            host.removeView(g);
        }
    }

    /** Chosen for this game; one already there changes places with the other; a bad file is the console's four. */
    @Test
    public void theSurfacesButtons() throws Exception {
        game.key = "58520042";
        Gallery g = only(SurfacePanel.KIND);
        PanelTesting t = new PanelTesting(g);
        float[] gear = { 1125, 625 }, first = { 185, 870 }, a = { 210, 170 }, white = { 210, 370 };
        t.tap(gear);
        t.tap(first);
        assertEquals("not pressed while choosing", new TouchPad.State(), game.touch);
        shot(g, "surface-choose-en");
        t.tap(a);
        t.press(1, first);
        assertEquals("still in the settings", new TouchPad.State(), game.touch);
        t.move(1, new float[] { 600, 200 });
        t.lift(1);
        t.tap(first);
        t.tap(white);   // it was second
        t.tap(gear);
        assertArrayEquals(new int[] { TouchPad.WHITE, TouchPad.A, TouchPad.L3, TouchPad.R3 },
                          SurfacePanel.buttons(app, game.key, new TouchPad()));
        t.press(1, first);
        assertEquals(1 << TouchPad.AN_WHITE, game.touch.analogMask);
        t.lift(1);
        int[] own = SurfacePanel.defaults(TouchPad.Layout.XBOX);
        assertArrayEquals("another game", own, SurfacePanel.buttons(app, "58520043", new TouchPad()));
        for (String bad : new String[] { "8,8,14,15", "8,9", "x,9,14,15", "1,9,14,15", "8,9,14,99" }) {
            GameStore.writeSmall(app, SurfacePanel.BUTTONS_FILE + "58520043", bad);
            assertArrayEquals(bad, own, SurfacePanel.buttons(app, "58520043", new TouchPad()));
        }
        host.removeView(g);
        game.key = "ps1-0042";
        game.layout = TouchPad.Layout.PS1_ANALOG;
        g = only(SurfacePanel.KIND);
        t = new PanelTesting(g);
        t.tap(gear);
        t.tap(first);
        shot(g, "surface-choose-ps1");
        host.removeView(g);
        game.key = "n64-0042";
        game.layout = TouchPad.Layout.N64;
        GameStore.writeSmall(app, SurfacePanel.BUTTONS_FILE + game.key, "21,23,4,5");
        g = only(SurfacePanel.KIND);
        t = new PanelTesting(g);
        t.press(1, first);
        assertEquals("a C button is the stick pushed", 32767, game.touch.ry);
        t.lift(1);
        assertEquals(0, game.touch.ry);
    }

    /** The top edge still changes the panel; lower, a slide is the game's. */
    @Test
    public void theSurfaceKeepsItsSlides() {
        Gallery g = only(SurfacePanel.KIND);
        PanelTesting t = new PanelTesting(g);
        t.press(1, new float[] { 900, 100 });
        t.move(1, new float[] { 600, 100 });
        assertEquals(1, g.page());
        t.lift(1);
        t.press(1, new float[] { 900, 40 });
        t.move(1, new float[] { 700, 40 });
        t.move(1, new float[] { 600, 40 });
        t.lift(1);
        assertEquals(0, g.page());
    }

    /** With the real pad: one overlay, the stick pushed further wins, and it is off with the panel. */
    @Test
    public void theSurfaceInTheOverlay() {
        final String[] last = { "" };
        OverlayMixer m = new OverlayMixer(new OverlayMixer.Sink() {
            @Override
            public void pad(int buttons, int analogMask, int lt, int rt, int lx, int ly, int rx, int ry) {
                last[0] = buttons + " " + analogMask + " " + lt + " " + rt + " " + rx + " " + ry;
            }

            @Override
            public void off() {
                last[0] = "off";
            }
        });
        m.panel(TouchPad.XB_START, 0);
        TouchPad.State s = new TouchPad.State(), u = new TouchPad.State();
        s.buttons = TouchPad.XB_RTHUMB;
        s.lt = 255;
        s.rx = -20000;
        s.ry = 100;
        m.surface(s);
        assertEquals((TouchPad.XB_START | TouchPad.XB_RTHUMB) + " 0 255 0 -20000 100", last[0]);
        u.rx = 5000;
        u.ry = 5000;
        m.touch(u);
        assertTrue(last[0], last[0].endsWith("-20000 100"));
        m.touchOff();
        m.panelOff();
        assertEquals("off", last[0]);
        m.panel(0, 0);
        assertEquals("0 0 0 0 0 0", last[0]);
    }

    @Test
    public void aim() {
        Aim a = new Aim();
        assertFalse("nothing moved", a.step(16, 5));
        int before = 0;
        for (int speed : new int[] { 1, 5, 10 }) {
            a.release();
            for (int i = 0; i < 6; i++) {
                a.move(4, 0);
                a.step(16, speed);
            }
            assertTrue("faster at " + speed + ": " + a.x, a.x > before);
            assertEquals(0, a.y);
            before = a.x;
        }
        for (int i = 0; i < 6; i++) {
            a.move(500, 500);
            a.step(16, 10);
        }
        assertEquals("round, never past the edge", 32767, Math.hypot(a.x, a.y), 2);
        assertTrue("down is negative", a.y < 0);
        for (int i = 0; i < 12; i++)
            a.step(16, 10);
        assertTrue(a.still());
    }

    // ---- Souvenirs ---------------------------------------------------------------------------------------------------

    private static Bitmap plain(int color) {
        Bitmap b = Bitmap.createBitmap(64, 48, Bitmap.Config.ARGB_8888);
        b.eraseColor(color);
        return b;
    }

    private void waitForPictures() throws Exception {
        for (Thread t : Thread.getAllStackTraces().keySet())
            if (t.getName().equals("souvenirs"))
                t.join(5000);
        idle(20);
    }

    @Test
    public void souvenirs() throws Exception {
        for (String lang : new String[] { "en", "fr" }) {
            TestSupport.device(lang + "-w1240dp-h1080dp-land-mdpi");
            game.key = "5852010" + ("en".equals(lang) ? "0" : "1");
            Album a = new Album(app.getFilesDir(), game.key);
            game.open = true;   // paused: it does not take one at once
            Gallery g = only(SouvenirsPanel.KIND);
            shot(g, "souvenirs-none-" + lang);
            host.removeView(g);
            game.open = false;
            long now = System.currentTimeMillis();
            for (int i = 0; i < 6; i++)
                assertNotNull(a.add(GamePageTest.scene(640, 480, 40 * i), now - (6 - i) * 60_000L - (i < 2 ? 3 * 86_400_000L : 0)));
            g = only(SouvenirsPanel.KIND);
            PanelTesting t = new PanelTesting(g);
            waitForPictures();
            shot(g, "souvenirs-last-" + lang);
            t.press(1, new float[] { 400, 500 });
            t.move(1, new float[] { 800, 500 });
            t.lift(1);
            waitForPictures();
            shot(g, "souvenirs-" + lang);
            t.tap(new float[] { 900, 250 });
            shot(g, "souvenirs-one-" + lang);
            t.tap(new float[] { 330, 970 });
            assertEquals("deleted", 5, a.pictures().size());
            t.tap(new float[] { 620, 500 });
            waitForPictures();
            shot(g, "souvenirs-options-" + lang);
            t.tap(new float[] { 910, 970 });
            assertEquals("asked first", 5, a.pictures().size());
            shot(g, "souvenirs-sure-" + lang);
            t.tap(new float[] { 910, 970 });
            assertEquals(0, a.pictures().size());
            int frames = game.frames;
            idle(5000);
            assertEquals("not another one at once", frames, game.frames);
            host.removeView(g);
        }
    }

    /** One when it opens in a running game, then one every five minutes; dimmed too; none when off, paused or gone. */
    @Test
    public void souvenirsAreTaken() throws Exception {
        game.key = "58520102";
        Album a = new Album(app.getFilesDir(), game.key);
        Gallery g = only(SouvenirsPanel.KIND);
        SouvenirsPanel p = (SouvenirsPanel)((ModuleView)g.shown()).module();
        PanelTesting t = new PanelTesting(g);
        idle(2100);
        assertEquals(1, a.pictures().size());
        assertEquals(1, p.count());
        int frames = game.frames;
        idle(5000);
        assertEquals("not again so soon", frames, game.frames);
        File f = a.pictures().get(0);
        File old = new File(f.getParentFile(), (Album.when(f) - SouvenirsPanel.EVERY_MS) + ".jpg");
        assertTrue(f.renameTo(old));
        t.tap(new float[] { 620, 500 });
        t.tap(new float[] { 330, 970 });
        assertFalse(p.takes());
        assertEquals("off", GameStore.readSmall(app, SouvenirsPanel.TAKE_FILE));
        host.removeView(g);
        g = only(SouvenirsPanel.KIND);
        idle(3000);
        assertEquals("off, and kept", frames, game.frames);
        GameStore.writeSmall(app, SouvenirsPanel.TAKE_FILE, "on");
        host.removeView(g);
        game.open = true;
        g = only(SouvenirsPanel.KIND);
        idle(3000);
        assertEquals("paused", frames, game.frames);
        game.open = false;
        idle(2100);
        assertEquals(frames + 1, game.frames);
        g.go(0);
        for (File x : a.pictures())
            assertTrue(x.delete());
        idle(3000);
        assertEquals("gone", frames + 1, game.frames);
        g.go(1);
        ((PanelView)g.shown()).tickNow();
        idle(310_000);
        assertTrue(((PanelView)g.shown()).isDimmed());
        frames = game.frames;
        for (File x : a.pictures())
            assertTrue(x.delete());
        host.removeView(g);
    }

    @Test
    public void theAlbumsLimits() throws Exception {
        Album a = new Album(app.getFilesDir(), "58520103"), b = new Album(app.getFilesDir(), "58520104");
        for (int i = 1; i <= Album.EACH_GAME + 3; i++)
            a.add(plain(0xFF336699), i * 1000L);
        assertEquals(Album.EACH_GAME, a.pictures().size());
        assertEquals("the oldest went", 4000L, Album.when(a.pictures().get(0)));
        b.add(plain(0xFF336699), 500L);
        long each = a.pictures().get(0).length();
        a.trim(Album.EACH_GAME, 10 * each, Long.MAX_VALUE);
        assertEquals(10, a.pictures().size());
        assertEquals("another game's stay", 1, b.pictures().size());
        a.trim(Album.EACH_GAME, Long.MAX_VALUE, 5 * each);
        assertEquals("all games: the oldest of any", 0, b.pictures().size());
        assertEquals(5, a.pictures().size());
        a.clear();
        assertEquals(0, a.pictures().size());
        int[] black = Album.sign(plain(0xFF000000)), scene = Album.sign(GamePageTest.scene(640, 480, 250));
        assertFalse(Album.worth(black, null));
        assertTrue(Album.worth(scene, null));
        assertFalse("the same again", Album.worth(scene, scene));
        assertEquals(480, Album.small(Bitmap.createBitmap(1280, 960, Bitmap.Config.ARGB_8888)).getHeight());
    }

    // ---- Companion ---------------------------------------------------------------------------------------------------

    @Test
    public void companion() throws Exception {
        for (String lang : new String[] { "en", "fr" }) {
            TestSupport.device(lang + "-w1240dp-h1080dp-land-mdpi");
            Gallery g = only(PetPanel.KIND);
            PetPanel p = (PetPanel)((ModuleView)g.shown()).module();
            idle(300);
            assertEquals(PetPanel.Mood.CALM, p.mood());
            assertEquals(PetPanel.WATCH_MS, p.stepMs(false));
            shot(g, "companion-" + lang);
            game.rumble = 0.05f;
            idle(300);
            assertEquals("the hum of an engine", PetPanel.Mood.CALM, p.mood());
            game.rumble = 0.9f;
            idle(300);
            assertEquals(PetPanel.Mood.SHAKEN, p.mood());
            assertEquals("it jumps", PetPanel.JUMP_STEP_MS, p.stepMs(false));
            shot(g, "companion-shaken-" + lang);
            game.rumble = 0;
            idle(700);
            assertEquals("down again, still surprised", PetPanel.Mood.SHAKEN, p.mood());
            assertEquals(PetPanel.WATCH_MS, p.stepMs(false));
            idle(1000);
            assertEquals(PetPanel.Mood.CALM, p.mood());
            game.open = true;
            idle(1100);
            assertEquals(PetPanel.Mood.ASLEEP, p.mood());
            shot(g, "companion-asleep-" + lang);
            game.open = false;
            idle(1100);
            assertEquals(PetPanel.Mood.CALM, p.mood());
            PanelTesting t = new PanelTesting(g);
            t.tap(new float[] { 100, 950 });
            idle(50);
            assertEquals("beside it", 1, g.page());
            t.tap(new float[] { 620, 600 });
            idle(50);
            assertEquals("its actions are the tools", 0, g.page());
            host.removeView(g);
        }
    }

    /** Nothing happens: it draws nothing but a blink now and then, and never jumps in the simple one. */
    @Test
    public void theCompanionIsStill() {
        PetPanel p = new PetPanel(app, game);
        PanelView.clock.now();
        p.step(false);
        int drawn = 0;
        for (int i = 0; i < 100; i++) {
            idle(100);
            if (p.step(false))
                drawn++;
        }
        assertTrue("ten seconds: " + drawn, drawn <= 4);
        game.rumble = 1;
        p.step(true);
        assertEquals(PetPanel.Mood.SHAKEN, p.mood());
        assertEquals(PetPanel.SIMPLE_MS, p.stepMs(true));
        game.rumble = 0;
    }

    // ---- Reflection --------------------------------------------------------------------------------------------------

    private static Bitmap drawn(Gallery g) {
        Bitmap b = Bitmap.createBitmap(1240, 1080, Bitmap.Config.ARGB_8888);
        g.draw(new Canvas(b));
        return b;
    }

    @Test
    public void reflection() throws Exception {
        game.frame = Bitmap.createBitmap(1920, 1080, Bitmap.Config.ARGB_8888);   // red above, green below
        game.frame.eraseColor(0xFF00FF00);
        Paint red = new Paint();
        red.setColor(0xFFFF0000);
        new Canvas(game.frame).drawRect(0, 0, 1920, 540, red);
        game.copies = 0;
        Gallery g = only(ReflectionPanel.KIND);
        idle(3100);
        assertTrue("twenty copies a second: " + game.copies, game.copies >= 50 && game.copies <= 65);
        Bitmap b = drawn(g);
        int up = b.getPixel(620, 250), low = b.getPixel(620, 800);
        assertTrue("the picture's foot is at the shore", android.graphics.Color.green(up) > 4 * android.graphics.Color.red(up) + 20);
        assertTrue("upside down", android.graphics.Color.red(low) > 4 * android.graphics.Color.green(low));
        assertTrue("darker far away", android.graphics.Color.red(low) < android.graphics.Color.green(up));
        game.frame = GamePageTest.scene(1920, 1080, 250);
        idle(200);
        shot(g, "reflection");

        ReflectionPanel p = (ReflectionPanel)((ModuleView)g.shown()).module();
        PanelTesting t = new PanelTesting(g);
        assertEquals(0, p.ringsForTest());
        t.press(1, new float[] { 500, 640 });
        t.move(1, new float[] { 530, 640 });
        assertEquals("too close to the first", 1, p.ringsForTest());
        t.move(1, new float[] { 800, 640 });
        assertEquals(2, p.ringsForTest());
        t.press(2, new float[] { 200, 900 });
        assertEquals("one finger at a time", 2, p.ringsForTest());
        t.lift(2);
        t.lift(1);
        idle(700);
        TestSupport.screenshot(g, "gallery-reflection-finger");
        idle(2500);
        assertEquals("gone", 0, p.ringsForTest());
        assertFalse("no menu, no other page", game.open);
        assertEquals(1, g.page());

        game.open = true;
        idle(1100);
        int copies = game.copies;
        idle(3000);
        assertEquals("paused: nothing is copied", copies, game.copies);
        game.open = false;
        idle(1100);
        assertTrue(game.copies > copies);
        g.go(0);
        copies = game.copies;
        idle(2000);
        assertEquals("hidden: nothing", copies, game.copies);
        host.removeView(g);
    }

    /** Not in a released version until it was tried on a device; a test build has it. */
    @Test
    public void theReflectionIsInTestBuildsOnly() {
        PanelChoice.all = were;
        List<PanelModule.Kind> released = PanelChoice.offered("0.19.13+46ec8174"), test = PanelChoice.offered("46ec8174");
        assertFalse(released.contains(ReflectionPanel.KIND));
        assertEquals("only that one is left out", were.size() - 1, released.size());
        assertEquals(were, test);
        PanelChoice.save(app, java.util.Arrays.asList(ReflectionPanel.KIND, PartsPanel.KIND));
        assertEquals("this build is a test one", 2, PanelChoice.chosen(app).size());
        android.content.Context c = new android.content.ContextWrapper(app) {
            @Override
            public android.content.res.Resources getResources() {
                android.content.res.Resources r = app.getResources();
                return new android.content.res.Resources(r.getAssets(), r.getDisplayMetrics(), r.getConfiguration()) {
                    @Override
                    public CharSequence getText(int id) {
                        return id == R.string.xba_version ? "0.19.13+46ec8174" : super.getText(id);
                    }

                    @Override
                    public String getString(int id) {
                        return getText(id).toString();
                    }
                };
            }
        };
        assertEquals("kept from a test build, not shown", java.util.Collections.singletonList(PartsPanel.KIND), PanelChoice.chosen(c));
    }

    /** The simple one: ten a second, the water stands still, a finger draws nothing. Any shape of screen above. */
    @Test
    public void theSimpleReflection() {
        for (int[] size : new int[][] { { 1920, 1080 }, { 1280, 960 }, { 1080, 1240 } }) {
            game.frame = GamePageTest.scene(size[0], size[1], 250);
            Gallery g = only(ReflectionPanel.KIND);
            ReflectionPanel p = (ReflectionPanel)((ModuleView)g.shown()).module();
            assertEquals(ReflectionPanel.SIMPLE_MS, p.stepMs(true));
            p.step(true);
            idle(20);
            Bitmap a = Bitmap.createBitmap(620, 540, Bitmap.Config.ARGB_8888), b = a.copy(Bitmap.Config.ARGB_8888, true);
            p.draw((PanelView)g.shown(), new Canvas(a), true, false);
            PanelView.clock.now();
            p.step(true);
            p.touch(1, 300, 300, true);
            p.draw((PanelView)g.shown(), new Canvas(b), true, false);
            assertTrue("still", a.sameAs(b));
            host.removeView(g);
        }
    }
}
