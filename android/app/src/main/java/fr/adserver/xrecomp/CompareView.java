package fr.adserver.xrecomp;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RadialGradient;
import android.graphics.Rect;
import android.graphics.RectF;
import android.graphics.Shader;
import android.text.TextPaint;
import android.view.MotionEvent;
import android.view.View;

import java.io.File;

/**
 * Before / after of a game's picture settings (the new interface): one picture, cut in two, drawn as the console's own
 * resolution on the left and as chosen on the right. The picture is the game's when the device has one (source()),
 * else an example drawn here; the line under it says which, and that the difference is a simulation made larger.
 */
final class CompareView extends View {
    /** What a picture setting changes here: how many times the console's resolution, its shape, its screen effect. */
    static final class Look {
        final int level;
        final boolean wide;
        final String effect;

        Look(int level, boolean wide, String effect) {
            this.level = level;
            this.wide = wide;
            this.effect = effect;
        }

        static final Look NATIVE = new Look(1, false, null);

        /** What the game draws with, from Settings' values and its own (GameProfile.play). */
        static Look of(Console c, RecompConfig global, RecompConfig game) {
            boolean xbox = c == null || c == Console.XBOX;
            String own = xbox ? GameSettings.effective(global, game, "RECOMP_GPU_SCALE") : null;
            String all = GameSettings.effective(global, game, ConsoleVideo.ENV_UPSCALE);
            String shape = xbox ? GameSettings.effective(global, game, "RECOMP_ASPECT")
                                : GameSettings.effective(global, game, ConsoleVideo.ENV_SCALE);
            return new Look(c == Console.GBA ? 1 : "auto".equals(own) ? 3 : number(own != null ? own : all),
                            xbox ? "16:9".equals(shape) : ConsoleVideo.SCALE_STRETCH.equals(shape),
                            GameSettings.effective(global, game, ConsoleVideo.ENV_SHADER));
        }

        private static int number(String s) {
            try {
                return s == null ? 1 : Math.max(1, Math.min(8, Integer.parseInt(s.trim())));
            } catch (NumberFormatException e) {
                return 1;
            }
        }

        @Override
        public boolean equals(Object o) {
            return o instanceof Look && ((Look)o).level == level && ((Look)o).wide == wide
                   && java.util.Objects.equals(((Look)o).effect, effect);
        }

        @Override
        public int hashCode() {
            return level;
        }
    }

    static final int SOURCE_W = 640;
    static final int CAPTION_H = 44;

    private Bitmap source;
    private boolean example;
    private Look after = Look.NATIVE;
    private String afterName = "";
    private Bitmap before, now;
    private float split = 0.5f;
    /** The new interface's large picture: as big as it is given, its captions over it, head the screen's title. */
    private String head;
    private final Paint face = new Paint(Paint.ANTI_ALIAS_FLAG), line = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint sharp = new Paint(), smooth = new Paint(Paint.FILTER_BITMAP_FLAG);
    private final TextPaint tag = new TextPaint(Paint.ANTI_ALIAS_FLAG), caption = new TextPaint(Paint.ANTI_ALIAS_FLAG);
    private final RectF box = new RectF(), pic = new RectF(), t = new RectF();
    private final Path clip = new Path();

    CompareView(Context c) {
        super(c);
        tag.setTypeface(Theme.MEDIUM);
        tag.setTextSize(Theme.T_SMALL);
        caption.setTypeface(Theme.REGULAR);
        caption.setTextSize(Theme.T_SMALL - 2);
        example(true);
    }

    /** The game's own picture, null for the example. */
    void setSource(Bitmap b) {
        example(b == null);
        if (b != null) {
            source = b;
            remake();
        }
    }

    boolean exampleForTest() {
        return example;
    }

    Look afterForTest() {
        return after;
    }

    private void example(boolean on) {
        example = on;
        if (on)
            source = drawExample();
        remake();
    }

    void setAfter(String name, Look l) {
        afterName = name;
        boolean same = l.equals(after);
        after = l;
        if (!same)
            remake();
        setContentDescription(getContext().getString(R.string.CMP_AFTER, name) + ". " + captionText());
        invalidate();
    }

    String captionText() {
        return getContext().getString(example ? R.string.CMP_EXAMPLE : R.string.CMP_REAL);
    }

    void setHead(String s) {
        head = s;
        tag.setTypeface(Theme.BOLD);
        requestLayout();
    }

