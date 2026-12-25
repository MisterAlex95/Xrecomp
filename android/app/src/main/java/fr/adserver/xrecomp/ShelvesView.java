package fr.adserver.xrecomp;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Rect;
import android.graphics.RectF;
import android.text.TextPaint;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.VelocityTracker;
import android.view.View;
import android.view.ViewConfiguration;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;

/**
 * The library's rows (LibraryShelves), one view for all of them: only the posters on screen are drawn and load their
 * art, so a thousand games cost what ten do. It holds one selection, moved by the D-pad (left and right in the row, up
 * and down between rows, each row keeping its place), by L2 / R2 or the letters of a long row, and by the finger (drag
 * a row sideways, the rows up and down, a tap selects, a second one opens). Nothing moves by itself: it draws again
 * only while it scrolls.
 */
final class ShelvesView extends View {
    interface Listener {
        /** The selection is another game, or the same one after a refresh. */
        void selected(LibraryScreen.Entry e);

        /** A tap on the game already selected. */
        void opened(LibraryScreen.Entry e);

        /** The selection moved under the player's hand (a sound). */
        void moved();
    }

    /** A poster's frame, the gap to the next, a row's title above and the name and state under. */
    static final int W = 266, H = 150, GAP = 24, HEAD = 50, FOOT = 86, ROW_GAP = 14;
    static final int ROW = HEAD + H + FOOT + ROW_GAP;
    /** The selection's frame stands this far around the card. */
    private static final int RING = 11;
    /** Holding left or right this long goes from letter to letter. */
    private static final int HOLD_REPEATS = 14;
    /** The rest of a scroll left after this long is 1/e of it. */
    private static final float EASE_MS = 55;

    private List<LibraryShelves.Shelf> shelves = new ArrayList<>();
    private final Map<String, Integer> places = new HashMap<>();   // a row's selected game, kept while on others
    private final Map<String, Float> scrolls = new HashMap<>();
    private int row;
    private float sy, targetY;
    private float[] sx = new float[0], targetX = new float[0];
    private String[][] letters = new String[0][];
    private Listener listener;
    private java.util.function.Function<LibraryScreen.Entry, ArtCache.Loader> art = e -> null;
    private boolean badges;
    private Set<String> favourites = new HashSet<>();
    private final Set<String> watched = new HashSet<>();
    private long lastFrame;

    private final Poster poster = new Poster();
    private final TextPaint headP = paint(Theme.T_ROW, Theme.BOLD), countP = paint(Theme.T_ROW, Theme.REGULAR);
    private final TextPaint ofP = paint(Theme.T_BODY, Theme.REGULAR);
    private final TextPaint nameP = paint(Theme.T_BODY, Theme.BOLD), stateP = paint(Theme.T_SMALL, Theme.MEDIUM);
    private final TextPaint letterP = paint(Theme.T_SMALL, Theme.MEDIUM), badgeP = paint(22, Theme.MEDIUM);
    private final Paint fillP = new Paint(Paint.ANTI_ALIAS_FLAG), ringP = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF frame = new RectF(), tmp = new RectF();
    private final Path clip = new Path();

    ShelvesView(Context c) {
        super(c);
        setFocusable(true);
        setFocusableInTouchMode(true);
        setDefaultFocusHighlightEnabled(false);
        ringP.setStyle(Paint.Style.STROKE);
        ringP.setStrokeWidth(Theme.FRAME_W);
        slop = ViewConfiguration.get(c).getScaledTouchSlop();
    }

    private static TextPaint paint(float size, android.graphics.Typeface t) {
        TextPaint p = new TextPaint(Paint.ANTI_ALIAS_FLAG);
        p.setTextSize(size);
        p.setTypeface(t);
        return p;
    }

    void setListener(Listener l) {
        listener = l;
    }

    void setArt(java.util.function.Function<LibraryScreen.Entry, ArtCache.Loader> f) {
        art = f;
    }

    void setMarks(boolean badges, Set<String> favourites) {
        this.badges = badges;
        this.favourites = new HashSet<>(favourites);
        invalidate();
    }

