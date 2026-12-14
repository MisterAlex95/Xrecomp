package fr.adserver.xrecomp;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import android.content.Context;

import org.json.JSONObject;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;
import org.junit.runner.RunWith;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.annotation.Config;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.text.Normalizer;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;

/** What a failed Prepare's report says of the player's files (PrepareMask): their type, never a folder or a name. */
@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
public class PrepareMaskTest {
    @Rule
    public TemporaryFolder tmp = new TemporaryFolder();
    private Context c;

    @Before
    public void setUp() {
        c = RuntimeEnvironment.getApplication();
    }

    @After
    public void tearDown() {
        PrepareMask.masker = PrepareMask.MASK;
    }

    private static String mask(String s, String... sources) {
        return PrepareMask.mask(s, Arrays.asList(sources));
    }

    /** in, masked: the same vectors as macos/Sources/xrecomp-check/ReportChecks.swift « report: Prepare mask ». */
    static final String[][] VECTORS = {
        // Shared storage, SD cards: spaces, brackets, apostrophes, accents, other scripts.
        { "open /storage/emulated/0/Mes Jeux/Été à la mer (Europe) (Fr,De).iso: No such file",
          "open <path>/<name>.iso: No such file" },
        { "/storage/1A2B-3C4D/Alex's stuff/ゲーム/ドラゴン 2.cue: PSX.EXE not on the disc",
          "<path>/<name>.cue: PSX.EXE not on the disc" },
        { "/sdcard/Alex's stuff/xbox/default.xbe", "<path>/default.xbe" },
        { "/mnt/media_rw/1A2B-3C4D/x.BIN", "<path>/<name>.bin" },
        { "/storage/emulated/0/Famille Martin/Halo: no default.xbe in this folder",
          "<path>: no default.xbe in this folder" },
        // The command, then Python's own messages.
        { "x -m tools.prepare /storage/emulated/0/My Games/Night Ops.iso --android --work "
          + "/data/user/0/fr.adserver.xrecomp.shell/files/work/58410001 --opt 2",
          "x -m tools.prepare <path>/<name>.iso --android --work "
          + "<app:fr.adserver.xrecomp.shell>/files/work/58410001 --opt 2" },
        { "FileNotFoundError: [Errno 2] No such file or directory: '/storage/emulated/0/a b/Les Amis.gba'",
          "FileNotFoundError: [Errno 2] No such file or directory: '<path>/<name>.gba'" },
        { "PermissionError: [Errno 13] Permission denied: \"/storage/emulated/0/Alex's/x y.iso\"",
          "PermissionError: [Errno 13] Permission denied: \"<path>/<name>.iso\"" },
        // Documents and network addresses.
        { "rom: content://com.android.externalstorage.documents/tree/primary%3AMes%20Jeux/document/primary%3AMes%20Jeux"
          + "%2F%C3%89t%C3%A9.gba copied to /data/user/0/fr.adserver.xrecomp.shell/files/work/g/rom.gba (9 bytes)",
          "rom: content://<path>/<name>.gba copied to <app:fr.adserver.xrecomp.shell>/files/work/g/rom.gba (9 bytes)" },
        { "no access to content://com.android.providers.media.documents/document/alex: denied",
          "no access to content://<path>: denied" },
        { "open smb://alex:123@nas.local:445/Famille Martin/Halo 2.iso", "open smb://<path>/<name>.iso" },
        // Home folders, drives, the launchers' own folders.
        { "File \"/Users/zoé martin/src/Xrecomp/tools/prepare/x.py\", line 5",
          "File \"<path>/x.py\", line 5" },
        { "/home/zoe/b/gen/recomp_01.c:12:5: error: expected ';'", "<path>/recomp_01.c:12:5: error: expected ';'" },
        { "cc -I/Users/zoe/inc", "cc -I<path>" },
        { "/Volumes/Disque de Zoé/Jeux/Halo.iso: short read", "<path>/<name>.iso: short read" },
        { "log C:\\Users\\Zoé Martin\\Jeux\\x.iso", "log <path>/<name>.iso" },
        { "/Users/zoé/Library/Application Support/xboxrecomp/titles/58410004/work/a.log",
          "<app:xboxrecomp>/titles/58410004/work/a.log" },
        { "/custom mount/zoe/Halo.iso", "<path>/<name>.iso" },
        { "/data/data/com.other.app/files/zoe/x.iso", "<path>/<name>.iso" },
        // Names without a folder.
        { "Été 2.cue names Piste 1.bin, not found beside it", "<name>.cue <name>.bin, not found beside it" },
        { "/storage/emulated/0/Zoé/Été.cue names Piste 1.bin", "<path>/<name>.bin" },
        { "Games/Zoé/Halo 2.iso is cut short", "<name>.iso is cut short" },
        { "Games (Zoé)/Halo 2.iso is cut short", "<name>.iso is cut short" },
        // What a report is for stays.
        { "XBA_PROGRESS step=1/5 id=identify pct=0 msg=finding default.xbe",
          "XBA_PROGRESS step=1/5 id=identify pct=0 msg=finding default.xbe" },
        { "$ /data/app/~~r2==/fr.adserver.xrecomp.shell-x==/lib/arm64/libxbapython.so -m tools.disasm "
          + "/data/user/0/fr.adserver.xrecomp.shell/files/work/55530018/xbe/default.xbe --force --lean",
          "$ /data/app/~~r2==/fr.adserver.xrecomp.shell-x==/lib/arm64/libxbapython.so -m tools.disasm "
          + "<app:fr.adserver.xrecomp.shell>/files/work/55530018/xbe/default.xbe --force --lean" },
        { "tools.disasm failed (exit -11), see /data/user/0/fr.adserver.xrecomp.shell/files/work/55530018/prepare.log",
          "tools.disasm failed (exit -11), see <app:fr.adserver.xrecomp.shell>/files/work/55530018/prepare.log" },
        { "$ /data/app/a/libxbapython.so -m tools.xbe_parser /sdcard/Zoé/a b.xbe --json /sdcard/Zoé/a.json",
          "$ /data/app/a/libxbapython.so -m tools.xbe_parser <path>/<name>.xbe --json <path>" },
        { "   /* 0x00011000 */ x = a / b; // y", "   /* 0x00011000 */ x = a / b; // y" },
        { "/system/bin/sh: 1/2", "/system/bin/sh: 1/2" },
        { "", "" },
    };

