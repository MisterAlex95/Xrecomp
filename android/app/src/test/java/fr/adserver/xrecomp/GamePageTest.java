package fr.adserver.xrecomp;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.robolectric.Shadows.shadowOf;

import android.app.Application;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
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

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.time.Duration;
import java.util.ArrayList;
import java.util.List;

/** The new interface's game page: saved games with their pictures (SlotFile), a tile for each thing of the game's. */
@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34, qualifiers = "w1920dp-h1080dp-land-mdpi")
@GraphicsMode(GraphicsMode.Mode.NATIVE)
public class GamePageTest {
    @Rule
    public final TestSupport.StockTheme stockTheme = new TestSupport.StockTheme();
    @Rule
    public TemporaryFolder tmp = new TemporaryFolder();

    private static final String TID = "58420001";
    private Application app;

    @Before
    public void setUp() throws Exception {
        ShadowEnvironment.addExternalDir("sdcard");
        ShadowEnvironment.setExternalStorageState("mounted");
        app = RuntimeEnvironment.getApplication();
        shadowOf(app).grantPermissions(android.Manifest.permission.MANAGE_EXTERNAL_STORAGE);
        org.robolectric.shadows.ShadowInstrumentation.getInstrumentation().setInTouchMode(false);
        GameStore.setNewUi(app, true);
        Toolchain.assetsOverride = TestSupport.toolAssets(tmp.newFolder("assets"), "1");
        Toolchain.nativeDirOverride = TestSupport.fakeNativeDir(tmp.newFolder("native")).getAbsolutePath();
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

    private void game(boolean picture) throws Exception {
        File root = tmp.newFolder("xbox");
        File files = app.getFilesDir();
        File d = new File(root, "Balise Boréale");
        TestSupport.write(new File(d, "default.xbe"),
                          TestSupport.xbe(0x58420001, "Balise Boréale", XbeInfo.REGION_WORLD, 0, 0x100));
        Library.Record r = new Library.Record();
        r.titleId = TID;
        r.title = "Balise Boréale";
        r.dataDir = d.getAbsolutePath();
        r.dataKind = Library.KIND_IN_PLACE;
        r.source = LibraryIndex.fileLoc(d);
        r.lastPlayed = System.currentTimeMillis() - 3_600_000L;
        r.playMs = 7_000_000L;
        Library.Games g = new Library.Games();
        g.put(r);
        Library.write(Library.gamesFile(files), g);
        TestSupport.writePack(files, TID, 64);
        Library.setFolder(app, "content://com.android.externalstorage.documents/tree/primary%3Axbox",
                          root.getAbsolutePath());
        if (picture) {
            File f = TitleArt.cacheFile(files, TID);
            f.getParentFile().mkdirs();
            try (FileOutputStream o = new FileOutputStream(f)) {
                scene(256, 340, 210).compress(Bitmap.CompressFormat.PNG, 100, o);
            }
        }
    }

    static Bitmap scene(int w, int h, int hue) {
        Bitmap b = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888);
        Canvas c = new Canvas(b);
        Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        c.drawColor(Theme.hsv(hue, 0.45f, 0.75f));
        p.setColor(Theme.hsv(hue + 180, 0.35f, 0.98f));
        c.drawCircle(w * 0.35f, h * 0.3f, w * 0.15f, p);
        p.setColor(Theme.hsv(hue + 20, 0.6f, 0.4f));
        c.drawCircle(w * 0.6f, h * 1.2f, w * 0.6f, p);
        return b;
    }

    /** A state file as recomp_states.c writes it: header, RGB565 picture, then the state itself. */
    private static void state(File f, long at, Bitmap b) throws Exception {
        int w = b == null ? 0 : b.getWidth(), h = b == null ? 0 : b.getHeight();
        ByteBuffer o = ByteBuffer.allocate(96 + w * h * 2 + 16).order(ByteOrder.LITTLE_ENDIAN);
        o.put("XRSLOT\0\0".getBytes("US-ASCII")).putInt(1).putInt(96);
        o.putLong(72, at).putShort(88, (short)w).putShort(90, (short)h).putInt(92, 16);
        for (int i = 0; i < w * h; i++) {
            int c = b.getPixel(i % w, i / w);
            o.putShort(96 + 2 * i, (short)((c >> 19 & 31) << 11 | (c >> 10 & 63) << 5 | c >> 3 & 31));
        }
        TestSupport.write(f, o.array());
    }

