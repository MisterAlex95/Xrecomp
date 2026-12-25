package fr.adserver.xrecomp;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Matrix;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.os.PowerManager;

/**
 * Companion: a small creature that lives with the game. It jumps when the pad shakes, looks where the stick goes, sleeps
 * while the game is paused, and says when the device is hot or its battery low. A touch on it opens the tools. Still
 * between two things that happen: it is drawn again only then, and while it jumps.
 */
final class PetPanel extends PanelModule {
    static final PanelModule.Kind KIND =
            new PanelModule.Kind("companion", R.string.PANEL_PET, R.string.PANEL_PET_DETAIL, PetPanel::new);

    enum Mood { CALM, SHAKEN, ASLEEP, HOT, TIRED }

    static final int WATCH_MS = 100, SIMPLE_MS = 250, JUMP_STEP_MS = 33;
    /** It stays surprised a little after the pad stopped. */
    static final long SHAKEN_MS = 1200;
    private static final long JUMP_MS = 420, BLINK_EVERY_MS = 5000, BLINK_MS = 150, DEVICE_MS = 10_000;
    /** A shake weaker than this is the hum of an engine. */
    private static final float SHAKE = 0.12f;
    private static final int GROUND = 0xFF0C1513, SHADOW = 0xFF14231E, INK = 0xFFF5F0E4, DIM = 0xFFA9ADA5, CHEEK = 0xB3FF9D8A;

