package fr.adserver.xrecomp;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import org.json.JSONObject;
import org.junit.After;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;
import org.junit.runner.RunWith;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.annotation.Config;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.nio.charset.StandardCharsets;
import java.util.Locale;
import java.util.zip.CRC32;

/**
 * Other consoles (XBA-147): the import filter, the console and title key read from a game's content (synthetic
 * headers and volumes built here, no game data), the console field of pack.json, and the route a game takes.
 */
@RunWith(RobolectricTestRunner.class)
@Config(sdk = 34)
public class ConsoleTest {
    @Rule
    public TemporaryFolder tmp = new TemporaryFolder();

    /** XBA-182 / XBA-183: the consoles whose runtimes save states (the in-game menu's state rows). */
    @Test
    public void saveStatesPerConsole() {
        assertTrue(Console.GBA.hasSaveStates());
        assertTrue(Console.PS1.hasSaveStates());
        assertTrue(Console.N64.hasSaveStates());
        assertTrue(Console.GC.hasSaveStates());   // XBA-264
        assertTrue(Console.X360.hasSaveStates());   // XBA-280
        assertFalse(Console.XBOX.hasSaveStates());
        // XBA-240: every console fast-forwards, the Xbox too.
        for (Console c : Console.values())
            assertTrue(c.name(), c.hasFastForward());
    }

    private final Console.DiscKeyReader nativeChd = Console.chdReader;

    @After
    public void restoreChdReader() {
        Console.chdReader = nativeChd;
    }

    // ---- Synthetic games ------------------------------------------------------------------------------------------

    /** A homebrew-shaped GBA ROM: game code, 0x96 at 0xB2, the complement check at 0xBD. */
    static byte[] gba(String code) {
        byte[] b = new byte[0x400];
        for (int i = 0xC0; i < b.length; i++)
            b[i] = (byte)(i * 7);
        System.arraycopy("XRECOMPTEST ".getBytes(StandardCharsets.US_ASCII), 0, b, 0xA0, 12);
        System.arraycopy(code.getBytes(StandardCharsets.ISO_8859_1), 0, b, 0xAC, 4);
        b[0xB2] = (byte)0x96;
        int sum = 0;
        for (int i = 0xA0; i <= 0xBC; i++)
            sum -= b[i] & 0xff;
        b[0xBD] = (byte)(sum - 0x19);
        return b;
    }

    /** An N64 ROM header in byte order 0 (.z64), 1 (.v64) or 2 (.n64): CRC1 635A2BFF, game code NSME. */
    static byte[] n64(int order) {
        byte[] z = new byte[0x1000];
        z[0] = (byte)0x80; z[1] = 0x37; z[2] = 0x12; z[3] = 0x40;
        z[0x10] = 0x63; z[0x11] = 0x5A; z[0x12] = 0x2B; z[0x13] = (byte)0xFF;
        System.arraycopy("NSME".getBytes(StandardCharsets.US_ASCII), 0, z, 0x3B, 4);
        byte[] v = new byte[z.length];
        for (int i = 0; i < z.length; i++)
            v[i] = order == 0 ? z[i] : order == 1 ? z[i ^ 1] : z[(i & ~3) + 3 - (i & 3)];
        return v;
    }

    /** A GameCube DOL (XBA-259): text 0 at file 0x100 loaded at 0x80003100, data 0 after it, a BSS, the entry. */
    static byte[] dol() {
        byte[] d = new byte[0x400];
        for (int i = 0x100; i < d.length; i++)
            d[i] = (byte)(i * 7);
        be32(d, 0x00, 0x100); be32(d, 0x48, 0x80003100L); be32(d, 0x90, 0x100);
        be32(d, 0x1C, 0x200); be32(d, 0x64, 0x80003200L); be32(d, 0xAC, 0x100);
        be32(d, 0xD8, 0x80003300L); be32(d, 0xDC, 0x1000);
        be32(d, 0xE0, 0x80003100L);
        return d;
    }

    private static void put32(byte[] b, int o, long v) {
        b[o] = (byte)v; b[o + 1] = (byte)(v >> 8); b[o + 2] = (byte)(v >> 16); b[o + 3] = (byte)(v >> 24);
    }

