package fr.adserver.xrecomp;

import android.content.Context;
import android.graphics.Bitmap;

import java.io.DataInputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;

/**
 * A save state's header and picture (src/platform/recomp_states.c: « XRSLOT », 96 bytes, then RGB565), read without the
 * game: what a game's page shows of its saved games. The states themselves are the runtime's alone.
 */
final class SlotFile {
    /** 0: where the player left off (auto.st); 1 to 4: the player's own. */
    final int slot;
    final long savedAt;
    final int width, height;
    private final File file;

    private static final int HEADER = 96, MAX_W = 160, MAX_H = 120;

    private SlotFile(int slot, long savedAt, int width, int height, File file) {
        this.slot = slot;
        this.savedAt = savedAt;
        this.width = width;
        this.height = height;
        this.file = file;
    }

    /** The saved games of a library key, where the player left off first. */
    static List<SlotFile> of(Context c, String key, Console con) {
        String dir = con == Console.XBOX ? "xbox-" + key.toUpperCase(java.util.Locale.ROOT) : key;
        return in(new File(GameTheme.saveDir(c), dir));
    }

    static List<SlotFile> in(File dir) {
        List<SlotFile> l = new ArrayList<>();
        for (int i = 0; i <= GameMenu.SLOTS; i++) {
            SlotFile s = read(new File(dir, i == 0 ? "auto.st" : "state" + i + ".st"), i);
            if (s != null)
                l.add(s);
        }
        return l;
    }

    static SlotFile read(File f, int slot) {
        if (f.length() < HEADER)
            return null;
        byte[] h = new byte[HEADER];
        try (DataInputStream in = new DataInputStream(new FileInputStream(f))) {
            in.readFully(h);
        } catch (IOException e) {
            return null;
        }
        if (!new String(h, 0, 6, StandardCharsets.US_ASCII).equals("XRSLOT"))
            return null;
        ByteBuffer b = ByteBuffer.wrap(h).order(ByteOrder.LITTLE_ENDIAN);
        int w = b.getShort(88) & 0xffff, ht = b.getShort(90) & 0xffff;
        if (w > MAX_W || ht > MAX_H)
            return null;
        return new SlotFile(slot, b.getLong(72), w, ht, f);
    }

    /** The last frame before the save (at most 160 x 120), or null. */
    Bitmap picture() {
        if (width == 0 || height == 0)
            return null;
        byte[] px = new byte[width * height * 2];
        try (DataInputStream in = new DataInputStream(new FileInputStream(file))) {
            in.readFully(new byte[HEADER]);
            in.readFully(px);
        } catch (IOException e) {
            return null;
        }
        int[] argb = new int[width * height];
        for (int i = 0; i < argb.length; i++) {
            int p = px[2 * i] & 0xff | (px[2 * i + 1] & 0xff) << 8;
            int r = p >> 11 & 31, g = p >> 5 & 63, bl = p & 31;
            argb[i] = 0xFF000000 | (r << 3 | r >> 2) << 16 | (g << 2 | g >> 4) << 8 | bl << 3 | bl >> 2;
        }
        return Bitmap.createBitmap(argb, width, height, Bitmap.Config.ARGB_8888);
    }
}
