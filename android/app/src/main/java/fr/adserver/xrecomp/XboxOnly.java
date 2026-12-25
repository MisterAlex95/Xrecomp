package fr.adserver.xrecomp;

import android.content.Context;

import java.util.HashMap;
import java.util.Map;

/**
 * The launcher shows the original Xbox only (Alex, 2026-12-24, for now): the other consoles' games, settings and words
 * are hidden, their code, files and saves stay as they are. {@link #DEFAULT} false shows every console again.
 * docs/android/app-shell.md « Xbox only ».
 */
final class XboxOnly {
    private XboxOnly() {}

    static final boolean DEFAULT = true;

    /** The unit tests of the other consoles run with xba.consoles=all (build.gradle); XboxOnlyTest turns it on. */
    static boolean on = DEFAULT && !"all".equals(System.getProperty("xba.consoles"));

    /** At the launcher's start: a console game's own app (ConsoleApp) keeps everything about its console. */
    static void start(Context c) {
        if (ConsoleApp.ownKey(c) != null)
            on = false;
    }

    static boolean hides(Console c) {
        return on && c != null && c != Console.XBOX;
    }

    /** A library key (Console.ofKey) of a hidden console. */
    static boolean hidesKey(String key) {
        return hides(Console.ofKey(key));
    }

    private static final Map<Integer, Integer> WORDS = new HashMap<>();

    static {
        WORDS.put(R.string.SETUP_LIBRARY_TEXT, R.string.SETUP_LIBRARY_TEXT_XBOX_ONLY);
        WORDS.put(R.string.SETUP_EXAMPLE_TREE, R.string.SETUP_EXAMPLE_TREE_XBOX_ONLY);
        WORDS.put(R.string.SETUP_FOUND_PREPARE, R.string.SETUP_FOUND_PREPARE_XBOX_ONLY);
        WORDS.put(R.string.SETUP_NONE_TEXT, R.string.SETUP_NONE_TEXT_XBOX_ONLY);
        WORDS.put(R.string.HELP_Q_AT_ONCE, R.string.HELP_Q_AT_ONCE_XBOX_ONLY);
        WORDS.put(R.string.HELP_A_AT_ONCE, R.string.HELP_A_AT_ONCE_XBOX_ONLY);
        WORDS.put(R.string.COVER_DOWNLOAD_DETAIL, R.string.COVER_DOWNLOAD_DETAIL_XBOX_ONLY);
        WORDS.put(R.string.CHEATS_DETAIL, R.string.CHEATS_DETAIL_XBOX_ONLY);
        WORDS.put(R.string.SETUP_NETWORK_TEXT, R.string.SETUP_NETWORK_TEXT_XBOX_ONLY);
        WORDS.put(R.string.HELP_A_NET, R.string.HELP_A_NET_XBOX_ONLY);
        WORDS.put(R.string.HK_DETAIL_SCOPE, R.string.HK_DETAIL_SCOPE_XBOX_ONLY);
        WORDS.put(R.string.LIB_NO_FOLDER, R.string.LIB_NO_FOLDER_XBOX_ONLY);
        WORDS.put(R.string.NET_ADD_TORRENT_SUB, R.string.NET_ADD_TORRENT_SUB_XBOX_ONLY);
        WORDS.put(R.string.OPT_LSFG_DETAIL, R.string.OPT_LSFG_DETAIL_XBOX_ONLY);
        WORDS.put(R.string.OPT_GPU_SCALE_DETAIL, R.string.OPT_GPU_SCALE_DETAIL_XBOX_ONLY);
        WORDS.put(R.string.OPT_UPSCALE_DETAIL, R.string.OPT_UPSCALE_DETAIL_XBOX_ONLY);
        WORDS.put(R.string.ROM_OPT_UPSCALE_DETAIL, R.string.ROM_OPT_UPSCALE_DETAIL_XBOX_ONLY);
        WORDS.put(R.string.OPT_REWIND_DETAIL, R.string.OPT_REWIND_DETAIL_XBOX_ONLY);
        WORDS.put(R.string.OPT_REWIND_MB_DETAIL, R.string.OPT_REWIND_MB_DETAIL_XBOX_ONLY);
        WORDS.put(R.string.OPT_CSHADER_DETAIL, R.string.OPT_CSHADER_DETAIL_XBOX_ONLY);
        WORDS.put(R.string.OPT_RUMBLE_DETAIL, R.string.OPT_RUMBLE_DETAIL_XBOX_ONLY);
        WORDS.put(R.string.OPT_VK_DRIVER_DETAIL, R.string.OPT_VK_DRIVER_DETAIL_XBOX_ONLY);
        WORDS.put(R.string.VKD_LAST_UNSUPPORTED, R.string.VKD_LAST_UNSUPPORTED_XBOX_ONLY);
        WORDS.put(R.string.CTL_TOUCH_EDIT_DETAIL, R.string.CTL_TOUCH_EDIT_DETAIL_XBOX_ONLY);
        WORDS.put(R.string.CTL_TOUCH_RESET_DETAIL, R.string.CTL_TOUCH_RESET_DETAIL_XBOX_ONLY);
    }

    /** The string to show for id: its Xbox-only wording when there is one. */
    static int text(int id) {
        Integer x = on ? WORDS.get(id) : null;
        return x == null ? id : x;
    }
}