    private final Path body = new Path(), ears = new Path(), lines = new Path();
    private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG), line = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF box = new RectF();
    private final Matrix flip = new Matrix();
    private final PadWatch pad;
    private Mood mood = Mood.CALM;
    private long shakenAt = Long.MIN_VALUE / 2, jumpAt = Long.MIN_VALUE / 2, blinkAt, deviceAt = Long.MIN_VALUE / 2;
    private float force;
    private boolean blink, hot, low, inside;
    /** Where it looks, -1..1. */
    private float lookX, lookY;

    PetPanel(Context c, GamePanel.Game game) {
        super(c, game);
        pad = game.pad();
        blinkAt = PanelView.clock.now();
        line.setStyle(Paint.Style.STROKE);
        line.setStrokeCap(Paint.Cap.ROUND);
        body.moveTo(330, 830);
        body.cubicTo(300, 520, 420, 330, 620, 330);
        body.cubicTo(820, 330, 940, 520, 910, 830);
        for (int[] w : new int[][] { { 865, 815 }, { 765, 715 }, { 667, 620 }, { 573, 525 }, { 475, 425 } })
            body.quadTo(w[0], 880, w[1], 835);
        body.quadTo(375, 880, 330, 830);
        body.close();
        ears.moveTo(430, 420);
        ears.lineTo(380, 270);
        ears.lineTo(520, 350);
        ears.close();
        lines.moveTo(230, 500);
        lines.rLineTo(-60, -30);
        lines.moveTo(225, 590);
        lines.rLineTo(-75, 0);
        flip.setScale(-1, 1, 620, 0);
        Path other = new Path();
        ears.transform(flip, other);
        ears.addPath(other);
        lines.transform(flip, other);
        lines.addPath(other);
    }

    /** What it is like now; asleep whatever the rest. */
    Mood mood() {
        return game.menuOpen() ? Mood.ASLEEP : mood;
    }

    @Override
    int stepMs(boolean simple) {
        return simple ? SIMPLE_MS : jumping(PanelView.clock.now()) ? JUMP_STEP_MS : WATCH_MS;
    }

    private boolean jumping(long now) {
        return now - jumpAt < JUMP_MS;
    }

    @Override
    long dimMs() {
        return 120_000;
    }

    @Override
    boolean step(boolean simple) {
        long now = PanelView.clock.now();
        boolean changed = jumping(now) || force > 0;
        float r = game.rumble();
        if (r >= SHAKE) {
            shakenAt = now;
            if (!simple && !jumping(now)) {
                jumpAt = now;
                force = r;
                changed = true;
            }
        } else if (!jumping(now)) {
            force = 0;   // on the ground: drawn once more there
        }
        if (now - deviceAt >= DEVICE_MS) {
            deviceAt = now;
            hot = PanelView.thermal(context) >= PowerManager.THERMAL_STATUS_MODERATE;
            low = PanelView.batteryLow(context);
        }
        Mood m = now - shakenAt < SHAKEN_MS ? Mood.SHAKEN : hot ? Mood.HOT : low ? Mood.TIRED : Mood.CALM;
        changed |= m != mood;
        mood = m;
        boolean b = !simple && (now - blinkAt) % BLINK_EVERY_MS >= BLINK_EVERY_MS - BLINK_MS;
        changed |= b != blink;
        blink = b;
        float x = step(pad.lx), y = step(pad.ly);
        if (x != lookX || y != lookY) {
            lookX = x;
            lookY = y;
            changed = true;
        }
        return changed;
    }

    /** Left, middle or right: a stick that trembles draws nothing. */
    private static float step(float v) {
        return v < -0.5f ? -1 : v > 0.5f ? 1 : 0;
    }

    @Override
    boolean touch(int pointer, float x, float y, boolean down) {
        boolean on = x >= 300 && x <= 940 && y >= 250 && y <= 900;
        if (down) {
            inside = on;
            return false;
        }
        if (inside && on && tools != null)
            tools.run();
        inside = false;
        return false;
    }

    // ---- Drawing -----------------------------------------------------------------------------------------------------

    @Override
    void draw(PanelView v, Canvas c, boolean simple, boolean dimmed) {
        if (dimmed) {
            line.setStrokeWidth(3);
            line.setColor(Theme.alpha(Theme.ACCENT, 0.3f));
            c.drawPath(body, line);
            return;
        }
        Mood m = mood();
        c.drawColor(GROUND);
        float t = Math.min(1, (PanelView.clock.now() - jumpAt) / (float)JUMP_MS);
        float up = m == Mood.SHAKEN ? (float)Math.sin(Math.PI * Math.max(0, t)) * (25 + 35 * Math.min(1, force)) : 0;
        float wide = 420 - up;
        fill.setColor(SHADOW);
        c.drawOval(620 - wide, 860 - wide / 7, 620 + wide, 860 + wide / 7, fill);
        c.save();
        c.translate(0, -up);
        int skin = skin(m);
        fill.setColor(skin);
        c.drawPath(body, fill);
        c.drawPath(ears, fill);
        face(c, m);
        c.restore();
        if (m == Mood.SHAKEN) {
            line.setStrokeWidth(14);
            line.setColor(INK);
            c.drawPath(lines, line);
        }
        v.text.setTextAlign(Paint.Align.CENTER);
        v.text.setTypeface(Theme.BOLD);
        if (m == Mood.ASLEEP) {
            v.text.setColor(DIM);
            for (int i = 0; i < 3; i++) {
                v.text.setTextSize(44 + 22 * i);
                c.drawText("z", 930 + 60 * i, 400 - 70 * i, v.text);
            }
        }
        v.text.setTextSize(72);
        v.text.setColor(INK);
        v.drawFit(c, context.getString(words(m)), 620, 170, PanelView.W - 120);
        v.text.setTypeface(Theme.MEDIUM);
        v.text.setTextSize(36);
        v.text.setColor(DIM);
        v.drawFit(c, context.getString(R.string.PET_TOUCH), 620, 1000, PanelView.W - 120);
    }

    static int words(Mood m) {
        switch (m) {
        case SHAKEN:
            return R.string.PET_SHAKE;
        case ASLEEP:
            return R.string.PET_SLEEP;
        case HOT:
            return R.string.PET_HOT;
        case TIRED:
            return R.string.PET_TIRED;
        default:
            return R.string.PET_CALM;
        }
    }

    private static int skin(Mood m) {
        return m == Mood.HOT ? 0xFFF0A860 : m == Mood.TIRED ? 0xFF7FB894 : 0xFF52E58C;
    }

    private void face(Canvas c, Mood m) {
        boolean shut = m == Mood.ASLEEP || blink && m != Mood.SHAKEN, half = m == Mood.HOT || m == Mood.TIRED;
        for (int x = 520; x <= 720; x += 200) {
            if (shut) {
                line.setStrokeWidth(14);
                line.setColor(GROUND);
                box.set(x - 48, 530, x + 48, 590);
                c.drawArc(box, 20, 140, false, line);
                continue;
            }
            fill.setColor(0xFFFFFFFF);
            c.drawCircle(x, 560, 62, fill);
            fill.setColor(GROUND);
            boolean ahead = lookX == 0 && lookY == 0;
            c.drawCircle(x + (ahead ? 15 : lookX * 26), 560 + (ahead ? -12 : lookY * 26), 32, fill);
            if (half) {   // heavy lids
                fill.setColor(skin(m));
                box.set(x - 64, 496, x + 64, 624);
                c.drawArc(box, 180, 180, true, fill);
            }
        }
        fill.setColor(CHEEK);
        c.drawOval(390, 628, 470, 672, fill);
        c.drawOval(770, 628, 850, 672, fill);
        if (m == Mood.SHAKEN || m == Mood.HOT) {
            fill.setColor(GROUND);
            c.drawOval(574, 634, 666, 746, fill);
            return;
        }
        line.setStrokeWidth(14);
        line.setColor(GROUND);
        if (m == Mood.TIRED) {
            c.drawLine(580, 690, 660, 690, line);
        } else {
            box.set(565, 620, 675, 710);
            c.drawArc(box, 25, 130, false, line);
        }
    }
}
