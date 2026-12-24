package fr.adserver.xrecomp;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.RadialGradient;
import android.graphics.RectF;
import android.graphics.Shader;
import android.graphics.Typeface;
import android.os.BatteryManager;
import android.text.format.DateFormat;

import java.util.Date;

/**
 * Ambience: the colours of the picture's bottom edge run on below it, soft and slow, with the time and the battery.
 * The game's picture is copied at 16 x 4 pixels, four times a second. The simple one copies nothing: the colours of the
 * game's last picture stay.
 */
final class AmbiencePanel extends PanelModule {
    static final PanelModule.Kind KIND =
            new PanelModule.Kind("ambience", R.string.PANEL_AMBIENCE, R.string.PANEL_AMBIENCE_DETAIL, AmbiencePanel::new);

    static final int COLS = 16, ROWS = 4, STEP_MS = 250;
    /** The part of the picture whose colours are taken: its bottom. */
    private static final RectF EDGE = new RectF(0, 0.7f, 1, 1);
    /** How much of the way to the new colours is gone at each copy. */
    private static final float EASE = 0.22f;
    /** The brightest ground behind the white words: 4.5 to 1. */
    private static final double UNDER_WORDS = 0.15;
    /** Where the left, right and middle lights are, and how far they go (parts of the grid); the order they are drawn in. */
    private static final float[][] AT = { { 0.1f, 0.2f, 0.9f }, { 0.7f, 0, 0.9f }, { 0.45f, 1, 0.8f } };
    private static final int[] ORDER = { 0, 2, 1 };
    /** The part of the way where a light has become the colour around it. */
    private static final float MID = 0.45f;
    private static final long BATTERY_MS = 10_000;

