package fr.adserver.xrecomp;

import android.util.Log;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.IOException;
import java.io.RandomAccessFile;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardOpenOption;
import java.text.Normalizer;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collection;
import java.util.HashSet;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Locale;
import java.util.Set;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/**
 * What a failed Prepare's report may say about the player's files: nothing but their type. prepare.log names the
 * game's source on almost every line (the command, tools.prepare's errors, the copies made of a content:// document),
 * so it is masked harder than CrashReport.scrub does: no folder and no file name of the player's, on shared storage, an
 * SD card, a content:// or network address or a home folder (« &lt;path>/&lt;name>.iso »). The app's own folders
 * (« &lt;app:…>/files/… »), the system's, and the names of our own files (default.xbe, x.py) stay.
 *
 * Two ways at once: the names PrepareService noted when the Prepare started ({@link #note}: what it was given to
 * read), replaced wherever they appear; and the shape of a path. A name with spaces has no sure end in a log line, so
 * a path goes on until something that cannot be part of it: too much is masked rather than too little.
 *
 * It fails closed: {@link #log} and {@link #message} give null when anything goes wrong or a path is still there, and
 * the report leaves without. The macOS launcher's PrepareMask.swift is the same, with the same test vectors.
 */
final class PrepareMask {
    private static final String TAG = "xba";
    /** Beside prepare.log: the sources of that Prepare, one per line. Never sent. */
    static final String SOURCES = "sources";
    /** Read of a log at most: its first CrashReport.LOG_HEAD and its end, cut between lines. */
    static final int READ_MAX = 8 * CrashReport.LOG_MAX;
    /** A longer line is cut before it is masked. */
    static final int LINE_MAX = 16 * 1024;

    /** Names looked for outside paths, at most (a desktop log can list thousands of files). */
    static final int NAMES_MAX = 64;

    private PrepareMask() {}

    /** The masking itself; a field so the tests can make it fail. */
    interface Masker {
        String mask(String text, Collection<String> sources);
    }

    static final Masker MASK = PrepareMask::mask;
    static Masker masker = MASK;

    // ---- The report's two texts --------------------------------------------------------------------------------

    /** prepare.log, masked; null when there is none, it cannot be read, or it could not be masked. */
    static byte[] log(File log) {
        try {
            byte[] raw = read(log, READ_MAX);
            if (raw == null || raw.length == 0)
                return null;
            String s = checked(new String(raw, StandardCharsets.UTF_8), sources(log));
            return s == null ? null : s.getBytes(StandardCharsets.UTF_8);
        } catch (IOException | RuntimeException | StackOverflowError | OutOfMemoryError e) {
            Log.w(TAG, "report: prepare.log left out: " + e.getClass().getSimpleName());
            return null;
        }
    }

    /** The failure's message, masked; null when it could not be. */
    static String message(String msg, File log) {
        try {
            return checked(msg, sources(log));
        } catch (RuntimeException | StackOverflowError | OutOfMemoryError e) {
            return null;
        }
    }

    private static String checked(String text, Collection<String> sources) {
        String s = masker.mask(text, sources);
        if (s == null || ROOTS.matcher(s).find() || OPEN_URI.matcher(s).find()) {
            Log.w(TAG, "report: a path is left after masking: text left out");
            return null;
        }
        return s;
    }

    // ---- Sources -----------------------------------------------------------------------------------------------

    /** Notes what a Prepare reads (a path, a content:// address, a document's or a track's name) in statusDir. */
    static synchronized void note(File statusDir, boolean first, String... names) {
        StringBuilder b = new StringBuilder();
        for (String n : names)
            if (n != null && !n.isEmpty())
                b.append(n.replace('\n', ' ').replace('\r', ' ')).append('\n');
        try {
            File f = new File(statusDir, SOURCES);
            if (first)
                Files.write(f.toPath(), b.toString().getBytes(StandardCharsets.UTF_8));
            else
                Files.write(f.toPath(), b.toString().getBytes(StandardCharsets.UTF_8), StandardOpenOption.CREATE,
                            StandardOpenOption.APPEND);
        } catch (IOException | RuntimeException e) {
            Log.w(TAG, "prepare: cannot note its source: " + e.getClass().getSimpleName());
        }
    }

