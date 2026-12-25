package fr.adserver.xrecomp;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.RectF;

/**
 * Reflection: the game's picture upside down below it, as in dark water that moves a little; a finger makes rings. A
 * small copy of the picture's middle twenty times a second, bent by the graphics chip along a coarse grid. The simple
 * one: ten a second, on still water.
 */
final class ReflectionPanel extends PanelModule {
    static final PanelModule.Kind KIND = new PanelModule.Kind("reflection", R.string.PANEL_REFLECTION, R.string.PANEL_REFLECTION_DETAIL,
                                                              ReflectionPanel::new);

    static final int STEP_MS = 50, SIMPLE_MS = 100;
    /** The copy's height: a whole 16:9 picture would be 320 x 180, only its middle is taken. */
    static final int HIGH = 180;
    /** The grid the picture is bent along, and how far it goes past the edges, so that a bent edge never shows. */
    private static final int COLS = 12, ROWS = 72, OVER = 90;
    static final long RING_MS = 1800;
    private static final long NEXT_MS = 260;
    private static final int DROPS = 6, RINGS = 3;
    /** Seen from the side, a ring is flat; how far it goes; how far a finger slides between two of them. */
    private static final float FLAT = 0.32f, REACH = 330, APART = 90;
    private static final int NIGHT = 0xFF070B16;

