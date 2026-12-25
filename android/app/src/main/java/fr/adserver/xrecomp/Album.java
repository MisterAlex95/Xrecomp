package fr.adserver.xrecomp;

import android.graphics.Bitmap;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.util.ArrayList;
import java.util.Comparator;
import java.util.List;

/**
 * The pictures the Souvenirs panel takes, on this device only: files/souvenirs/&lt;title ID&gt;/&lt;when, Unix ms&gt;.jpg. A game
 * keeps so many, all games together so much; the oldest ones go. Off the UI thread, except the small ones.
 */
final class Album {
    static final int EACH_GAME = 40;
    static final long GAME_BYTES = 10L << 20, ALL_BYTES = 200L << 20;
    static final int WIDTH = 640, QUALITY = 85;
    private static final String DIR = "souvenirs", EXT = ".jpg";

    private final File all, dir;

    /** key: the game's title ID, never null. */
    Album(File filesDir, String key) {
        all = new File(filesDir, DIR);
        dir = new File(all, key);
    }

    static long when(File f) {
        String n = f.getName();
        try {
            return n.endsWith(EXT) ? Long.parseLong(n.substring(0, n.length() - EXT.length())) : -1;
        } catch (NumberFormatException e) {
            return -1;
        }
    }

    /** This game's, the oldest first. */
    List<File> pictures() {
        return in(dir);
    }

    private static List<File> in(File d) {
        List<File> l = new ArrayList<>();
        File[] fs = d.listFiles();
        if (fs != null)
            for (File f : fs)
                if (when(f) >= 0)
                    l.add(f);
        l.sort(Comparator.comparingLong(Album::when));
        return l;
    }

    /** null when it could not be written: nothing is left of it. */
    synchronized File add(Bitmap b, long when) {
        File f = new File(dir, when + EXT), tmp = new File(dir, when + ".tmp");
        if (!(dir.mkdirs() || dir.isDirectory()))
            return null;
        boolean ok;
        try (FileOutputStream o = new FileOutputStream(tmp)) {
            ok = b.compress(Bitmap.CompressFormat.JPEG, QUALITY, o);
        } catch (IOException e) {
            ok = false;
        }
        if (!ok || !tmp.renameTo(f)) {
            tmp.delete();
            return null;
        }
        trim(EACH_GAME, GAME_BYTES, ALL_BYTES);
        return f;
    }

    /** Deletes the oldest ones over the limits: this game's, then anyone's. */
    void trim(int count, long gameBytes, long allBytes) {
        cut(pictures(), count, gameBytes);
        List<File> every = new ArrayList<>();
        File[] games = all.listFiles();
        if (games != null)
            for (File g : games)
                every.addAll(in(g));
        every.sort(Comparator.comparingLong(Album::when));
        cut(every, Integer.MAX_VALUE, allBytes);
    }

    private static void cut(List<File> l, int count, long bytes) {
        long sum = 0;
        for (File f : l)
            sum += f.length();
        int left = l.size();
        for (int i = 0; i < l.size() && (left > count || sum > bytes); i++) {
            long n = l.get(i).length();
            if (l.get(i).delete()) {
                sum -= n;
                left--;
            }
        }
    }

    void clear() {
        for (File f : pictures())
            f.delete();
        dir.delete();   // only when empty
    }

    // ---- What is worth a picture ---------------------------------------------------------------------------------------

    private static final int SIGN = 12;

    /** A picture in a few greys, to tell two apart. */
    static int[] sign(Bitmap b) {
        Bitmap s = Bitmap.createScaledBitmap(b, SIGN, SIGN, true);
        int[] px = new int[SIGN * SIGN];
        s.getPixels(px, 0, SIGN, 0, 0, SIGN, SIGN);
        for (int i = 0; i < px.length; i++)
            px[i] = ((px[i] >> 16 & 255) * 3 + (px[i] >> 8 & 255) * 6 + (px[i] & 255)) / 10;
        return px;
    }

    /** Not a black screen, a plain one, nor the last picture again. */
    static boolean worth(int[] sign, int[] last) {
        int lo = 255, hi = 0, apart = 0;
        for (int i = 0; i < sign.length; i++) {
            lo = Math.min(lo, sign[i]);
            hi = Math.max(hi, sign[i]);
            if (last != null)
                apart += Math.abs(sign[i] - last[i]);
        }
        return hi - lo >= 24 && (last == null || apart / sign.length >= 5);
    }

    /** The picture as it is kept. */
    static Bitmap small(Bitmap b) {
        int w = Math.min(WIDTH, b.getWidth()), h = Math.max(1, Math.round(b.getHeight() * (w / (float)b.getWidth())));
        return w == b.getWidth() ? b : Bitmap.createScaledBitmap(b, w, h, true);
    }
}