    @Test
    public void masksFoldersAndNames() {
        for (String[] v : VECTORS)
            assertEquals(v[1], mask(v[0]));
        // Twice changes nothing: the envelope scrubs again.
        for (String[] v : VECTORS)
            assertEquals(v[1], CrashReport.scrub(mask(mask(v[0]))));
    }

    /** The source Prepare was given is masked wherever it is named, whatever its accents' form or case. */
    @Test
    public void masksTheKnownNameOutsidePaths() {
        String name = "Zoé & Léo – vacances";
        String src = "/storage/emulated/0/Jeux/" + name + ".chd";
        for (String n : new String[] { name, name.toUpperCase(java.util.Locale.ROOT),
                                       Normalizer.normalize(name, Normalizer.Form.NFD) })
            assertEquals("msg=<name> (PS1, key 4009E1ED)", mask("msg=" + n + " (PS1, key 4009E1ED)", src));
        assertEquals("msg=<name> (PS1)",
                     mask("msg=Mon Été (PS1)", "content://a.b/document/primary%3AJeux%2FMon%20%C3%89t%C3%A9.chd"));
        // Learnt from the log itself when there is no list (a Prepare from before the update).
        assertEquals("reading <path>/<name>.iso\nmsg=<name> (PS1)",
                     mask("reading /storage/emulated/0/Mon Jeu.iso\nmsg=Mon Jeu (PS1)"));
        // The app's copy is named by its key, which the report carries anyway.
        assertEquals("title 55530018", mask("title 55530018",
                                            "/data/user/0/fr.adserver.xrecomp.shell/files/discs/55530018"));
    }

    private File log(String text, String... sources) throws Exception {
        File d = tmp.newFolder();
        File f = new File(d, "prepare.log");
        TestSupport.write(f, text);
        if (sources.length > 0)
            PrepareMask.note(d, true, sources);
        return f;
    }

    private CrashReport report(String msg, File log) {
        return CrashReport.prepare(c, "55530018", "Beyond", "ANALYSE_FAILED", msg, log);
    }

    private static final List<String> FINGERPRINT = Arrays.asList("prepare", "xbox", "55530018", "ANALYSE_FAILED");

