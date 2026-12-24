package fr.adserver.xrecomp;

import android.content.Context;
import android.system.ErrnoException;
import android.system.OsConstants;

import java.io.FileNotFoundException;
import java.util.Locale;

/**
 * What went wrong, in the player's words, for the new interface (docs/android/app-shell.md « The new interface »):
 * what happened and what to do. The error's code and own text stay one press away: under « Technical detail » on a
 * failed Prepare, in Settings › Advanced › « Last problem » for a note.
 */
final class Trouble {
    static final String KEY_LAST = "last_trouble";
    /** The longest detail kept. */
    private static final int DETAIL_MAX = 600;

    private Trouble() {}

    /** A failed Prepare's code (tools/prepare/progress.py, PrepareRunner) → the sentence to show. */
    static int prepare(String code) {
        switch (code == null ? "" : code) {
        case "NO_XBE":
        case "BAD_XBE":
            return R.string.TROUBLE_GAME_FILES;
        case "ANALYSE_FAILED":
        case "LIFT_FAILED":
        case "COMPILE_FAILED":
        case "LINK_FAILED":
        case PrepareRunner.PACK_INVALID:
            return R.string.TROUBLE_TRANSLATION;
        case "PACK_FAILED":
        case PrepareRunner.INSTALL_FAILED:
            return R.string.TROUBLE_WRITE;
        case "NO_SPACE":
            return R.string.TROUBLE_NO_SPACE;
        case PrepareRunner.KILLED:
            return R.string.TROUBLE_MEMORY;
        case "BUSY":
            return R.string.TROUBLE_BUSY;
        case PrepareRunner.NO_TOOLS:
        case PrepareRunner.ASSET_HASH:
        case PrepareRunner.SPAWN_FAILED:
            return R.string.TROUBLE_TOOLS;
        case "NO_KEY":
            return R.string.X360_NO_KEY_NOTE;
        case PrepareRunner.UNSUPPORTED_DISC:
            return R.string.PREPARE_HINT_PS2_DISC;
        default:
            return R.string.TROUBLE_UNKNOWN;
        }
    }

    /** « COMPILE_FAILED · compile 4/5 » and the tool's own message. */
    static String detail(PrepareProtocol.Status s) {
        String head = (s.code.isEmpty() ? s.state : s.code) + (s.step > 0 ? " · " + s.id + " " + s.step + "/" + s.n : "");
        return s.msg.isEmpty() ? head : head + "\n" + s.msg;
    }

    /**
     * An error for a note: its own message with the old interface; with the new one a reason anyone can read, when
     * there is one, the message being kept for « Last problem ».
     */
    static String why(Context c, Throwable e) {
        String raw = String.valueOf(e == null ? "" : e.getMessage());
        if (e == null || !GameStore.newUi(c))
            return raw;
        remember(c, e.getClass().getSimpleName() + ": " + raw);
        int r = reason(e);
        return r == 0 ? raw : c.getString(r);
    }

    /** The plain reason of an error, by its kind; 0 when only its own message tells. */
    static int reason(Throwable e) {
        for (Throwable t = e; t != null; t = t.getCause()) {
            String m = String.valueOf(t.getMessage()).toLowerCase(Locale.ROOT);
            if (t instanceof ErrnoException && ((ErrnoException)t).errno == OsConstants.ENOSPC || m.contains("enospc")
                || m.contains("no space left"))
                return R.string.WHY_SPACE;
            if (t instanceof java.net.UnknownHostException || t instanceof java.net.SocketException
                || t instanceof java.net.SocketTimeoutException)
                return R.string.WHY_NETWORK;
            if (t instanceof SecurityException || m.contains("eacces") || m.contains("permission denied"))
                return R.string.WHY_ACCESS;
            if (t instanceof FileNotFoundException || m.contains("enoent"))
                return R.string.WHY_MISSING;
            if (m.contains("eio") && m.contains("i/o error"))
                return R.string.WHY_CARD;
        }
        return 0;
    }

    static void remember(Context c, String detail) {
        String d = detail.length() > DETAIL_MAX ? detail.substring(0, DETAIL_MAX) + "…" : detail;
        GameStore.prefs(c).edit().putString(KEY_LAST, d).apply();
    }

    /** The last note's technical detail; "" when there was none. */
    static String last(Context c) {
        return GameStore.prefs(c).getString(KEY_LAST, "");
    }

    /** A setting's description without the names of the variables it sets: « … starts. (RECOMP_SCALE) » → « … starts. ». */
    static String plain(String description) {
        return description == null ? null : description.replaceAll("\\s*\\((?:pack\\.json env_force )?RECOMP_[^)]*\\)", "");
    }

    /** The variables a description names, « RECOMP_SCALE »; "" when none. */
    static String technical(String description) {
        java.util.regex.Matcher m = java.util.regex.Pattern.compile("\\(((?:pack\\.json env_force )?RECOMP_[^)]*)\\)")
                .matcher(description == null ? "" : description);
        return m.find() ? m.group(1) : "";
    }
}
