package fr.adserver.xrecomp;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapShader;
import android.graphics.Canvas;
import android.graphics.Matrix;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.graphics.Shader;

/**
 * Disc: the game's picture on a disc that turns while the game runs, and the time played; the ring is the present hour.
 * A touch on the disc pauses the game, another goes on. The simple one does not turn.
 */
final class DiscPanel extends PanelModule {
    static final PanelModule.Kind KIND =
            new PanelModule.Kind("disc", R.string.PANEL_DISC, R.string.PANEL_DISC_DETAIL, DiscPanel::new);

    private static final float X = 620, Y = 450, RADIUS = 360, RING = 405, DEGREES_A_SECOND = 24;
    private static final int STEP_MS = 50;

    private final Paint art = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG),
                        fill = new Paint(Paint.ANTI_ALIAS_FLAG), line = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Matrix place = new Matrix();
    private final Path shine = new Path(), glint = new Path();
    private final RectF ring = new RectF(X - RING, Y - RING, X + RING, Y + RING);
    private final BitmapShader face;
    private float angle = -18;
    private long last = -1, seconds = -1;
    private boolean paused, inside;

    DiscPanel(Context c, GamePanel.Game game) {
        super(c, game);
        int side = (int)(2 * RADIUS);
        Bitmap b = Bitmap.createBitmap(side, side, Bitmap.Config.ARGB_8888);
        new Poster().fill(new Canvas(b), new RectF(0, 0, side, side), game.picture(), game.hue(), TitleArt.initials(game.title()));
        face = new BitmapShader(b, Shader.TileMode.CLAMP, Shader.TileMode.CLAMP);
        art.setShader(face);
        line.setStyle(Paint.Style.STROKE);
        line.setStrokeCap(Paint.Cap.ROUND);
        wedge(shine, 224, 249);
        wedge(glint, 44, 69);
    }

    /** A sector of the disc between two angles, clockwise from the right. */
    private static void wedge(Path p, float from, float to) {
        p.moveTo(X, Y);
        p.arcTo(new RectF(X - RADIUS, Y - RADIUS, X + RADIUS, Y + RADIUS), from, to - from, false);
        p.close();
    }

    @Override
    void stop() {
        last = -1;
    }

    @Override
    int stepMs(boolean simple) {
        return simple ? 0 : STEP_MS;
    }

    /** It turns for a while without a touch, then rests in the dark like the others. */
    @Override
    long dimMs() {
        return 120_000;
    }

    @Override
    boolean step(boolean simple) {
        long now = PanelView.clock.now();
        if (last >= 0 && !simple)
            angle = (angle + Math.min(200, now - last) * DEGREES_A_SECOND / 1000) % 360;
        last = now;
        long s = game.playedMs() / 1000;
        boolean changed = s != seconds;
        seconds = s;
        return changed || !simple;
    }

    float angleForTest() {
        return angle;
    }

    @Override
    boolean touch(int pointer, float x, float y, boolean down) {
        boolean on = Math.hypot(x - X, y - Y) <= RING;
        if (down) {
            inside = on;
            return false;
        }
        if (inside && on)
            game.pause();
        inside = false;
        return true;
    }

    @Override
    void draw(PanelView v, Canvas c, boolean simple, boolean dimmed) {
        paused = game.menuOpen();
        long played = game.playedMs();
        float hour = played % 3_600_000L / 3_600_000f * 360;
        line.setStrokeWidth(dimmed ? 4 : 12);
        line.setColor(dimmed ? Theme.alpha(Theme.ACCENT, 0.4f) : Theme.ACCENT);
        c.drawArc(ring, -90, Math.max(2, hour), false, line);
        v.text.setTextAlign(Paint.Align.CENTER);
        v.text.setTypeface(Theme.BOLD);
        v.text.setTextSize(64);
        if (dimmed) {
            v.text.setColor(Theme.alpha(Theme.TEXT_DIM, 0.5f));
            c.drawText(minutes(played), X, 955, v.text);
            return;
        }
        fill.setColor(Theme.PANEL);
        c.drawCircle(X, Y, RADIUS + 15, fill);
        line.setStrokeWidth(4);
        line.setColor(Theme.LINE);
        c.drawCircle(X, Y, RADIUS + 15, line);
        place.setTranslate(X - RADIUS, Y - RADIUS);
        place.postRotate(angle, X, Y);
        face.setLocalMatrix(place);
        art.setShader(face);   // the canvas keeps the matrix it was given
        c.drawCircle(X, Y, RADIUS, art);
        fill.setColor(0x2EFFFFFF);
        c.drawPath(shine, fill);
        fill.setColor(0x1FFFFFFF);
        c.drawPath(glint, fill);
        fill.setColor(0xE6D8DDD6);
        c.drawCircle(X, Y, 95, fill);
        fill.setColor(0xFF000000);
        c.drawCircle(X, Y, 42, fill);
        v.text.setColor(Theme.TEXT);
        v.drawFit(c, context.getString(paused ? R.string.PANEL_PAUSED : R.string.DISC_PLAYED, minutes(played)), X, 955, PanelView.W - 120);
        v.text.setTypeface(Theme.MEDIUM);
        v.text.setTextSize(36);
        v.text.setColor(Theme.TEXT_DIM);
        v.drawFit(c, context.getString(paused ? R.string.DISC_RESUME : R.string.DISC_PAUSE), X, 1015, PanelView.W - 120);
    }

    private String minutes(long ms) {
        return GamePanel.minutes(context, ms);
    }
}