    /** The two pictures at their own size: only made again when a setting changes. */
    private void remake() {
        before = at(1);
        now = FilterPictures.through(after.level == 1 ? before : at(after.level), after.effect == null ? "" : after.effect);
        invalidate();
    }

    private Bitmap at(int level) {
        int w = Math.max(24, Math.min(source.getWidth(), source.getWidth() * level / 4));
        return w >= source.getWidth() ? source
               : Bitmap.createScaledBitmap(source, w, Math.max(1, source.getHeight() * w / source.getWidth()), true);
    }

    @Override
    protected void onMeasure(int wSpec, int hSpec) {
        int w = MeasureSpec.getSize(wSpec);
        if (head != null) {
            setMeasuredDimension(w, MeasureSpec.getSize(hSpec));
            return;
        }
        int h = Theme.portrait ? Math.min(w * 9 / 16, 360) : w * 9 / 16;
        setMeasuredDimension(w, h + CAPTION_H);
    }

    /** The picture without the caption under it; the large one has its caption over it. */
    int pictureHeight() {
        return getHeight() - (head != null ? 0 : CAPTION_H);
    }

    @Override
    protected void onDraw(Canvas c) {
        float w = getWidth(), h = pictureHeight();
        box.set(0, 0, w, h);
        clip.reset();
        clip.addRoundRect(box, Theme.ROW_RADIUS, Theme.ROW_RADIUS, Path.Direction.CW);
        c.save();
        c.clipPath(clip);
        c.drawColor(0xFF000000);
        if (head != null) {   // beside a 4:3 picture: its own colours, not black
            if (far == null || farOf != source) {
                far = Bitmap.createScaledBitmap(Bitmap.createScaledBitmap(source, 24, 18, true), 6, 5, true);
                farOf = source;
            }
            c.drawBitmap(far, null, box, smooth);
            c.drawColor(0x90000000);
        }
        float x = w * split;
        c.save();
        c.clipRect(0, 0, x, h);
        draw(c, before, false, 1, null, w, h);
        c.restore();
        c.save();
        c.clipRect(x, 0, w, h);
        draw(c, now, after.wide, after.level, after.effect, w, h);
        c.restore();
        line.setColor(0xFFFFFFFF);
        c.drawRect(x - 2, 0, x + 2, h, line);
        tag(c, getContext().getString(R.string.CMP_BEFORE), getContext().getString(R.string.CMP_BEFORE_SHORT), 16, h, false);
        tag(c, getContext().getString(R.string.CMP_AFTER, afterName), getContext().getString(R.string.CMP_AFTER_SHORT),
            w - 16, h, true);
        if (head != null) {
            float used = chip(c, head, 16, 16, w * 0.6f, false);
            chip(c, captionText(), w - 16, 16, w - used - 64, true);
        }
        c.restore();
        if (head != null)
            return;
        caption.setColor(Theme.TEXT_DIM);
        c.drawText(Widgets.fit(captionText(), caption, w), 0, h + 34, caption);
    }

    private void draw(Canvas c, Bitmap b, boolean wide, int level, String effect, float w, float h) {
        float pw = wide ? w : Math.min(w, h * 4 / 3);
        pic.set((w - pw) / 2, 0, (w + pw) / 2, h);
        float sc = Math.max(pic.width() / b.getWidth(), h / b.getHeight());   // cover, but a wide picture is stretched
        int sw = wide ? b.getWidth() : Math.round(pic.width() / sc), sh = wide ? b.getHeight() : Math.round(h / sc);
        Rect src = new Rect((b.getWidth() - sw) / 2, (b.getHeight() - sh) / 2, (b.getWidth() + sw) / 2, (b.getHeight() + sh) / 2);
        c.drawBitmap(b, src, pic, level < 4 && b != source ? sharp : smooth);
        if (effect == null)
            return;
        boolean crt = effect.equals(ConsoleVideo.SHADER_CRT), lcd = effect.equals(ConsoleVideo.SHADER_LCD);
        if (!crt && !lcd && !effect.equals(ConsoleVideo.SHADER_SCANLINES))
            return;
        line.setColor(0x70000000);
        for (float y = 0; y < h; y += 9)
            c.drawRect(pic.left, y, pic.right, y + 3, line);
        if (lcd)
            for (float x = pic.left; x < pic.right; x += 9)
                c.drawRect(x, 0, x + 2, h, line);
        if (crt) {
            face.setShader(new RadialGradient(w / 2, h / 2, pic.width() * 0.7f, new int[] { 0, 0, 0xB0000000 },
                                              new float[] { 0, 0.55f, 1 }, Shader.TileMode.CLAMP));
            c.drawRect(pic, face);
            face.setShader(null);
        }
    }