    /** Left, right, middle, what is between middle and right, then the ground they fade into: r, g, b each. */
    private static final int LIGHTS = 5;
    private final float[] now = new float[3 * LIGHTS], want = new float[3 * LIGHTS], hsv = new float[3];
    private final int[] pixels = new int[COLS * ROWS], drawn = new int[LIGHTS];
    private final Bitmap copy = Bitmap.createBitmap(COLS, ROWS, Bitmap.Config.ARGB_8888);
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.DITHER_FLAG);
    private final Shader[] glows = new Shader[3];
    private final Typeface light = Typeface.create("sans-serif-light", Typeface.NORMAL);
    private boolean pending, running, first = true;
    private String time = "", battery = "";
    private long batteryAt = Long.MIN_VALUE;
    private float hours;

    AmbiencePanel(Context c, GamePanel.Game game) {
        super(c, game);
        paint.setDither(true);
        Bitmap p = game.picture();   // before the first copy, and all there is in the simple one
        if (p != null) {
            Bitmap s = Bitmap.createScaledBitmap(p, COLS, ROWS, true);
            s = s.getConfig() == Bitmap.Config.ARGB_8888 ? s : s.copy(Bitmap.Config.ARGB_8888, false);
            s.getPixels(pixels, 0, COLS, 0, 0, COLS, ROWS);
        } else {
            java.util.Arrays.fill(pixels, Color.HSVToColor(new float[] { game.hue(), 0.55f, 0.6f }));
        }
        aim();
        step(true);
    }

    @Override
    void start() {
        running = true;
    }

    @Override
    void stop() {
        running = false;
    }

    /** It is meant to be there all along: the clock moves with the layout (burn-in), the light is low. */
    @Override
    long dimMs() {
        return Long.MAX_VALUE;
    }

    @Override
    int stepMs(boolean simple) {
        return simple ? 0 : STEP_MS;
    }

    @Override
    boolean step(boolean simple) {
        if (!simple && running && !pending) {
            pending = true;
            game.copy(EDGE, copy, ok -> {
                pending = false;
                if (!ok || !running)
                    return;
                copy.getPixels(pixels, 0, COLS, 0, 0, COLS, ROWS);
                aim();
            });
        }
        boolean changed = words();
        for (int i = 0; i < now.length; i++)
            now[i] = first ? want[i] : now[i] + (want[i] - now[i]) * EASE;
        first = false;
        for (int i = 0; i < LIGHTS; i++) {
            int c = Color.rgb(Math.round(now[3 * i]), Math.round(now[3 * i + 1]), Math.round(now[3 * i + 2]));
            if (apart(c, drawn[i]) > 2) {
                drawn[i] = c;
                changed = true;
                if (i < 4)
                    glows[i == 3 ? 1 : i] = null;
            }
        }
        return changed;
    }

    private static int apart(int a, int b) {
        return Math.max(Math.abs(Color.red(a) - Color.red(b)),
                        Math.max(Math.abs(Color.green(a) - Color.green(b)), Math.abs(Color.blue(a) - Color.blue(b))));
    }

    /** The lights from the pixels, each from its quarter of the edge, the bright and coloured ones first. */
    private void aim() {
        mean(0, 0, COLS / 4, 1.3f);
        mean(1, COLS * 3 / 4, COLS, 1.2f);
        mean(2, COLS / 4, COLS / 2, 1.2f);
        mean(3, COLS / 2, COLS * 3 / 4, 1.15f);
        mean(4, 0, COLS, 0.16f);
        while (tooBright())   // snow, a white menu: the time stays legible
            for (int i = 0; i < want.length; i++)
                if (i / 3 != 1)   // the right one is far from them
                    want[i] *= 0.96f;
    }

    /** Whether the lights, put together as draw() does, are too bright somewhere behind the words. */
    private boolean tooBright() {
        for (int x = 320; x <= 920; x += 60)
            for (int y = 440; y <= 660; y += 55) {
                float r = want[12], g = want[13], b = want[14];
                for (int k = 0; k < ORDER.length; k++) {
                    int i = ORDER[k], around = i == 1 ? 3 : i;
                    float d = (float)Math.hypot(x - AT[i][0] * PanelView.W, y - AT[i][1] * PanelView.H) / (AT[i][2] * PanelView.W);
                    if (d >= 1)
                        continue;
                    float mid = i == 1 ? 0.75f : 0.55f, in = Math.min(1, d / MID);   // 0 at the light, 1 where it is around's
                    float a = d < MID ? 1 + (mid - 1) * in : mid * (1 - d) / (1 - MID);
                    r += a * (want[3 * i] + (want[3 * around] - want[3 * i]) * in - r);
                    g += a * (want[3 * i + 1] + (want[3 * around + 1] - want[3 * i + 1]) * in - g);
                    b += a * (want[3 * i + 2] + (want[3 * around + 2] - want[3 * i + 2]) * in - b);
                }
                if (GamePalette.luminance(Color.rgb(Math.round(r), Math.round(g), Math.round(b))) > UNDER_WORDS)
                    return true;
            }
        return false;
    }

    private void mean(int at, int from, int to, float strength) {
        float r = 0, g = 0, b = 0, sum = 0;
        for (int y = 0; y < ROWS; y++)
            for (int x = from; x < to; x++) {
                int p = pixels[y * COLS + x], hi = Math.max(Color.red(p), Math.max(Color.green(p), Color.blue(p))),
                    lo = Math.min(Color.red(p), Math.min(Color.green(p), Color.blue(p)));
                float w = 1 + hi + 4 * (hi - lo);   // the black bars beside a 4:3 picture hardly count
                r += w * Color.red(p);
                g += w * Color.green(p);
                b += w * Color.blue(p);
                sum += w;
            }
        // A mean is greyer than the picture it comes from: some of the colour is given back.
        Color.RGBToHSV(Math.round(r / sum), Math.round(g / sum), Math.round(b / sum), hsv);
        hsv[1] = Math.min(1, hsv[1] * 1.25f);
        hsv[2] = Math.min(1, hsv[2] * strength);
        int c = Color.HSVToColor(hsv);
        want[3 * at] = Color.red(c);
        want[3 * at + 1] = Color.green(c);
        want[3 * at + 2] = Color.blue(c);
    }

    /** The time and the battery; true when they changed. */
    private boolean words() {
        String t = DateFormat.getTimeFormat(context).format(new Date());
        boolean changed = !t.equals(time);
        time = t;
        long at = PanelView.clock.now();
        if (batteryAt != Long.MIN_VALUE && at - batteryAt < BATTERY_MS)
            return changed;
        batteryAt = at;
        String b = batteryWords();
        changed |= !b.equals(battery);
        battery = b;
        return changed;
    }

    private String batteryWords() {
        BatteryManager bm = context.getSystemService(BatteryManager.class);
        int pct = bm == null ? 0 : bm.getIntProperty(BatteryManager.BATTERY_PROPERTY_CAPACITY);
        if (pct <= 0 || pct > 100)
            return "";
        if (bm.isCharging())
            return context.getString(R.string.AMBIENCE_CHARGING, pct);
        long left = minutesLeft(bm.getIntProperty(BatteryManager.BATTERY_PROPERTY_CHARGE_COUNTER),
                                bm.getIntProperty(BatteryManager.BATTERY_PROPERTY_CURRENT_NOW));
        return left <= 0 ? context.getString(R.string.PANEL_BATTERY, pct + " %")
                         : context.getString(R.string.AMBIENCE_LEFT, pct, left / 60, left % 60);
    }

    /**
     * What is left at the present pace, rounded to ten minutes, 0 when the device does not say (some give other units,
     * or nothing). The pace is smoothed: a loading screen does not change it much.
     */
    long minutesLeft(int microAmpHours, int microAmps) {
        if (microAmpHours <= 0 || microAmps == 0 || microAmps == Integer.MIN_VALUE)
            return 0;
        float h = microAmpHours / (float)Math.abs(microAmps);
        if (h < 0.1f || h > 24)
            return 0;
        hours = hours == 0 ? h : hours + (h - hours) * 0.2f;
        return Math.max(10, Math.round(hours * 6) * 10L);
    }

    @Override
    void draw(PanelView v, Canvas c, boolean simple, boolean dimmed) {
        // Over the edges: the layout moves by a few pixels, and the screen may not have the grid's shape.
        float l = -400, t = -400, r = PanelView.W + 400, b = PanelView.H + 400;
        paint.setShader(null);
        paint.setColor(drawn[4]);
        c.drawRect(l, t, r, b, paint);
        paint.setColor(0xFF000000);
        for (int i : ORDER)
            glow(c, i, l, t, r, b);
        v.text.setTextAlign(Paint.Align.CENTER);
        v.text.setColor(Theme.ON_ART);
        v.text.setTypeface(light);
        v.text.setTextSize(150);
        c.drawText(time, PanelView.W / 2, 560, v.text);
        v.text.setTypeface(Theme.MEDIUM);
        v.text.setTextSize(42);
        v.drawFit(c, battery, PanelView.W / 2, 640, PanelView.W - 160);
    }

    private void glow(Canvas c, int i, float l, float t, float r, float b) {
        int around = drawn[i == 1 ? 3 : i];   // the right one goes through the colour beside it
        if (glows[i] == null)
            glows[i] = new RadialGradient(AT[i][0] * PanelView.W, AT[i][1] * PanelView.H, AT[i][2] * PanelView.W,
                                          new int[] { drawn[i], Theme.alpha(around, i == 1 ? 0.75f : 0.55f), Theme.alpha(around, 0) },
                                          new float[] { 0, MID, 1 }, Shader.TileMode.CLAMP);
        paint.setShader(glows[i]);
        c.drawRect(l, t, r, b, paint);
    }

    int[] lightsForTest() {
        return drawn.clone();
    }
}