    /** A PS1 data track: ISO 9660, system ID PLAYSTATION (or another), SYSTEM.CNF with cnf (none when null). */
    static byte[] ps1(boolean raw, String cnf, String systemId) {
        byte[][] s = new byte[24][2048];
        byte[] pvd = s[16];
        pvd[0] = 1;
        System.arraycopy("CD001".getBytes(StandardCharsets.US_ASCII), 0, pvd, 1, 5);
        pvd[6] = 1;
        for (int i = 8; i < 40; i++)
            pvd[i] = ' ';
        System.arraycopy(systemId.getBytes(StandardCharsets.US_ASCII), 0, pvd, 8, systemId.length());
        int r = 156;
        pvd[r] = 34; put32(pvd, r + 2, 20); put32(pvd, r + 10, 2048); pvd[r + 25] = 2; pvd[r + 32] = 1;
        s[17][0] = (byte)0xff;
        System.arraycopy("CD001".getBytes(StandardCharsets.US_ASCII), 0, s[17], 1, 5);
        byte[] root = s[20];
        root[0] = 34; put32(root, 2, 20); put32(root, 10, 2048); root[25] = 2; root[32] = 1; root[33] = 0;
        root[34] = 34; put32(root, 36, 20); put32(root, 44, 2048); root[59] = 2; root[66] = 1; root[67] = 1;
        int o = 68;
        root[o] = 46; put32(root, o + 2, 21); put32(root, o + 10, cnf == null ? 0 : cnf.length()); root[o + 32] = 12;
        System.arraycopy((cnf != null ? "SYSTEM.CNF;1" : "OTHER.TXT;1 ").getBytes(StandardCharsets.US_ASCII), 0, root,
                         o + 33, 12);
        if (cnf != null)
            System.arraycopy(cnf.getBytes(StandardCharsets.US_ASCII), 0, s[21], 0, cnf.length());
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        for (byte[] sec : s) {
            if (raw) {
                byte[] head = new byte[24];
                for (int i = 1; i <= 10; i++)
                    head[i] = (byte)0xff;
                head[15] = 2;
                out.write(head, 0, head.length);
                out.write(sec, 0, sec.length);
                out.write(new byte[2352 - 24 - 2048], 0, 2352 - 24 - 2048);
            } else {
                out.write(sec, 0, sec.length);
            }
        }
        return out.toByteArray();
    }

    private static void be32(byte[] b, int o, long v) {
        b[o] = (byte)(v >> 24); b[o + 1] = (byte)(v >> 16); b[o + 2] = (byte)(v >> 8); b[o + 3] = (byte)v;
    }

    private static long rbe32(byte[] b, int o) {
        return (b[o] & 0xffL) << 24 | (b[o + 1] & 0xffL) << 16 | (b[o + 2] & 0xffL) << 8 | (b[o + 3] & 0xffL);
    }

    /** CHD frames: 2352 bytes of sector + 96 of subcode; 8 per hunk (chdman's CD hunk). */
    static final int CHD_FRAME = 2448, CHD_HUNK = 8 * CHD_FRAME;

    /**
     * An uncompressed CHD v5 of a raw (2352-byte sector) data track, as consoles/ps1/tests/test_disc.c writes one:
     * 124-byte header, a map of 4-byte hunk numbers (hunk h at h * hunk bytes), one CHT2 track metadata entry, hunks
     * of 8 frames from hunk 1.
     */
    static byte[] chd(byte[] rawTrack) {
        int frames = rawTrack.length / 2352, hunks = (frames + 7) / 8;
        byte[] f = new byte[(hunks + 1) * CHD_HUNK];
        System.arraycopy("MComprHD".getBytes(StandardCharsets.US_ASCII), 0, f, 0, 8);
        be32(f, 8, 124);
        be32(f, 12, 5);
        be32(f, 36, (long)hunks * CHD_HUNK);   // logical bytes (low word)
        be32(f, 44, 124);                       // map offset (low word)
        int meta = 124 + hunks * 4;
        be32(f, 52, meta);                      // metadata offset (low word)
        be32(f, 56, CHD_HUNK);
        be32(f, 60, CHD_FRAME);
        for (int h = 0; h < hunks; h++)
            be32(f, 124 + h * 4, h + 1);
        String m = "TRACK:1 TYPE:MODE2_RAW SUBTYPE:NONE FRAMES:" + frames
                   + " PREGAP:0 PGTYPE:MODE2_RAW PGSUB:NONE POSTGAP:0";
        System.arraycopy("CHT2".getBytes(StandardCharsets.US_ASCII), 0, f, meta, 4);
        be32(f, meta + 4, m.length() + 1);
        System.arraycopy(m.getBytes(StandardCharsets.US_ASCII), 0, f, meta + 16, m.length());
        for (int i = 0; i < frames; i++)
            System.arraycopy(rawTrack, i * 2352, f, CHD_HUNK + i * CHD_FRAME, 2352);
        return f;
    }

    /**
     * What the native reader (Ps1Native: recomp_pack_rom_identify + ps1_disc + libchdr) answers, for the uncompressed
     * CHDs above: the frames' sectors read as a .bin. The real reader is tested natively (consoles/ps1/tests
     * test_identify.c: uncompressed and cdzl CHDs); here only the app's side is: which files go to it, with what path.
     */
    static String chdKey(byte[] chd) {
        if (chd == null || chd.length < 124 || !new String(chd, 0, 8, StandardCharsets.US_ASCII).equals("MComprHD")
            || rbe32(chd, 12) != 5 || rbe32(chd, 16) != 0)
            return null;
        int hunkBytes = (int)rbe32(chd, 56), hunks = (int)(rbe32(chd, 36) / hunkBytes), map = (int)rbe32(chd, 44);
        ByteArrayOutputStream raw = new ByteArrayOutputStream();
        for (int h = 0; h < hunks; h++) {
            long at = rbe32(chd, map + h * 4) * hunkBytes;
            for (int i = 0; i < hunkBytes / CHD_FRAME && at + (i + 1) * (long)CHD_FRAME <= chd.length; i++)
                raw.write(chd, (int)(at + i * CHD_FRAME), 2352);
        }
        Console.Identity id = Console.identify(Console.source(raw.toByteArray()));
        return id != null && id.console == Console.PS1 ? id.key : null;
    }