    private void saves() throws Exception {
        File d = new File(GameTheme.saveDir(app), "xbox-" + TID);
        long now = System.currentTimeMillis();
        state(new File(d, "auto.st"), now - 3_600_000L, scene(160, 120, 20));
        state(new File(d, "state1.st"), now - 86_400_000L, scene(160, 120, 120));
        state(new File(d, "state3.st"), now - 5 * 86_400_000L, null);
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
        key(a, KeyEvent.KEYCODE_BUTTON_X);
        assertEquals(LauncherActivity.Screen.HOME, a.screenForTest());
        idle(400);
        return a;
    }

    private static void key(LauncherActivity a, int code) {
        a.dispatchKeyEvent(new KeyEvent(KeyEvent.ACTION_DOWN, code));
        a.dispatchKeyEvent(new KeyEvent(KeyEvent.ACTION_UP, code));
        idle(300);
    }

    private static <T extends View> List<T> all(View v, Class<T> k) {
        List<T> l = new ArrayList<>();
        if (k.isInstance(v))
            l.add(k.cast(v));
        if (v instanceof ViewGroup)
            for (int i = 0; i < ((ViewGroup)v).getChildCount(); i++)
                l.addAll(all(((ViewGroup)v).getChildAt(i), k));
        return l;
    }

    private Widgets.Tile tile(LauncherActivity a, int name) {
        for (Widgets.Tile t : all(a.getWindow().getDecorView(), Widgets.Tile.class))
            if (t.title.equals(app.getString(name)))
                return t;
        return null;
    }

    @Test
    public void slotFiles() throws Exception {
        saves();
        List<SlotFile> l = SlotFile.of(app, TID, Console.XBOX);
        assertEquals(3, l.size());
        assertEquals(0, l.get(0).slot);
        assertEquals(1, l.get(1).slot);
        assertEquals(3, l.get(2).slot);
        Bitmap b = l.get(0).picture();
        assertEquals(160, b.getWidth());
        assertEquals("the picture's colours, within 5 or 6 bits", Theme.hsv(20, 0.45f, 0.75f) >> 19 & 31,
                     b.getPixel(159, 0) >> 19 & 31);
        assertNull(l.get(2).picture());
        File bad = new File(tmp.getRoot(), "bad.st");
        TestSupport.write(bad, new byte[200]);
        assertNull("not a state", SlotFile.read(bad, 1));
        ByteArrayOutputStream cut = new ByteArrayOutputStream();
        cut.write("XRSLOT".getBytes("US-ASCII"));
        TestSupport.write(bad, cut.toByteArray());
        assertNull("cut short", SlotFile.read(bad, 1));
    }

    /** Each tile leads where the old Home and its second screens led. */
    @Test
    public void tiles() throws Exception {
        game(true);
        saves();
        LauncherActivity a = launch();
        assertEquals(3, all(a.getWindow().getDecorView(), Widgets.SaveCard.class).size());
        Object[][] want = { { R.string.PAGE_SETTINGS, LauncherActivity.Screen.GAME_SETTINGS },
                            { R.string.CONTROLS, LauncherActivity.Screen.CONTROLS },
                            { R.string.PAGE_SAVE_FILES, LauncherActivity.Screen.GAME_DATA },
                            { R.string.PAGE_FILES, LauncherActivity.Screen.GAME_DATA },
                            { R.string.PAGE_JOURNAL, LauncherActivity.Screen.JOURNAL } };
        assertNotNull(tile(a, R.string.PAGE_CHEATS));
        for (Object[] w : want) {
            Widgets.Tile t = tile(a, (int)w[0]);
            assertNotNull(app.getString((int)w[0]), t);
            t.performClick();
            idle(300);
            assertEquals(w[1], a.screenForTest());
            if ((int)w[0] == R.string.PAGE_SAVE_FILES)
                TestSupport.screenshot(a.getWindow().getDecorView(), "page-saves");
            key(a, KeyEvent.KEYCODE_BUTTON_B);
            assertEquals(LauncherActivity.Screen.HOME, a.screenForTest());
        }
        key(a, KeyEvent.KEYCODE_BUTTON_Y);   // every game's settings: a hint, not a tile of this game
        assertEquals(LauncherActivity.Screen.SETTINGS, a.screenForTest());
        key(a, KeyEvent.KEYCODE_BUTTON_B);
        assertEquals(LauncherActivity.Screen.HOME, a.screenForTest());
    }