    @Test
    public void theReportCarriesTheMaskedLog() throws Exception {
        File log = log("reading /storage/emulated/0/Mes Jeux/Été.iso\nmsg=Été (title)\nXBA_RESULT error\n",
                       "/storage/emulated/0/Mes Jeux/Été.iso");
        CrashReport r = report("/storage/emulated/0/Mes Jeux/Été.iso: bad", log);
        assertEquals("ANALYSE_FAILED: <path>/<name>.iso: bad", r.value);
        assertEquals(FINGERPRINT, r.fingerprint);
        byte[] env = r.envelope("0123456789abcdef0123456789abcdef", 1L);
        List<Object[]> it = CrashReportTest.items(env);
        assertEquals(3, it.size());
        assertEquals("prepare.log", ((JSONObject)it.get(2)[0]).getString("filename"));
        assertEquals("reading <path>/<name>.iso\nmsg=<name> (title)\nXBA_RESULT error\n",
                     new String((byte[])it.get(2)[1], StandardCharsets.UTF_8));
        String all = new String(env, StandardCharsets.UTF_8);
        for (String s : new String[] { "Été", "Mes Jeux", "/storage" })
            assertFalse(s, all.contains(s));
    }

    @Test
    public void noLogStillMakesAReport() throws Exception {
        File dir = tmp.newFolder();
        for (File f : new File[] { null, new File(dir, "missing.log"), dir, log("") }) {
            CrashReport r = report("no space", f);
            assertNull(r.log);
            assertEquals("ANALYSE_FAILED: no space", r.value);
            assertEquals(FINGERPRINT, r.fingerprint);
            assertEquals(2, CrashReportTest.items(r.envelope("0123456789abcdef0123456789abcdef", 1L)).size());
        }
        File unreadable = log("a line\n");
        if (unreadable.setReadable(false) && !unreadable.canRead())   // root reads everything
            assertNull(report("x", unreadable).log);
    }

    /** Masking that fails, or lets a path through, leaves the text out; the report still goes, grouped the same. */
    @Test
    public void masksOrSendsNoLog() throws Exception {
        File log = log("reading /storage/emulated/0/Mes Jeux/a.iso\n");
        PrepareMask.Masker[] bad = {
            (t, s) -> { throw new IllegalStateException(); },
            (t, s) -> { throw new StackOverflowError(); },
            (t, s) -> t,
            (t, s) -> "left content://a.b/document/1",
            (t, s) -> null,
        };
        for (PrepareMask.Masker m : bad) {
            PrepareMask.masker = m;
            CrashReport r = report("/storage/emulated/0/Mes Jeux/a.iso: bad", log);
            assertNull(r.log);
            assertEquals("ANALYSE_FAILED", r.value);
            assertEquals(FINGERPRINT, r.fingerprint);
            assertEquals(2, CrashReportTest.items(r.envelope("0123456789abcdef0123456789abcdef", 1L)).size());
        }
    }

    /** A long log keeps its first lines and its end, cut between lines: no half path, which nothing would mask. */
    @Test
    public void aLongLogIsCutBetweenLines() throws Exception {
        String line = "copy /storage/emulated/0/Mes Jeux/Secrets de Zoé/Été.iso: done\n";
        StringBuilder b = new StringBuilder("FIRST\n");
        while (b.length() < PrepareMask.READ_MAX + 100_000)
            b.append(line);
        File log = log(b.append("=== failed ANALYSE_FAILED\n").toString());
        byte[] read = PrepareMask.read(log, 100_003);
        assertTrue(read.length <= 100_003 + 64);
        for (String l : new String(read, StandardCharsets.UTF_8).split("\n"))
            assertTrue(l, l.equals("FIRST") || (l + "\n").equals(line) || l.startsWith("=== failed")
                          || l.matches("# ---- \\d+ bytes cut ----"));
        CrashReport r = report("x", log);
        assertNotNull(r.log);
        byte[] sent = (byte[])CrashReportTest.items(r.envelope("0123456789abcdef0123456789abcdef", 1L)).get(2)[1];
        assertEquals(CrashReport.LOG_MAX, sent.length);
        String s = new String(sent, StandardCharsets.UTF_8);
        assertTrue(s.startsWith("FIRST\n"));
        assertTrue(s.endsWith("=== failed ANALYSE_FAILED\n"));
        for (String w : new String[] { "Jeux", "Secrets", "Zoé", "Été" })
            assertFalse(w, s.contains(w));
        // One line longer than a log has: cut, still masked.
        String one = mask("/storage/emulated/0/" + String.join("", Collections.nCopies(100_000, "zoe ")));
        assertFalse(one.contains("zoe"));
    }
}