    /** An Xbox XISO: "MICROSOFT*XBOX*MEDIA" at sector 32. */
    static byte[] xiso() {
        byte[] b = new byte[0x10800];
        System.arraycopy("MICROSOFT*XBOX*MEDIA".getBytes(StandardCharsets.US_ASCII), 0, b, 0x10000, 20);
        return b;
    }

    private File file(String name, byte[] content) throws Exception {
        File f = new File(tmp.getRoot(), name);
        TestSupport.write(f, content);
        return f;
    }

    private static String crc(byte[] b) {
        CRC32 c = new CRC32();
        c.update(b);
        return String.format(Locale.ROOT, "%08X", c.getValue());
    }

    // ---- Import filter -----------------------------------------------------------------------------------------

    @Test
    public void importFilterByName() {
        assertEquals(Console.GBA, Console.byName("Game.gba"));
        assertEquals(Console.GBA, Console.byName("GAME.GBA"));
        assertEquals(Console.PS1, Console.byName("Game (Track 1).bin"));
        assertEquals(Console.PS1, Console.byName("Game.cue"));
        assertEquals(Console.PS1, Console.byName("Game.chd"));
        assertEquals(Console.N64, Console.byName("Game.z64"));
        assertEquals(Console.N64, Console.byName("Game.n64"));
        assertEquals(Console.N64, Console.byName("Game.V64"));
        assertEquals(Console.GC, Console.byName("padtest.dol"));
        assertEquals(Console.GC, Console.byName("BOOT.DOL"));
        assertEquals(Console.XBOX, Console.byName("Halo.xiso"));
        assertEquals(Console.XBOX, Console.byName("Halo.cso"));
        assertEquals(Console.XBOX, Console.byName("Halo.1.cci"));
        assertNull(Console.byName("Game.iso"));               // Xbox or PS1: the content says
        assertNull(Console.byName("Game.iso.1"));
        assertNull(Console.byName("notes.txt"));
        assertNull(Console.byName("default.xbe"));
        assertNull(Console.byName("gba"));
        assertNull(Console.byName(null));

        for (String n : new String[] { "a.gba", "a.bin", "a.cue", "a.chd", "a.iso", "a.z64", "a.n64", "a.v64",
                                       "a.dol", "a.xiso", "a.iso.1", "a.part1.iso" })
            assertTrue(n, Console.importable(n));
        for (String n : new String[] { "a.txt", "a.zip", "a.sav", "a.xbe", "a", "" })
            assertFalse(n, Console.importable(n));
    }

    @Test
    public void isoIsToldApartByContent() throws Exception {
        assertEquals(Console.XBOX, Console.detect(file("Halo.iso", xiso())));
        assertEquals(Console.PS1, Console.detect(file("Game.iso", ps1(false, "BOOT = cdrom:\\SLUS_005.94;1\n",
                                                                    "PLAYSTATION"))));
        assertEquals(Console.PS1, Console.detect(file("Raw.iso", ps1(true, null, "PLAYSTATION"))));
        assertNull(Console.detect(file("Other.iso", ps1(false, null, "WIN32"))));   // another ISO 9660 disc
        assertNull(Console.detect(file("Empty.iso", new byte[100])));
        assertEquals(Console.GBA, Console.detect(new File(tmp.getRoot(), "missing.gba")));   // by name alone
    }

    // ---- Title key ---------------------------------------------------------------------------------------------

    @Test
    public void gbaKeyIsGameCodeAndCrc() throws Exception {
        byte[] rom = gba("AXVE");
        Console.Identity id = Console.identify(file("Game.gba", rom));
        assertNotNull(id);
        assertEquals(Console.GBA, id.console);
        assertEquals("AXVE-" + crc(rom), id.key);
        assertEquals("gba-AXVE-" + crc(rom), id.packName());

        Console.Identity odd = Console.identify(file("Homebrew.gba", gba("a\0 1")));
        assertTrue(odd.key, odd.key.startsWith("___1-"));

        byte[] bad = gba("AXVE");
        bad[0xBD] ^= 1;
        assertNull(Console.identify(file("Bad.gba", bad)));
    }

    @Test
    public void n64KeyIsTheSameInEveryByteOrder() throws Exception {
        String[] ext = { "z64", "v64", "n64" };
        for (int order = 0; order < 3; order++) {
            Console.Identity id = Console.identify(file("Game." + ext[order], n64(order)));
            assertNotNull(ext[order], id);
            assertEquals(Console.N64, id.console);
            assertEquals("NSME-635A2BFF", id.key);
        }
    }

