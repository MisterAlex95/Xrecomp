package fr.adserver.xrecomp;

import android.content.Context;

import java.util.ArrayList;
import java.util.List;

/**
 * The panels the player keeps on the bottom screen, and their order: MAX at most, the first ones there are until he
 * chooses. In a small file, as the bottom screen's setting: a running game reads the change (GameStore).
 */
final class PanelChoice {
    static final int MAX = 3;
    static final String FILE = "bottom_panels";
    private static final String NONE = "none";

    /** Every panel there is, in the order Settings lists them. */
    static List<PanelModule.Kind> all = new ArrayList<>(java.util.Arrays.asList(AmbiencePanel.KIND, DiscPanel.KIND, PadPanel.KIND, FiltersPanel.KIND, PartsPanel.KIND,
                                                                              SurfacePanel.KIND, SouvenirsPanel.KIND, PetPanel.KIND, ReflectionPanel.KIND));

    /** Not tried on a real device yet: in the test builds only, a released version does not offer them. */
    static List<PanelModule.Kind> trial = java.util.Collections.singletonList(ReflectionPanel.KIND);

    private PanelChoice() {}

    static List<PanelModule.Kind> offered(Context c) {
        return offered(c.getString(R.string.xba_version));
    }

    /** What a build of this version offers. */
    static List<PanelModule.Kind> offered(String version) {
        List<PanelModule.Kind> l = new ArrayList<>(all);
        if (AppUpdate.defaultChannel(version) == AppUpdate.Channel.RELEASES)
            l.removeAll(trial);
        return l;
    }

    static PanelModule.Kind kind(String id) {
        for (PanelModule.Kind k : all)
            if (k.id.equals(id))
                return k;
        return null;
    }

    static List<PanelModule.Kind> chosen(Context c) {
        List<PanelModule.Kind> l = parse(GameStore.readSmall(c, FILE));
        l.retainAll(offered(c));   // chosen in a test build, then a released version
        return l;
    }

    /** What the file says; a panel this version does not know is left out. */
    static List<PanelModule.Kind> parse(String v) {
        List<PanelModule.Kind> l = new ArrayList<>();
        if (v == null || v.trim().isEmpty()) {
            l.addAll(all.subList(0, Math.min(MAX, all.size())));
            return l;
        }
        for (String id : v.trim().split(",")) {
            PanelModule.Kind k = kind(id);
            if (k != null && !l.contains(k) && l.size() < MAX)
                l.add(k);
        }
        return l;
    }

    static boolean save(Context c, List<PanelModule.Kind> l) {
        StringBuilder sb = new StringBuilder();
        for (PanelModule.Kind k : l)
            sb.append(sb.length() == 0 ? "" : ",").append(k.id);
        return GameStore.writeSmall(c, FILE, sb.length() == 0 ? NONE : sb.toString());
    }

    /** On (after the others) or off; false when there are MAX already. */
    static boolean toggle(List<PanelModule.Kind> l, PanelModule.Kind k) {
        if (l.remove(k))
            return true;
        if (l.size() >= MAX)
            return false;
        l.add(k);
        return true;
    }

    /** One place earlier (-1) or later (1); false at the end, or when it is off. */
    static boolean move(List<PanelModule.Kind> l, PanelModule.Kind k, int by) {
        int at = l.indexOf(k), to = at + by;
        if (at < 0 || to < 0 || to >= l.size())
            return false;
        l.remove(at);
        l.add(to, k);
        return true;
    }
}
