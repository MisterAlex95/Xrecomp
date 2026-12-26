package fr.adserver.xrecomp;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.robolectric.Shadows.shadowOf;

import android.app.Activity;
import android.app.Application;
import android.graphics.Bitmap;
import android.os.Looper;
import android.view.KeyEvent;
import android.view.View;
import android.widget.FrameLayout;

import java.io.File;
import java.io.FileOutputStream;
import java.time.Duration;
import java.util.ArrayList;
import java.util.List;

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
import org.robolectric.shadows.ShadowDisplayManager;
import org.robolectric.shadows.ShadowEnvironment;

/** The second screen with the new interface: what it shows for each screen above, what a touch does, both looks. */
@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34, qualifiers = "w1920dp-h1080dp-land-mdpi")
@GraphicsMode(GraphicsMode.Mode.NATIVE)
public class SecondScreenTest {
    @Rule
    public final TestSupport.StockTheme stockTheme = new TestSupport.StockTheme();
    @Rule
    public TemporaryFolder tmp = new TemporaryFolder();

    private static final String[] TIDS = { "58420001", "58420002", "58420003" };
    private static final String[] NAMES = { "Balise Boréale", "Night Drive", "Sample Quest" };
    private Application app;
    private int display;

    @Before
    public void setUp() throws Exception {
        ShadowEnvironment.addExternalDir("sdcard");
        ShadowEnvironment.setExternalStorageState("mounted");
        app = RuntimeEnvironment.getApplication();
        shadowOf(app.getSystemService(android.os.BatteryManager.class))
            .setIntProperty(android.os.BatteryManager.BATTERY_PROPERTY_CAPACITY, 78);
        shadowOf(app).grantPermissions(android.Manifest.permission.MANAGE_EXTERNAL_STORAGE);
        org.robolectric.shadows.ShadowInstrumentation.getInstrumentation().setInTouchMode(false);
        Toolchain.assetsOverride = TestSupport.toolAssets(tmp.newFolder("assets"), "1");
        Toolchain.nativeDirOverride = TestSupport.fakeNativeDir(tmp.newFolder("native")).getAbsolutePath();
        File root = tmp.newFolder("xbox"), files = app.getFilesDir();
        Library.Games g = new Library.Games();
        for (int i = 0; i < NAMES.length; i++) {
            File d = new File(root, NAMES[i]);
            TestSupport.write(new File(d, "default.xbe"),
                              TestSupport.xbe(0x58420001 + i, NAMES[i], XbeInfo.REGION_WORLD, 0, 0x100));
            Library.Record r = new Library.Record();
            r.titleId = TIDS[i];
            r.title = NAMES[i];
            r.dataDir = d.getAbsolutePath();
            r.dataKind = Library.KIND_IN_PLACE;
            r.source = LibraryIndex.fileLoc(d);
            r.lastPlayed = System.currentTimeMillis() - (i + 1) * 3_600_000L;
            r.playMs = 7_000_000L;
            g.put(r);
            File f = TitleArt.cacheFile(files, TIDS[i]);
            f.getParentFile().mkdirs();
            try (FileOutputStream o = new FileOutputStream(f)) {
                GamePageTest.scene(256, 340, 210 + i * 90).compress(Bitmap.CompressFormat.PNG, 100, o);
            }
        }
        Library.write(Library.gamesFile(files), g);
        TestSupport.writePack(files, TIDS[0], 64);
        Library.setFolder(app, "content://com.android.externalstorage.documents/tree/primary%3Axbox",
                          root.getAbsolutePath());
    }

    @After
    public void tearDown() {
        Toolchain.assetsOverride = null;
        Toolchain.nativeDirOverride = null;
        TestSupport.device("en-w1920dp-h1080dp-land-mdpi");
    }

    private static void idle(long ms) {
        shadowOf(Looper.getMainLooper()).idleFor(Duration.ofMillis(ms));
    }

    private void bottom() {
        display = ShadowDisplayManager.addDisplay((app.getResources().getConfiguration().getLocales().get(0).getLanguage()) + "-w1240dp-h1080dp-mdpi");
        idle(50);
    }