    /** XBA-259: a DOL's key is its CRC32; a header that does not hold up is no DOL. */
    @Test
    public void gcKeyIsTheDolCrc() throws Exception {
        byte[] d = dol();
        Console.Identity id = Console.identify(file("padtest.dol", d));
        assertNotNull(id);
        assertEquals(Console.GC, id.console);
        assertEquals("DOL-" + crc(d), id.key);
        assertEquals("gc-DOL-" + crc(d), id.packName());
        assertEquals(Console.GC, Console.ofKey(id.packName()));
        assertEquals("GC", Console.GC.badge());
        assertTrue(Console.GC.playable() && Console.GC.directLaunch());
        assertTrue(Console.GC.prepares());   // XBA-264
        assertTrue(Console.GC.hasSaveStates());   // XBA-264
        assertEquals(Console.GC, Console.fromPack("gc"));

        byte[] entryOut = dol();
        be32(entryOut, 0xE0, 0x80003000L);   // before the text section
        assertNull(Console.identify(file("a.dol", entryOut)));
        byte[] tooLong = dol();
        be32(tooLong, 0x90, 0x10FF);        // text 0 past the end of the file
        assertNull(Console.identify(file("b.dol", tooLong)));
        byte[] padding = dol();
        padding[0xF0] = 1;
        assertNull(Console.identify(file("c.dol", padding)));
        assertNull(Console.identify(file("d.dol", new byte[0x400])));   // no text section
        assertNull(Console.identify(file("e.dol", new byte[0x80])));    // shorter than a header
    }

    @Test
    public void ps1KeyIsTheSerial() throws Exception {
        Console.Identity id = Console.identify(file("Game.iso", ps1(false, "BOOT = cdrom:\\SLUS_005.94;1\r\nTCB = 4\r\n",
                                                                     "PLAYSTATION")));
        assertEquals(Console.PS1, id.console);
        assertEquals("SLUS-00594", id.key);

        file("Game (Track 1).bin", ps1(true, "BOOT=cdrom:\\scus_944.26;1\n", "PLAYSTATION"));
        File cue = file("Game.cue", "FILE \"Game (Track 1).bin\" BINARY\n  TRACK 01 MODE2/2352\n"
                                    .getBytes(StandardCharsets.US_ASCII));
        assertEquals("SCUS-94426", Console.identify(new File(tmp.getRoot(), "Game (Track 1).bin")).key);
        Console.Identity viaCue = Console.identify(cue);
        assertEquals(Console.PS1, viaCue.console);
        assertEquals("SCUS-94426", viaCue.key);

        String exe = Console.identify(file("Homebrew.bin", ps1(true, "BOOT = cdrom:\\PSX.EXE;1\n", "PLAYSTATION"))).key;
        assertTrue(exe, exe.matches("PSX-[0-9A-F]{8}"));
        assertTrue(Console.identify(file("NoCnf.iso", ps1(false, null, "PLAYSTATION"))).key.startsWith("PSX-"));

        assertEquals("SLES-12345", Console.ps1Serial("BOOT = cdrom0:\\SLES_123.45;1"));
        assertNull(Console.ps1Serial("BOOT = cdrom:\\MAIN.EXE;1"));
        assertNull(Console.ps1Serial("VMODE = NTSC"));
    }

    /**
     * XRECOMP-11: a PlayStation 2 disc is a « PLAYSTATION » ISO 9660 volume too, whose SYSTEM.CNF boots with BOOT2.
     * It was taken for a PS1 disc without a serial (« PSX-… »), and its Prepare failed on a missing PSX.EXE. It has
     * no identity (no game of the app's), raw or cooked, through its .cue, as a plain .iso; isPs2Disc names it.
     */
    @Test
    public void aPlayStation2DiscIsNotAPs1Game() throws Exception {
        String cnf = "BOOT2 = cdrom0:\\SLES_123.45;1\r\nVER = 1.00\r\nVMODE = PAL\r\n";
        File bin = file("Racer (Track 1).bin", ps1(true, cnf, "PLAYSTATION"));
        File cue = file("Racer.cue", "FILE \"Racer (Track 1).bin\" BINARY\n  TRACK 01 MODE2/2352\n"
                                     .getBytes(StandardCharsets.US_ASCII));
        File iso = file("Racer.iso", ps1(false, cnf, "PLAYSTATION"));
        assertNull(Console.identify(bin));
        assertNull(Console.identify(cue));
        assertNull(Console.identify(iso));
        assertNull(Console.sniffIso(iso));
        assertNull(Console.detect(iso));
        assertTrue(Console.isPs2Disc(Console.source(ps1(true, cnf, "PLAYSTATION"))));
        assertTrue(Console.isPs2Disc(Console.source(ps1(false, cnf, "PLAYSTATION"))));

        // A PS1 disc stays one: a serial, PSX.EXE, no SYSTEM.CNF, and a BOOT line next to a BOOT2 one.
        for (String ps1Cnf : new String[] { "BOOT = cdrom:\\SLUS_005.94;1\r\n", "BOOT = cdrom:\\PSX.EXE;1\n", "TCB=4\n",
                                            null, "BOOT2 = cdrom0:\\A.ELF;1\r\nBOOT = cdrom:\\SLUS_005.94;1\r\n" }) {
            assertFalse(String.valueOf(ps1Cnf), Console.isPs2Disc(Console.source(ps1(true, ps1Cnf, "PLAYSTATION"))));
            assertEquals(Console.PS1, Console.identify(Console.source(ps1(true, ps1Cnf, "PLAYSTATION"))).console);
        }
        assertFalse(Console.isPs2Disc(Console.source(ps1(true, cnf, "WIN32"))));   // another CD
        assertFalse(Console.isPs2Disc(Console.source(new byte[4096])));

        assertTrue(Console.ps2Cnf(cnf));
        assertTrue(Console.ps2Cnf("boot2=cdrom0:\\X.ELF;1"));
        assertFalse(Console.ps2Cnf("BOOT = cdrom:\\SLUS_005.94;1\r\nTCB = 4\r\n"));
        assertFalse(Console.ps2Cnf(""));
        assertFalse(Console.ps2Cnf(null));
    }

