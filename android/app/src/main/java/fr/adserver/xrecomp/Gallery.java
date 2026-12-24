package fr.adserver.xrecomp;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.os.PowerManager;
import android.util.Log;
import android.view.MotionEvent;
import android.view.View;
import android.widget.FrameLayout;

import java.util.List;

/**
 * The bottom screen in a game with the new interface: the page of tools (GamePanel), then the panels the player chose
 * (docs/android/app-shell.md « The gallery »). A swipe along the top edge goes to the next one: the rest of the screen
 * belongs to the page, which may hold pad buttons. One view at a time is in the tree, so a hidden panel costs nothing.
 */
final class Gallery extends FrameLayout {
    /** The top edge where a swipe starts, and how far it goes, on PanelView's grid. */
    static final float STRIP = 140, SWIPE = 120;
    private static final long DOTS_MS = 3000;

    private final CompanionPanel.Sink sink;
    private final CompanionPanel.Stats stats;
    private final GamePanel.Game game;
    private final List<PanelModule.Kind> kinds;
    private final PanelBudget budget = new PanelBudget();
    private final Paint dot = new Paint(Paint.ANTI_ALIAS_FLAG);
    final GamePanel tools;
    private int at;
    private boolean changing, dots;
    private float downX, downY;
    private boolean fromStrip;

    private final Runnable second = new Runnable() {
        @Override
        public void run() {
            secondNow();
            if (isAttachedToWindow())
                postDelayed(this, PanelView.TICK_MS);
        }
    };
    private final Runnable noDots = () -> {
        dots = false;
        invalidate();
    };

    Gallery(Context c, CompanionPanel.Sink out, CompanionPanel.Stats stats, GamePanel.Game game) {
        super(c);
        this.stats = stats;
        this.game = game;
        kinds = PanelChoice.chosen(c);
        // From one page to the next the stand-in pad stays: a game would see it unplugged.
        sink = new CompanionPanel.Sink() {
            @Override
            public void overlay(int buttons, int analogMask) {
                out.overlay(buttons, analogMask);
            }

            @Override
            public void release() {
                if (!changing)
                    out.release();
            }

            @Override
            public void action(int id) {
                out.action(id);
            }
        };
        tools = new GamePanel(c, sink, stats, game);
        setWillNotDraw(false);
        addView(tools, full());
    }

    private static LayoutParams full() {
        return new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT);
    }

    int pages() {
        return 1 + kinds.size();
    }

    /** 0: the tools. */
    int page() {
        return at;
    }

    View shown() {
        return getChildAt(0);
    }

    PanelBudget budgetForTest() {
        return budget;
    }

    void go(int page) {
        int n = pages(), to = Math.floorMod(page, n);
        if (to == at)
            return;
        at = to;
        budget.reset();
        changing = true;
        removeAllViews();
        PanelModule.Kind k = to == 0 ? null : kinds.get(to - 1);
        if (k == null) {
            addView(tools, full());
        } else {
            PanelModule m = k.maker.make(getContext(), game);
            m.tools = () -> post(() -> go(0));   // not in the middle of its own touch
            addView(new ModuleView(getContext(), m, game, budget), full());
        }
        changing = false;
        Log.i(LauncherActivity.TAG, "shell: bottom screen page " + (k == null ? "tools" : k.id));
        showDots();
    }

    /** Every finger let go, on whatever page (the menu opens). */
    void releaseAll() {
        ((PanelView)shown()).releaseAll();
    }

    /** A short message: only the tools have a place for it. */
    void flash(String s) {
        if (at == 0)
            tools.flash(s);
    }

    void secondNow() {
        if (kinds.isEmpty())
            return;
        int[] st = stats == null ? null : stats.read();
        boolean usable = st != null && !game.menuOpen() && !game.fastForward();
        PowerManager pm = getContext().getSystemService(PowerManager.class);
        PanelBudget.Level was = budget.level();
        budget.second(usable ? st[0] / 100f : 0, at != 0, PanelView.thermal(getContext()), pm != null && pm.isPowerSaveMode());
        if (at != 0 && budget.level() != was)
            Log.i(LauncherActivity.TAG, "shell: bottom screen panel " + kinds.get(at - 1).id + ": " + budget.level()
                                        + (budget.hot() ? " (heat)" : " (speed)"));
    }

    @Override
    protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        removeCallbacks(second);
        postDelayed(second, PanelView.TICK_MS);
    }

    @Override
    protected void onDetachedFromWindow() {
        removeCallbacks(second);
        removeCallbacks(noDots);
        super.onDetachedFromWindow();
        if (at != 0)
            sink.release();   // the tools do it themselves
    }

    private float strip() {
        return shown() instanceof ModuleView ? ((ModuleView)shown()).strip() : STRIP;
    }

    private float scale() {
        return Math.min(getWidth() / PanelView.W, getHeight() / PanelView.H);
    }

    @Override
    public boolean onInterceptTouchEvent(MotionEvent e) {
        if (kinds.isEmpty())
            return false;
        switch (e.getActionMasked()) {
        case MotionEvent.ACTION_DOWN:
            downX = e.getX();
            downY = e.getY();
            fromStrip = downY - (getHeight() - PanelView.H * scale()) / 2 <= strip() * scale();
            showDots();
            return false;
        case MotionEvent.ACTION_POINTER_DOWN:
            fromStrip = false;
            return false;
        case MotionEvent.ACTION_MOVE:
            float dx = e.getX() - downX;
            return fromStrip && Math.abs(dx) >= SWIPE * scale() && Math.abs(dx) > 2 * Math.abs(e.getY() - downY);
        default:
            return false;
        }
    }

    /** The swipe is one: taken from the page (its fingers are let go), done at once. */
    @Override
    public boolean onTouchEvent(MotionEvent e) {
        if (fromStrip && kinds.size() > 0 && e.getActionMasked() != MotionEvent.ACTION_DOWN) {
            fromStrip = false;
            go(at + (e.getX() < downX ? 1 : -1));
        }
        return true;
    }

    private void showDots() {
        dots = true;
        removeCallbacks(noDots);
        postDelayed(noDots, DOTS_MS);
        invalidate();
    }

    boolean dotsForTest() {
        return dots;
    }

    @Override
    protected void dispatchDraw(Canvas c) {
        super.dispatchDraw(c);
        if (!dots || kinds.isEmpty())
            return;
        float s = scale();
        c.save();
        c.translate((getWidth() - PanelView.W * s) / 2, (getHeight() - PanelView.H * s) / 2);
        c.scale(s, s);
        for (int i = 0; i < pages(); i++) {
            dot.setColor(i == at ? Theme.TEXT : Theme.alpha(Theme.TEXT, 0.35f));
            c.drawCircle(PanelView.W / 2 + (i - (pages() - 1) / 2f) * 30, 30, i == at ? 8 : 6, dot);
        }
        c.restore();
    }
}
