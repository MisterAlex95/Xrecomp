package fr.adserver.xrecomp;

import java.util.ArrayList;
import java.util.List;

/**
 * The new interface's three profiles for a game: battery first, balanced, best picture. A profile is one key of the
 * game's own file (KEY); its values are never written there. They sit between the game's own values and Settings':
 * what the player set for this game always wins (kept()), what he set for every game gives way to the profile in this
 * game only, and the screen names it (replaced()). Ignored with the new interface off.
 */
enum GameProfile {
    ECO(R.string.PROFILE_ECO, R.string.PROFILE_ECO_SHORT, R.string.PROFILE_ECO_COST),
    BALANCED(R.string.PROFILE_BALANCED, R.string.PROFILE_BALANCED_SHORT, R.string.PROFILE_BALANCED_COST),
    BEST(R.string.PROFILE_BEST, R.string.PROFILE_BEST_SHORT, R.string.PROFILE_BEST_COST);

    /** The launcher's own: never exported (GameSettings.runEnv exports known keys only). */
    static final String KEY = "XRECOMP_PROFILE";

    /** Its name, what it does and costs in a few words (its row), then in full (beside the list). */
    final int label, brief, cost;

    GameProfile(int label, int brief, int cost) {
        this.label = label;
        this.brief = brief;
        this.cost = cost;
    }

    /** One value a profile gives: an option and one of its choices. */
    static final class Value {
        final RecompConfig.Option option;
        final int choice;

        private Value(RecompConfig.Option option, int choice) {
            this.option = option;
            this.choice = choice;
        }
    }

    /** The game's profile, or null: as in Settings. */
    static GameProfile of(RecompConfig game) {
        String v = game == null ? null : game.get(KEY);
        for (GameProfile p : values())
            if (p.name().equalsIgnoreCase(v))
                return p;
        return null;
    }

    static void choose(RecompConfig game, GameProfile p) {
        game.set(KEY, p == null ? null : p.name().toLowerCase(java.util.Locale.ROOT));
    }

    private int pick(int eco, int balanced, int best) {
        return this == ECO ? eco : this == BALANCED ? balanced : best;
    }

    /**
     * What this profile sets on a console. The frame rate stays the runtime's Auto everywhere: a fixed 30 would slow
     * down a game whose logic follows its 60 frames a second.
     */
    List<Value> values(Console c, boolean lsfg) {
        List<RecompConfig.Option> all = GameSettings.options(c, lsfg);
        List<Value> l = new ArrayList<>();
        if (c == null || c == Console.XBOX) {
            add(l, all, R.string.OPT_GPU_SCALE, pick(R.string.VAL_SCALE_1, R.string.VAL_SCALE_2, R.string.VAL_SCALE_3));
            add(l, all, R.string.OPT_TEX, pick(R.string.VAL_TEX_SHARP, R.string.VAL_TEX_SHARP, R.string.VAL_TEX_ANISO16));
            add(l, all, R.string.OPT_GPU_FPS_CAP, R.string.VAL_AUTO);
        } else if (c == Console.GBA) {   // no finer picture to draw: how it is shown
            add(l, all, R.string.OPT_CSHADER, pick(R.string.VAL_CSHADER_NONE, R.string.VAL_CSHADER_SHARP,
                                                   R.string.VAL_CSHADER_LCD));
        } else {
            add(l, all, R.string.OPT_UPSCALE,
                c == Console.X360 ? pick(R.string.VAL_UPSCALE_NATIVE, R.string.VAL_UPSCALE_NATIVE, R.string.VAL_UPSCALE_2X)
                                  : pick(R.string.VAL_UPSCALE_NATIVE, R.string.VAL_UPSCALE_2X, R.string.VAL_UPSCALE_4X));
        }
        if (this == ECO) {   // both cost the graphics chip
            add(l, all, R.string.OPT_LSFG, R.string.VAL_OFF);
            add(l, all, R.string.OPT_CSHADER, R.string.VAL_CSHADER_NONE);
        }
        return l;
    }

    private static void add(List<Value> l, List<RecompConfig.Option> all, int title, int choice) {
        for (Value v : l)
            if (v.option.title == title)
                return;
        for (RecompConfig.Option o : all)
            if (o.title == title)
                for (int i = 0; i < o.choices.length; i++)
                    if (o.choices[i].label == choice) {
                        l.add(new Value(o, i));
                        return;
                    }
    }

    /**
     * Whether the player set this for the game himself. The Xbox has two rows for its resolution, and the profile's
     * wins over the other: the player's value in either keeps both.
     */
    private static boolean own(RecompConfig game, RecompConfig.Option o) {
        return GameSettings.owns(game, o) || o.title == R.string.OPT_GPU_SCALE && game.has(ConsoleVideo.ENV_UPSCALE);
    }

    /** The profile's options the player set for this game: his values stay. */
    static List<RecompConfig.Option> kept(RecompConfig game, Console c, boolean lsfg) {
        return kept(of(game), game, c, lsfg);
    }

    static List<RecompConfig.Option> kept(GameProfile p, RecompConfig game, Console c, boolean lsfg) {
        List<RecompConfig.Option> l = new ArrayList<>();
        if (p != null)
            for (Value v : p.values(c, lsfg))
                if (own(game, v.option))
                    l.add(v.option);
        return l;
    }

    /** The options set for every game (recomp.cfg) that the profile p replaces in this game. */
    static List<RecompConfig.Option> replaced(GameProfile p, RecompConfig global, RecompConfig game, Console c,
                                              boolean lsfg) {
        List<RecompConfig.Option> l = new ArrayList<>();
        if (p != null)
            for (Value v : p.values(c, lsfg))
                if (!own(game, v.option) && GameSettings.owns(global, v.option)
                    && GameSettings.globalIndex(global, v.option) != v.choice)
                    l.add(v.option);
        return l;
    }

    /** The game's values as it plays: its own, then its profile's. Never to be saved. */
    static RecompConfig play(RecompConfig game, Console c, boolean lsfg) {
        return play(of(game), game, c, lsfg);
    }

    static RecompConfig play(GameProfile p, RecompConfig game, Console c, boolean lsfg) {
        if (p == null || game == null)
            return game;
        RecompConfig r = game.view();
        for (Value v : p.values(c, lsfg))
            if (!own(game, v.option))
                GameSettings.setPosition(r, v.option, v.choice + 1);
        return r;
    }

    /** What the game's rows follow when it has no value of its own: its profile's values over Settings'. */
    static RecompConfig base(RecompConfig global, RecompConfig game, Console c, boolean lsfg) {
        GameProfile p = of(game);
        if (p == null || global == null)
            return global;
        RecompConfig r = global.view();
        for (Value v : p.values(c, lsfg))
            if (!own(game, v.option))
                r.set(v.option, v.option.choices[v.choice]);
        return r;
    }

    /** True when option o follows the game's profile rather than Settings. */
    static boolean drives(RecompConfig game, Console c, boolean lsfg, RecompConfig.Option o) {
        GameProfile p = of(game);
        if (p != null && !own(game, o))
            for (Value v : p.values(c, lsfg))
                if (v.option == o)
                    return true;
        return false;
    }
}