    /**
     * A .chd (XBA-159) goes to the native CHD reader with its path, by content (the « MComprHD » magic, whatever its
     * name), and its key is the one the same disc has as a .bin.
     */
    @Test
    public void chdKeyComesFromTheNativeReader() throws Exception {
        byte[] bin = ps1(true, "BOOT = cdrom:\\SLUS_005.94;1\r\nTCB = 4\r\n", "PLAYSTATION");
        File disc = file("Game.chd", chd(bin));
        File renamed = file("Game.img", chd(bin));
        java.util.List<String> asked = new java.util.ArrayList<>();
        Console.chdReader = path -> {
            asked.add(path);
            try {
                return chdKey(java.nio.file.Files.readAllBytes(new File(path).toPath()));
            } catch (java.io.IOException e) {
                return null;
            }
        };
        Console.Identity id = Console.identify(disc);
        assertNotNull(id);
        assertEquals(Console.PS1, id.console);
        assertEquals("SLUS-00594", id.key);
        assertEquals(Console.identify(file("Game.bin", bin)).key, id.key);
        assertEquals("ps1-SLUS-00594", id.packName());
        assertEquals(java.util.Collections.singletonList(disc.getPath()), asked);
        assertEquals("SLUS-00594", Console.identify(renamed).key);

        // Another CD's CHD (no PLAYSTATION volume): no key.
        assertNull(Console.identify(file("Other.chd", chd(ps1(true, "BOOT = cdrom:\\SLUS_005.94;1\r\n", "WIN32")))));
        // Bytes with no path for native code (a test's Source): not read.
        asked.clear();
        assertNull(Console.identify(Console.source(chd(bin))));
        assertTrue(asked.isEmpty());
        // A key that cannot name a pack folder is refused.
        Console.chdReader = path -> "../x";
        assertNull(Console.identify(disc));
        // Without the native library (a JVM, an APK built without it): an « other file », as before.
        Console.chdReader = path -> null;
        assertNull(Console.identify(disc));
        assertNull(Ps1Native.titleKey(disc.getPath()));   // no libxba_import.so on the JVM
    }

    // ---- GameCube (XBA-261) ------------------------------------------------------------------------------------

    /** A GameCube disc's start: game code, maker, disc number, revision, magic 0xC2339F3D at 0x1C, padding. */
    static byte[] gcDisc(String id, int disc, int rev, int size) {
        byte[] b = new byte[size];
        System.arraycopy(id.getBytes(StandardCharsets.US_ASCII), 0, b, 0, 6);
        b[6] = (byte)disc;
        b[7] = (byte)rev;
        b[0x1C] = (byte)0xC2;
        b[0x1D] = 0x33;
        b[0x1E] = (byte)0x9F;
        b[0x1F] = 0x3D;
        for (int i = 0x440; i < size; i++)
            b[i] = (byte)(i * 13 + (i >> 9));
        return b;
    }

    private static void le(byte[] b, int at, long v, int n) {
        for (int i = 0; i < n; i++)
            b[at + i] = (byte)(v >> (8 * i));
    }

    /** A GCZ of iso: blocks of block bytes, zlib unless stored is set (stored blocks carry the top bit). */
    static byte[] gcz(byte[] iso, int block, boolean stored) {
        int n = (iso.length + block - 1) / block;
        ByteArrayOutputStream data = new ByteArrayOutputStream();
        byte[] head = new byte[32 + 12 * n];
        for (int i = 0; i < n; i++) {
            byte[] raw = java.util.Arrays.copyOfRange(iso, i * block, (i + 1) * block);
            byte[] d = raw;
            if (!stored) {
                java.util.zip.Deflater z = new java.util.zip.Deflater(9);
                z.setInput(raw);
                z.finish();
                byte[] buf = new byte[block + 1024];
                d = java.util.Arrays.copyOf(buf, z.deflate(buf));
                z.end();
            }
            le(head, 32 + 8 * i, data.size() | (stored ? 1L << 63 : 0), 8);
            java.util.zip.Adler32 a = new java.util.zip.Adler32();
            a.update(d);
            le(head, 32 + 8 * n + 4 * i, a.getValue(), 4);
            data.write(d, 0, d.length);
        }
        le(head, 0, 0xB10BC001L, 4);
        le(head, 8, data.size(), 8);
        le(head, 16, iso.length, 8);
        le(head, 24, block, 4);
        le(head, 28, n, 4);
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        out.write(head, 0, head.length);
        byte[] d = data.toByteArray();
        out.write(d, 0, d.length);
        return out.toByteArray();
    }