    /**
     * The rows to show; the selection goes to wantId in the row wantShelf when it is there, else to wantId in any row,
     * else stays at its place. No animation: a refresh moves nothing.
     */
    void setShelves(List<LibraryShelves.Shelf> l, String wantShelf, String wantId) {
        for (int i = 0; i < shelves.size(); i++)
            scrolls.put(shelves.get(i).id, sx[i]);
        shelves = l;
        sx = new float[l.size()];
        targetX = new float[l.size()];
        letters = new String[l.size()][];
        int found = -1;
        for (int i = 0; i < l.size(); i++) {
            LibraryShelves.Shelf s = l.get(i);
            Float x = scrolls.get(s.id);
            sx[i] = targetX[i] = x == null ? 0 : x;
            if (s.indexed())
                letters[i] = s.letters().toArray(new String[0]);
            int at = index(s, wantId);
            if (at >= 0 && (found < 0 || s.id.equals(wantShelf))) {
                found = i;
                places.put(s.id, at);
            }
        }
        row = found >= 0 ? found : Math.max(0, Math.min(row, l.size() - 1));
        reveal(true);
        invalidate();
    }

    private static int index(LibraryShelves.Shelf s, String id) {
        for (int i = 0; id != null && i < s.games.size(); i++)
            if (id.equals(s.games.get(i).tid))
                return i;
        return -1;
    }

    List<LibraryShelves.Shelf> shelves() {
        return shelves;
    }

    int row() {
        return row;
    }

    private int place(int r) {
        Integer p = places.get(shelves.get(r).id);
        return p == null ? 0 : Math.max(0, Math.min(p, shelves.get(r).games.size() - 1));
    }

    String shelfId() {
        return shelves.isEmpty() ? null : shelves.get(row).id;
    }

    LibraryScreen.Entry selected() {
        return shelves.isEmpty() ? null : shelves.get(row).games.get(place(row));
    }

    /** To row r, on the game it was left at (the second screen's plan). */
    void toRow(int r) {
        if (r >= 0 && r < shelves.size())
            select(r, place(r), true);
    }

    /** Selects the game at i of row r, scrolls to it and tells the listener. */
    void select(int r, int i, boolean byHand) {
        if (shelves.isEmpty())
            return;
        r = Math.max(0, Math.min(r, shelves.size() - 1));
        i = Math.max(0, Math.min(i, shelves.get(r).games.size() - 1));
        boolean same = r == row && i == place(r);
        row = r;
        places.put(shelves.get(r).id, i);
        reveal(false);
        invalidate();
        if (!same && listener != null) {
            if (byHand)
                listener.moved();
            listener.selected(selected());
        }
    }

    /** The scroll goals that show the selection: its row at the top, its poster with a neighbour on each side. */
    private void reveal(boolean now) {
        if (shelves.isEmpty())
            return;
        targetY = clampY(row * ROW);
        float x = place(row) * (W + GAP);
        float t = targetX[row], pad = W + GAP;
        if (x - pad < t)
            t = x - pad;
        if (x + W + pad > t + getWidth())
            t = x + W + pad - getWidth();
        targetX[row] = clampX(row, t);
        if (now || !isAttachedToWindow() || getWidth() == 0) {
            sy = targetY;
            System.arraycopy(targetX, 0, sx, 0, sx.length);
        }
    }

    private float clampX(int r, float x) {
        float all = shelves.get(r).games.size() * (W + GAP) - GAP;
        return getWidth() == 0 ? Math.max(0, x) : Math.max(0, Math.min(x, all - getWidth()));
    }

    private float clampY(float y) {
        // The last row may come to the top: what is selected is always at the same place under the thumb. Where several
        // rows fit (upright), the last ones stay at the bottom instead: no row hidden above an empty space.
        return Math.max(0, Math.min(y, (shelves.size() - fit()) * ROW));
    }

    /** How many whole rows are in sight. */
    private int fit() {
        return Math.max(1, getHeight() / ROW);
    }

    @Override
    protected void onSizeChanged(int w, int h, int ow, int oh) {
        super.onSizeChanged(w, h, ow, oh);
        for (int i = 0; i < sx.length; i++)
            sx[i] = targetX[i] = clampX(i, targetX[i]);
        reveal(true);
    }

    // ---- The D-pad, L2 / R2 -----------------------------------------------------------------------------------------