    @Test
    public void screens() throws Exception {
        game(true);
        saves();
        shots("");
    }

    @Test
    public void withoutPicture() throws Exception {
        game(false);
        shots("-bare");
    }

    /** A white, black or very vivid picture: every word over it is read, in the library and on the page, upright too. */
    @Test
    public void legibleOnAnyPicture() throws Exception {
        game(true);
        saves();
        StringBuilder bad = new StringBuilder();
        int[] colours = { 0xFFFFFFFF, 0xFF000000, 0xFFFFFF00, 0xFF00FFFF, 0xFFFF00FF, 0xFFFF0000 };
        for (GameStore.Look look : new GameStore.Look[] { GameStore.Look.DARK, GameStore.Look.LIGHT })
            for (String q : new String[] { "fr-w1920dp-h1080dp-land-mdpi", "fr-w1080dp-h2400dp-port-mdpi" })
                for (int c : colours) {
                    TestSupport.device(q);
                    GameStore.setLook(app, look);
                    Bitmap art = Bitmap.createBitmap(256, 340, Bitmap.Config.ARGB_8888);
                    art.eraseColor(c);
                    try (FileOutputStream o = new FileOutputStream(TitleArt.cacheFile(app.getFilesDir(), TID))) {
                        art.compress(Bitmap.CompressFormat.PNG, 100, o);
                    }
                    File theme = new File(TitleArt.cacheFile(app.getFilesDir(), TID).getPath().replace(".png", ".theme"));
                    if (theme.isFile())
                        assertTrue(theme.delete());
                    String at = look + (q.contains("port") ? " upright " : " ") + GamePalette.hex(c);
                    LauncherActivity a = launch();
                    legible(a, at + " page", bad);
                    key(a, KeyEvent.KEYCODE_BUTTON_B);
                    idle(400);
                    assertEquals(LauncherActivity.Screen.LIBRARY, a.screenForTest());
                    legible(a, at + " library", bad);
                    a.finish();
                }
        assertEquals("", bad.toString());
    }