    @Test
    public void gameCubeImportFilterAndKeys() throws Exception {
        for (String n : new String[] { "Game.gcm", "Game.RVZ", "Game.gcz", "Game.wia" })
            assertEquals(n, Console.GC, Console.byName(n));
        assertTrue(Console.importable("a.rvz") && Console.importable("a.gcm") && Console.importable("a.gcz"));
        assertEquals(Console.XBOX, Console.byName("Game.ciso"));   // an Xbox CISO unless its content says otherwise
        byte[] iso = gcDisc("GALE01", 0, 0, 0x10000);
        assertEquals(Console.GC, Console.detect(file("Melee.iso", iso)));   // after the Xbox and PS1 checks
        Console.Identity id = Console.identify(file("Melee.iso", iso));
        assertEquals(Console.GC, id.console);
        assertEquals("GALE01-0", id.key);
        assertEquals("gc-GALE01-0", id.packName());
        assertEquals("GXXE01-2-D2", Console.identify(file("Disc2.gcm", gcDisc("GXXE01", 1, 2, 0x1000))).key);
        assertEquals("G___01-0", Console.identify(file("Odd.gcm", gcDisc("G?x 01", 0, 0, 0x1000))).key);
        // GCZ: block 0 inflated, or stored
        assertEquals("GALE01-0", Console.identify(file("Melee.gcz", gcz(iso, 0x4000, false))).key);
        assertEquals("GALE01-0", Console.identify(file("Stored.gcz", gcz(iso, 0x4000, true))).key);
        // CISO: "CISO", block size, map; block 0 after the 0x8000-byte header
        byte[] ciso = new byte[0x8000 + 0x8000];
        System.arraycopy("CISO".getBytes(StandardCharsets.US_ASCII), 0, ciso, 0, 4);
        le(ciso, 4, 0x8000, 4);
        ciso[8] = 1;
        System.arraycopy(iso, 0, ciso, 0x8000, 0x8000);
        assertEquals("GALE01-0", Console.identify(file("Melee.ciso", ciso)).key);
        assertEquals(Console.GC, Console.detect(file("Melee.ciso", ciso)));
        // RVZ / WIA: the disc's first 0x80 bytes at 0x58 of the header
        byte[] rvz = new byte[0x200];
        System.arraycopy("RVZ\u0001".getBytes(StandardCharsets.ISO_8859_1), 0, rvz, 0, 4);
        System.arraycopy(iso, 0, rvz, 0x58, 0x80);
        assertEquals("GALE01-0", Console.identify(file("Melee.rvz", rvz)).key);
        rvz[0] = 'W';
        rvz[1] = 'I';
        rvz[2] = 'A';
        assertEquals("GALE01-0", Console.identify(file("Melee.wia", rvz)).key);
        // not GameCube
        byte[] bad = iso.clone();
        bad[0x1F] = 0;
        assertNull(Console.identify(file("Bad.gcm", bad)));
        assertNull(Console.detect(file("Bad.iso", bad)));
    }

    // ---- Xbox 360 (XBA-280): tests/recomp_pack's test_x360 ----------------------------------------------------

    private static void le32(byte[] b, int o, long v) {
        b[o] = (byte) v;
        b[o + 1] = (byte) (v >> 8);
        b[o + 2] = (byte) (v >> 16);
        b[o + 3] = (byte) (v >> 24);
    }

    /** An XEX2 header whose execution info (at 0x20) has the title id. */
    static byte[] xex(long tid) {
        byte[] x = new byte[0x200];
        x[0] = 'X';
        x[1] = 'E';
        x[2] = 'X';
        x[3] = '2';
        be32(x, 20, 1);
        be32(x, 24, 0x00040006L);
        be32(x, 28, 0x20);
        be32(x, 0x20, 0x11223344L);
        be32(x, 0x20 + 12, tid);
        return x;
    }

    /** An XDVDFS volume at base: sector 32 its descriptor, root directory at sector 40 with `name` (file at 48). */
    private File xdvdfs(String fileName, long base, String name, byte[] data) throws Exception {
        File f = new File(tmp.getRoot(), fileName);
        try (java.io.RandomAccessFile raf = new java.io.RandomAccessFile(f, "rw")) {
            byte[] vd = new byte[0x800];
            byte[] magic = "MICROSOFT*XBOX*MEDIA".getBytes(StandardCharsets.US_ASCII);
            System.arraycopy(magic, 0, vd, 0, 20);
            le32(vd, 20, 40);
            le32(vd, 24, 0x800);
            System.arraycopy(magic, 0, vd, 0x7EC, 20);
            byte[] dir = new byte[0x800];
            java.util.Arrays.fill(dir, (byte) 0xFF);
            for (int i = 0; i < 14; i++)
                dir[i] = 0;
            le32(dir, 4, 48);
            le32(dir, 8, data.length);
            dir[12] = 0x20;
            dir[13] = (byte) name.length();
            System.arraycopy(name.getBytes(StandardCharsets.US_ASCII), 0, dir, 14, name.length());
            raf.seek(base + 0x10000L);
            raf.write(vd);
            raf.seek(base + 40 * 2048L);
            raf.write(dir);
            raf.seek(base + 48 * 2048L);
            raf.write(data);
        }
        return f;
    }

