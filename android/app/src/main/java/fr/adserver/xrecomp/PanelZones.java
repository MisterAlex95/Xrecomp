package fr.adserver.xrecomp;

import android.content.Context;
import android.graphics.RectF;

import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

/**
 * The parts of a game's picture the player circled, kept per game and per shape of the picture's surface: a game places
 * its counters otherwise in 4:3 and in 16:9, upright and not. Fractions of the surface, so any resolution will do. One
 * line in files/settings/zones_TITLEID: shape:left,top,right,bottom,above;…
 */
final class PanelZones {
    static final String PREFIX = "zones_";
    static final int MAX = 4;
    /** The smallest side of a zone, a fraction of the picture's. */
    static final float LEAST = 0.03f;
    /** What becomes of the part in the picture above: as it is, blurred, covered. */
    static final int SEEN = 0, BLURRED = 1, COVERED = 2;

    static final class Zone {
        final RectF at;
        int above;

        Zone(RectF at, int above) {
            this.at = at;
            this.above = above;
        }
    }

    private PanelZones() {}

    /** 178 for 16:9. */
    static int shape(float ratio) {
        return Math.round(ratio * 100);
    }

    static List<Zone> load(Context c, String key, float ratio) {
        List<Zone> l = new ArrayList<>();
        if (key == null)
            return l;
        for (String s : parts(GameStore.readSmall(c, PREFIX + key))) {
            Zone z = zone(s, shape(ratio));
            if (z != null && l.size() < MAX)
                l.add(z);
        }
        return l;
    }

    /** Those of this shape are replaced, the others stay. */
    static boolean save(Context c, String key, float ratio, List<Zone> zones) {
        if (key == null)
            return false;
        StringBuilder sb = new StringBuilder();
        for (String s : parts(GameStore.readSmall(c, PREFIX + key)))
            if (!s.startsWith(shape(ratio) + ":"))
                sb.append(s).append(';');
        for (Zone z : zones)
            sb.append(String.format(Locale.ROOT, "%d:%.4f,%.4f,%.4f,%.4f,%d;", shape(ratio), z.at.left, z.at.top, z.at.right,
                                    z.at.bottom, z.above));
        return GameStore.writeSmall(c, PREFIX + key, sb.toString());
    }

    private static String[] parts(String line) {
        return line == null ? new String[0] : line.split(";");
    }

    /** null: of another shape, or not one. */
    private static Zone zone(String s, int shape) {
        if (!s.startsWith(shape + ":"))
            return null;
        String[] n = s.substring(s.indexOf(':') + 1).split(",");
        if (n.length != 5)
            return null;
        try {
            RectF r = clean(new RectF(Float.parseFloat(n[0]), Float.parseFloat(n[1]), Float.parseFloat(n[2]), Float.parseFloat(n[3])));
            int above = Integer.parseInt(n[4]);
            return r == null ? null : new Zone(r, above >= SEEN && above <= COVERED ? above : SEEN);
        } catch (NumberFormatException e) {
            return null;
        }
    }

    /** Inside the picture; null when too small to be meant. */
    static RectF clean(RectF r) {
        RectF z = new RectF(Math.max(0, r.left), Math.max(0, r.top), Math.min(1, r.right), Math.min(1, r.bottom));
        return z.width() >= LEAST && z.height() >= LEAST ? z : null;   // false for NaN too
    }
}