    /** Every text's contrast with what is really drawn behind it: 4.5, 3 for the large title. */
    private static void legible(LauncherActivity a, String at, StringBuilder bad) throws Exception {
        View root = a.getWindow().getDecorView();
        TestSupport.screenshot(root, "legible-" + at.replace(' ', '-').replace("#", ""));
        List<android.widget.TextView> texts = new ArrayList<>();
        for (android.widget.TextView t : all(root, android.widget.TextView.class))
            if (t.isShown() && t.length() > 0 && t.getLayout() != null)
                texts.add(t);
        List<Widgets.StateLine> states = new ArrayList<>();
        for (Widgets.StateLine s : all(root, Widgets.StateLine.class))
            if (s.isShown() && s.getWidth() > 0)
                states.add(s);
        assertFalse(texts.isEmpty());
        assertFalse(states.isEmpty());
        List<View> hidden = new ArrayList<>(texts);
        hidden.addAll(states);
        List<Float> alphas = new ArrayList<>();
        for (View v : hidden) {
            alphas.add(v.getAlpha());
            v.setAlpha(0);
        }
        Bitmap b = Bitmap.createBitmap(root.getWidth(), root.getHeight(), Bitmap.Config.ARGB_8888);
        root.draw(new Canvas(b));
        if (a.screenForTest() == LauncherActivity.Screen.LIBRARY) {   // « row 1 of 2 », drawn by the rows themselves
            View v = a.shelvesForTest();
            int[] p = new int[2];
            v.getLocationInWindow(p);
            for (int x = v.getWidth() - 500; x < v.getWidth() - 220; x += 20)
                for (int y = 8; y < ShelvesView.HEAD - 8; y += 6) {
                    double k = GamePalette.contrast(Theme.TEXT_DIM, b.getPixel(p[0] + x, p[1] + y));
                    if (k < 4.5) {
                        bad.append(at).append(String.format(java.util.Locale.ROOT, " row count %.1f\n", k));
                        x = v.getWidth();
                        break;
                    }
                }
        }
        for (int i = 0; i < hidden.size(); i++) {
            View v = hidden.get(i);
            v.setAlpha(alphas.get(i));
            int[] p = new int[2];
            v.getLocationInWindow(p);
            float left = p[0], width = v.getWidth(), top = p[1], height = v.getHeight(), need = 4.5f;
            int ink;
            String words;
            if (v instanceof android.widget.TextView) {
                android.widget.TextView t = (android.widget.TextView)v;
                left += t.getCompoundPaddingLeft() + t.getLayout().getLineLeft(0);
                width = t.getLayout().getLineWidth(0);
                ink = t.getCurrentTextColor();
                words = t.getText().toString();
                need = t.getTextSize() >= Theme.T_TITLE ? 3 : 4.5f;
            } else {
                ink = ShelvesView.ink(((Widgets.StateLine)v).colorForTest());
                words = ((Widgets.StateLine)v).label();
            }
            double worst = 99;
            for (int y = 1; y < 8; y++)
                for (int x = 0; x <= 40; x++) {
                    int px = Math.round(left + width * x / 40), py = Math.round(top + height * y / 8);
                    if (px < 0 || py < 0 || px >= b.getWidth() || py >= b.getHeight())
                        continue;
                    int back = b.getPixel(px, py);
                    worst = Math.min(worst, GamePalette.contrast(GamePalette.over(ink, (ink >>> 24) / 255.0 * v.getAlpha(), back), back));
                }
            if (worst < need)
                bad.append(at).append(" « ").append(words).append(" » ")
                   .append(String.format(java.util.Locale.ROOT, "%.1f", worst)).append('\n');
        }
    }

    /** Before a Prepare: what it does, card by card, and one main action. */
    @Test
    public void toPrepare() throws Exception {
        game(true);
        for (File f : Pack.packDir(app.getFilesDir(), TID).listFiles())
            assertTrue(f.delete());
        for (String q : new String[] { "fr-w837dp-h471dp-land-367dpi", "en-w640dp-h480dp-land-320dpi" }) {
            TestSupport.device(q);
            LauncherActivity a = launch();
            List<Widgets.StepCard> l = all(a.getWindow().getDecorView(), Widgets.StepCard.class);
            assertEquals(4, l.size());
            for (Widgets.StepCard s : l)
                assertEquals("to do", -1, s.stateForTest());
            TestSupport.screenshot(a.getWindow().getDecorView(), "page-prepare-" + q.substring(0, 2));
        }
    }

    private void status(String id, int step) throws Exception {
        PrepareProtocol.Status s = new PrepareProtocol.Status();
        s.titleId = TID;
        s.state = PrepareProtocol.RUNNING;
        s.id = id;
        s.step = step;
        s.n = 5;
        s.pct = 42;
        s.eta = 720;
        s.code = s.msg = "";
        s.startedAt = s.updatedAt = System.currentTimeMillis();
        PrepareProtocol.writeStatus(PrepareService.statusFile(app, TID), s);
    }