    @Test
    public void xbox360ImportFilterAndKeys() throws Exception {
        assertEquals(Console.X360, Console.byName("default.xex"));
        assertTrue(Console.importable("Game.XEX"));
        assertEquals("360", Console.X360.badge());
        assertTrue(Console.X360.playable() && Console.X360.directLaunch());
        assertEquals(Console.X360, Console.fromPack("x360"));
        assertEquals(Console.X360, Console.ofKey("x360-X360-4D5307E6-00000000"));
        byte[] x = xex(0x4D5307E6L);
        java.util.zip.CRC32 crc = new java.util.zip.CRC32();
        crc.update(x, 0x20, 24);
        String want = String.format(java.util.Locale.ROOT, "X360-4D5307E6-%08X", crc.getValue());
        Console.Identity id = Console.identify(file("default.xex", x));
        assertEquals(Console.X360, id.console);
        assertEquals(want, id.key);
        assertEquals("x360-" + want, id.packName());
        // an XGD3 image (game partition at 0x2080000, sparse) and an extracted one: default.xex's key
        File xgd3 = xdvdfs("Game.iso", 0x2080000L, "default.xex", x);
        assertEquals(Console.X360, Console.detect(xgd3));
        assertEquals(want, Console.identify(xgd3).key);
        File extracted = xdvdfs("Game360.xiso", 0, "DEFAULT.XEX", x);
        assertEquals(Console.X360, Console.detect(extracted));
        // XBA-282: the 360 prepares; PrepareService copies default.xex out of a disc document at the place found here
        assertTrue(Console.X360.prepares());
        try (java.io.FileInputStream in = new java.io.FileInputStream(xgd3)) {
            long[] at = Console.x360DiscXex(Console.source(in.getChannel()));
            assertEquals(0x2080000L + 48 * 2048L, at[0]);
            assertEquals(x.length, at[1]);
        }
        // an Xbox image (default.xbe) stays the Xbox's
        File xbox = xdvdfs("Xbox.iso", 0, "default.xbe", new byte[] { 'X', 'B', 'E', 'H' });
        assertEquals(Console.XBOX, Console.detect(xbox));
        assertNull(Console.identify(xbox));
    }

    @Test
    public void xboxGamesAndOthersHaveNoKey() throws Exception {
        assertNull(Console.identify(file("Halo.iso", xiso())));
        assertNull(Console.identify(file("default.xbe", TestSupport.xbe(0x4D530004, "Halo"))));
        Console.chdReader = path -> chdKey("MComprHD".getBytes(StandardCharsets.US_ASCII));
        assertNull(Console.identify(file("Game.chd", "MComprHD".getBytes(StandardCharsets.US_ASCII))));
        assertNull(Console.identify(file("Loop.cue", "FILE \"Loop.cue\" BINARY\n".getBytes(StandardCharsets.US_ASCII))));
        assertNull(Console.identify(new File(tmp.getRoot(), "missing.gba")));
        assertNull(Console.identify(tmp.getRoot()));
    }

    @Test
    public void packDirNames() {
        assertEquals("4D530004", Console.packDirName(Console.XBOX, "0x4d530004"));
        assertEquals("ps1-SLUS-00594", Console.packDirName(Console.PS1, "SLUS-00594"));
        assertNull(Console.packDirName(Console.GBA, "../x"));
        assertNull(Console.packDirName(Console.GBA, ""));
        assertNull(Console.packDirName(null, "A"));
    }

    // ---- pack.json and dispatch --------------------------------------------------------------------------------

    @Test
    public void consoleField() {
        assertEquals(Console.XBOX, Console.fromPack(null));
        assertEquals(Console.XBOX, Console.fromPack(""));
        assertEquals(Console.XBOX, Console.fromPack("xbox"));
        assertEquals(Console.GBA, Console.fromPack("gba"));
        assertEquals(Console.PS1, Console.fromPack("ps1"));
        assertEquals(Console.N64, Console.fromPack("n64"));
        assertNull(Console.fromPack("GBA"));
        assertNull(Console.fromPack("snes"));
    }

    /** A pack for a game of another console, as a future Prepare writes it. */
    private File writeConsolePack(Console c, String key, String console, int libSize) throws Exception {
        File dir = Pack.packDir(tmp.getRoot(), c, key);
        TestSupport.write(new File(dir, "libtitle.so"), new byte[libSize]);
        JSONObject o = new JSONObject();
        o.put("format", 1);
        o.put("console", console);
        o.put("title_key", key);
        o.put("abi", "arm64-v8a");
        o.put("shell_abi", Pack.SHELL_ABI);
        o.put("lib", "libtitle.so");
        o.put("lib_size", libSize);
        TestSupport.write(new File(dir, "pack.json"), o.toString());
        return dir;
    }

