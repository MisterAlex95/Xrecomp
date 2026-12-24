package fr.adserver.xrecomp;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.view.View;

import java.util.ArrayList;
import java.util.List;

/**
 * Over the game's picture, under the menu: what hides the parts shown on the bottom screen (PartsPanel). A view of its
 * own: the game's picture is not touched, so the copies of it below stay whole. Not there when nothing is hidden.
 */
final class CoverView extends View {
    static final class Cover {
        /** Fractions of the game's surface. */
        final RectF at;
        /** The part in a few pixels: drawn large it is a blur. null: a plain cover. */
        final Bitmap blur;

        Cover(RectF at, Bitmap blur) {
            this.at = at;
            this.blur = blur;
        }
    }

    private static final int PLAIN = 0xFF101513;

    private final List<Cover> covers = new ArrayList<>();
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final RectF box = new RectF();
    private final Path clip = new Path();

    CoverView(Context c) {
        super(c);
        setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
        paint.setColor(PLAIN);
    }

    void show(List<Cover> l) {
        covers.clear();
        covers.addAll(l);
        invalidate();
    }

    @Override
    protected void onDraw(Canvas c) {
        for (Cover v : covers) {
            box.set(v.at.left * getWidth(), v.at.top * getHeight(), v.at.right * getWidth(), v.at.bottom * getHeight());
            float r = Math.min(24, Math.min(box.width(), box.height()) / 4);
            c.drawRoundRect(box, r, r, paint);
            if (v.blur == null)
                continue;
            clip.reset();
            clip.addRoundRect(box, r, r, Path.Direction.CW);
            c.save();
            c.clipPath(clip);
            c.drawBitmap(v.blur, null, box, paint);
            c.restore();
        }
    }
}