    /** While it runs: the percentage in large and the same four cards, which follow the status. */
    @Test
    public void preparing() throws Exception {
        game(true);
        for (File f : Pack.packDir(app.getFilesDir(), TID).listFiles())
            assertTrue(f.delete());
        for (String q : new String[] { "fr-w837dp-h471dp-land-367dpi", "en-w640dp-h480dp-land-320dpi",
                                       "fr-w411dp-h914dp-port-420dpi" }) {
            TestSupport.device(q);
            status("compile", 4);
            LauncherActivity a = launch();
            a.goForTest(LauncherActivity.Screen.PREPARE);
            idle(400);
            View root = a.getWindow().getDecorView();
            TestSupport.screenshot(root, "preparing-" + q.substring(3, 8));
            List<Widgets.StepCard> l = all(root, Widgets.StepCard.class);
            assertEquals(4, l.size());
            assertEquals("done", 1, l.get(0).stateForTest());
            assertEquals("now", 0, l.get(PrepareProtocol.stage("compile") - 1).stateForTest());
            assertEquals("to do", -1, l.get(3).stateForTest());
            status("analyse", 1);
            idle(2500);
            assertEquals("now", 0, l.get(0).stateForTest());
            assertEquals("to do", -1, l.get(2).stateForTest());
        }
    }

    /** Upright 16:9: every setting is above the hints, and nothing is drawn over them. */
    @Test
    public void settingsUpright() throws Exception {
        game(true);
        for (String q : new String[] { "en-w411dp-h731dp-port-420dpi", "fr-w411dp-h914dp-port-420dpi" }) {
            TestSupport.device(q);
            LauncherActivity a = launch();
            tile(a, R.string.PAGE_SETTINGS).performClick();
            idle(500);
            View root = a.getWindow().getDecorView();
            TestSupport.screenshot(root, "gs-upright-" + q.substring(9, 14));
            Widgets.Mosaic m = all(root, Widgets.Mosaic.class).get(0);
            View sc = (View)m.getParent(), last = m.getChildAt(m.getChildCount() - 1);
            assertTrue(last.getBottom() + " in " + sc.getHeight(), last.getBottom() <= sc.getHeight());
        }
    }

    /** Game settings: a profile chosen from its row, what the player set himself kept and named, before and after. */
    @Test
    public void settings() throws Exception {
        game(false);
        LauncherActivity a = launch();
        tile(a, R.string.PAGE_SETTINGS).performClick();
        idle(500);
        assertEquals(LauncherActivity.TAB_PROFILE, a.gameTabForTest());
        assertTrue("no picture of this game: the example", a.compareForTest().exampleForTest());
        row(a, R.string.PROFILE_BEST).requestFocus();
        idle(200);
        assertEquals("shown before it is chosen", 3, a.compareForTest().afterForTest().level);
        assertNull(GameProfile.of(GameSettings.load(app, TID)));
        row(a, R.string.PROFILE_BEST).performClick();
        assertEquals(GameProfile.BEST, GameProfile.of(GameSettings.load(app, TID)));
        idle(300);
        TestSupport.screenshot(a.getWindow().getDecorView(), "gs-profile");
        for (int i = 0; i < 3; i++) {
            row(a, new int[] { R.string.OPT_LANGUAGE, R.string.OPT_RUMBLE, R.string.PROFILE_BEST }[i]).requestFocus();
            idle(100);
            assertFalse("what it does is said under the picture", a.contextForTest().isEmpty());
            assertTrue(a.noteOnScreenForTest());
        }
        Widgets.MenuRow shape = row(a, R.string.OPT_ASPECT);
        assertTrue("a tile: left and right go on to the next one", shape.isTile());
        String was = shape.value;
        shape.performClick();
        assertNotEquals(was, shape.value);
        assertEquals(app.getString(R.string.GS_BADGE), shape.badge);
        assertTrue(a.showGameTabForTest(LauncherActivity.TAB_EXPERT));
        idle(300);
        Widgets.MenuRow res = row(a, R.string.OPT_GPU_SCALE);
        assertEquals(app.getString(R.string.ROM_OPT_PROFILE, app.getString(R.string.VAL_SCALE_3)), res.value);
        res.cycler.step(1);
        res.cycler.step(1);
        assertEquals("1", GameSettings.load(app, TID).get("RECOMP_GPU_SCALE"));
        TestSupport.screenshot(a.getWindow().getDecorView(), "gs-expert-own");
        assertTrue(a.showGameTabForTest(LauncherActivity.TAB_PROFILE));
        idle(300);
        row(a, R.string.PROFILE_ECO).performClick();
        assertEquals("1", GameSettings.load(app, TID).get("RECOMP_GPU_SCALE"));
        assertEquals(1, a.compareForTest().afterForTest().level);
        assertTrue(a.showGameTabForTest(LauncherActivity.TAB_GAME));
        idle(300);
        assertEquals("the resolution; no profile sets the shape", "1", row(a, R.string.PROFILE_YOURS).value);
        row(a, R.string.PROFILE_YOURS).requestFocus();
        idle(300);
        TestSupport.screenshot(a.getWindow().getDecorView(), "gs-yours");
        row(a, R.string.PROFILE_YOURS).performClick();
        assertNull(GameSettings.load(app, TID).get("RECOMP_GPU_SCALE"));
        assertTrue(a.showGameTabForTest(LauncherActivity.TAB_EXPERT));
        idle(300);
        TestSupport.screenshot(a.getWindow().getDecorView(), "gs-expert");
        key(a, KeyEvent.KEYCODE_BUTTON_B);
        assertEquals(LauncherActivity.Screen.HOME, a.screenForTest());
    }

