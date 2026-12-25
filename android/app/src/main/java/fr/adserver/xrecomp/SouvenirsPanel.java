package fr.adserver.xrecomp;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RectF;
import android.os.Handler;
import android.os.Looper;
import android.text.format.DateFormat;
import android.text.format.DateUtils;

import java.io.File;
import java.time.Instant;
import java.time.LocalDate;
import java.time.ZoneId;
import java.util.ArrayList;
import java.util.Date;
import java.util.List;

/**
 * Souvenirs: while this panel is up, a picture of the game every few minutes, laid out like prints on a table (Album:
 * on this device only). Touched, one comes large and can be deleted; the table touched, taking them can be turned off.
 */
final class SouvenirsPanel extends PanelModule {
    static final PanelModule.Kind KIND =
            new PanelModule.Kind("souvenirs", R.string.PANEL_SOUVENIRS, R.string.PANEL_SOUVENIRS_DETAIL, SouvenirsPanel::new);
    /** A small file: « off » when the player wants no pictures. */
    static final String TAKE_FILE = "souvenirs";
    static final String OFF = "off";

    static final long EVERY_MS = 5 * 60_000, FIRST_MS = 60_000, AGAIN_MS = 30_000;
    private static final int EACH = 4, TABLE = 0xFF2A1F1A, PAPER = 0xFFF3EEE2, INK = 0xFF3A332C;
    /** Left, top, turn of the four prints, 510 x 400 (the drawing's). */
    private static final float[][] PLACES = { { 70, 70, -6 }, { 640, 50, 5 }, { 90, 560, 4 }, { 650, 570, -5 } };
    private static final float PW = 510, PH = 400;
    private static final RectF LEFT = new RectF(50, 900, 610, 1040), RIGHT = new RectF(630, 900, 1190, 1040);

    private enum Mode { TABLE, ONE, OPTIONS }

    private final Album album;
    private final Handler handler = new Handler(Looper.getMainLooper());
    private final Paint art = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final RectF box = new RectF();
    /** The oldest first; the last page has the newest. */
    private List<File> files = new ArrayList<>();
    private final Bitmap[] shown = new Bitmap[EACH];
    private int page, loaded = -1;
    private Mode mode = Mode.TABLE;
    /** The one that is large, in files. */
    private int one;
    private boolean take, sure, busy, listed;
    private long tryAt;
    private int[] last;
    private float downX = -1, downY;
    /** Goes up when the panel goes: what a worker brings then is dropped. */
    private volatile int turn;

    SouvenirsPanel(Context c, GamePanel.Game game) {
        super(c, game);
        String key = game.key();
        album = key == null ? null : new Album(c.getFilesDir(), key);
        take = !OFF.equals(GameStore.readSmall(c, TAKE_FILE));
    }

    int count() {
        return files.size();
    }

    boolean takes() {
        return take;
    }

    @Override
    void start() {
        list(true);
    }

    @Override
    void stop() {
        turn++;
        busy = false;
        loaded = -1;
    }

    /** It goes on taking them while nobody touches the screen. */
    @Override
    boolean restsDimmed() {
        return false;
    }

    /** It is watched, not touched. */
    @Override
    long dimMs() {
        return 300_000;
    }

    private int pages() {
        return Math.max(1, (files.size() + EACH - 1) / EACH);
    }

    /** The files again, then this page's pictures. */
    private void list(boolean newest) {
        files = album == null ? new ArrayList<>() : album.pictures();
        listed = true;
        page = newest ? pages() - 1 : Math.min(page, pages() - 1);
        load();
    }

    private void load() {
        java.util.Arrays.fill(shown, null);
        loaded = page;
        int mine = turn, from = page * EACH;
        if (from >= files.size())
            return;
        List<File> four = new ArrayList<>(files.subList(from, Math.min(files.size(), from + EACH)));
        Thread t = new Thread(() -> {
            Bitmap[] b = new Bitmap[EACH];
            for (int i = 0; i < four.size(); i++)
                b[i] = BitmapFactory.decodeFile(four.get(i).getPath());
            handler.post(() -> {
                if (mine != turn || from != page * EACH || files.size() <= from || !files.get(from).equals(four.get(0)))
                    return;
                System.arraycopy(b, 0, shown, 0, EACH);
                if (redraw != null)
                    redraw.run();
            });
        }, "souvenirs");
        t.start();
    }