    /** A list that is there and cannot be read throws: a name it holds could get through. */
    private static List<String> sources(File log) {
        File f = log == null || log.getParentFile() == null ? null : new File(log.getParentFile(), SOURCES);
        try {
            return f == null || !f.isFile() ? new ArrayList<>()
                                            : Arrays.asList(new String(Files.readAllBytes(f.toPath()),
                                                                       StandardCharsets.UTF_8).split("\n"));
        } catch (IOException e) {
            throw new java.io.UncheckedIOException(e);
        }
    }

    // ---- Reading ----------------------------------------------------------------------------------------------

    /** At most max bytes of f, cut between lines: half a path would not look like one. Null when there is no file. */
    static byte[] read(File f, int max) throws IOException {
        if (f == null || !f.isFile())
            return null;
        try (RandomAccessFile r = new RandomAccessFile(f, "r")) {
            long len = r.length();
            if (len <= max) {
                byte[] all = new byte[(int)len];
                r.readFully(all);
                return all;
            }
            byte[] head = new byte[Math.min(CrashReport.LOG_HEAD, max / 4)], tail = new byte[max - head.length];
            r.readFully(head);
            r.seek(len - tail.length);
            r.readFully(tail);
            int h = head.length, t = 0;
            while (h > 0 && head[h - 1] != '\n')
                h--;
            while (t < tail.length && tail[t] != '\n')
                t++;
            t = Math.min(tail.length, t + 1);
            ByteArrayOutputStream b = new ByteArrayOutputStream(max);
            b.write(head, 0, h);
            byte[] mark = ("# ---- " + (len - h - (tail.length - t)) + " bytes cut ----\n")
                    .getBytes(StandardCharsets.UTF_8);
            b.write(mark, 0, mark.length);
            b.write(tail, t, tail.length - t);
            return b.toByteArray();
        }
    }

    // ---- Masking (PrepareMask.swift: the same patterns, in the same order) --------------------------------------

    /** File types a game comes as: kept after a masked name, and what makes a bare name one of the player's. */
    private static final String GAME_EXT = "iso|xiso|xbe|xex|cue|bin|img|chd|gcm|rvz|wia|ciso|cso|gcz|dol|gba|gbc|gb"
            + "|z64|n64|v64|zip|7z|rar|pbp|ccd|mdf|m3u|nds|3ds|cia|cci|gdi|cdi|wbfs";
    /** Not « tools.xbe_parser ». */
    private static final Pattern EXT = Pattern.compile("(?i)\\.(" + GAME_EXT + ")(?![A-Za-z0-9]|_parser)");
    /** Names that are the toolkit's or every game's, never the player's. */
    private static final Set<String> OURS = new HashSet<>(Arrays.asList(
            "default.xbe", "default.xex", "disc.iso", "disc.gcm", "rom.z64", "rom.gba", "game.dol", "source.xex",
            "python-stdlib.zip", "sysroot.zip", "toolkit.zip", "prepare.log", "launcher-prepare.log"));
    /** Source and object files: a compiler's or Python's « x.py:12 » is what the report is for. */
    private static final Pattern CODE = Pattern.compile("[A-Za-z0-9_.+-]+\\.(?:py|c|h|cc|cpp|m|mm|swift|o|a|so|dylib)");