    /** Android's own words for a date are in the language of the screen; each profile says what it does and costs. */
    @Test
    public void french() throws Exception {
        game(false);
        TestSupport.device("fr-w1920dp-h1080dp-land-mdpi");
        LauncherActivity a = launch();
        String ago = a.lastPlayedTextForTest(System.currentTimeMillis() - 3_600_000L);
        assertTrue(ago, ago.startsWith("Il y a"));
        assertEquals("À l'instant", a.lastPlayedTextForTest(System.currentTimeMillis() - 5_000L));
        a.goForTest(LauncherActivity.Screen.GAME_SETTINGS);
        idle(300);
        for (GameProfile p : GameProfile.values())
            assertEquals(app.getString(p.brief), row(a, p.label).subtitle);
        assertTrue(a.showGameTabForTest(LauncherActivity.TAB_GAME));
        idle(300);
        assertEquals(app.getString(R.string.PROFILE_NONE_SHORT), row(a, R.string.PROFILE_NONE).subtitle);
    }

    /** The page never holds the focus (Play does), nor shows Android's grey one; a focused pill is not cut, old or new. */
    @Test
    public void focusIsTheAppsOwn() throws Exception {
        game(false);
        for (boolean on : new boolean[] { true, false }) {
            GameStore.setNewUi(app, true);
            launch();   // the game chosen
            GameStore.setNewUi(app, on);
            LauncherActivity a = Robolectric.buildActivity(LauncherActivity.class).setup().get();
            idle(500);
            a.goForTest(LauncherActivity.Screen.HOME);
            idle(300);
            for (android.widget.ScrollView s : all(a.getWindow().getDecorView(), android.widget.ScrollView.class)) {
                assertFalse(s.getDefaultFocusHighlightEnabled());
                assertFalse(on && s.isFocusable());
            }
            java.util.List<Widgets.PillRow> pills = all(a.getWindow().getDecorView(), Widgets.PillRow.class);
            assertFalse(pills.isEmpty());
            for (Widgets.PillRow r : pills)
                for (android.view.ViewParent p = r; p instanceof android.view.ViewGroup && !(p instanceof Widgets.Stage)
                                                   && !(p instanceof android.widget.ScrollView); p = p.getParent())
                    assertFalse(((android.view.ViewGroup)p).getClipChildren());
        }
    }

    /** Every option of before is in one tab of now, once. */
    @Test
    public void noOptionLost() throws Exception {
        game(false);
        java.util.Set<String> before = options(false), after = options(true);
        // the new interface's own rows: the profiles, and the way to the experts' tab
        for (int n : new int[] { R.string.PROFILE_ECO, R.string.PROFILE_BALANCED, R.string.PROFILE_BEST,
                                 R.string.PROFILE_NONE, R.string.PROFILE_YOURS, R.string.GS_TAB_EXPERT })
            assertTrue(after.remove(app.getString(n)));
        assertEquals(before, after);
        assertTrue(before.size() > 15);
    }