    private LauncherActivity launch() throws Exception {
        LauncherActivity a = Robolectric.buildActivity(LauncherActivity.class).setup().get();
        idle(300);
        Thread t = a.scannerForTest();
        if (t != null)
            t.join(20_000);
        idle(400);
        if (a.screenForTest() != LauncherActivity.Screen.LIBRARY)
            a.goForTest(LauncherActivity.Screen.LIBRARY);
        idle(300);
        a.forceFocusForTest();
        idle(300);
        return a;
    }

    private static void key(LauncherActivity a, int code) {
        a.dispatchKeyEvent(new KeyEvent(KeyEvent.ACTION_DOWN, code));
        a.dispatchKeyEvent(new KeyEvent(KeyEvent.ACTION_UP, code));
        idle(400);
    }

    private void go(LauncherActivity a, LauncherActivity.Screen s) {
        a.goForTest(s);
        idle(300);
        a.forceFocusForTest();
        idle(300);
    }

    private static View panel(LauncherActivity a) {
        View v = a.companionForTest().screen().content();
        PanelTesting.layout(v);
        return v;
    }

    private static void shot(View v, String name) throws Exception {
        PanelTesting.layout(v);
        assertTrue(TestSupport.screenshot(v, "second-" + name).length() > 0);
    }

    private static PanelView.Button named(PanelView p, String label) {
        for (PanelView.Button b : p.buttons)
            if (label.equals(b.label))
                return b;
        throw new AssertionError(label + " is not on the panel");
    }

    private void touch(PanelView p, String label) {
        new PanelTesting(p).tap(PanelTesting.centre(named(p, label)));
        idle(500);
    }

    private void status(String tid, String state, int step, String code) throws Exception {
        PrepareProtocol.Status s = new PrepareProtocol.Status();
        s.titleId = tid;
        s.state = state;
        s.id = "compile";
        s.step = step;
        s.n = 5;
        s.pct = 42;
        s.eta = 720;
        s.code = code;
        s.msg = "";
        s.startedAt = s.updatedAt = System.currentTimeMillis();
        PrepareProtocol.writeStatus(PrepareService.statusFile(app, tid), s);
    }

    /** Every screen above, in both languages and both looks: what the bottom one shows, and its picture. */
    @Test
    public void eachScreen() throws Exception {
        for (String[] c : new String[][] { { "fr", "dark" }, { "en", "light" } }) {
            GameStore.setLook(app, "light".equals(c[1]) ? GameStore.Look.LIGHT : GameStore.Look.DARK);
            TestSupport.device(c[0] + "-w1920dp-h1080dp-land-mdpi");
            bottom();
            String n = "-" + c[0] + "-" + c[1];
            LauncherActivity a = launch();
            shot((RowsPanel)panel(a), "library" + n);
            key(a, KeyEvent.KEYCODE_BUTTON_X);
            assertEquals(LauncherActivity.Screen.HOME, a.screenForTest());
            PagePanel page = (PagePanel)panel(a);
            assertEquals(NAMES[0], page.titleForTest());
            assertTrue(page.tilesForTest().size() >= 6);
            for (int s : new int[] { R.string.GAME_SETTINGS, R.string.CONTROLS, R.string.PAGE_SAVE_FILES, R.string.CHEATS })
                assertNotNull(named(page, a.getString(s)));
            shot(page, "page" + n);
            go(a, LauncherActivity.Screen.GAME_SETTINGS);
            ExplainPanel x = (ExplainPanel)panel(a);
            assertFalse(x.titleForTest().isEmpty());
            assertFalse(x.whatForTest().isEmpty());
            assertTrue("before / after", x.compareForTest());
            shot(x, "game-settings" + n);
            go(a, LauncherActivity.Screen.SETTINGS);
            x = (ExplainPanel)panel(a);
            assertFalse(x.titleForTest().isEmpty());
            shot(x, "settings" + n);
            go(a, LauncherActivity.Screen.CONTROLS);
            shot(panel(a), "controls" + n);
            if (PanelView.light())
                assertTrue("dark words on light", GamePalette.luminance(Theme.TEXT) < 0.2);
            idle(BoardPanel.DIM_MS + 2000);
            assertTrue(((PanelView)panel(a)).isDimmed());
            shot(panel(a), "dimmed" + n);
            a.finish();
            ShadowDisplayManager.removeDisplay(display);
        }
    }

