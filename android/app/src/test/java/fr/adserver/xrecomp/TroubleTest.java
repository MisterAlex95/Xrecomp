package fr.adserver.xrecomp;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertTrue;

import android.app.Application;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.annotation.Config;

import java.io.IOException;
import java.net.UnknownHostException;

/** Errors in plain words (docs/android/app-shell.md « The new interface »). */
@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
public class TroubleTest {
    private final Application app = RuntimeEnvironment.getApplication();

    @Test
    public void everyKnownCodeHasItsSentence() {
        String[] codes = { "NO_XBE", "BAD_XBE", "ANALYSE_FAILED", "LIFT_FAILED", "COMPILE_FAILED", "LINK_FAILED",
                           "PACK_FAILED", "NO_SPACE", "BUSY", "NO_KEY", PrepareRunner.KILLED, PrepareRunner.NO_TOOLS,
                           PrepareRunner.ASSET_HASH, PrepareRunner.SPAWN_FAILED, PrepareRunner.PACK_INVALID,
                           PrepareRunner.INSTALL_FAILED, PrepareRunner.UNSUPPORTED_DISC };
        for (String c : codes) {
            assertNotEquals(c, R.string.TROUBLE_UNKNOWN, Trouble.prepare(c));
            assertFalse(c, app.getString(Trouble.prepare(c)).contains(c));
        }
        assertEquals(R.string.TROUBLE_UNKNOWN, Trouble.prepare("INTERNAL"));
        assertEquals(R.string.TROUBLE_UNKNOWN, Trouble.prepare(null));
    }

    @Test
    public void theDetailKeepsEverything() {
        PrepareProtocol.Status s = new PrepareProtocol.Status();
        s.state = PrepareProtocol.FAILED;
        s.code = "COMPILE_FAILED";
        s.id = "compile";
        s.step = 4;
        s.n = 5;
        s.msg = "clang: error";
        assertEquals("COMPILE_FAILED · compile 4/5\nclang: error", Trouble.detail(s));
    }

    @Test
    public void notesSayAReasonAndKeepTheWords() {
        IOException full = new IOException("write failed: ENOSPC (No space left on device)");
        GameStore.setNewUi(app, false);
        assertEquals("the old interface is unchanged", full.getMessage(), Trouble.why(app, full));
        assertEquals("", Trouble.last(app));
        GameStore.setNewUi(app, true);
        assertEquals(app.getString(R.string.WHY_SPACE), Trouble.why(app, full));
        assertTrue(Trouble.last(app).contains("ENOSPC"));
        assertEquals(app.getString(R.string.WHY_NETWORK),
                     Trouble.why(app, new IOException("poll", new UnknownHostException("host"))));
        assertEquals("nothing better than its own words", "not a disc image", Trouble.why(app, new IOException("not a disc image")));
    }

    @Test
    public void descriptionsWithoutVariables() {
        assertEquals("Applies next time.", Trouble.plain("Applies next time. (RECOMP_SCALE)"));
        assertEquals("RECOMP_LSFG, RECOMP_LSFG_MULT", Trouble.technical("Smooth. (RECOMP_LSFG, RECOMP_LSFG_MULT)"));
        assertEquals("", Trouble.technical("Two (2) words"));
        for (java.lang.reflect.Field f : R.string.class.getFields())
            try {
                String t = app.getString(f.getInt(null));
                if (f.getName().endsWith("_DETAIL"))
                    assertFalse(f.getName() + ": " + Trouble.plain(t), Trouble.plain(t).contains("RECOMP_"));
            } catch (IllegalAccessException e) {
                throw new AssertionError(e);
            }
    }
}