    private java.util.Set<String> options(boolean on) throws Exception {
        GameStore.setNewUi(app, true);
        launch();   // the game chosen
        GameStore.setNewUi(app, on);
        LauncherActivity a = Robolectric.buildActivity(LauncherActivity.class).setup().get();
        idle(500);
        a.goForTest(LauncherActivity.Screen.GAME_SETTINGS);
        idle(300);
        java.util.Set<String> l = new java.util.TreeSet<>();
        for (int t : on ? new int[] { LauncherActivity.TAB_PROFILE, LauncherActivity.TAB_EXPERT, LauncherActivity.TAB_GAME }
                        : new int[] { 0, 1, 2, 3, LauncherActivity.TAB_GAME }) {
            if (!a.showGameTabForTest(t))
                continue;
            idle(200);
            for (Widgets.MenuRow r : all(a.getWindow().getDecorView(), Widgets.MenuRow.class))
                assertTrue("twice: " + r.title, l.add(r.title));
        }
        return l;
    }

    private Widgets.MenuRow row(LauncherActivity a, int name) {
        for (Widgets.MenuRow r : all(a.getWindow().getDecorView(), Widgets.MenuRow.class))
            if (r.title.equals(app.getString(name)))
                return r;
        throw new AssertionError("no row " + app.getString(name));
    }

    @Test
    public void settingsScreens() throws Exception {
        game(true);
        saves();
        String[][] sizes = { { "thor", "fr-w837dp-h471dp-land-367dpi" }, { "5in", "en-w697dp-h392dp-land-441dpi" },
                             { "1x1", "fr-w480dp-h480dp-land-240dpi" }, { "phone", "fr-w411dp-h914dp-port-420dpi" } };
        for (String[] s : sizes) {
            GameStore.setLook(app, s[0].equals("5in") ? GameStore.Look.LIGHT : GameStore.Look.DARK);
            TestSupport.device(s[1]);
            LauncherActivity a = launch();
            a.goForTest(LauncherActivity.Screen.GAME_SETTINGS);
            idle(500);
            assertTrue("a saved game's frame: this game", !a.compareForTest().exampleForTest());
            row(a, R.string.PROFILE_BALANCED).requestFocus();
            idle(300);
            TestSupport.screenshot(a.getWindow().getDecorView(), "gs-" + s[0]);
        }
    }

    private void shots(String kind) throws Exception {
        String[][] sizes = { { "thor", "fr-w837dp-h471dp-land-367dpi" }, { "5in", "en-w697dp-h392dp-land-441dpi" },
                             { "4x3", "fr-w640dp-h480dp-land-320dpi" }, { "1x1", "en-w480dp-h480dp-land-240dpi" },
                             { "phone", "fr-w411dp-h914dp-port-420dpi" } };
        for (String[] s : sizes)
            for (GameStore.Look look : new GameStore.Look[] { GameStore.Look.DARK, GameStore.Look.LIGHT }) {
                if (look == GameStore.Look.LIGHT && !s[0].equals("thor"))
                    continue;
                GameStore.setLook(app, look);
                TestSupport.device(s[1]);
                LauncherActivity a = launch();
                View root = a.getWindow().getDecorView();
                String n = "page-" + s[0] + (look == GameStore.Look.LIGHT ? "-light" : "") + kind;
                TestSupport.screenshot(root, n);
                List<Widgets.Tile> tiles = all(root, Widgets.Tile.class);
                Widgets.Tile last = tiles.get(tiles.size() - 1);
                last.requestFocus();
                idle(400);
                TestSupport.screenshot(root, n + "-down");
                int[] at = new int[2];
                last.getLocationInWindow(at);
                assertTrue(n + ": the last tile scrolls into view", at[1] >= 0 && at[1] < root.getHeight());
            }
    }
}