    /** Touching the bottom opens the page's own screens above, and the pad goes on from there. */
    @Test
    public void tilesActAboveAndThePadStays() throws Exception {
        bottom();
        LauncherActivity a = launch();
        key(a, KeyEvent.KEYCODE_BUTTON_X);
        touch((PagePanel)panel(a), a.getString(R.string.GAME_SETTINGS));
        assertEquals(LauncherActivity.Screen.GAME_SETTINGS, a.screenForTest());
        assertNotNull("the pad has a place above", a.focusForTest());
        ExplainPanel x = (ExplainPanel)panel(a);
        String first = x.titleForTest();
        key(a, KeyEvent.KEYCODE_BUTTON_B);
        assertEquals(LauncherActivity.Screen.HOME, a.screenForTest());
        assertTrue(panel(a) instanceof PagePanel);
        touch((PagePanel)panel(a), a.getString(R.string.CONTROLS));
        assertEquals(LauncherActivity.Screen.CONTROLS, a.screenForTest());
        assertFalse(first.isEmpty());
    }

    /** − and + change the setting the pad is on, above and below at once. */
    @Test
    public void aSettingStepsFromBelow() throws Exception {
        bottom();
        LauncherActivity a = launch();
        go(a, LauncherActivity.Screen.SETTINGS);
        ExplainPanel x = (ExplainPanel)panel(a);
        String was = x.valueForTest(), row = x.titleForTest();
        assertEquals(a.getString(R.string.OPEN_DIRECTLY), row);
        touch(x, "+");
        x = (ExplainPanel)panel(a);
        assertEquals(row, x.titleForTest());
        assertFalse(was.equals(x.valueForTest()));
        assertTrue(GameStore.autoStart(app));
        touch(x, "−");
        assertEquals(was, ((ExplainPanel)panel(a)).valueForTest());
        assertFalse(GameStore.autoStart(app));
    }

    /** Settings › Bottom screen panels: on, off, three at most, their order, with the pad. */
    @Test
    public void thePanelsAreChosenInSettings() throws Exception {
        for (String lang : new String[] { "en", "fr" }) {
            TestSupport.device(lang + "-w1920dp-h1080dp-land-mdpi");
            PanelChoice.save(app, PanelChoice.all.subList(0, 3));
            bottom();
            LauncherActivity a = launch();
            go(a, LauncherActivity.Screen.SETTINGS);
            Widgets.MenuRow row = null;
            for (View v : views(a.getWindow().getDecorView()))
                if (v instanceof Widgets.MenuRow && a.getString(R.string.GALLERY_ROW).equals(((Widgets.MenuRow)v).title))
                    row = (Widgets.MenuRow)v;
            assertNotNull(row);
            row.requestFocus();
            idle(300);
            TestSupport.screenshot(a.getWindow().getDecorView(), "gallery-settings-" + lang);
            key(a, KeyEvent.KEYCODE_BUTTON_A);
            assertNotNull(a.sheetForTest());
            assertEquals(PanelChoice.all.size(), a.sheetForTest().rows.getChildCount());
            key(a, KeyEvent.KEYCODE_DPAD_RIGHT);
            assertEquals("the first one is second now", PanelChoice.all.get(0), PanelChoice.chosen(app).get(1));
            a.sheetForTest().rows.getChildAt(3).requestFocus();
            key(a, KeyEvent.KEYCODE_BUTTON_A);
            assertFalse("a fourth one: said, not done", PanelChoice.chosen(app).contains(PanelChoice.all.get(3)));
            assertNotNull("the sheet stays", a.sheetForTest());
            a.sheetForTest().rows.getChildAt(2).requestFocus();
            key(a, KeyEvent.KEYCODE_BUTTON_A);
            assertEquals(2, PanelChoice.chosen(app).size());
            a.sheetForTest().rows.getChildAt(3).requestFocus();
            key(a, KeyEvent.KEYCODE_BUTTON_A);
            assertEquals(PanelChoice.all.get(3), PanelChoice.chosen(app).get(2));
            TestSupport.screenshot(a.getWindow().getDecorView(), "gallery-sheet-" + lang);
            key(a, KeyEvent.KEYCODE_BUTTON_B);
            assertNull(a.sheetForTest());
            assertTrue(row.value.endsWith(a.getString(PanelChoice.all.get(3).label)));
            a.finish();
            ShadowDisplayManager.removeDisplay(display);
        }
    }

