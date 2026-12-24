package fr.adserver.xrecomp;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.robolectric.Shadows.shadowOf;

import android.app.Application;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.os.Looper;
import android.os.SystemClock;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;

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
import java.io.FileOutputStream;
import java.time.Duration;
import java.time.Instant;
import java.util.ArrayList;
import java.util.List;

/**
 * The new interface's library in rows (LibraryShelves, ShelvesView), with sixty made-up games: every state, long rows,
 * games with and without a picture; drawn to build/screenshots/shelves-*.png.
 */
@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34, qualifiers = "w1920dp-h1080dp-land-mdpi")
@GraphicsMode(GraphicsMode.Mode.NATIVE)
public class ShelvesTest {
    @Rule
    public final TestSupport.StockTheme stockTheme = new TestSupport.StockTheme();
    @Rule
    public TemporaryFolder tmp = new TemporaryFolder();

    private Application app;
    private File root;
    private static final String[] A = { "Abri", "Atelier", "Balise", "Bielle", "Canal", "Cendre", "Dune", "Écluse",
                                        "Falaise", "Filature", "Givre", "Halte", "Île", "Jardin", "Kiosque", "Lichen",
                                        "Moulin", "Nocturne", "Orbite", "Phare", "Quai", "Rallye", "Sentier", "Tilleul",
                                        "Usine", "Vallon", "Wagon", "Xylo", "Yole", "Zéphyr" };
    private static final String[] B = { "Boréal", "de Verre" };

