package fr.adserver.xrecomp;

import android.util.Log;

import org.json.JSONException;
import org.json.JSONObject;

import java.io.File;
import java.io.IOException;
import java.io.RandomAccessFile;
import java.nio.charset.StandardCharsets;
import java.time.Instant;
import java.time.format.DateTimeParseException;
import java.util.Collections;
import java.util.HashMap;
import java.util.Iterator;
import java.util.Map;

/**
 * What is known of how each game really plays (docs/android/app-shell.md « Real state of a game »): the last grade
 * « Check my library » gave it (check/compat-results.jsonl) and how its last sessions went (files/play_evidence.json:
 * the longest one, and how many in a row ended in a crash soon after the start). {@link PlayState} turns it into the
 * state the library shows. Nothing here leaves the device.
 */
final class PlayEvidence {
    private PlayEvidence() {}

    static final String FILE = "play_evidence.json";
    /** The end of the check's report that is read: the newest lines, far more than one per game. */
    static final int REPORT_TAIL = 1 << 20;
    /** A crash this soon after the start: the game never got going. */
    static final long EARLY_MS = 90_000;

    /** One game's evidence; the times are System.currentTimeMillis, 0 for never. */
    static final class Of {
        /** The last check's stage (LibraryCheck.STAGES), "" when it was never started by one, and when. */
        String stage = "";
        long stageAt;
        /** The longest time on screen of one session since the game was last prepared, and when it ended. */
        long longestMs, longestAt;
        /** Sessions in a row that crashed within EARLY_MS, and when the last did. */
        int earlyCrashes;
        long crashAt;
    }

    static final Of NONE = new Of();

    static File file(File filesDir) {
        return new File(filesDir, FILE);
    }

    /** Every game's evidence, by library key. */
    static Map<String, Of> read(File filesDir) {
        Map<String, Of> m = new HashMap<>();
        JSONObject games = sessions(filesDir);
        for (Iterator<String> it = games.keys(); it.hasNext();) {
            String k = it.next();
            JSONObject o = games.optJSONObject(k);
            if (o == null)
                continue;
            Of e = new Of();
            e.longestMs = o.optLong("longest_ms", 0);
            e.longestAt = o.optLong("longest_at", 0);
            e.earlyCrashes = o.optInt("early_crashes", 0);
            e.crashAt = o.optLong("crash_at", 0);
            m.put(k, e);
        }
        for (Map.Entry<String, Of> g : grades(LibraryCheck.resultsFile(filesDir)).entrySet()) {
            Of e = m.computeIfAbsent(g.getKey(), k -> new Of());
            e.stage = g.getValue().stage;
            e.stageAt = g.getValue().stageAt;
        }
        return m;
    }

    // ---- The check's grades -----------------------------------------------------------------------------------------

    private static String gradesStamp = "";
    private static Map<String, Of> gradesRead = Collections.emptyMap();

    /** The last grade of each title in the report; read again only when the file changed. */
    private static synchronized Map<String, Of> grades(File f) {
        String stamp = f.getPath() + ":" + f.length() + ":" + f.lastModified();
        if (!stamp.equals(gradesStamp)) {
            gradesRead = f.isFile() ? parse(tail(f)) : Collections.emptyMap();
            gradesStamp = stamp;
        }
        return gradesRead;
    }

    private static String tail(File f) {
        try (RandomAccessFile in = new RandomAccessFile(f, "r")) {
            long from = Math.max(0, in.length() - REPORT_TAIL);
            byte[] b = new byte[(int)(in.length() - from)];
            in.seek(from);
            in.readFully(b);
            return new String(b, StandardCharsets.UTF_8);   // (a line cut at the start does not parse: skipped)
        } catch (IOException e) {
            Log.w(LibraryCheck.TAG, "evidence: cannot read the check's report: " + e);
            return "";
        }
    }

    /** The last grade per title ID of the report's lines. A title the check could not start has no grade. */
    static Map<String, Of> parse(String lines) {
        Map<String, Of> m = new HashMap<>();
        for (String line : lines.split("\n")) {
            JSONObject o;
            try {
                o = new JSONObject(line);
            } catch (JSONException e) {
                continue;
            }
            String tid = o.optString("title_id", "").trim().toUpperCase(java.util.Locale.ROOT);
            String stage = o.optString("stage", "");
            if (tid.isEmpty() || stage.isEmpty())
                continue;
            if (o.optString("blocker", "").startsWith("not booted")) {
                m.remove(tid);
                continue;
            }
            Of e = new Of();
            e.stage = stage;
            try {
                e.stageAt = Instant.parse(o.optString("time", "")).toEpochMilli();
            } catch (DateTimeParseException x) {
                e.stageAt = 0;
            }
            m.put(tid, e);
        }
        return m;
    }

    // ---- The sessions -----------------------------------------------------------------------------------------------

    private static JSONObject sessions(File filesDir) {
        File f = file(filesDir);
        if (!f.isFile())
            return new JSONObject();
        try {
            return new JSONObject(PrepareProtocol.readText(f, 4 << 20));
        } catch (IOException | JSONException e) {
            Log.w(LibraryCheck.TAG, "evidence: " + f + " unreadable: " + e);
            return new JSONObject();
        }
    }

    /**
     * A session of key ended: onScreenMs on screen, crashed or not. A new preparation (preparedAt after what is known)
     * starts the count again: another build of the game plays now.
     */
    static void sessionEnded(File filesDir, String key, long now, long onScreenMs, boolean crashed, long preparedAt) {
        if (key == null || key.isEmpty())
            return;
        JSONObject all = sessions(filesDir);
        JSONObject o = all.optJSONObject(key);
        if (o == null || preparedAt > Math.max(o.optLong("longest_at", 0), o.optLong("crash_at", 0)))
            o = new JSONObject();
        try {
            if (onScreenMs >= o.optLong("longest_ms", 0) && !(crashed && onScreenMs < EARLY_MS))
                o.put("longest_ms", onScreenMs).put("longest_at", now);
            if (crashed && onScreenMs < EARLY_MS)
                o.put("early_crashes", o.optInt("early_crashes", 0) + 1).put("crash_at", now);
            else
                o.put("early_crashes", 0);
            all.put(key, o);
            Library.writeAtomically(file(filesDir), all.toString() + "\n");
        } catch (IOException | JSONException e) {
            Log.w(LibraryCheck.TAG, "evidence: cannot keep the session: " + e);
        }
    }
}