    private static List<View> views(View v) {
        List<View> l = new ArrayList<>();
        l.add(v);
        if (v instanceof android.view.ViewGroup)
            for (int i = 0; i < ((android.view.ViewGroup)v).getChildCount(); i++)
                l.addAll(views(((android.view.ViewGroup)v).getChildAt(i)));
        return l;
    }

    /** A Prepare: its step and time below, « Keep browsing » leaves it running, and its line follows everywhere. */
    @Test
    public void preparingThenBrowsing() throws Exception {
        for (String[] c : new String[][] { { "fr", "dark" }, { "en", "light" } }) {
            GameStore.setLook(app, "light".equals(c[1]) ? GameStore.Look.LIGHT : GameStore.Look.DARK);
            TestSupport.device(c[0] + "-w1920dp-h1080dp-land-mdpi");
            bottom();
            String n = "-" + c[0] + "-" + c[1];
            LauncherActivity a = launch();
            key(a, KeyEvent.KEYCODE_BUTTON_X);
            status(TIDS[0], PrepareProtocol.RUNNING, 4, "");
            go(a, LauncherActivity.Screen.PREPARE);
            PreparingPanel p = (PreparingPanel)panel(a);
            p.tickNow();
            shot(p, "preparing" + n);
            p.text.setTextAlign(android.graphics.Paint.Align.CENTER);
            p.text.setTextSize(150);
            p.drawBattery(new android.graphics.Canvas(), "78 %");
            assertEquals("the texts after the battery stay centred", android.graphics.Paint.Align.CENTER,
                         p.text.getTextAlign());
            assertEquals("and the percentage big", 150, p.text.getTextSize(), 0);
            touch(p, a.getString(R.string.PANEL_KEEP_BROWSING));
            assertEquals(LauncherActivity.Screen.HOME, a.screenForTest());
            idle(2500);
            PagePanel page = (PagePanel)panel(a);
            assertNotNull("the line of the Prepare", page.preparingForTest());
            assertTrue(page.preparingForTest().contains(NAMES[0]));
            go(a, LauncherActivity.Screen.SETTINGS);
            idle(2500);
            assertNotNull(((ExplainPanel)panel(a)).preparingForTest());
            shot(panel(a), "settings-while-preparing" + n);
            status(TIDS[0], PrepareProtocol.FAILED, 4, "COMPILE_FAILED");
            go(a, LauncherActivity.Screen.PREPARE);
            page = (PagePanel)panel(a);
            assertEquals(a.getString(R.string.PREPARE_FAILED_HEAD), page.statusForTest());
            assertNull("nothing is being prepared any more", page.preparingForTest());
            assertNotNull(named(page, a.getString(R.string.PREPARE_RETRY)));
            assertNotNull(named(page, a.getString(R.string.SHARE_LOG)));
            shot(page, "failed" + n);
            a.finish();
            ShadowDisplayManager.removeDisplay(display);
        }
    }

    /** The grid keeps the game, its page and the options at hand. */
    @Test
    public void grid() throws Exception {
        TestSupport.newUiGrid();
        bottom();
        LauncherActivity a = launch();
        PagePanel p = (PagePanel)panel(a);
        assertFalse(p.titleForTest().isEmpty());
        shot(p, "grid");
        touch(p, a.getString(R.string.SHELF_PAGE));
        assertEquals(LauncherActivity.Screen.HOME, a.screenForTest());
    }

