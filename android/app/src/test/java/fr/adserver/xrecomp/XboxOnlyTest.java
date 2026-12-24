package fr.adserver.xrecomp;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.robolectric.Shadows.shadowOf;

import android.app.Application;
import android.os.Looper;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.TextView;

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
import java.util.Arrays;
import java.util.List;
import java.util.regex.Pattern;

/**
 * The launcher as the app ships it, the Xbox only (XboxOnly; every other test runs with every console): the other
 * consoles' games are in the index and shown nowhere, and no screen names another console. Synthetic games only.
 */
@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34, qualifiers = "w1920dp-h1080dp-land-mdpi")
@GraphicsMode(GraphicsMode.Mode.NATIVE)
public class XboxOnlyTest {
    @Rule
    public final TestSupport.StockTheme stockTheme = new TestSupport.StockTheme();

    @Rule
    public TemporaryFolder tmp = new TemporaryFolder();

    private Application app;
    private static final Pattern OTHER = Pattern.compile(
            "GBA|Game Boy|PlayStation|PS1|PS2|N64|Nintendo|GameCube|Xbox 360|DualShock|GameShark"
            + "|All consoles|every console|Toutes les consoles|toutes les consoles|one per console|un par console");

    @Before
    public void setUp() throws Exception {
        assertTrue("the app hides the other consoles", XboxOnly.DEFAULT);
        XboxOnly.on = true;
        ShadowEnvironment.addExternalDir("sdcard");
        ShadowEnvironment.setExternalStorageState("mounted");
        app = RuntimeEnvironment.getApplication();
        shadowOf(app).grantPermissions(android.Manifest.permission.MANAGE_EXTERNAL_STORAGE);
    }

    @After
    public void tearDown() {
        XboxOnly.on = false;
        RuntimeEnvironment.setQualifiers("en-w1920dp-h1080dp-land-mdpi");
    }

    private static void idle(long ms) {
        shadowOf(Looper.getMainLooper()).idleFor(Duration.ofMillis(ms));
    }

    private static void key(LauncherActivity a, int code) {
        a.dispatchKeyEvent(new KeyEvent(KeyEvent.ACTION_DOWN, code));
        a.dispatchKeyEvent(new KeyEvent(KeyEvent.ACTION_UP, code));
        idle(300);
    }

    private LauncherActivity launch() throws Exception {
        LauncherActivity a = Robolectric.buildActivity(LauncherActivity.class).setup().get();
        idle(300);
        Thread t = a.scannerForTest();
        if (t != null)
            t.join(20_000);
        idle(400);
        return a;
    }

    /** One Xbox game, a GBA game, a file that is none, and a GBA game played before. */
    private void library() throws Exception {
        File root = tmp.newFolder("games");
        TestSupport.write(new File(root, "Night Drive/default.xbe"),
                          TestSupport.xbe(0x58420001, "Night Drive", XbeInfo.REGION_WORLD, 0, 0x100));
        TestSupport.write(new File(root, "Pocket Quest.gba"), ConsoleTest.gba("AXVE"));
        TestSupport.write(new File(root, "Broken.gba"), new byte[64]);
        Library.Games g = new Library.Games();
        Library.Record r = new Library.Record();
        r.titleId = "gba-BXVE-12345678";
        r.title = "Pocket Garden";
        r.lastPlayed = System.currentTimeMillis();
        g.put(r);
        Library.write(Library.gamesFile(app.getFilesDir()), g);
        Library.setFolder(app, "content://com.android.externalstorage.documents/tree/primary%3Agames",
                          root.getAbsolutePath());
        TestSupport.write(new File(app.getExternalFilesDir(null), "save/gba-BXVE-12345678/game.sav"), new byte[64]);
    }