    @Before
    public void setUp() throws Exception {
        ShadowEnvironment.addExternalDir("sdcard");
        ShadowEnvironment.setExternalStorageState("mounted");
        app = RuntimeEnvironment.getApplication();
        shadowOf(app).grantPermissions(android.Manifest.permission.MANAGE_EXTERNAL_STORAGE);
        root = tmp.newFolder("xbox");
        // a finger in another test: a key would leave the touch mode on a device, not here
        org.robolectric.shadows.ShadowInstrumentation.getInstrumentation().setInTouchMode(false);
        GameStore.setNewUi(app, true);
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

    private static String tid(int i) {
        return String.format("%08X", 0x58420001 + i);
    }

    private static String name(int i) {
        return A[i % A.length] + " " + B[i / A.length];
    }

    /** n games: two in three prepared; of those, some only start and some fail; every other one has a picture. */
    private void library(int n) throws Exception {
        Toolchain.assetsOverride = TestSupport.toolAssets(tmp.newFolder("assets"), "1");
        Toolchain.nativeDirOverride = TestSupport.fakeNativeDir(tmp.newFolder("native")).getAbsolutePath();
        Library.Games g = new Library.Games();
        StringBuilder report = new StringBuilder();
        long now = System.currentTimeMillis();
        File files = app.getFilesDir();
        for (int i = 0; i < n; i++) {
            File d = new File(root, name(i));
            TestSupport.write(new File(d, "default.xbe"),
                              TestSupport.xbe(0x58420001 + i, name(i), XbeInfo.REGION_WORLD, 0, 0x100));
            Library.Record r = new Library.Record();
            r.titleId = tid(i);
            r.title = name(i);
            r.dataDir = d.getAbsolutePath();
            r.dataKind = Library.KIND_IN_PLACE;
            r.source = LibraryIndex.fileLoc(d);
            if (i % 9 == 0) {
                r.lastPlayed = now - (i + 1) * 3_600_000L;
                r.playMs = (i + 3) * 1_900_000L;
            }
            g.put(r);
            if (i % 3 != 2)
                TestSupport.writePack(files, tid(i), 64);
            String stage = i % 3 == 2 ? null : i % 10 == 4 ? "renders" : i % 10 == 7 ? "prepares" : "sustained";
            if (stage != null)
                report.append("{\"title_id\":\"").append(tid(i)).append("\",\"stage\":\"").append(stage)
                        .append("\",\"time\":\"").append(Instant.ofEpochMilli(now)).append("\"}\n");
            if (i % 2 == 0)
                picture(TitleArt.cacheFile(files, tid(i)), i);
        }
        TestSupport.write(LibraryCheck.resultsFile(files), report.toString());
        Library.write(Library.gamesFile(files), g);
        Library.setFolder(app, "content://com.android.externalstorage.documents/tree/primary%3Axbox",
                          root.getAbsolutePath());
    }

    /** A made-up picture: a sky, a sun and hills, in the colours of i. */
    private static void picture(File f, int i) throws Exception {
        Bitmap b = Bitmap.createBitmap(256, i % 4 == 0 ? 256 : 340, Bitmap.Config.ARGB_8888);
        Canvas c = new Canvas(b);
        Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        c.drawColor(Theme.hsv(i * 47, 0.45f, 0.75f));
        p.setColor(Theme.hsv(i * 47 + 180, 0.35f, 0.98f));
        c.drawCircle(90 + i % 5 * 20, 90, 44, p);
        for (int k = 0; k < 3; k++) {
            p.setColor(Theme.hsv(i * 47 + 20, 0.6f, 0.55f - k * 0.16f));
            c.drawCircle(60 + k * 80, b.getHeight() + 40, 150 - k * 14, p);
        }
        f.getParentFile().mkdirs();
        try (FileOutputStream o = new FileOutputStream(f)) {
            b.compress(Bitmap.CompressFormat.PNG, 100, o);
        }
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
        idle(400);
        a.forceFocusForTest();
        idle(200);
        return a;
    }

    private static void key(LauncherActivity a, int code) {
        boolean used = a.dispatchKeyEvent(new KeyEvent(KeyEvent.ACTION_DOWN, code));
        int dir = code == KeyEvent.KEYCODE_DPAD_UP ? View.FOCUS_UP : code == KeyEvent.KEYCODE_DPAD_DOWN ? View.FOCUS_DOWN
                : code == KeyEvent.KEYCODE_DPAD_LEFT ? View.FOCUS_LEFT : View.FOCUS_RIGHT;
        View f = a.focusForTest();
        if (!used && f != null && f.focusSearch(dir) != null)
            f.focusSearch(dir).requestFocus(dir);
        a.dispatchKeyEvent(new KeyEvent(KeyEvent.ACTION_UP, code));
        idle(150);
    }

    private static void shot(LauncherActivity a, String name) throws Exception {
        a.shelvesForTest().settleForTest();
        TestSupport.screenshot(a.getWindow().getDecorView(), "shelves-" + name);
    }

    private static LibraryShelves.Shelf shelf(LauncherActivity a, String id) {
        for (LibraryShelves.Shelf s : a.shelvesForTest().shelves())
            if (s.id.equals(id))
                return s;
        return null;
    }

    @Test
    public void rowsByState() throws Exception {
        library(60);
        LauncherActivity a = launch();
        ShelvesView v = a.shelvesForTest();
        assertNotNull(v);
        assertEquals("continue", v.shelfId());
        assertEquals("the last game played comes first", name(0), v.selected().title());
        int states = 0;
        for (String id : new String[] { "ready", "prepare", "boots", "broken" })
            states += shelf(a, id).games.size();
        assertEquals("every game is in the row of its state", 60, states);
        assertTrue(shelf(a, "ready").indexed());
        // down and up: each row keeps its place
        key(a, KeyEvent.KEYCODE_DPAD_DOWN);
        assertEquals("ready", v.shelfId());
        for (int i = 0; i < 3; i++)
            key(a, KeyEvent.KEYCODE_DPAD_RIGHT);
        String third = v.selected().tid;
        key(a, KeyEvent.KEYCODE_DPAD_DOWN);
        assertEquals("prepare", v.shelfId());
        assertEquals(app.getString(R.string.PREPARE), a.shelfButtonsForTest().get(0).title);
        key(a, KeyEvent.KEYCODE_DPAD_UP);
        assertEquals(third, v.selected().tid);
        assertEquals(app.getString(R.string.PLAY), a.shelfButtonsForTest().get(0).title);
        // a refresh leaves the selection where it is
        a.goForTest(LauncherActivity.Screen.ABOUT);
        idle(200);
        a.dispatchKeyEvent(new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_BUTTON_B));
        a.dispatchKeyEvent(new KeyEvent(KeyEvent.ACTION_UP, KeyEvent.KEYCODE_BUTTON_B));
        idle(400);
        assertEquals("ready", a.shelvesForTest().shelfId());
        assertEquals(third, a.shelvesForTest().selected().tid);
        // up out of the first row: the buttons of the game
        a.shelvesForTest().select(0, 0, false);
        key(a, KeyEvent.KEYCODE_DPAD_UP);
        assertTrue(a.focusForTest() instanceof Widgets.PillButton);
        String button = ((Widgets.PillButton)a.focusForTest()).title;
        a.goForTest(LauncherActivity.Screen.LIBRARY);   // a refresh keeps it
        idle(200);
        assertEquals(button, ((Widgets.PillButton)a.focusForTest()).title);
        key(a, KeyEvent.KEYCODE_DPAD_DOWN);
        assertTrue(a.focusForTest() instanceof ShelvesView);
    }