    /** One screen, a screen that goes while it is touched, « Off »: the launcher works the same. */
    @Test
    public void withoutOrLosingTheScreen() throws Exception {
        LauncherActivity one = launch();
        assertNull(one.companionForTest().screen().content());
        key(one, KeyEvent.KEYCODE_BUTTON_X);
        go(one, LauncherActivity.Screen.GAME_SETTINGS);
        go(one, LauncherActivity.Screen.SETTINGS);
        one.finish();
        bottom();
        LauncherActivity a = launch();
        key(a, KeyEvent.KEYCODE_BUTTON_X);
        PagePanel p = (PagePanel)panel(a);
        PanelTesting t = new PanelTesting(p);
        t.press(1, PanelTesting.centre(p.button(PagePanel.TILE)));
        ShadowDisplayManager.removeDisplay(display);
        idle(300);
        assertNull(a.companionForTest().screen().content());
        go(a, LauncherActivity.Screen.SETTINGS);
        bottom();
        idle(300);
        assertTrue("back with the screen", panel(a) instanceof ExplainPanel);
        GameStore.setBottomScreen(app, GameStore.BottomScreen.OFF);
        a.companionForTest().screen().refresh();
        assertNull(a.companionForTest().screen().content());
        go(a, LauncherActivity.Screen.GAME_SETTINGS);
    }

    // ---- In a game -------------------------------------------------------------------------------------------------

    static final class FakeGame implements GamePanel.Game {
        final List<String> calls = new ArrayList<>();
        final long[] times = { 0, 1, 0, 0, 0 };
        boolean states = true, fasts = true, fast, open;
        TouchPad.Layout layout = TouchPad.Layout.XBOX;
        TouchPad.State touch = new TouchPad.State();
        float rumble;

        @Override
        public float rumble() {
            return rumble;
        }

        @Override
        public TouchPad.Layout layout() {
            return layout;
        }

        @Override
        public void touch(TouchPad.State s) {
            touch = s;
        }
        int volume = 80, pictureless;

        @Override
        public boolean states() {
            return states;
        }

        @Override
        public boolean fastForwards() {
            return fasts;
        }

        @Override
        public boolean fastForward() {
            return fast;
        }

        @Override
        public void toggleFastForward() {
            fast = !fast;
        }

        @Override
        public long slotTime(int slot) {
            return times[slot] == 0 ? 0 : System.currentTimeMillis() - 3_600_000L;
        }

        @Override
        public Bitmap slotPicture(int slot) {
            return slot == pictureless ? null : GamePageTest.scene(160, 120, 40 * slot);
        }

        @Override
        public void slot(int slot, boolean save) {
            calls.add((save ? "save " : "load ") + slot);
        }

        @Override
        public int volume() {
            return volume;
        }

        @Override
        public void volume(int v) {
            volume = v;
        }

        @Override
        public int volumeBeforeMute() {
            return 80;
        }

        @Override
        public boolean menuOpen() {
            return open;
        }

        Console console = Console.GBA;
        String filter = "none";
        int frames;

        @Override
        public String[] filters() {
            return FilterPictures.of(console);
        }

        @Override
        public String filter() {
            return filter;
        }

        @Override
        public void filter(String name) {
            filter = name;
        }

        @Override
        public <T> void frame(java.util.function.Function<Bitmap, T> work, java.util.function.Consumer<T> done) {
            frames++;
            T made = work.apply(GamePageTest.scene(640, 480, 250));
            new android.os.Handler(Looper.getMainLooper()).post(() -> done.accept(made));
        }

        final PadWatch pad = new PadWatch();

        @Override
        public PadWatch pad() {
            return pad;
        }

        @Override
        public void pause() {
            open = !open;
        }

        @Override
        public Bitmap picture() {
            return GamePageTest.scene(640, 480, 210);
        }

        @Override
        public String title() {
            return NAMES[0];
        }

        String key = "58520001";

        @Override
        public String key() {
            return key;
        }

        @Override
        public float shape() {
            return frame.getWidth() / (float)frame.getHeight();
        }