    @Override
    public boolean onKeyDown(int k, KeyEvent e) {
        if (shelves.isEmpty())
            return super.onKeyDown(k, e);
        int i = place(row);
        switch (k) {
        case KeyEvent.KEYCODE_DPAD_LEFT:
        case KeyEvent.KEYCODE_DPAD_RIGHT:
            int d = k == KeyEvent.KEYCODE_DPAD_RIGHT ? 1 : -1;
            if (e.getRepeatCount() >= HOLD_REPEATS && shelves.get(row).indexed()) {
                if (e.getRepeatCount() % 4 == 0)
                    jump(d);
            } else {
                select(row, i + d, true);
            }
            return true;
        case KeyEvent.KEYCODE_DPAD_DOWN:
            if (row < shelves.size() - 1)
                select(row + 1, place(row + 1), true);
            return true;
        case KeyEvent.KEYCODE_DPAD_UP:
            if (row == 0)
                return super.onKeyDown(k, e);   // out of the rows: the buttons above
            select(row - 1, place(row - 1), true);
            return true;
        case KeyEvent.KEYCODE_BUTTON_L2:
        case KeyEvent.KEYCODE_BUTTON_R2:
            if (e.getRepeatCount() == 0)
                jump(k == KeyEvent.KEYCODE_BUTTON_R2 ? 1 : -1);
            return true;
        default:
            return super.onKeyDown(k, e);
        }
    }

    /** To the next letter (1) or the one before (-1) of a row in the order of the names; five games further else. */
    void jump(int dir) {
        if (shelves.isEmpty())
            return;
        LibraryShelves.Shelf s = shelves.get(row);
        int i = place(row);
        select(row, s.byName ? s.jump(i, dir) : i + 5 * dir, true);
    }

    @Override
    protected void onFocusChanged(boolean gained, int direction, Rect previous) {
        super.onFocusChanged(gained, direction, previous);
        invalidate();
    }

    // ---- The finger -------------------------------------------------------------------------------------------------

    private final int slop;
    private float downX, downY, lastX, lastY;
    private int dragRow = -1, axis;   // axis: 0 not known yet, 1 sideways, 2 up and down, 3 the letters
    private VelocityTracker velocity;

    @Override
    public boolean onTouchEvent(MotionEvent e) {
        if (shelves.isEmpty())
            return false;
        float x = e.getX(), y = e.getY();
        switch (e.getActionMasked()) {
        case MotionEvent.ACTION_DOWN:
            downX = lastX = x;
            downY = lastY = y;
            axis = 0;
            dragRow = rowAt(y);
            targetY = sy;   // the finger stops a scroll
            if (dragRow >= 0)
                targetX[dragRow] = sx[dragRow];
            if (dragRow == row && letterAt(x, y) >= 0) {
                axis = 3;
                toLetter(letterAt(x, y));
            }
            velocity = VelocityTracker.obtain();
            velocity.addMovement(e);
            getParent().requestDisallowInterceptTouchEvent(true);
            return true;
        case MotionEvent.ACTION_MOVE:
            if (velocity != null)
                velocity.addMovement(e);
            if (axis == 0 && Math.max(Math.abs(x - downX), Math.abs(y - downY)) > slop)
                axis = Math.abs(x - downX) > Math.abs(y - downY) && dragRow >= 0 ? 1 : 2;
            if (axis == 1)
                sx[dragRow] = targetX[dragRow] = clampX(dragRow, sx[dragRow] - (x - lastX));
            else if (axis == 2)
                sy = targetY = clampY(sy - (y - lastY));
            else if (axis == 3)
                toLetter(letterAt(x, headY(row) + HEAD / 2f));
            lastX = x;
            lastY = y;
            invalidate();
            return true;
        case MotionEvent.ACTION_UP:
            if (axis == 0)
                tap(x, y);
            else if (velocity != null && axis < 3) {
                velocity.addMovement(e);
                velocity.computeCurrentVelocity(1);   // pixels per millisecond
                if (axis == 1) {
                    targetX[dragRow] = clampX(dragRow, sx[dragRow] - velocity.getXVelocity() * 260);
                } else {
                    // the rows stop with one at the top, and it takes the selection unless its game is still in sight
                    int r = Math.round(clampY(sy - velocity.getYVelocity() * 200) / ROW);
                    if (row < r || row >= r + fit())
                        select(r, place(Math.max(0, Math.min(r, shelves.size() - 1))), false);
                    targetY = clampY(r * ROW);
                }
                invalidate();
            }
            // fall through
        case MotionEvent.ACTION_CANCEL:
            if (velocity != null)
                velocity.recycle();
            velocity = null;
            return true;
        default:
            return true;
        }
    }

