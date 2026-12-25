package fr.adserver.xrecomp;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;
import org.junit.runner.RunWith;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.annotation.Config;

import java.util.Locale;

/** The new interface's profiles (GameProfile): what they give, and what they never touch. */
@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
public class GameProfileTest {
    @Rule
    public TemporaryFolder tmp = new TemporaryFolder();

    private static final String SCALE = "RECOMP_GPU_SCALE";

    private RecompConfig global(String... kv) throws Exception {
        RecompConfig c = RecompConfig.load(tmp.newFolder());
        for (int i = 0; i < kv.length; i += 2)
            c.set(kv[i], kv[i + 1]);
        return c;
    }

    private RecompConfig game(GameProfile p, String... kv) throws Exception {
        RecompConfig g = GameSettings.load(tmp.newFolder(), "58420001");
        for (int i = 0; i < kv.length; i += 2)
            g.set(kv[i], kv[i + 1]);
        GameProfile.choose(g, p);
        assertTrue(GameSettings.save(g));
        return g;
    }

    private static GameSettings.Env env(RecompConfig global, RecompConfig game, Console c) {
        return GameSettings.runEnv(c, global, GameProfile.play(game, c, true), Locale.ENGLISH, true);
    }

    @Test
    public void everyConsoleHasThree() {
        for (Console c : new Console[] { Console.XBOX, Console.GBA, Console.PS1, Console.N64, Console.GC, Console.X360 })
            for (GameProfile p : GameProfile.values()) {
                assertFalse(c + " " + p, p.values(c, true).isEmpty());
                for (GameProfile.Value v : p.values(c, true))
                    assertTrue(GameSettings.appliesTo(v.option, c));
            }
    }

    @Test
    public void givesItsValues() throws Exception {
        RecompConfig none = global();
        assertEquals("1", env(none, game(GameProfile.ECO), Console.XBOX).value(SCALE));
        assertEquals("2", env(none, game(GameProfile.BALANCED), Console.XBOX).value(SCALE));
        assertEquals("3", env(none, game(GameProfile.BEST), Console.XBOX).value(SCALE));
        assertEquals("4", env(none, game(GameProfile.BEST), Console.PS1).value(ConsoleVideo.ENV_UPSCALE));
        assertNull("no profile, nothing set", env(none, game(null), Console.XBOX).value(SCALE));
        assertNull("the profile itself is the launcher's",
                   env(none, game(GameProfile.BEST), Console.XBOX).value(GameProfile.KEY));
        assertFalse("nothing slows a game down", "30".equals(env(none, game(GameProfile.ECO), Console.XBOX)
                                                                     .value("RECOMP_GPU_FPS_CAP")));
    }

    /** What the player set for the game stays, is named, and choosing a profile writes nothing but the profile. */
    @Test
    public void neverTouchesThePlayersValues() throws Exception {
        RecompConfig g = game(GameProfile.BEST, SCALE, "1", "RECOMP_ASPECT", "16:9");
        assertEquals("1", env(global(), g, Console.XBOX).value(SCALE));
        assertEquals("16:9", env(global(), g, Console.XBOX).value("RECOMP_ASPECT"));
        assertEquals(1, GameProfile.kept(g, Console.XBOX, true).size());
        assertEquals(R.string.OPT_GPU_SCALE, GameProfile.kept(g, Console.XBOX, true).get(0).title);
        GameProfile.choose(g, GameProfile.ECO);
        GameProfile.choose(g, null);
        assertEquals("1", g.get(SCALE));
        assertEquals("16:9", g.get("RECOMP_ASPECT"));
        assertNull(g.get("RECOMP_TEX_ANISO"));
        // the other row for the same thing counts too, or the profile's would win over it
        g = game(GameProfile.BEST, ConsoleVideo.ENV_UPSCALE, "2");
        assertNull(env(global(), g, Console.XBOX).value(SCALE));
        assertEquals("2", env(global(), g, Console.XBOX).value(ConsoleVideo.ENV_UPSCALE));
        // « default » chosen on purpose is a value of the player's
        g = game(GameProfile.BEST, SCALE, "");
        assertNull(env(global(SCALE, "2"), g, Console.XBOX).value(SCALE));
    }

    /** Over a value set for every game, in this game only, and said. */
    @Test
    public void namesWhatItReplaces() throws Exception {
        RecompConfig all = global(SCALE, "3");
        RecompConfig g = game(GameProfile.ECO);
        assertEquals("1", env(all, g, Console.XBOX).value(SCALE));
        assertEquals(1, GameProfile.replaced(GameProfile.ECO, all, g, Console.XBOX, true).size());
        assertEquals("3", all.get(SCALE));
        assertTrue(GameProfile.replaced(GameProfile.BEST, all, g, Console.XBOX, true).isEmpty());
    }

    @Test
    public void aViewIsNeverSaved() throws Exception {
        assertFalse(GameSettings.save(GameProfile.play(game(GameProfile.BEST), Console.XBOX, true)));
    }
}