    @Override
    boolean step(boolean simple) {
        long now = System.currentTimeMillis();
        if (album == null || !take || busy || !listed || game.playedMs() < FIRST_MS || now < tryAt)
            return false;
        long newest = files.isEmpty() ? 0 : Album.when(files.get(files.size() - 1));
        if (now - newest < EVERY_MS && newest <= now)
            return false;
        busy = true;
        tryAt = now + AGAIN_MS;   // a black screen, or the same as before: a little later
        int mine = turn;
        int[] was = last;
        game.frame(b -> {
            int[] s = Album.sign(b);
            return Album.worth(s, was) && album.add(Album.small(b), now) != null ? s : null;
        }, s -> {
            if (mine != turn)
                return;
            busy = false;
            if (s == null)
                return;
            last = s;
            boolean newestShown = page == pages() - 1 && mode != Mode.ONE;
            if (newestShown)
                list(true);
            else
                files = after(files, album.pictures());
            if (redraw != null)
                redraw.run();
        });
        return false;
    }

    /** The one that is large keeps its place when the oldest ones went. */
    private List<File> after(List<File> old, List<File> now) {
        int gone = 0;
        while (gone < old.size() && !now.contains(old.get(gone)))
            gone++;
        if (gone > 0) {
            one = Math.max(0, one - gone);
            files = now;
            page = Math.min(page, pages() - 1);
            mode = Mode.TABLE;
            load();
        }
        return now;
    }

    // ---- Touch -------------------------------------------------------------------------------------------------------

    @Override
    boolean touch(int pointer, float x, float y, boolean down) {
        if (down) {
            if (downX < 0) {
                downX = x;
                downY = y;
            }
            return false;
        }
        float fromX = downX, fromY = downY;
        downX = -1;
        if (fromX < 0 || Float.isNaN(x))
            return false;
        if (mode == Mode.TABLE && Math.abs(x - fromX) > Gallery.SWIPE) {
            int to = Math.max(0, Math.min(pages() - 1, page + (x < fromX ? 1 : -1)));
            if (to == page)
                return false;
            page = to;
            load();
            return true;
        }
        boolean left = LEFT.contains(x, y) && LEFT.contains(fromX, fromY), right = RIGHT.contains(x, y) && RIGHT.contains(fromX, fromY);
        switch (mode) {
        case ONE:
            if (left) {
                files.get(one).delete();
                tryAt = System.currentTimeMillis() + EVERY_MS;   // not another one in its place at once
                mode = Mode.TABLE;
                list(false);
            } else {
                mode = Mode.TABLE;
            }
            return true;
        case OPTIONS:
            if (left) {
                take = !take;
                GameStore.writeSmall(context, TAKE_FILE, take ? "on" : OFF);
            } else if (right && !files.isEmpty()) {
                if (sure) {
                    album.clear();
                    tryAt = System.currentTimeMillis() + EVERY_MS;
                    list(true);
                    mode = Mode.TABLE;
                }
                sure = !sure;
                return true;
            } else {
                mode = Mode.TABLE;
            }
            sure = false;
            return true;
        default:
            for (int i = 0; i < EACH && page * EACH + i < files.size(); i++) {
                float[] p = PLACES[i];
                box.set(p[0], p[1], p[0] + PW, p[1] + PH);
                if (box.contains(x, y) && box.contains(fromX, fromY)) {
                    one = page * EACH + i;
                    mode = Mode.ONE;
                    return true;
                }
            }
            if (album != null)
                mode = Mode.OPTIONS;
            sure = false;
            return true;
        }
    }

    // ---- Drawing -----------------------------------------------------------------------------------------------------

    /** « 21:04 », with its day when it is another one. */
    static String label(Context c, long when) {
        String t = DateFormat.getTimeFormat(c).format(new Date(when));
        ZoneId z = ZoneId.systemDefault();
        boolean today = Instant.ofEpochMilli(when).atZone(z).toLocalDate().equals(LocalDate.now(z));
        return today ? t : DateUtils.formatDateTime(c, when, DateUtils.FORMAT_SHOW_DATE | DateUtils.FORMAT_NUMERIC_DATE
                                                                               | DateUtils.FORMAT_NO_YEAR) + "  " + t;
    }