    private void tap(float x, float y) {
        int r = rowAt(y);
        if (r < 0)
            return;
        int i = (int)Math.floor((x + sx[r]) / (W + GAP));
        if (i < 0 || i >= shelves.get(r).games.size() || (x + sx[r]) % (W + GAP) > W)
            return;
        if (!isFocused())
            requestFocusFromTouch();
        playSoundEffect(android.view.SoundEffectConstants.CLICK);
        if (r == row && i == place(r)) {
            if (listener != null)
                listener.opened(selected());
        } else {
            select(r, i, true);
        }
    }

    private float headY(int r) {
        return r * ROW - sy;
    }

    private int rowAt(float y) {
        int r = (int)Math.floor((y + sy) / ROW);
        return r < 0 || r >= shelves.size() ? -1 : r;
    }

    // ---- The letters of a long row ----------------------------------------------------------------------------------

    private float letterStep(int n) {
        return Math.min(38, (getWidth() - 340f) / n);
    }

    /** The letter under (x, y) in the selected row's title line; -1 for none. */
    private int letterAt(float x, float y) {
        String[] l = letters[row];
        if (l == null || Math.abs(y - headY(row) - HEAD / 2f) > HEAD * 0.7f)
            return -1;
        float step = letterStep(l.length), left = getWidth() - step * l.length;
        if (axis != 3 && x < left - step)
            return -1;
        return Math.max(0, Math.min(l.length - 1, (int)Math.floor((x - left) / step)));
    }

    private void toLetter(int i) {
        if (i >= 0 && letters[row] != null)
            select(row, shelves.get(row).first(letters[row][i]), true);
    }

    // ---- Drawing ----------------------------------------------------------------------------------------------------

    /** Moves the scrolls towards their goals; true while there is a way to go. */
    private boolean step() {
        long now = android.view.animation.AnimationUtils.currentAnimationTimeMillis();
        float dt = lastFrame == 0 ? 16 : Math.max(1, Math.min(50, now - lastFrame));
        lastFrame = now;
        float k = 1 - (float)Math.exp(-dt / EASE_MS);
        boolean more = Math.abs(targetY - sy) > 0.5f;
        sy = more ? sy + (targetY - sy) * k : targetY;
        for (int i = 0; i < sx.length; i++) {
            boolean m = Math.abs(targetX[i] - sx[i]) > 0.5f;
            sx[i] = m ? sx[i] + (targetX[i] - sx[i]) * k : targetX[i];
            more |= m;
        }
        return more;
    }

    /** The posters drawn last (tests: only those on screen). */
    private int drawn;

    int drawnForTest() {
        return drawn;
    }

    /** The first row in sight. */
    int topRowForTest() {
        return Math.round(targetY / ROW);
    }

    void settleForTest() {
        sy = targetY;
        System.arraycopy(targetX, 0, sx, 0, sx.length);
        invalidate();
    }

    @Override
    protected void onDraw(Canvas c) {
        boolean more = step();
        drawn = 0;
        int w = getWidth(), h = getHeight();
        c.save();
        // to the edges of the screen sideways, never over the hints below
        c.clipRect(-Theme.MARGIN_X, -HEAD, w + Theme.MARGIN_X, h);
        for (int r = 0; r < shelves.size(); r++) {
            float y = headY(r);
            if (y + ROW <= -ROW_GAP || y >= h)
                continue;
            LibraryShelves.Shelf s = shelves.get(r);
            // A row on its way out at the top fades: it never runs under the buttons above.
            float a = y < 0 ? Math.max(0, 1 + y / (ROW * 0.6f)) : 1;
            if (a <= 0)
                continue;
            head(c, s, r, y, w, a);
            int first = Math.max(0, (int)Math.floor((sx[r] - Theme.MARGIN_X) / (W + GAP)));
            for (int i = first; i < s.games.size(); i++) {
                float x = i * (W + GAP) - sx[r];
                if (x > w + Theme.MARGIN_X)
                    break;
                card(c, s.games.get(i), x, y + HEAD, r == row && i == place(r), a);
                drawn++;
            }
        }
        c.restore();
        if (more)
            postInvalidateOnAnimation();
        else
            lastFrame = 0;
    }