    private final RectF part = new RectF();
    private final float[] mesh = new float[2 * (COLS + 1) * (ROWS + 1)], across = new float[COLS + 1];
    /** Darker and darker, away from the shore. */
    private final int[] night = new int[(COLS + 1) * (ROWS + 1)];
    private final Paint art = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG), line = new Paint(Paint.ANTI_ALIAS_FLAG);
    /** What is drawn, and what the next copy goes into, never the same. */
    private Bitmap front, back;
    private boolean pending, running;
    /** The water's own time: it stands still in the simple one. */
    private long water, at;
    private final float[] dropX = new float[DROPS], dropY = new float[DROPS];
    private final long[] dropAt = new long[DROPS];
    private int next, finger = -1;
    private float lastX, lastY;

    ReflectionPanel(Context c, GamePanel.Game game) {
        super(c, game);
        line.setStyle(Paint.Style.STROKE);
        line.setStrokeWidth(3);
        for (int i = 0; i < night.length; i++) {
            float down = Math.max(0, Math.min(1, high(i / (COLS + 1)) / PanelView.H)), k = 0.95f - 0.86f * down;
            night[i] = Color.rgb(Math.round(255 * k * 0.98f), Math.round(255 * k * 0.98f), Math.round(255 * k));
        }
        for (int i = 0; i <= COLS; i++)
            across[i] = (float)Math.sin(i * 1.7);
        java.util.Arrays.fill(dropAt, Long.MIN_VALUE / 2);
        at = PanelView.clock.now();
    }

    @Override
    void start() {
        running = true;
        at = PanelView.clock.now();
    }

    @Override
    void stop() {
        running = false;
        finger = -1;
    }

    /** It is the game's picture: as long as the game is there. */
    @Override
    long dimMs() {
        return Long.MAX_VALUE;
    }

    @Override
    int stepMs(boolean simple) {
        return simple ? SIMPLE_MS : STEP_MS;
    }

    @Override
    boolean step(boolean simple) {
        long now = PanelView.clock.now();
        if (!simple)
            water += Math.min(200, now - at);
        at = now;
        copy();
        return front != null;
    }

    /** The middle of the picture, as wide as this screen's shape asks. */
    private void copy() {
        float shape = game.shape();
        if (pending || shape <= 0)
            return;
        float want = PanelView.W / PanelView.H, w = Math.min(1, want / shape), h = Math.min(1, shape / want);
        part.set((1 - w) / 2, (1 - h) / 2, (1 + w) / 2, (1 + h) / 2);
        int wide = Math.round(HIGH * want);
        if (back == null)
            back = Bitmap.createBitmap(wide, HIGH, Bitmap.Config.ARGB_8888);
        pending = true;
        game.copy(part, back, ok -> {
            pending = false;
            if (!ok || !running)
                return;
            Bitmap b = front;
            front = back;
            back = b;
        });
    }

    // ---- The finger --------------------------------------------------------------------------------------------------

    @Override
    void release() {
        finger = -1;
    }

    @Override
    boolean touch(int pointer, float x, float y, boolean down) {
        if (!down) {
            if (pointer == finger)
                finger = -1;
            return false;
        }
        if (finger >= 0 && (pointer != finger || Math.hypot(x - lastX, y - lastY) < APART))
            return false;
        finger = pointer;
        lastX = dropX[next] = x;
        lastY = dropY[next] = y;
        dropAt[next] = PanelView.clock.now();
        next = (next + 1) % DROPS;
        return false;   // the next step draws it
    }

    int ringsForTest() {
        int n = 0;
        for (long t : dropAt)
            if (PanelView.clock.now() - t < RING_MS + (RINGS - 1) * NEXT_MS)
                n++;
        return n;
    }

    // ---- Drawing -----------------------------------------------------------------------------------------------------

    /** Where a line of the grid is on still water: the picture's first one is the lowest. */
    private static float high(int row) {
        return -OVER + (PanelView.H + 2 * OVER) * (1 - row / (float)ROWS);
    }

    /** Where each point of the picture goes: upside down, each line of water a little aside, the rings pushing outwards. */
    private void bend(boolean simple) {
        double t = water / 1000.0;
        int k = 0;
        for (int r = 0; r <= ROWS; r++) {
            float y = high(r);
            float near = 0.55f + 0.45f * Math.max(0, y) / PanelView.H;             // calmer at the shore
            float a = near * (float)(16 * Math.sin(y * 0.043 + t * 1.3) + 17 * Math.sin(y * 0.101 - t * 1.9)
                                         + 12 * Math.sin(y * 0.163 + t * 2.3) + 8 * Math.sin(y * 0.019 + t * 0.7));
            float b = near * (float)(16 * Math.sin(y * 0.071 + t * 1.1));
            float up = near * (float)(7 * Math.sin(y * 0.031 + t * 1.6));
            for (int c = 0; c <= COLS; c++) {
                mesh[k++] = -OVER + (PanelView.W + 2 * OVER) * c / (float)COLS + a + b * across[c];
                mesh[k++] = y + up;
            }
        }
        if (simple)
            return;
        for (int d = 0; d < DROPS; d++) {
            long age = at - dropAt[d];
            if (age < 0 || age >= RING_MS)
                continue;
            float gone = age / (float)RING_MS, edge = REACH * gone, push = 26 * (1 - gone);
            for (int i = 0; i < mesh.length; i += 2) {
                float x = mesh[i] - dropX[d], y = (mesh[i + 1] - dropY[d]) / FLAT, far = (float)Math.hypot(x, y);
                float in = 1 - Math.abs(far - edge) / 110;
                if (in <= 0 || far < 1)
                    continue;
                mesh[i] += push * in * x / far;
                mesh[i + 1] += push * in * y / far * FLAT;
            }
        }
    }

    @Override
    void draw(PanelView v, Canvas c, boolean simple, boolean dimmed) {
        c.drawColor(NIGHT);
        if (front == null || dimmed)
            return;
        bend(simple);
        c.drawBitmapMesh(front, COLS, ROWS, mesh, 0, night, 0, art);
        if (simple)
            return;
        for (int d = 0; d < DROPS; d++)
            for (int i = 0; i < RINGS; i++) {
                long age = at - dropAt[d] - i * NEXT_MS;
                if (age < 0 || age >= RING_MS)
                    continue;
                float gone = age / (float)RING_MS, r = 20 + REACH * gone;
                line.setColor(Theme.alpha(0xFFF5F0E4, 0.7f * (1 - gone) * (1 - gone)));
                c.drawOval(dropX[d] - r, dropY[d] - r * FLAT, dropX[d] + r, dropY[d] + r * FLAT, line);
            }
    }
}
