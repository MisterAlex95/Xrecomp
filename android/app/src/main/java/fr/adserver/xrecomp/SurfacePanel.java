package fr.adserver.xrecomp;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.util.SparseIntArray;

import java.util.ArrayList;
import java.util.List;

/**
 * Touch surface: a pad to look around with a finger (the right stick, Aim) and four buttons the player chooses for each
 * game, each finger on its own, added to what the real pad does. It works only while a finger is on it.
 */
final class SurfacePanel extends PanelModule {
    static final PanelModule.Kind KIND =
            new PanelModule.Kind("surface", R.string.PANEL_SURFACE, R.string.PANEL_SURFACE_DETAIL, SurfacePanel::new);
    static final String SPEED_FILE = "surface_speed";
    /** Then the game's title ID: its four buttons, by TouchPad's numbers. */
    static final String BUTTONS_FILE = "surface_";
    static final int PLACES = 4;

    private static final RectF PAD = new RectF(50, 50, 1190, 690), GEAR = new RectF(1080, 580, 1170, 670),
                               LESS = new RectF(330, 330, 490, 490), MORE = new RectF(750, 330, 910, 490);
    /** A finger that went less far than this tapped. */
    private static final float TAP = 24;
    private static final int TRAIL = 20;

    private final TouchPad.Layout layout;
    private final TouchPad all;
    private final boolean looks;
    /** What a place can be. */
    private final List<TouchPad.Control> choices = new ArrayList<>();
    private final List<TouchPad.Control> places = new ArrayList<>();
    private final Aim aim = new Aim();
    private final Handler handler = new Handler(Looper.getMainLooper());
    /** The place each finger went down on; it keeps it until it lifts. */
    private final SparseIntArray held = new SparseIntArray();
    private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG), line = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF box = new RectF();
    private final Path path = new Path();
    private final float[] trail = new float[2 * TRAIL];
    private int trailed;
    private boolean running, settings;
    /** The place whose button is being chosen, -1 for none. */
    private int choosing = -1;
    private int speed;
    /** The finger that looks around, the one on a button of the panel's own. */
    private int finger = -1, tapping = -1;
    /** What it went down on: a button of the panel's own, or a place (tappedPlace), or a choice. */
    private RectF tapped;
    private int tappedPlace, tappedChoice;
    private float x, y, downX, downY;
    private long steppedAt;
    private TouchPad.State sent = new TouchPad.State();

    private final Runnable look = new Runnable() {
        @Override
        public void run() {
            long now = SystemClock.uptimeMillis();
            aim.step(Math.min(100, now - steppedAt), speed);
            steppedAt = now;
            send();
            if (finger >= 0 || !aim.still())
                handler.postDelayed(this, Aim.STEP_MS);
        }
    };

    SurfacePanel(Context c, GamePanel.Game game) {
        super(c, game);
        layout = game.layout();
        all = new TouchPad(layout);
        looks = all.has(TouchPad.RSTICK) || all.has(TouchPad.C_UP);   // the N64's C buttons are on the right stick
        for (TouchPad.Control b : all.controls)
            if (b.kind == TouchPad.Kind.BUTTON)
                choices.add(b);
        for (int id : buttons(c, game.key(), all))
            places.add(all.control(id));
        speed = speed(c);
        line.setStyle(Paint.Style.STROKE);
        line.setStrokeCap(Paint.Cap.ROUND);
        line.setStrokeJoin(Paint.Join.ROUND);
    }

    /** What the thumbs reach the least on this console's pad. */
    static int[] defaults(TouchPad.Layout l) {
        switch (l) {
        case GBA:
            return new int[] { TouchPad.SHOULDER_L, TouchPad.SHOULDER_R, TouchPad.SELECT, TouchPad.START };
        case PS1:
            return new int[] { TouchPad.SHOULDER_L, TouchPad.SHOULDER_R, TouchPad.SHOULDER_L2, TouchPad.SHOULDER_R2 };
        case PS1_ANALOG:
            return new int[] { TouchPad.SHOULDER_L, TouchPad.SHOULDER_R, TouchPad.L3, TouchPad.R3 };
        case N64:
        case GC:
            return new int[] { TouchPad.SHOULDER_L, TouchPad.SHOULDER_R, TouchPad.Z, TouchPad.START };
        default:
            return new int[] { TouchPad.BLACK, TouchPad.WHITE, TouchPad.L3, TouchPad.R3 };
        }
    }

    /** This game's four; the console's when it has none, or not four different ones this console has. */
    static int[] buttons(Context c, String key, TouchPad pad) {
        String s = key == null ? null : GameStore.readSmall(c, BUTTONS_FILE + key);
        int[] ids = s == null ? new int[0] : java.util.Arrays.stream(s.split(",")).mapToInt(SurfacePanel::number).distinct().toArray();
        boolean good = ids.length == PLACES;
        for (int id : ids)
            good = good && pad.has(id) && pad.control(id).kind == TouchPad.Kind.BUTTON;
        return good ? ids : defaults(pad.layout);
    }

    private static int number(String s) {
        try {
            return Integer.parseInt(s.trim());
        } catch (NumberFormatException e) {
            return -1;
        }
    }

    static int speed(Context c) {
        try {
            int v = Integer.parseInt(String.valueOf(GameStore.readSmall(c, SPEED_FILE)));
            return Math.max(Aim.SLOWEST, Math.min(Aim.FASTEST, v));
        } catch (NumberFormatException e) {
            return Aim.SPEED;
        }
    }

    boolean settings() {
        return settings;
    }

    int speed() {
        return speed;
    }

    @Override
    void start() {
        running = true;
    }

    /** Nothing may stay pressed. */
    @Override
    void stop() {
        release();
        running = false;
    }

    @Override
    void release() {
        handler.removeCallbacks(look);
        aim.release();
        held.clear();
        finger = tapping = -1;
        trailed = 0;
        send();
    }

    /** The first touch counts too: it may be in the middle of a fight. */
    @Override
    boolean wakesOnly() {
        return false;
    }

    /** The pad goes up to the top edge. */
    @Override
    float strip() {
        return 70;
    }

    @Override
    long dimMs() {
        return 60_000;
    }

    @Override
    boolean step(boolean simple) {
        return false;   // it changes under the fingers only
    }

    private void send() {
        TouchPad.State s = new TouchPad.State();
        s.rx = aim.x;
        s.ry = aim.y;
        for (int i = 0; i < held.size(); i++) {
            TouchPad.Control c = places.get(held.valueAt(i));
            if (c.pushX != 0)
                s.rx = c.pushX * 32767;
            if (c.pushY != 0)
                s.ry = c.pushY * 32767;
            s.buttons |= c.bits;
            if (c.analog == TouchPad.AN_LT)
                s.lt = 255;
            else if (c.analog == TouchPad.AN_RT)
                s.rt = 255;
            else if (c.analog >= 0)
                s.analogMask |= 1 << c.analog;
        }
        if (s.equals(sent))
            return;
        sent = s;
        game.touch(s);
    }

    private static RectF place(int i, RectF out) {
        out.set(50 + i * 290, 730, 320 + i * 290, 1020);
        return out;
    }

    private int placeAt(float px, float py) {
        for (int i = 0; i < places.size(); i++)
            if (place(i, box).contains(px, py))
                return i;
        return -1;
    }

    // ---- Touch -------------------------------------------------------------------------------------------------------

    @Override
    boolean touch(int pointer, float px, float py, boolean down) {
        if (!running)
            return false;
        if (pointer == finger)
            return slide(px, py, down);
        if (pointer == tapping) {
            if (down)
                return false;
            tapping = -1;
            if (tappedPlace >= 0 && placeAt(px, py) == tappedPlace)
                choosing = choosing == tappedPlace ? -1 : tappedPlace;
            else if (tappedChoice >= 0 && choiceAt(px, py) == tappedChoice)
                choose(tappedChoice);
            else if (tapped != null && tapped.contains(px, py))
                tap(tapped);
            return true;
        }
        if (held.indexOfKey(pointer) >= 0) {
            if (down)
                return false;
            held.delete(pointer);
            send();
            return true;
        }
        return down && press(pointer, px, py);
    }

    private boolean press(int pointer, float px, float py) {
        int i = placeAt(px, py);
        if (settings) {
            if (tapping >= 0)
                return false;
            tappedPlace = i;
            tappedChoice = choosing >= 0 ? choiceAt(px, py) : -1;
            tapped = choosing >= 0 ? null : LESS.contains(px, py) ? LESS : MORE.contains(px, py) ? MORE : GEAR.contains(px, py) ? GEAR : null;
            if (tappedPlace < 0 && tappedChoice < 0 && tapped == null)
                return false;
            tapping = pointer;
            return true;
        }
        if (i >= 0) {
            held.put(pointer, i);
            send();
            return true;
        }
        if (finger >= 0 || !PAD.contains(px, py))
            return false;
        finger = pointer;
        x = downX = px;
        y = downY = py;
        trailed = 0;
        steppedAt = SystemClock.uptimeMillis();
        handler.removeCallbacks(look);
        handler.postDelayed(look, Aim.STEP_MS);
        return true;
    }

    private boolean slide(float px, float py, boolean down) {
        if (Float.isNaN(px)) {
            finger = -1;
            aim.release();
            send();
            return true;
        }
        if (looks)
            aim.move(px - x, py - y);
        x = px;
        y = py;
        System.arraycopy(trail, 0, trail, 2, trail.length - 2);
        trail[0] = x;
        trail[1] = y;
        trailed = Math.min(TRAIL, trailed + 1);
        if (!down) {   // the stick is let go at once, as a thumb would
            finger = -1;
            aim.release();
            send();
            if (GEAR.contains(downX, downY) && Math.hypot(x - downX, y - downY) < TAP)
                tap(GEAR);
        }
        return true;
    }

    /** Four in a row, three rows. */
    private static RectF choice(int i, RectF out) {
        float l = 80 + i % 4 * 272.5f, t = 80 + i / 4 * 197;
        out.set(l, t, l + 262.5f, t + 187);
        return out;
    }

    private int choiceAt(float px, float py) {
        for (int i = 0; i < choices.size(); i++)
            if (choice(i, box).contains(px, py))
                return i;
        return -1;
    }

    /** One that has another place already: the two change places. */
    private void choose(int i) {
        TouchPad.Control b = choices.get(i);
        int other = places.indexOf(b);
        if (other >= 0)
            places.set(other, places.get(choosing));
        places.set(choosing, b);
        choosing = -1;
        StringBuilder sb = new StringBuilder();
        for (TouchPad.Control p : places)
            sb.append(sb.length() == 0 ? "" : ",").append(p.id);
        if (game.key() != null)
            GameStore.writeSmall(context, BUTTONS_FILE + game.key(), sb.toString());
    }

    private void tap(RectF r) {
        if (r == GEAR) {
            settings = !settings;
            return;
        }
        if (!looks)
            return;
        speed = Math.max(Aim.SLOWEST, Math.min(Aim.FASTEST, speed + (r == MORE ? 1 : -1)));
        GameStore.writeSmall(context, SPEED_FILE, String.valueOf(speed));
    }

    // ---- Drawing -----------------------------------------------------------------------------------------------------

    @Override
    void draw(PanelView v, Canvas c, boolean simple, boolean dimmed) {
        if (dimmed) {
            line.setStrokeWidth(2);
            line.setColor(Theme.alpha(Theme.TEXT_FAINT, 0.32f));
            c.drawRoundRect(PAD, 40, 40, line);
            for (int i = 0; i < places.size(); i++)
                c.drawRoundRect(place(i, box), 40, 40, line);
            return;
        }
        fill.setColor(Theme.PANEL);
        c.drawRoundRect(PAD, 40, 40, fill);
        line.setStrokeWidth(4);
        line.setColor(Theme.LINE);
        c.drawRoundRect(PAD, 40, 40, line);
        if (choosing >= 0)
            for (int i = 0; i < choices.size(); i++)
                drawButton(v, c, choices.get(i), choice(i, box), choices.get(i) == places.get(choosing));
        else if (settings)
            drawSettings(v, c);
        else
            drawPad(v, c);
        for (int i = 0; i < places.size(); i++)
            drawButton(v, c, places.get(i), place(i, box), held.indexOfValue(i) >= 0 || i == choosing);
    }

    private void drawPad(PanelView v, Canvas c) {
        fill.setColor(Theme.LINE);
        for (int px = 110; px < 1160; px += 60)
            for (int py = 110; py < 660; py += 60)
                c.drawCircle(px, py, 4, fill);
        if (finger >= 0) {
            c.save();
            c.clipRect(PAD);
            line.setStrokeWidth(14);
            line.setColor(Theme.alpha(Theme.ACCENT, 0.45f));
            path.reset();   // one stroke: pieces would show where they meet
            path.moveTo(x, y);
            for (int i = 1; i < trailed; i++)
                path.lineTo(trail[2 * i], trail[2 * i + 1]);
            c.drawPath(path, line);
            fill.setColor(Theme.alpha(Theme.ACCENT, 0.25f));
            c.drawCircle(x, y, 62, fill);
            fill.setColor(Theme.ACCENT);
            c.drawCircle(x, y, 34, fill);
            c.restore();
        }
        words(v, 38, Theme.TEXT_DIM, Theme.MEDIUM);
        v.drawFit(c, context.getString(looks ? R.string.SURFACE_SLIDE : R.string.SURFACE_NO_STICK), 620, 640, 860);
        gear(c, Theme.TEXT_DIM);
    }

    /** Two sliders: what the button opens. */
    private void gear(Canvas c, int color) {
        line.setStrokeWidth(6);
        line.setColor(color);
        fill.setColor(color);
        float l = GEAR.left + 20, r = GEAR.right - 20, y1 = GEAR.centerY() - 14, y2 = GEAR.centerY() + 14;
        c.drawLine(l, y1, r, y1, line);
        c.drawLine(l, y2, r, y2, line);
        c.drawCircle(l + 14, y1, 10, fill);
        c.drawCircle(r - 14, y2, 10, fill);
    }

    private void drawSettings(PanelView v, Canvas c) {
        if (looks) {
            words(v, 44, Theme.TEXT, Theme.BOLD);
            v.drawFit(c, context.getString(R.string.SURFACE_SPEED), 620, 220, 1000);
            round(v, c, LESS, "−", speed > Aim.SLOWEST);
            round(v, c, MORE, "+", speed < Aim.FASTEST);
            words(v, 120, Theme.TEXT, Theme.BOLD);
            c.drawText(String.valueOf(speed), 620, 452, v.text);
        }
        words(v, 38, Theme.TEXT_DIM, Theme.MEDIUM);
        v.drawFit(c, context.getString(R.string.SURFACE_CHOOSE), 620, 640, 860);
        gear(c, Theme.ACCENT);
    }

    private void round(PanelView v, Canvas c, RectF r, String s, boolean on) {
        fill.setColor(Theme.PANEL_HI);
        c.drawCircle(r.centerX(), r.centerY(), r.width() / 2, fill);
        words(v, 90, on ? Theme.TEXT : Theme.TEXT_FAINT, Theme.BOLD);
        c.drawText(s, r.centerX(), r.centerY() + 31, v.text);
    }

    private static void words(PanelView v, float size, int color, android.graphics.Typeface face) {
        v.text.setTextAlign(Paint.Align.CENTER);
        v.text.setTypeface(face);
        v.text.setTextSize(size);
        v.text.setColor(color);
    }

    private void drawButton(PanelView v, Canvas c, TouchPad.Control b, RectF r, boolean on) {
        boolean white = b.id == TouchPad.WHITE;
        fill.setColor(on ? Theme.ACCENT : white ? 0xFFECE7DA : b.id == TouchPad.BLACK ? 0xFF1A1A1A : Theme.PANEL_HI);
        c.drawRoundRect(r, 40, 40, fill);
        if (!on) {
            line.setStrokeWidth(4);
            line.setColor(Theme.LINE);
            c.drawRoundRect(r, 40, 40, line);
        }
        words(v, 46, on || white ? 0xFF101513 : b.id == TouchPad.BLACK ? 0xFFF5F0E4 : Theme.TEXT, Theme.BOLD);
        v.drawFit(c, name(b), r.centerX(), r.centerY() + 16, r.width() - 30);
    }

    /** What is written on it. */
    String name(TouchPad.Control c) {
        switch (c.id) {
        case TouchPad.BLACK:
            return context.getString(R.string.PANEL_BLACK);
        case TouchPad.WHITE:
            return context.getString(R.string.PANEL_WHITE);
        case TouchPad.BACK:
            return context.getString(R.string.PANEL_BACK);
        case TouchPad.START:
            return context.getString(R.string.PANEL_START);
        case TouchPad.SELECT:
            return "Select";
        default:
            break;
        }
        switch (c.glyph) {
        case TouchPad.GLYPH_CROSS:
            return "✕";
        case TouchPad.GLYPH_CIRCLE:
            return "○";
        case TouchPad.GLYPH_SQUARE:
            return "□";
        case TouchPad.GLYPH_TRIANGLE:
            return "△";
        case TouchPad.GLYPH_UP:
            return "C ↑";
        case TouchPad.GLYPH_DOWN:
            return "C ↓";
        case TouchPad.GLYPH_LEFT:
            return "C ←";
        case TouchPad.GLYPH_RIGHT:
            return "C →";
        default:
            return c.label;
        }
    }
}