    private Bitmap far, farOf;

    /** A dark plate with s at the top; its width. */
    private float chip(Canvas c, String s, float x, float y, float room, boolean right) {
        s = Widgets.squeeze(s, tag, room - 40);
        float tw = tag.measureText(s) + 36;
        t.set(right ? x - tw : x, y, right ? x : x + tw, y + 54);
        face.setColor(0xC00B100E);
        c.drawRoundRect(t, 12, 12, face);
        tag.setColor(right ? 0xFFC9CCC6 : 0xFFFFFFFF);
        c.drawText(s, t.left + 18, y + 37, tag);
        tag.setTextScaleX(1);
        return tw;
    }

    private void tag(Canvas c, String s, String brief, float x, float h, boolean right) {
        if (tag.measureText(s) > getWidth() / 2f - 48)
            s = brief;
        float tw = tag.measureText(s) + 28;
        t.set(right ? x - tw : x, h - 60, right ? x : x + tw, h - 14);
        face.setColor(0xD0000000);
        c.drawRoundRect(t, 10, 10, face);
        tag.setColor(0xFFFFFFFF);
        c.drawText(s, t.left + 14, h - 28, tag);
    }

    /** The finger moves the cut. */
    @Override
    public boolean onTouchEvent(MotionEvent e) {
        if (e.getAction() == MotionEvent.ACTION_DOWN)
            getParent().requestDisallowInterceptTouchEvent(true);
        split = Math.max(0.1f, Math.min(0.9f, e.getX() / Math.max(1, getWidth())));
        invalidate();
        return true;
    }

    // ---- Pictures ---------------------------------------------------------------------------------------------------

    /**
     * The game's own picture: a frame the shell kept, the last frame of a saved game, else its cover or title image;
     * null without any.
     */
    static Bitmap source(File files, File saves, String key) {
        Bitmap b = ArtCache.decode(CoverArt.shotFile(files, key), SOURCE_W);
        for (SlotFile s : b != null ? java.util.Collections.<SlotFile>emptyList() : SlotFile.in(saves)) {
            b = s.picture();
            if (b != null)
                break;
        }
        return b != null ? b : CoverArt.load(files, key, SOURCE_W);
    }

    /** An invented scene: slanted lines, small windows, a round sun, what a finer picture shows best. */
    private static Bitmap drawExample() {
        Bitmap b = Bitmap.createBitmap(SOURCE_W, 480, Bitmap.Config.ARGB_8888);
        Canvas c = new Canvas(b);
        Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        p.setShader(new android.graphics.LinearGradient(0, 0, 0, 480, 0xFF274B7A, 0xFFF0B07A, Shader.TileMode.CLAMP));
        c.drawRect(0, 0, SOURCE_W, 480, p);
        p.setShader(null);
        p.setColor(0xFFFFE9B8);
        c.drawCircle(430, 190, 54, p);
        int[] hill = { 0xFF6D5A78, 0xFF46405E, 0xFF2A2B40 };
        Path q = new Path();
        for (int i = 0; i < 3; i++) {
            p.setColor(hill[i]);
            q.reset();
            q.moveTo(0, 480);
            for (int x = 0; x <= SOURCE_W; x += 80)
                q.lineTo(x, 280 + i * 60 - ((x / 80 * 37 + i * 53) % 90));
            q.lineTo(SOURCE_W, 480);
            c.drawPath(q, p);
        }
        for (int i = 0; i < 5; i++) {   // towers with lit windows
            int x = 60 + i * 118, top = 210 + i * 47 % 90;
            p.setColor(0xFF1B1D2C);
            c.drawRect(x, top, x + 54, 480, p);
            p.setColor(0xFFFFC766);
            for (int y = top + 14; y < 460; y += 22)
                for (int k = 0; k < 3; k++)
                    if ((y / 22 + k + i) % 3 != 0)
                        c.drawRect(x + 8 + k * 15, y, x + 16 + k * 15, y + 9, p);
            p.setColor(0xFFD9E2F2);
            p.setStrokeWidth(2);
            c.drawLine(x + 27, top, x + 145, 210 + (i + 1) * 47 % 90, p);
        }
        return b;
    }
}