    /** L2 / R2 go from letter to letter; the row of ready games is crossed in a few presses. */
    @Test
    public void lettersCrossALongRow() throws Exception {
        library(60);
        LauncherActivity a = launch();
        ShelvesView v = a.shelvesForTest();
        key(a, KeyEvent.KEYCODE_DPAD_DOWN);
        LibraryShelves.Shelf ready = shelf(a, "ready");
        String was = LibraryShelves.letter(v.selected().title());
        key(a, KeyEvent.KEYCODE_BUTTON_R2);
        assertTrue(LibraryShelves.letter(v.selected().title()).compareTo(was) > 0);
        key(a, KeyEvent.KEYCODE_BUTTON_L2);
        assertEquals(was, LibraryShelves.letter(v.selected().title()));
        int presses = 0;
        while (v.selected() != ready.games.get(ready.games.size() - 1) && presses < 40) {
            key(a, KeyEvent.KEYCODE_BUTTON_R2);
            presses++;
        }
        assertTrue("letters: " + presses, presses <= ready.letters().size());
        assertTrue("only what is on screen is drawn: " + v.drawnForTest(), v.drawnForTest() <= 24);
    }

    /** The finger: a drag scrolls a row, a tap selects, a second one opens the game's page. */
    @Test
    public void theFinger() throws Exception {
        library(60);
        LauncherActivity a = launch();
        ShelvesView v = a.shelvesForTest();
        touch(v, 700, ShelvesView.ROW + 100, 200, ShelvesView.ROW + 100);
        v.settleForTest();
        assertEquals("a drag selects nothing", "continue", v.shelfId());
        touch(v, 30, 120, 30, 120);
        assertEquals(LauncherActivity.Screen.HOME, a.screenForTest());
    }

    /** Upright, where several rows fit: the last row hides no other above an empty space. */
    @Test
    public void lastRowsUpright() throws Exception {
        library(60);
        TestSupport.device("fr-w411dp-h914dp-port-420dpi");
        LauncherActivity a = launch();
        ShelvesView v = a.shelvesForTest();
        int rows = v.shelves().size(), fit = v.getHeight() / ShelvesView.ROW;
        assertTrue("fit " + fit, fit >= 2 && rows > fit);
        v.select(rows - 1, 0, false);
        shot(a, "phone-last");
        assertEquals(rows - fit, v.topRowForTest());
        v.select(1, 0, false);
        v.settleForTest();
        assertEquals(1, v.topRowForTest());
        // a finger that moves the rows takes the selection only when its game leaves the screen
        touch(v, 300, 200, 300, 200 + ShelvesView.ROW);
        assertEquals(0, v.topRowForTest());
        assertEquals(1, v.row());
    }

    private static void touch(View v, float x, float y, float tx, float ty) {
        long t = SystemClock.uptimeMillis();
        v.dispatchTouchEvent(MotionEvent.obtain(t, t, MotionEvent.ACTION_DOWN, x, y, 0));
        for (int i = 1; i <= 5; i++)
            v.dispatchTouchEvent(MotionEvent.obtain(t, t + i * 10, MotionEvent.ACTION_MOVE, x + (tx - x) * i / 5,
                                                    y + (ty - y) * i / 5, 0));
        v.dispatchTouchEvent(MotionEvent.obtain(t, t + 60, MotionEvent.ACTION_UP, tx, ty, 0));
        idle(400);
    }