    /** Every word on the screen, the rows' descriptions included. */
    private static void words(View v, List<String> out) {
        if (v instanceof TextView)
            out.add(((TextView)v).getText().toString());
        if (v instanceof Widgets.MenuRow) {
            Widgets.MenuRow m = (Widgets.MenuRow)v;
            out.addAll(Arrays.asList(m.title, m.description, m.subtitle, m.badge, m.value));
        }
        if (v.getContentDescription() != null)
            out.add(v.getContentDescription().toString());
        if (v instanceof ViewGroup)
            for (int i = 0; i < ((ViewGroup)v).getChildCount(); i++)
                words(((ViewGroup)v).getChildAt(i), out);
    }

    private static int clean(LauncherActivity a, String where) {
        List<String> all = new ArrayList<>();
        words(a.getWindow().getDecorView(), all);
        if (a.descriptionForTest() != null)
            all.add(a.descriptionForTest());
        for (String s : all)
            assertFalse(where + ": " + s, s != null && OTHER.matcher(s).find());
        return all.size();
    }

    @Test
    public void theOtherConsolesGamesAreKeptAndNotShown() throws Exception {
        GameStore.setNewUi(app, false);   // the old interface, still offered in Settings
        library();
        LauncherActivity a = launch();
        assertEquals(1, a.libraryCardsForTest().size());
        assertEquals("Night Drive", a.libraryCardsForTest().get(0).titleForTest());
        key(a, KeyEvent.KEYCODE_BUTTON_R1);   // no tab per console
        assertNull(a.libraryViewForTest().console);
        clean(a, "library");
        LibraryIndex x = LibraryIndex.read(Library.indexFile(app.getFilesDir()));
        assertEquals(1, x.games().size());
        assertTrue("the broken GBA file is not reported", x.others().isEmpty());
        XboxOnly.on = false;
        assertEquals("both are still in the index", 2, x.games().size());
        assertEquals(1, x.others().size());
        assertTrue(Library.read(Library.gamesFile(app.getFilesDir())).games.containsKey("gba-BXVE-12345678"));
        assertEquals("shown again (the one played has no file)", 2, launch().libraryCardsForTest().size());
    }

    @Test
    public void firstStartNamesNoOtherConsole() {
        String s = app.getString(XboxOnly.text(R.string.SETUP_FOUND_PREPARE));
        assertFalse(s, s.contains("Xbox 360"));
    }

    @Test
    public void sortSkipsTheConsole() {
        LibraryView.Sort s = LibraryView.Sort.NAME;
        List<LibraryView.Sort> seen = new ArrayList<>();
        for (int i = 0; i < 3; i++)
            seen.add(s = s.next());
        assertEquals(Arrays.asList(LibraryView.Sort.LAST_PLAYED, LibraryView.Sort.MOST_PLAYED, LibraryView.Sort.NAME),
                     seen);
        assertEquals(LibraryView.Sort.NAME, LibraryView.Sort.parse("console"));
    }