    @Override
    void draw(PanelView v, Canvas c, boolean simple, boolean dimmed) {
        int from = page * EACH, n = Math.min(EACH, files.size() - from);
        if (dimmed) {
            v.stroke.setStrokeWidth(2);
            v.stroke.setColor(Theme.alpha(Theme.TEXT_FAINT, 0.32f));
            for (int i = 0; i < n; i++) {
                float[] p = PLACES[i];
                c.save();
                c.rotate(p[2], p[0] + 250, p[1] + 200);
                c.drawRect(p[0], p[1], p[0] + PW, p[1] + PH, v.stroke);
                c.restore();
            }
            return;
        }
        c.drawColor(TABLE);
        if (mode == Mode.ONE) {
            print(v, c, shown[one % EACH], label(context, Album.when(files.get(one))), 180, 40, 880, 830);
            button(v, c, LEFT, context.getString(R.string.SOUVENIRS_DELETE), true);
            button(v, c, RIGHT, context.getString(R.string.PANEL_CLOSE), false);
            return;
        }
        for (int i = 0; i < n; i++) {
            float[] p = PLACES[i];
            c.save();
            c.rotate(p[2], p[0] + 250, p[1] + 200);
            print(v, c, shown[i], label(context, Album.when(files.get(from + i))), p[0], p[1], PW, PH);
            c.restore();
        }
        if (n == 0) {
            words(v, Theme.BOLD, 56, PAPER);
            v.drawFit(c, context.getString(R.string.SOUVENIRS_NONE), 620, 480, 1080);
            words(v, Theme.MEDIUM, 36, 0xFFC9BDB0);
            v.drawFit(c, context.getString(!take ? R.string.SOUVENIRS_STOPPED : album == null ? R.string.PANEL_NOT_HERE : R.string.SOUVENIRS_HOW),
                      620, 550, 1080);
        }
        if (mode == Mode.OPTIONS) {
            v.fill.setColor(0xB0000000);
            c.drawRect(-60, -60, PanelView.W + 60, PanelView.H + 60, v.fill);
            words(v, Theme.MEDIUM, 38, PAPER);
            v.drawFit(c, context.getString(R.string.SOUVENIRS_HERE), 620, 850, 1100);
            button(v, c, LEFT, context.getString(take ? R.string.SOUVENIRS_ON : R.string.SOUVENIRS_OFF), false);
            if (!files.isEmpty())
                button(v, c, RIGHT, sure ? context.getResources().getQuantityString(R.plurals.SOUVENIRS_SURE, files.size(), files.size())
                                         : context.getString(R.string.SOUVENIRS_CLEAR), true);
        } else if (pages() > 1 && pages() <= 12) {
            for (int i = 0; i < pages(); i++) {
                v.fill.setColor(i == page ? PAPER : 0x59F3EEE2);
                c.drawCircle(PanelView.W / 2 + (i - (pages() - 1) / 2f) * 34, 1046, i == page ? 9 : 7, v.fill);
            }
        }
    }

    private static void words(PanelView v, android.graphics.Typeface face, float size, int color) {
        v.text.setTextAlign(Paint.Align.CENTER);
        v.text.setTypeface(face);
        v.text.setTextSize(size);
        v.text.setColor(color);
    }

    /** A print: white paper, the picture filling its window, when it was taken. */
    private void print(PanelView v, Canvas c, Bitmap b, String when, float x, float y, float w, float h) {
        float k = w / PW, foot = 80 * k, edge = 20 * k;
        v.fill.setColor(PAPER);
        c.drawRoundRect(x, y, x + w, y + h, 6 * k, 6 * k, v.fill);
        box.set(x + edge, y + edge, x + w - edge, y + h - foot);
        v.fill.setColor(0xFF17130F);
        c.drawRect(box, v.fill);
        if (b != null) {
            float s = Math.max(box.width() / b.getWidth(), box.height() / b.getHeight());
            c.save();
            c.clipRect(box);
            c.translate(box.centerX() - b.getWidth() * s / 2, box.centerY() - b.getHeight() * s / 2);
            c.scale(s, s);
            c.drawBitmap(b, 0, 0, art);
            c.restore();
        }
        words(v, Theme.BOLD, 40 * Math.min(k, 1.3f), INK);
        v.drawFit(c, when, x + w / 2, y + h - 28 * k, w - 2 * edge);
    }

    private static void button(PanelView v, Canvas c, RectF r, String s, boolean danger) {
        v.fill.setColor(danger ? 0xFF7A2A24 : 0xFF4A3A31);
        c.drawRoundRect(r, 70, 70, v.fill);
        words(v, Theme.BOLD, 42, PAPER);
        v.drawFit(c, s, r.centerX(), r.centerY() + 15, r.width() - 50);
    }
}
