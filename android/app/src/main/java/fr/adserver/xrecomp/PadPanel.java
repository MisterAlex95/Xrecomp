package fr.adserver.xrecomp;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;

import java.util.ArrayList;
import java.util.List;

/**
 * Controller: the pad drawn large, what is pressed lights up. Drawn again only when something changes, 30 times a second
 * at most, 10 for the simple one.
 */
final class PadPanel extends PanelModule {
    static final PanelModule.Kind KIND =
            new PanelModule.Kind("pad", R.string.PANEL_PAD, R.string.PANEL_PAD_DETAIL, PadPanel::new);

    private static final int DARK = 0xFF0B100E, FACE = 0xFF3A443E, INK = 0xFF06120B;
    /** Button, centre, letter and its colour (the Xbox's). */
    private static final Object[][] LETTERS = { { PadWatch.Y, 920f, 360f, "Y", 0xFFFFD98A }, { PadWatch.A, 920f, 540f, "A", 0xFF52E58C },
                                                { PadWatch.X, 830f, 450f, "X", 0xFF6CC3FF }, { PadWatch.B, 1010f, 450f, "B", 0xFFFF5A5A } };
    private static final int[][] NAMES = {
        { PadWatch.UP, R.string.PAD_UP }, { PadWatch.DOWN, R.string.PAD_DOWN }, { PadWatch.LEFT, R.string.PAD_LEFT },
        { PadWatch.RIGHT, R.string.PAD_RIGHT }, { PadWatch.L2, R.string.PAD_L2 }, { PadWatch.R2, R.string.PAD_R2 },
        { PadWatch.L3, R.string.PAD_L3 }, { PadWatch.R3, R.string.PAD_R3 } };