    private static final Pattern APP_DIR = Pattern.compile(
            "/data/(?:user/\\d+|data)/(fr\\.adserver\\.xrecomp[A-Za-z0-9_.]*)/");
    private static final Pattern MAC_APP_DIR = Pattern.compile(
            "(?:/Users/[^/\\n]+|~)/Library/Application Support/xboxrecomp/");
    /** Where the player's files are, whatever comes before (« -I/Users/… »). */
    private static final String ROOT = "/(?:storage|sdcard|mnt|media|Users|home|Volumes|data/media)/";
    private static final Pattern ROOTS = Pattern.compile(ROOT);
    private static final Pattern OPEN_URI = Pattern.compile("(?:content|file|smb|ftps?|sftp|nfs|davs?)://(?!<)");
    /** A path's or an address's first characters. */
    private static final Pattern START = Pattern.compile(
            "(?<![A-Za-z0-9])([A-Za-z][A-Za-z0-9+.-]{1,15}://)[^/\\s\"'<>]*"
            + "|" + ROOT
            + "|(?<![^\\s=:@('\",\\[])~?/(?=[^\\s/*])"
            + "|(?<![A-Za-z0-9])[A-Za-z]:[\\\\/]+(?i:users)[\\\\/]");
    /** The system's own folders: no name of the player's there. */
    private static final Pattern SYSTEM = Pattern.compile(
            "/(?:data/app|usr|system|system_ext|apex|vendor|product|odm|proc|sys|dev|bin|sbin|lib|lib64|etc|opt"
            + "|Applications/XRecomp\\.app|Applications/Xcode[^/ ]*\\.app|Library/Developer)/[^\\s\"']*");
    /** What ends a path: not a space, a name has those. */
    private static final String END = "\\t|: |:$|:(?=\\d+(?:[:,\\s]|$))| -> (?=[</])| copied to (?=[</])"
            + "| --[a-z][a-z-]+(?=[ =]|$)| -m tools\\.| <app:";
    private static final Pattern END_PLAIN = Pattern.compile(END);
    private static final Pattern END_SINGLE = Pattern.compile(END + "|'(?=[\\s,):;\\]]|$)");
    private static final Pattern END_DOUBLE = Pattern.compile(END + "|\"(?=[\\s,):;\\]]|$)");
    private static final Pattern SEPARATOR = Pattern.compile("[/\\\\]|%(?i:2F|3A|5C)");
    /** A game file's name without its folder: from the last thing that cannot be in it to its type. */
    private static final Pattern BARE = Pattern.compile(
            "(?<=^|[:=(\"',\\[] ?|\\.(?i:(?:" + GAME_EXT + ")) )"
            + "([^\\t\"<>|:]{0,300}?)\\.(?i:(" + GAME_EXT + "))(?![A-Za-z0-9]|_parser)");

    /** tools.prepare's own lines: what is before the message holds no name. */
    private static final Pattern PROTOCOL = Pattern.compile("^XBA_(?:PROGRESS|RESULT) .*? ?msg=");

    /** text with the player's folders and file names masked, then CrashReport.scrub's addresses and links. */
    static String mask(String text, Collection<String> sources) {
        if (text == null || text.isEmpty())
            return "";
        String[] lines = text.split("\n", -1);
        Set<String> names = new LinkedHashSet<>();
        for (String s : sources)
            addNames(names, s);
        for (int i = 0; i < lines.length; i++) {
            if (lines[i].length() > LINE_MAX)
                lines[i] = lines[i].substring(0, LINE_MAX) + " (line cut)";
            lines[i] = paths(lines[i], names);
        }
        List<Pattern> known = new ArrayList<>();
        List<String> longest = new ArrayList<>(names);   // « Halo 2 » before « Halo »
        longest.sort((a, b) -> b.length() - a.length());
        for (String n : longest)
            known.add(Pattern.compile("(?<![\\p{L}\\p{N}])" + Pattern.quote(n) + "(?![\\p{L}\\p{N}])",
                                      Pattern.CASE_INSENSITIVE | Pattern.UNICODE_CASE));
        StringBuilder out = new StringBuilder(text.length());
        for (int i = 0; i < lines.length; i++) {
            String l = lines[i];
            for (Pattern p : known)
                l = p.matcher(l).replaceAll("<name>");
            out.append(i > 0 ? "\n" : "").append(bare(l));
        }
        return CrashReport.scrub(out.toString());
    }