    private void head(Canvas c, LibraryShelves.Shelf s, int r, float y, int w, float a) {
        Paint.FontMetrics fm = headP.getFontMetrics();
        float base = y + HEAD / 2f - (fm.ascent + fm.descent) / 2 - 4;
        String t = s.title != 0 ? getContext().getString(s.title) : s.text;
        headP.setColor(Theme.alpha(Theme.TEXT, a));
        countP.setColor(Theme.alpha(Theme.TEXT_DIM, a));
        c.drawText(t, 0, base, headP);
        c.drawText(String.valueOf(s.games.size()), headP.measureText(t) + 16, base, countP);
        String[] l = letters[r];
        if (r == row && l == null && shelves.size() > 1) {
            String of = getContext().getString(R.string.SHELF_ROW_OF, r + 1, shelves.size());
            ofP.setColor(Theme.alpha(Theme.TEXT_DIM, a));
            c.drawText(of, w - ofP.measureText(of), base, ofP);
        }
        if (r != row || l == null || l.length < 2)
            return;
        float step = letterStep(l.length), x = w - step * l.length;
        String now = LibraryShelves.letter(selected().title());
        for (String k : l) {
            boolean on = k.equals(now);
            float cx = x + step / 2;
            if (on) {
                fillP.setColor(Theme.alpha(Theme.ACCENT, a));
                c.drawCircle(cx, y + HEAD / 2f - 4, 20, fillP);
            }
            letterP.setColor(Theme.alpha(on ? Theme.GLYPH_INK : Theme.TEXT_DIM, a));
            c.drawText(k, cx - letterP.measureText(k) / 2, base, letterP);
            x += step;
        }
    }

    private void card(Canvas c, LibraryScreen.Entry e, float x, float y, boolean on, float a) {
        frame.set(x, y, x + W, y + H);
        boolean dim = LibraryShelves.state(e) == PlayState.FILES_MISSING;
        int layer = a < 1 ? c.saveLayerAlpha(x - 16, y - 16, x + W + 16, y + H + FOOT + 12, Math.round(a * 255)) : -1;
        ArtCache.Loader l = art.apply(e);
        Bitmap b = null;
        if (l != null) {
            if (watched.add(e.tid) && isAttachedToWindow())
                ArtCache.watch(e.tid, this);
            b = ArtCache.get(e.tid, l, ArtCache.px(GameCard.ART), null);
        }
        c.save();
        clip.reset();
        clip.addRoundRect(frame, Theme.ROW_RADIUS, Theme.ROW_RADIUS, Path.Direction.CW);
        c.clipPath(clip);
        poster.draw(c, frame, b, Poster.hue(e.remote != null ? e.console().id : e.tid), TitleArt.initials(e.title()));
        if (dim) {
            fillP.setColor(0x88000000);
            c.drawRect(frame, fillP);
        }
        if (badges)
            badge(c, e.console().badge());
        if (favourites.contains(e.tid)) {
            float cx = frame.right - 32, cy = frame.top + 32;
            fillP.setColor(0xB0000000);
            c.drawCircle(cx, cy, 22, fillP);
            fillP.setColor(GamePalette.STOCK[GamePalette.ACCENT]);
            c.drawPath(Widgets.star(cx, cy + 1, 15), fillP);
        }
        c.restore();
        if (on) {
            // around the picture, the name and the state: what A acts on
            tmp.set(x - RING, y - RING, x + W + RING, y + H + FOOT + RING - 4);
            ringP.setColor(isFocused() ? Theme.TEXT : Theme.alpha(Theme.TEXT_DIM, 0.6f));
            c.drawRoundRect(tmp, Theme.ROW_RADIUS + RING, Theme.ROW_RADIUS + RING, ringP);
        }
        Paint.FontMetrics fm = nameP.getFontMetrics();
        float base = y + H + 6 - fm.ascent;
        nameP.setColor(on ? Theme.TEXT_BRIGHT : Theme.TEXT);
        c.drawText(Widgets.fit(e.title(), nameP, W), x, base, nameP);
        int col = LibraryScreen.chipColor(e);
        float cy = base + fm.descent + 19;
        mark(c, fillP, LibraryShelves.state(e), x + 13, cy, 12, col);
        stateP.setColor(ink(col));
        fm = stateP.getFontMetrics();
        String state = LibraryScreen.chipText(getContext(), e);
        stateP.setTextScaleX(1);
        stateP.setTextScaleX(Math.max(0.86f, Math.min(1, (W - 36) / stateP.measureText(state))));   // a little narrower
        c.drawText(Widgets.fit(state, stateP, W - 34), x + 36,
                   cy - (fm.ascent + fm.descent) / 2, stateP);
        if (layer >= 0)
            c.restoreToCount(layer);
    }