    @Test
    public void oldXboxPackStillValid() throws Exception {
        File files = tmp.getRoot();
        TestSupport.writePack(files, "4D530004", 10);         // no console field
        assertEquals(Pack.Check.VALID, Pack.check(files, "4D530004"));
        assertEquals(Pack.Check.VALID, Pack.check(files, Console.XBOX, "4D530004"));

        File json = new File(Pack.packDir(files, "4D530004"), "pack.json");
        JSONObject o = new JSONObject(PrepareProtocol.readText(json, 1 << 16));
        o.put("console", "xbox");
        TestSupport.write(json, o.toString());
        assertEquals(Pack.Check.VALID, Pack.check(files, "4D530004"));
        o.put("console", "gba");
        TestSupport.write(json, o.toString());
        assertEquals(Pack.Check.WRONG_CONSOLE, Pack.check(files, "4D530004"));
    }

    @Test
    public void consolePackCheck() throws Exception {
        File files = tmp.getRoot();
        assertEquals(Pack.Check.NO_PACK, Pack.check(files, Console.GBA, "AXVE-00000001"));
        File dir = writeConsolePack(Console.GBA, "AXVE-00000001", "gba", 64);
        assertEquals("gba-AXVE-00000001", dir.getName());
        assertEquals(Pack.Check.VALID, Pack.check(files, Console.GBA, "AXVE-00000001"));
        assertEquals(Pack.Check.NO_TITLE_ID, Pack.check(files, Console.GBA, "../.."));

        writeConsolePack(Console.GBA, "AXVE-00000001", "n64", 64);         // the pack says another console
        assertEquals(Pack.Check.WRONG_CONSOLE, Pack.check(files, Console.GBA, "AXVE-00000001"));
        writeConsolePack(Console.GBA, "AXVE-00000001", "", 64);            // no console: an Xbox pack's
        assertEquals(Pack.Check.WRONG_CONSOLE, Pack.check(files, Console.GBA, "AXVE-00000001"));

        File json = new File(writeConsolePack(Console.N64, "NSME-635A2BFF", "n64", 8), "pack.json");
        JSONObject o = new JSONObject(PrepareProtocol.readText(json, 1 << 16));
        o.put("title_key", "NSME-00000000");
        TestSupport.write(json, o.toString());
        assertEquals(Pack.Check.WRONG_TITLE, Pack.check(files, Console.N64, "NSME-635A2BFF"));
        o.put("title_key", "NSME-635A2BFF");
        o.put("lib_size", 9);
        TestSupport.write(json, o.toString());
        assertEquals(Pack.Check.LIB_SIZE, Pack.check(files, Console.N64, "NSME-635A2BFF"));
    }

    @Test
    public void routeDispatchesByConsole() throws Exception {
        File files = new File(tmp.getRoot(), "files");
        byte[] rom = gba("XRCT");
        File game = file("Game.gba", rom);
        String key = "XRCT-" + crc(rom);

        Pack.Route r = Pack.route(files, game);
        assertEquals(Console.GBA, r.console);
        assertEquals(key, r.key);
        assertEquals(Pack.Check.NO_PACK, r.check);                  // the launcher offers Prepare

        File dir = Pack.packDir(files, Console.GBA, key);
        TestSupport.write(new File(dir, "libtitle.so"), new byte[64]);
        TestSupport.write(new File(dir, "pack.json"),
                          "{\"format\":1,\"console\":\"gba\",\"title_key\":\"" + key + "\",\"abi\":\"arm64-v8a\","
                          + "\"shell_abi\":" + Pack.SHELL_ABI + ",\"lib\":\"libtitle.so\",\"lib_size\":64}");
        assertEquals(Pack.Check.VALID, Pack.route(files, game).check);

        Pack.Route p = Pack.route(files, file("Game.iso", ps1(false, "BOOT = cdrom:\\SLUS_005.94;1\n", "PLAYSTATION")));
        assertEquals(Console.PS1, p.console);
        assertEquals("SLUS-00594", p.key);
        assertEquals(Console.N64, Pack.route(files, file("Game.v64", n64(1))).console);

        // The Xbox path, unchanged: a game folder by its default.xbe's title ID, an image by name or content.
        File folder = new File(tmp.getRoot(), "halo");
        TestSupport.write(new File(folder, "default.xbe"), TestSupport.xbe(0x4D530004, "Halo"));
        TestSupport.writePack(files, "4D530004", 10);
        Pack.Route x = Pack.route(files, folder);
        assertEquals(Console.XBOX, x.console);
        assertEquals("4D530004", x.key);
        assertEquals(Pack.Check.VALID, x.check);
        Pack.Route xi = Pack.route(files, file("Halo.iso", xiso()));
        assertEquals(Console.XBOX, xi.console);
        assertNull(xi.key);

        assertNull(Pack.route(files, file("notes.txt", new byte[10])));
        assertNull(Pack.route(files, new File(tmp.getRoot(), "empty-folder")));
        assertNull(Pack.route(files, null));
    }
}
