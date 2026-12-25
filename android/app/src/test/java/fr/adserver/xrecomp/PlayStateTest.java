package fr.adserver.xrecomp;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import android.app.Application;

import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.annotation.Config;

import java.io.File;
import java.util.Map;

/** A game's real state: from its chip, the last library check and its last sessions (PlayState, PlayEvidence). */
@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
public class PlayStateTest {
    private static final String TID = "4D5300D1";
    private static final long PACK = 1_000_000, LATER = 2_000_000;

    private static PlayEvidence.Of graded(String stage, long at) {
        PlayEvidence.Of e = new PlayEvidence.Of();
        e.stage = stage;
        e.stageAt = at;
        return e;
    }

    private static PlayState state(PlayEvidence.Of e) {
        return PlayState.of(GameState.Chip.READY, e, PACK).state;
    }

    @Test
    public void theChipSaysTheRestOfTheStates() {
        assertEquals(PlayState.PREPARING, PlayState.of(GameState.Chip.QUEUED, null, 0).state);
        assertEquals(PlayState.TO_PREPARE, PlayState.of(GameState.Chip.PREPARE_FAILED, null, 0).state);
        assertEquals(PlayState.TO_PREPARE, PlayState.of(GameState.Chip.NOT_IMPORTED, null, 0).state);
        assertEquals(PlayState.FILES_MISSING, PlayState.of(GameState.Chip.SOURCE_GONE, null, 0).state);
        // every chip has a state
        for (GameState.Chip c : GameState.Chip.values())
            assertTrue(c.name(), PlayState.of(c, null, 0).label() != 0);
    }

    @Test
    public void neverTriedSaysSo() {
        PlayState.Seen s = PlayState.of(GameState.Chip.READY, null, PACK);
        assertEquals(PlayState.READY, s.state);
        assertFalse(s.tried);
        assertEquals(R.string.PLAY_READY_UNTRIED, s.label());
    }

    @Test
    public void theLastCheckCounts() {
        assertEquals(PlayState.READY, state(graded("sustained", LATER)));
        assertEquals(PlayState.READY, state(graded("responsive", LATER)));
        assertEquals(PlayState.BOOTS_ONLY, state(graded("renders", LATER)));
        assertEquals(PlayState.BOOTS_ONLY, state(graded("boots", LATER)));
        assertEquals(PlayState.BROKEN, state(graded("prepares", LATER)));
        // a grade from before the last preparation is about another build: not known any more
        PlayState.Seen old = PlayState.of(GameState.Chip.READY, graded("boots", PACK - 1), PACK);
        assertEquals(PlayState.READY, old.state);
        assertFalse(old.tried);
    }

    @Test
    public void sessionsCount() {
        PlayEvidence.Of e = graded("boots", LATER);
        e.longestMs = PlayState.PLAYED_MS;
        e.longestAt = LATER + 1;
        assertEquals("ten minutes of play say more than a check", PlayState.READY, state(e));
        e = new PlayEvidence.Of();
        e.earlyCrashes = 1;
        e.crashAt = LATER;
        assertEquals("one crash is not enough", PlayState.READY, state(e));
        e.earlyCrashes = 2;
        assertEquals(PlayState.BROKEN, state(e));
        assertEquals("prepared again since", PlayState.READY,
                     PlayState.of(GameState.Chip.READY, e, LATER + 1).state);
    }

    @Test
    public void sessionsAreKept() {
        Application app = RuntimeEnvironment.getApplication();
        File files = app.getFilesDir();
        PlayEvidence.sessionEnded(files, TID, LATER, 20_000, true, PACK);
        PlayEvidence.sessionEnded(files, TID, LATER + 1, 30_000, true, PACK);
        PlayEvidence.Of e = PlayEvidence.read(files).get(TID);
        assertEquals(2, e.earlyCrashes);
        assertEquals("a crash at the start is no play time", 0, e.longestMs);
        PlayEvidence.sessionEnded(files, TID, LATER + 2, 700_000, false, PACK);
        e = PlayEvidence.read(files).get(TID);
        assertEquals(0, e.earlyCrashes);
        assertEquals(700_000, e.longestMs);
        PlayEvidence.sessionEnded(files, TID, LATER + 9, 5_000, false, LATER + 5);
        e = PlayEvidence.read(files).get(TID);
        assertEquals("prepared again: counted from there", 5_000, e.longestMs);
        assertNull(PlayEvidence.read(files).get("OTHER"));
    }

    @Test
    public void theReportsLastLineWins() throws Exception {
        String a = "{\"title_id\":\"" + TID.toLowerCase() + "\",\"stage\":\"boots\",\"blocker\":null,"
                   + "\"time\":\"2026-12-01T10:00:00Z\"}\n";
        String b = "{\"title_id\":\"" + TID + "\",\"stage\":\"sustained\",\"time\":\"2026-12-02T10:00:00Z\"}\n";
        String c = "{\"title_id\":\"00000001\",\"stage\":\"prepares\",\"blocker\":\"not booted: no files\"}\n";
        Map<String, PlayEvidence.Of> m = PlayEvidence.parse("cut off}\n" + a + b + c);
        assertEquals("sustained", m.get(TID).stage);
        assertEquals(java.time.Instant.parse("2026-12-02T10:00:00Z").toEpochMilli(), m.get(TID).stageAt);
        assertNull("never started by the check: no grade", m.get("00000001"));
        File files = RuntimeEnvironment.getApplication().getFilesDir();
        TestSupport.write(LibraryCheck.resultsFile(files), a);
        assertEquals("boots", PlayEvidence.read(files).get(TID).stage);
        TestSupport.write(LibraryCheck.resultsFile(files), a + b);
        assertEquals("sustained", PlayEvidence.read(files).get(TID).stage);
    }

    /** The library's card: the real state with the new interface on, the words of before with it off. */
    @Test
    public void theCardSaysIt() throws Exception {
        Application app = RuntimeEnvironment.getApplication();
        File files = app.getFilesDir();
        TestSupport.writePack(files, TID, 64);
        TestSupport.write(LibraryCheck.resultsFile(files), "{\"title_id\":\"" + TID
                          + "\",\"stage\":\"boots\",\"time\":\"2099-01-01T00:00:00Z\"}\n");
        TestSupport.write(new File(files, "g/default.xbe"), TestSupport.xbe(0x4D5300D1, "Sample Game"));
        Library.Games g = new Library.Games();
        Library.Record r = new Library.Record();
        r.titleId = TID;
        r.title = "Sample Game";
        r.dataDir = new File(files, "g").getAbsolutePath();
        r.dataKind = Library.KIND_IMPORTED;
        r.xbeSha256 = "00";
        g.games.put(TID, r);
        LibraryScreen.Env env = new LibraryScreen.Env();
        env.toolchain = env.accessible = true;
        LibraryScreen.Entry e = LibraryScreen.entries(files, g, null, env).get(0);
        assertNull(e.play);
        assertEquals(app.getString(R.string.LIB_CHIP_PREPARED), LibraryScreen.chipText(app, e));
        env.evidence = PlayEvidence.read(files);
        e = LibraryScreen.entries(files, g, null, env).get(0);
        assertEquals(PlayState.BOOTS_ONLY, e.play.state);
        assertEquals(app.getString(R.string.PLAY_BOOTS_ONLY), LibraryScreen.chipText(app, e));
        assertEquals(Theme.WARN, LibraryScreen.chipColor(e));
    }
}
