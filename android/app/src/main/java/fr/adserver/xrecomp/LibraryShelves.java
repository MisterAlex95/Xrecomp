package fr.adserver.xrecomp;

import java.util.ArrayList;
import java.util.List;
import java.util.function.Predicate;

/**
 * The new interface's library in rows (docs/android/app-shell.md « The new interface »): the games by state, by
 * console or by name. Pure: the launcher gives the entries, ShelvesView draws the rows.
 */
final class LibraryShelves {
    private LibraryShelves() {}

    enum Order {
        STATE(R.string.SHELF_BY_STATE), CONSOLE(R.string.SHELF_BY_CONSOLE), NAME(R.string.SHELF_BY_NAME);

        final int label;

        Order(int label) {
            this.label = label;
        }

        static Order parse(String s) {
            for (Order o : values())
                if (o.name().equalsIgnoreCase(s))
                    return o;
            return STATE;
        }
    }

    /** « Continue » holds this many games at most. */
    static final int CONTINUE_MAX = 8;
    /** By name, this many rows at most: neighbouring letters share one. */
    static final int NAME_ROWS = 8;
    /** A row this long, in the order of the names, has an index of letters. */
    static final int INDEX_FROM = 12;

    /** One row: its title (a string, or a text such as « A – C »), its games, and whether they are in name order. */
    static final class Shelf {
        /** Stable across refreshes: the focus comes back to the same row. */
        final String id;
        final int title;
        final String text;
        final List<LibraryScreen.Entry> games;
        final boolean byName;

        Shelf(String id, int title, String text, List<LibraryScreen.Entry> games, boolean byName) {
            this.id = id;
            this.title = title;
            this.text = text;
            this.games = games;
            this.byName = byName;
        }

        boolean indexed() {
            return byName && games.size() >= INDEX_FROM;
        }

        /** The letters its games start with, in order, once each. */
        List<String> letters() {
            List<String> l = new ArrayList<>();
            for (LibraryScreen.Entry e : games) {
                String s = letter(e.title());
                if (l.isEmpty() || !l.get(l.size() - 1).equals(s))
                    l.add(s);
            }
            return l;
        }

        /** The place of the first game of letter; -1 when none. */
        int first(String letter) {
            for (int i = 0; i < games.size(); i++)
                if (letter(games.get(i).title()).equals(letter))
                    return i;
            return -1;
        }

        /** From the game at i: the first of the next letter (dir 1); of its own letter, then of the one before (-1). */
        int jump(int i, int dir) {
            int n = games.size();
            if (n == 0)
                return 0;
            String l = letter(games.get(i).title());
            if (dir > 0) {
                for (int j = i + 1; j < n; j++)
                    if (!letter(games.get(j).title()).equals(l))
                        return j;
                return n - 1;
            }
            int own = first(l);
            if (own < i)
                return own;
            return i == 0 ? 0 : first(letter(games.get(i - 1).title()));
        }
    }

    /** « É » → « E », « 4x4 » and anything that is no letter A to Z → « # » (they sort first). */
    static String letter(String title) {
        String f = LibraryView.fold(title);
        if (f.isEmpty())
            return "#";
        char c = Character.toUpperCase(f.charAt(0));
        return c >= 'A' && c <= 'Z' ? String.valueOf(c) : "#";
    }

    /** The rows for the entries (any order), the empty ones left out. */
    static List<Shelf> of(List<LibraryScreen.Entry> all, Order order, LibraryView.State view) {
        List<LibraryScreen.Entry> l = new ArrayList<>(all);
        l.sort((a, b) -> {   // what is no letter first, so that the index follows the row
            int c = Boolean.compare(!letter(a.title()).equals("#"), !letter(b.title()).equals("#"));
            return c != 0 ? c : LibraryView.byName().compare(a, b);
        });
        List<Shelf> out = new ArrayList<>();
        String q = view.query.trim();
        if (!q.isEmpty()) {
            add(out, "found", R.string.SHELF_FOUND, l, e -> LibraryView.matches(e.title(), q));
            return out;
        }
        if (order == Order.CONSOLE) {
            for (Console c : LibraryView.consoles(l)) {
                List<LibraryScreen.Entry> g = pick(l, e -> e.console() == c);
                out.add(new Shelf(c.id, 0, c.badge(), g, true));
            }
            return out;
        }
        if (order == Order.NAME)
            return byName(l);
        List<LibraryScreen.Entry> recent = LibraryView.recent(l, CONTINUE_MAX);
        recent.removeIf(e -> e.chip != GameState.Chip.READY && e.chip != GameState.Chip.RUNNING
                             || state(e) == PlayState.BROKEN);
        if (!recent.isEmpty())
            out.add(new Shelf("continue", R.string.SHELF_CONTINUE, null, recent, false));
        add(out, "favourites", R.string.SHELF_FAVOURITES, l, e -> view.favourite(e.tid));
        add(out, "ready", R.string.SHELF_READY, l, e -> state(e) == PlayState.READY);
        add(out, "preparing", R.string.SHELF_PREPARING, l, e -> state(e) == PlayState.PREPARING);
        add(out, "prepare", R.string.SHELF_TO_PREPARE, l,
            e -> state(e) == PlayState.TO_PREPARE && e.chip != GameState.Chip.ON_NETWORK);
        add(out, "boots", R.string.SHELF_BOOTS_ONLY, l, e -> state(e) == PlayState.BOOTS_ONLY);
        add(out, "broken", R.string.SHELF_BROKEN, l, e -> state(e) == PlayState.BROKEN);
        add(out, "missing", R.string.SHELF_MISSING, l, e -> state(e) == PlayState.FILES_MISSING);
        add(out, "network", R.string.SHELF_NETWORK, l, e -> e.chip == GameState.Chip.ON_NETWORK);
        return out;
    }

    static PlayState state(LibraryScreen.Entry e) {
        return e.play != null ? e.play.state : PlayState.of(e.chip, null, 0).state;
    }

    private static List<LibraryScreen.Entry> pick(List<LibraryScreen.Entry> l, Predicate<LibraryScreen.Entry> p) {
        List<LibraryScreen.Entry> g = new ArrayList<>();
        for (LibraryScreen.Entry e : l)
            if (p.test(e))
                g.add(e);
        return g;
    }

    private static void add(List<Shelf> out, String id, int title, List<LibraryScreen.Entry> l,
                            Predicate<LibraryScreen.Entry> p) {
        List<LibraryScreen.Entry> g = pick(l, p);
        if (!g.isEmpty())
            out.add(new Shelf(id, title, null, g, true));
    }

    /** By name: NAME_ROWS rows at most, each with the same number of letters (« A – C »). */
    private static List<Shelf> byName(List<LibraryScreen.Entry> l) {
        List<Shelf> out = new ArrayList<>();
        List<String> letters = new Shelf("", 0, "", l, true).letters();
        int k = Math.max(1, (letters.size() + NAME_ROWS - 1) / NAME_ROWS);
        for (int i = 0; i < letters.size(); i += k) {
            List<String> part = letters.subList(i, Math.min(letters.size(), i + k));
            String a = part.get(0), b = part.get(part.size() - 1);
            out.add(new Shelf("name-" + a, 0, a.equals(b) ? a : a + " – " + b,
                              pick(l, e -> part.contains(letter(e.title()))), true));
        }
        return out;
    }
}