    private void badge(Canvas c, String s) {
        Paint.FontMetrics fm = badgeP.getFontMetrics();
        float h = fm.descent - fm.ascent + 8;
        tmp.set(frame.left + 10, frame.top + 10, frame.left + 34 + badgeP.measureText(s), frame.top + 10 + h);
        fillP.setColor(0xB0000000);
        c.drawRoundRect(tmp, h / 2, h / 2, fillP);
        badgeP.setColor(0xFFF4F6F5);
        c.drawText(s, tmp.left + 12, tmp.centerY() - (fm.ascent + fm.descent) / 2, badgeP);
    }

    /** A state's word in its colour, unless that is the quiet one. */
    static int ink(int color) {
        return color == Theme.TEXT_DIM || color == Theme.TEXT_FAINT || color == 0 ? Theme.TEXT_DIM : color;
    }

    /** A state's own shape, for who does not see its colour: a check, a part of a disc, a clock, a triangle... */
    static void mark(Canvas c, Paint p, PlayState s, float cx, float cy, float r, int color) {
        p.setColor(color);
        p.setStyle(Paint.Style.FILL);
        p.setStrokeWidth(3.5f);
        switch (s) {
        case READY:
            c.drawCircle(cx, cy, r, p);
            p.setStyle(Paint.Style.STROKE);
            p.setColor(Theme.BG_BOTTOM);
            p.setStrokeWidth(r * 0.27f);
            c.drawLine(cx - r * 0.45f, cy + r * 0.02f, cx - r * 0.12f, cy + r * 0.36f, p);
            c.drawLine(cx - r * 0.2f, cy + r * 0.36f, cx + r * 0.46f, cy - r * 0.34f, p);
            break;
        case PREPARING:
            c.drawArc(cx - r * 0.7f, cy - r * 0.7f, cx + r * 0.7f, cy + r * 0.7f, -90, 120, true, p);
            p.setStyle(Paint.Style.STROKE);
            c.drawCircle(cx, cy, r - 1.75f, p);
            break;
        case TO_PREPARE:
            p.setStyle(Paint.Style.STROKE);
            c.drawCircle(cx, cy, r - 1.75f, p);
            c.drawLine(cx, cy - r * 0.5f, cx, cy + r * 0.15f, p);
            c.drawLine(cx, cy, cx + r * 0.45f, cy, p);
            break;
        case BOOTS_ONLY:
            Path t = new Path();
            t.moveTo(cx, cy - r);
            t.lineTo(cx + r * 1.05f, cy + r * 0.85f);
            t.lineTo(cx - r * 1.05f, cy + r * 0.85f);
            t.close();
            c.drawPath(t, p);
            break;
        case BROKEN:
            c.drawRoundRect(cx - r * 0.9f, cy - r * 0.9f, cx + r * 0.9f, cy + r * 0.9f, 3, 3, p);
            break;
        default:
            p.setStyle(Paint.Style.STROKE);
            c.drawLine(cx - r * 0.8f, cy - r * 0.8f, cx + r * 0.8f, cy + r * 0.8f, p);
            c.drawLine(cx + r * 0.8f, cy - r * 0.8f, cx - r * 0.8f, cy + r * 0.8f, p);
            break;
        }
        p.setStyle(Paint.Style.FILL);
    }

    @Override
    protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        for (String k : watched)
            ArtCache.watch(k, this);
    }

    @Override
    protected void onDetachedFromWindow() {
        for (String k : watched)
            ArtCache.unwatch(k, this);
        super.onDetachedFromWindow();
    }
}