    @Test
    public void searchAndGrid() throws Exception {
        library(60);
        LauncherActivity a = launch();
        key(a, KeyEvent.KEYCODE_BUTTON_Y);
        assertNotNull(a.librarySearchForTest());
        a.librarySearchForTest().setText("ecluse");
        idle(200);
        assertEquals(1, a.shelvesForTest().shelves().size());
        assertEquals(2, a.shelvesForTest().shelves().get(0).games.size());
        TestSupport.screenshot(a.getWindow().getDecorView(), "shelves-search");
        a.librarySearchForTest().setText("rien du tout");
        idle(200);
        assertNull(a.shelvesForTest().selected());
        a.dispatchKeyEvent(new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_BUTTON_B));
        a.dispatchKeyEvent(new KeyEvent(KeyEvent.ACTION_UP, KeyEvent.KEYCODE_BUTTON_B));
        idle(300);
        assertTrue(a.shelvesForTest().shelves().size() > 4);
        // the grid, with one state only; both kept
        LibraryView.State view = a.libraryViewForTest();
        view.grid = true;
        view.show = PlayState.BROKEN;
        LibraryView.save(app.getFilesDir(), view);
        a = launch();
        assertNull(a.shelvesForTest());
        assertFalse(a.libraryCardsForTest().isEmpty());
        assertTrue(a.libraryCardsForTest().size() < 10);
        TestSupport.screenshot(a.getWindow().getDecorView(), "shelves-grid");
    }

    @Test
    public void screens() throws Exception {
        library(60);
        String[][] sizes = { { "thor", "fr-w837dp-h471dp-land-367dpi" }, { "5in", "en-w697dp-h392dp-land-441dpi" },
                             { "4x3", "fr-w640dp-h480dp-land-320dpi" }, { "1x1", "en-w480dp-h480dp-land-240dpi" },
                             { "phone", "fr-w411dp-h914dp-port-420dpi" } };
        for (String[] s : sizes)
            for (GameStore.Look look : new GameStore.Look[] { GameStore.Look.DARK, GameStore.Look.LIGHT }) {
                if (look == GameStore.Look.LIGHT && !s[0].equals("thor") && !s[0].equals("phone"))
                    continue;
                GameStore.setLook(app, look);
                TestSupport.device(s[1]);
                LauncherActivity a = launch();
                String n = s[0] + (look == GameStore.Look.LIGHT ? "-light" : "");
                shot(a, n);
                a.shelvesForTest().select(1, 7, false);
                idle(400);
                shot(a, n + "-ready");
            }
    }

    /** The second screen: the selected game, its action, and the plan of the rows; a tap goes to one. */
    @Test
    public void secondScreen() throws Exception {
        org.robolectric.shadows.ShadowDisplayManager.addDisplay("w1240dp-h1080dp-mdpi");
        library(60);
        LauncherActivity a = launch();
        RowsPanel p = (RowsPanel)a.companionForTest().screen().content();
        assertEquals(name(0), p.titleForTest());
        PanelView.Button ready = null;
        for (int i = 0; i < a.shelvesForTest().shelves().size(); i++)
            if (p.button(RowsPanel.ROW + i).label.equals(app.getString(shelf(a, "ready").title)))
                ready = p.button(RowsPanel.ROW + i);
        p.onAction(ready);
        idle(400);
        assertEquals("ready", a.shelvesForTest().shelfId());
        p = (RowsPanel)a.companionForTest().screen().content();
        assertEquals(a.shelvesForTest().selected().title(), p.titleForTest());
        p.preparing(name(4) + " · Compilation · 42 %");
        TestSupport.screenshot(p, "shelves-second");
        // half a minute with nothing pressed: dark; the pad lights it up again, like a finger
        idle(31_000);
        assertTrue(p.isDimmed());
        key(a, KeyEvent.KEYCODE_DPAD_RIGHT);
        assertFalse(p.isDimmed());
        a.goForTest(LauncherActivity.Screen.SETTINGS);
        idle(300);
        assertTrue(a.companionForTest().screen().content() instanceof ExplainPanel);
        a.goForTest(LauncherActivity.Screen.LIBRARY);
        idle(400);
        assertTrue(a.companionForTest().screen().content() instanceof RowsPanel);
    }

    /** What opening costs, the grid of before and the rows, with sixty games (a comparison, printed). */
    @Test
    public void cost() throws Exception {
        library(60);
        StringBuilder out = new StringBuilder();
        for (boolean on : new boolean[] { false, true }) {
            GameStore.setNewUi(app, on);
            LauncherActivity a = launch();
            View root = a.getWindow().getDecorView();
            Bitmap b = Bitmap.createBitmap(root.getWidth(), root.getHeight(), Bitmap.Config.ARGB_8888);
            List<Long> open = new ArrayList<>(), draw = new ArrayList<>();
            for (int i = 0; i < 15; i++) {
                long t = System.nanoTime();
                a.goForTest(LauncherActivity.Screen.LIBRARY);
                root.measure(View.MeasureSpec.makeMeasureSpec(root.getWidth(), View.MeasureSpec.EXACTLY),
                             View.MeasureSpec.makeMeasureSpec(root.getHeight(), View.MeasureSpec.EXACTLY));
                root.layout(0, 0, root.getWidth(), root.getHeight());
                open.add(System.nanoTime() - t);
                t = System.nanoTime();
                root.draw(new Canvas(b));
                draw.add(System.nanoTime() - t);
                idle(300);
            }
            java.util.Collections.sort(open);
            java.util.Collections.sort(draw);
            out.append(on ? "rows" : "grid").append(": open ").append(open.get(7) / 10_000 / 100.0).append(" ms, draw ")
                    .append(draw.get(7) / 10_000 / 100.0).append(" ms\n");
        }
        TestSupport.write(new File(System.getProperty("xba.screenshots", "build/screenshots"), "shelves-cost.txt"),
                          out.toString());
    }
}