    /** One line's paths and addresses masked; the game files they name are added to names. */
    private static String paths(String l, Set<String> names) {
        l = APP_DIR.matcher(l).replaceAll("<app:$1>/");
        l = MAC_APP_DIR.matcher(l).replaceAll("<app:xboxrecomp>/");
        StringBuilder out = new StringBuilder();
        Matcher m = START.matcher(l), sys = SYSTEM.matcher(l);
        int at = 0;
        while (m.find(at)) {
            out.append(l, at, m.start());
            if (m.group(1) == null && sys.region(m.start(), l.length()).lookingAt()
                && !ROOTS.matcher(sys.group()).find()) {
                out.append(sys.group());
                at = sys.end();
                continue;
            }
            char before = m.start() > 0 ? l.charAt(m.start() - 1) : ' ';
            Matcher e = (before == '\'' ? END_SINGLE : before == '"' ? END_DOUBLE : END_PLAIN).matcher(l);
            int end = e.find(m.end()) ? e.start() : l.length();
            String path = l.substring(m.start(), end);
            addNames(names, path);
            if (m.group(1) != null)
                out.append(m.group(1));
            out.append("<path>").append(kept(path));
            at = end;
        }
        return out.append(l, at, l.length()).toString();
    }

    private static String lastPart(String path) {
        String[] p = SEPARATOR.split(path);
        return p.length == 0 ? "" : p[p.length - 1].trim();
    }

    /** What a masked path still says: our own file's name, or the type of the player's. */
    private static String kept(String path) {
        String last = lastPart(path);
        if (OURS.contains(last) || CODE.matcher(last).matches())
            return "/" + last;
        String ext = null;
        Matcher m = EXT.matcher(last);
        while (m.find())
            ext = m.group(1);
        return ext == null ? "" : "/<name>." + ext.toLowerCase(Locale.ROOT);
    }

    /** The file name in source (a path, an address, a name), as written and decoded, without its type. */
    private static void addNames(Set<String> names, String source) {
        if (source == null || APP_DIR.matcher(source).lookingAt() || MAC_APP_DIR.matcher(source).lookingAt())
            return;   // the app's own copy: its key, not a name
        String last = lastPart(source);
        Matcher m = EXT.matcher(last);
        int cut = -1;
        while (m.find())
            cut = m.start();
        if (cut < 0)
            return;   // a folder: its path is masked, the word alone is not worth it (often the game's title)
        if (OURS.contains(last.toLowerCase(Locale.ROOT)))
            return;
        String stem = last.substring(0, cut).trim();
        for (String n : new String[] { stem, decode(stem) })
            if (n.length() >= 3 && names.size() < NAMES_MAX) {
                names.add(Normalizer.normalize(n, Normalizer.Form.NFC));
                names.add(Normalizer.normalize(n, Normalizer.Form.NFD));
            }
    }

    private static String decode(String s) {
        try {
            return java.net.URLDecoder.decode(s.replace("+", "%2B"), "UTF-8");
        } catch (java.io.UnsupportedEncodingException | IllegalArgumentException e) {
            return s;
        }
    }

    private static String bare(String l) {
        Matcher p = PROTOCOL.matcher(l);
        if (p.find())
            return p.group() + bare(l.substring(p.end()));
        Matcher m = BARE.matcher(l);
        StringBuffer out = new StringBuffer();
        while (m.find()) {
            String whole = m.group();
            String last = whole.substring(Math.max(whole.lastIndexOf(' '), whole.lastIndexOf('/')) + 1);
            boolean folder = SEPARATOR.matcher(whole).find();
            String r = !OURS.contains(last) ? "<name>." + m.group(2).toLowerCase(Locale.ROOT)
                       : folder ? "<path>/" + last : whole.trim();
            m.appendReplacement(out, Matcher.quoteReplacement((whole.startsWith(" ") ? " " : "") + r));
        }
        return m.appendTail(out).toString();
    }
}