        @Override
        public int tall() {
            return frame.getHeight();
        }

        @Override
        public int hue() {
            return 210;
        }

        @Override
        public long playedMs() {
            return 48 * 60_000;
        }

        List<CoverView.Cover> covers = new ArrayList<>();

        @Override
        public void cover(List<CoverView.Cover> l) {
            covers = l;
        }

        Bitmap frame = GamePageTest.scene(1920, 1080, 250);
        int copies;
        /** Pixels of the last copy. */
        int copied;

        @Override
        public void copy(android.graphics.RectF part, Bitmap into, java.util.function.Consumer<Boolean> done) {
            copies++;
            copied = into.getWidth() * into.getHeight();
            int w = frame.getWidth(), h = frame.getHeight();
            new android.graphics.Canvas(into).drawBitmap(frame,
                    new android.graphics.Rect((int)(part.left * w), (int)(part.top * h), (int)(part.right * w), (int)(part.bottom * h)),
                    new android.graphics.Rect(0, 0, into.getWidth(), into.getHeight()),
                    new android.graphics.Paint(android.graphics.Paint.FILTER_BITMAP_FLAG));
            new android.os.Handler(Looper.getMainLooper()).post(() -> done.accept(true));
        }
    }

    private GamePanel inGame(FakeGame g, PanelTesting.Sink sink) {
        Activity act = Robolectric.buildActivity(Activity.class).setup().get();
        FrameLayout host = new FrameLayout(act);
        act.setContentView(host);
        GamePanel p = new GamePanel(act, sink, () -> new int[] { 5994, 412 }, g);
        host.addView(p, new FrameLayout.LayoutParams(1240, 1080));
        idle(0);
        PanelTesting.layout(p);
        return p;
    }

    /** Everything the old panel did is there, on the same pad buttons, and Save, Load, Fast and Sound. */
    @Test
    public void nothingOfTheOldPanelIsLost() throws Exception {
        PanelTesting.Sink sink = new PanelTesting.Sink();
        GamePanel p = inGame(new FakeGame(), sink);
        CompanionPanel old = new CompanionPanel(app, new PanelTesting.Sink(), null);
        for (PanelView.Button b : old.buttons) {
            PanelView.Button now = p.button(b.id);
            assertNotNull(b.label, now);
            assertEquals(b.kind, now.kind);
            if (b.kind == PanelView.Kind.PAD)
                assertTrue("under the same thumb", now.r.contains(b.r.centerX(), b.r.centerY()));
        }
        for (int i = 0; i < p.buttons.size(); i++)
            for (int k = i + 1; k < p.buttons.size(); k++)
                assertFalse(p.buttons.get(i).label + " / " + p.buttons.get(k).label,
                            android.graphics.RectF.intersects(p.buttons.get(i).r, p.buttons.get(k).r));
        PanelTesting t = new PanelTesting(p);
        t.press(1, PanelTesting.centre(p.button(CompanionPanel.BLACK)));
        assertEquals(1 << CompanionPanel.XB_BLACK, sink.analog);
        t.press(2, PanelTesting.centre(p.button(GamePanel.SOUND)));   // another finger opens a page: the pad stays held
        t.lift(2);
        assertEquals(GamePanel.Page.SOUND, p.page());
        assertEquals(1 << CompanionPanel.XB_BLACK, sink.analog);
        t.lift(1);
        assertEquals(0, sink.analog);
    }