    /** The driver of the Vulkan renderer: under Renderer, in Settings and in the game's own, and no other console. */
    @Test
    public void theVulkanDriverIsUnderTheRenderer() throws Exception {
        GameStore.setNewUi(app, false);   // the old interface, still offered in Settings
        library();
        VkDrivers vk = VkDrivers.of(app);
        VkDrivers.Driver d = vk.install(new java.io.ByteArrayInputStream(VkDriversTest.zip(VkDriversTest.good())),
                                        VkDrivers.Origin.manual());
        TestSupport.write(new File(vk.root(), d.id + VkDrivers.STATUS_SUFFIX), "unsupported\n".getBytes("UTF-8"));
        for (String loc : new String[] { "en", "fr" }) {
            RuntimeEnvironment.setQualifiers(loc + "-w1920dp-h1080dp-land-mdpi");
            vk.setGameChoice("58420001", null);
            GameStore.remember(app, new File(tmp.getRoot(), "games/Night Drive").getPath(), "Night Drive");
            LauncherActivity a = launch();
            a.goForTest(LauncherActivity.Screen.SETTINGS);
            idle(400);
            key(a, KeyEvent.KEYCODE_BUTTON_R1);
            Widgets.MenuRow r = under(a, app.getString(R.string.OPT_GPU));
            assertEquals(app.getString(R.string.OPT_VK_DRIVER), r.title);
            assertEquals(app.getString(R.string.OPT_VK_DRIVER_DETAIL_XBOX_ONLY), r.description);
            r.requestFocusFromTouch();
            idle(300);
            TestSupport.screenshot(a.getWindow().getDecorView(), "xbox-only-" + loc + "-vulkan-driver");
            clean(a, loc + " settings, driver");
            a.goForTest(LauncherActivity.Screen.DRIVERS);
            idle(400);
            clean(a, loc + " drivers");

            a.goForTest(LauncherActivity.Screen.GAME_SETTINGS);
            idle(400);
            assertTrue(a.showGameTabForTest(LauncherActivity.TAB_GRAPHICS));
            idle(400);
            r = under(a, app.getString(R.string.OPT_GPU));
            assertEquals(app.getString(R.string.OPT_VK_DRIVER), r.title);
            r.requestFocusFromTouch();
            r.cycler.step(1);
            assertEquals(VkDrivers.SYSTEM, vk.gameChoice("58420001"));
            r.cycler.step(1);
            assertEquals("the driver this game starts with", d.id, vk.resolve("58420001").id);
            idle(300);
            assertTrue(a.descriptionForTest().contains(app.getString(R.string.VKD_LAST_UNSUPPORTED_XBOX_ONLY)));
            clean(a, loc + " the game's driver");
        }
    }

    private static void rows(View v, List<Widgets.MenuRow> out) {
        if (v instanceof Widgets.MenuRow)
            out.add((Widgets.MenuRow)v);
        if (v instanceof ViewGroup)
            for (int i = 0; i < ((ViewGroup)v).getChildCount(); i++)
                rows(((ViewGroup)v).getChildAt(i), out);
    }

    private static Widgets.MenuRow row(LauncherActivity a, String title) {
        List<Widgets.MenuRow> all = new ArrayList<>();
        rows(a.getWindow().getDecorView(), all);
        for (Widgets.MenuRow r : all)
            if (title.equals(r.title))
                return r;
        return null;
    }

    /** The row that follows the one titled title. */
    private static Widgets.MenuRow under(LauncherActivity a, String title) {
        List<Widgets.MenuRow> all = new ArrayList<>();
        rows(a.getWindow().getDecorView(), all);
        return all.get(all.indexOf(row(a, title)) + 1);
    }

    @Test
    public void noScreenNamesAnotherConsole() throws Exception {
        library();
        for (String loc : new String[] { "en", "fr" }) {
            RuntimeEnvironment.setQualifiers(loc + "-w1920dp-h1080dp-land-mdpi");
            LauncherActivity a = launch();
            clean(a, loc + " library");
            for (LauncherActivity.Screen s : new LauncherActivity.Screen[] {
                     LauncherActivity.Screen.HOME, LauncherActivity.Screen.CONTROLS, LauncherActivity.Screen.STORAGE,
                     LauncherActivity.Screen.GAME_SETTINGS, LauncherActivity.Screen.HELP,
                     LauncherActivity.Screen.SETTINGS }) {
                a.goForTest(s);
                idle(400);
                int tabs = s == LauncherActivity.Screen.SETTINGS || s == LauncherActivity.Screen.GAME_SETTINGS ? 4 : 1;
                for (int t = 0; t < tabs; t++) {
                    assertTrue(loc + " " + s + " is empty", clean(a, loc + " " + s + " " + t) > 5);
                    TestSupport.screenshot(a.getWindow().getDecorView(), "xbox-only-" + loc + "-" + s + "-" + t);
                    if (tabs > 1)
                        key(a, KeyEvent.KEYCODE_BUTTON_R1);
                }
            }
        }
    }
}