    private final PadWatch pad;
    private final Path body = new Path(), cross = new Path();
    private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG), line = new Paint(Paint.ANTI_ALIAS_FLAG);
    private int seen = -1;

    PadPanel(Context c, GamePanel.Game game) {
        super(c, game);
        pad = game.pad();
        line.setStyle(Paint.Style.STROKE);
        body.moveTo(330, 260);
        body.lineTo(910, 260);
        body.quadTo(1090, 260, 1130, 520);
        body.lineTo(1170, 800);
        body.quadTo(1160, 930, 1050, 880);
        body.lineTo(890, 720);
        body.lineTo(350, 720);
        body.lineTo(190, 880);
        body.quadTo(80, 930, 70, 800);
        body.lineTo(110, 520);
        body.quadTo(150, 260, 330, 260);
        body.close();
        float x = 480, y = 620, a = 27, b = 78;
        cross.addRoundRect(x - a, y - b, x + a, y + b, 12, 12, Path.Direction.CW);
        cross.addRoundRect(x - b, y - a, x + b, y + a, 12, 12, Path.Direction.CW);
    }

    @Override
    int stepMs(boolean simple) {
        return simple ? 100 : 33;
    }

    @Override
    boolean step(boolean simple) {
        boolean changed = pad.version != seen;
        seen = pad.version;
        return changed;
    }

    /** It is watched, not touched: five minutes. */
    @Override
    long dimMs() {
        return 300_000;
    }

    private void disc(Canvas c, float x, float y, float r, int color) {
        fill.setColor(color);
        c.drawCircle(x, y, r, fill);
    }

    private void bar(Canvas c, float l, float t, float r, float b, int color) {
        fill.setColor(color);
        c.drawRoundRect(l, t, r, b, (b - t) / 2, (b - t) / 2, fill);
    }

    @Override
    void draw(PanelView v, Canvas c, boolean simple, boolean dimmed) {
        if (dimmed) {
            line.setStrokeWidth(3);
            line.setColor(Theme.alpha(Theme.TEXT_FAINT, 0.4f));
            c.drawPath(body, line);
            return;
        }
        int held = pad.held(), on = Theme.ACCENT;
        fill.setColor(Theme.PANEL_HI);
        c.drawPath(body, fill);
        line.setStrokeWidth(6);
        line.setColor(Theme.LINE);
        c.drawPath(body, line);
        v.text.setTextAlign(Paint.Align.CENTER);
        v.text.setTypeface(Theme.BOLD);
        trigger(c, 230, pad.lt, (held & PadWatch.L2) != 0);
        trigger(c, 750, pad.rt, (held & PadWatch.R2) != 0);
        key(v, c, 508, 150, 604, 220, "L1", (held & PadWatch.L1) != 0);
        key(v, c, 636, 150, 732, 220, "R1", (held & PadWatch.R1) != 0);
        key(v, c, 540, 420, 606, 456, null, (held & PadWatch.SELECT) != 0);
        key(v, c, 634, 420, 700, 456, null, (held & PadWatch.START) != 0);
        stick(c, 340, 450, 95, 62, 45, pad.lx, pad.ly, (held & PadWatch.L3) != 0);
        stick(c, 760, 620, 80, 55, 36, pad.rx, pad.ry, (held & PadWatch.R3) != 0);
        fill.setColor(DARK);
        c.drawPath(cross, fill);
        for (int i = 0; i < 4; i++) {
            int[] d = { PadWatch.UP, PadWatch.DOWN, PadWatch.LEFT, PadWatch.RIGHT };
            if ((held & d[i]) != 0)
                disc(c, 480 + (i == 2 ? -52 : i == 3 ? 52 : 0), 620 + (i == 0 ? -52 : i == 1 ? 52 : 0), 24, on);
        }
        v.text.setTextSize(54);
        for (Object[] l : LETTERS) {
            boolean lit = (held & (int)l[0]) != 0;
            float x = (float)l[1], y = (float)l[2];
            int color = (int)l[4];
            disc(c, x, y, 50, lit ? color : DARK);
            line.setColor(color);
            c.drawCircle(x, y, 50, line);
            v.text.setColor(lit ? INK : color);
            c.drawText((String)l[3], x, y + 20, v.text);
        }
        v.text.setTypeface(Theme.MEDIUM);
        v.text.setTextSize(40);
        v.text.setColor(Theme.TEXT_DIM);
        v.drawFit(c, words(held), PanelView.W / 2, 1010, PanelView.W - 120);
    }

    /** How far the trigger is pulled; a trigger that is a plain button is full. */
    private void trigger(Canvas c, float l, float pull, boolean held) {
        bar(c, l, 150, l + 260, 220, DARK);
        float p = pull > 0.02f ? Math.min(1, pull) : held ? 1 : 0;
        bar(c, l, 150, l + 70 + 190 * p, 220, p > 0 ? Theme.ACCENT : FACE);
    }

    private void key(PanelView v, Canvas c, float l, float t, float r, float b, String name, boolean on) {
        bar(c, l, t, r, b, on ? Theme.ACCENT : DARK);
        if (name == null)
            return;
        v.text.setTextSize(34);
        v.text.setColor(on ? INK : Theme.TEXT_DIM);
        c.drawText(name, (l + r) / 2, (t + b) / 2 + 12, v.text);
    }

    private void stick(Canvas c, float x, float y, float well, float cap, float reach, float dx, float dy, boolean click) {
        float d = (float)Math.hypot(dx, dy), k = d > 1 ? 1 / d : 1;
        disc(c, x, y, well, click ? Theme.ACCENT_DEEP : DARK);
        disc(c, x + dx * k * reach, y + dy * k * reach, cap, d > 0.15f || click ? Theme.ACCENT : FACE);
    }

    /** « A and right trigger »; nothing held: what the panel is for. */
    String words(int held) {
        List<String> l = new ArrayList<>();
        for (Object[] b : LETTERS)
            if ((held & (int)b[0]) != 0)
                l.add((String)b[3]);
        for (int[] n : NAMES)
            if ((held & n[0]) != 0)
                l.add(context.getString(n[1]));
        if (l.isEmpty())
            return context.getString(R.string.PAD_NOTHING);
        String last = l.remove(l.size() - 1);
        return l.isEmpty() ? last : context.getString(R.string.PAD_AND, android.text.TextUtils.join(", ", l), last);
    }
}