    @Test
    public void savesAndLoads() throws Exception {
        FakeGame g = new FakeGame();
        GamePanel p = inGame(g, new PanelTesting.Sink());
        PanelTesting t = new PanelTesting(p);
        t.tap(PanelTesting.centre(p.button(GamePanel.SAVE)));
        assertEquals(GamePanel.Page.SAVE, p.page());
        float[] full = PanelTesting.centre(p.button(GamePanel.SLOT + 1));
        t.tap(full);
        assertTrue("a saved game is not replaced by a tap", g.calls.isEmpty());
        t.press(1, full);
        idle(PanelView.HOLD_MS + 20);
        t.lift(1);
        assertEquals("[save 1]", g.calls.toString());
        assertEquals(GamePanel.Page.TOOLS, p.page());
        t.tap(PanelTesting.centre(p.button(GamePanel.SAVE)));
        t.tap(PanelTesting.centre(p.button(GamePanel.SLOT + 2)));
        assertEquals("an empty slot takes a tap", "[save 1, save 2]", g.calls.toString());
        t.tap(PanelTesting.centre(p.button(GamePanel.LOAD)));
        assertFalse("nothing to load", p.button(GamePanel.SLOT + 3).enabled);
        t.press(1, PanelTesting.centre(p.button(GamePanel.SLOT + 1)));
        idle(PanelView.HOLD_MS + 20);
        t.lift(1);
        assertEquals("[save 1, save 2, load 1]", g.calls.toString());
    }

    @Test
    public void soundFastAndWhatAGameCannotDo() throws Exception {
        FakeGame g = new FakeGame();
        GamePanel p = inGame(g, new PanelTesting.Sink());
        PanelTesting t = new PanelTesting(p);
        t.tap(PanelTesting.centre(p.button(GamePanel.FAST)));
        assertTrue(g.fast && p.button(GamePanel.FAST).on);
        g.fast = false;   // the pad's own shortcut
        p.tickNow();
        assertFalse(p.button(GamePanel.FAST).on);
        t.tap(PanelTesting.centre(p.button(GamePanel.SOUND)));
        t.tap(PanelTesting.centre(p.button(GamePanel.LOUDER)));
        assertEquals(90, g.volume);
        t.tap(PanelTesting.centre(p.button(GamePanel.MUTE)));
        assertEquals(0, g.volume);
        t.tap(PanelTesting.centre(p.button(GamePanel.MUTE)));
        assertEquals(80, g.volume);
        t.tap(PanelTesting.centre(p.button(GamePanel.CLOSE)));
        g.states = false;
        p.tickNow();
        assertFalse(p.button(GamePanel.SAVE).enabled);
        assertEquals(p.getContext().getString(R.string.PANEL_NOT_HERE), p.button(GamePanel.SAVE).hint);
    }

    /** Nothing moves by itself in a game: the same second drawn twice asks for no new picture. */
    @Test
    public void quietInAGame() throws Exception {
        GamePanel p = inGame(new FakeGame(), new PanelTesting.Sink());
        p.tickNow();
        assertFalse(p.onTick());
        idle(CompanionPanel.GAME_DIM_MS + 1000);
        assertTrue(p.isDimmed());
        assertFalse(p.onTick());
    }

    @Test
    public void gamePictures() throws Exception {
        for (String l : new String[] { "fr", "en" }) {
            TestSupport.device(l + "-w1240dp-h1080dp-land-mdpi");
            FakeGame g = new FakeGame();
            g.times[3] = 1;
            g.pictureless = 3;   // saved by an older version
            GamePanel p = inGame(g, new PanelTesting.Sink());
            p.tickNow();
            shot(p, "game-" + l);
            PanelTesting t = new PanelTesting(p);
            g.open = true;
            t.tap(PanelTesting.centre(p.button(GamePanel.FAST)));
            p.tickNow();
            shot(p, "game-menu-open-" + l);
            g.open = false;
            t.tap(PanelTesting.centre(p.button(CompanionPanel.PERF)));
            shot(p, "game-perf-" + l);
            t.tap(PanelTesting.centre(p.button(GamePanel.SAVE)));
            shot(p, "game-save-" + l);
            t.tap(PanelTesting.centre(p.button(GamePanel.CLOSE)));
            t.tap(PanelTesting.centre(p.button(GamePanel.SOUND)));
            shot(p, "game-sound-" + l);
            t.tap(PanelTesting.centre(p.button(GamePanel.CLOSE)));
            idle(CompanionPanel.GAME_DIM_MS + 1000);
            shot(p, "game-dimmed-" + l);
            g.states = false;
            p.wake();
            p.tickNow();
            assertTrue("its menu is then the main action", p.button(CompanionPanel.MENU).accent);
            shot(p, "game-no-states-" + l);
        }
    }
}
