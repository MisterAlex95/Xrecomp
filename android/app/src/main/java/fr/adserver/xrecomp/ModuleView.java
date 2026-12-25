package fr.adserver.xrecomp;

import android.content.Context;
import android.graphics.Canvas;
import android.view.MotionEvent;

/**
 * Shows one panel of the gallery: its steps at its own pace, none while the game is paused, the screen dimmed or the
 * budget says no; then a sentence says why, and a touch tries again.
 */
final class ModuleView extends PanelView {
    private final PanelModule module;
    private final GamePanel.Game game;
    private final PanelBudget budget;
    private boolean running, simple;
    private PanelBudget.Level shown = PanelBudget.Level.FULL;

    private final Runnable step = new Runnable() {
        @Override
        public void run() {
            if (!running)
                return;
            if (module.step(simple))
                invalidate();
            int ms = module.stepMs(simple);
            if (ms > 0)
                postDelayed(this, ms);
        }
    };

    ModuleView(Context c, PanelModule module, GamePanel.Game game, PanelBudget budget) {
        super(c, module.dimMs());
        this.module = module;
        this.game = game;
        this.budget = budget;
        module.redraw = this::invalidate;
    }

    @Override
    long dimMs() {
        return module.dimMs();   // it depends on what the panel shows
    }

    PanelModule module() {
        return module;
    }

    boolean running() {
        return running;
    }

    /** Runs or rests, as things are now. */
    private void follow() {
        PanelBudget.Level l = budget.level();
        boolean run = isAttachedToWindow() && l != PanelBudget.Level.OFF && !game.menuOpen()
                      && !(isDimmed() && module.restsDimmed());
        if (l != shown) {
            shown = l;
            invalidate();
        }
        simple = l != PanelBudget.Level.FULL;
        if (run == running)
            return;
        running = run;
        removeCallbacks(step);
        if (run) {
            module.start();
            if (module.stepMs(simple) > 0)
                post(step);
            else
                module.step(simple);
        } else {
            module.stop();
        }
        invalidate();
    }

    @Override
    protected boolean onTick() {
        follow();
        return running && module.stepMs(simple) == 0 && module.step(simple);
    }

    @Override
    void tickNow() {
        super.tickNow();
        follow();   // it may just have dimmed
    }

    @Override
    protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        follow();
    }

    @Override
    protected void onDetachedFromWindow() {
        super.onDetachedFromWindow();
        removeCallbacks(step);
        if (running)
            module.stop();
        running = false;
    }

    @Override
    void releaseAll() {
        super.releaseAll();
        module.release();
    }

    /** See PanelModule.strip. */
    float strip() {
        return module.strip();
    }

    @Override
    protected void onAction(Button b) {}

    @Override
    public boolean onTouchEvent(MotionEvent e) {
        boolean dim = isDimmed();
        super.onTouchEvent(e);
        int action = e.getActionMasked();
        if (action == MotionEvent.ACTION_DOWN && shown == PanelBudget.Level.OFF && !budget.hot())
            budget.reset();
        follow();
        if (dim && module.wakesOnly() || shown == PanelBudget.Level.OFF)   // paused, it can be touched: it is how the game goes on
            return true;
        if (action == MotionEvent.ACTION_CANCEL) {
            for (int i = 0; i < e.getPointerCount(); i++)
                module.touch(e.getPointerId(i), Float.NaN, Float.NaN, false);
            return true;
        }
        boolean one = action != MotionEvent.ACTION_MOVE;
        boolean down = action != MotionEvent.ACTION_UP && action != MotionEvent.ACTION_POINTER_UP;
        for (int i = one ? e.getActionIndex() : 0; i < (one ? e.getActionIndex() + 1 : e.getPointerCount()); i++)
            if (module.touch(e.getPointerId(i), gridX(e, i), gridY(e, i), down))
                invalidate();
        follow();   // it may have paused the game
        return true;
    }

    @Override
    protected void drawPanel(Canvas c, boolean dimmed) {
        if (shown != PanelBudget.Level.OFF) {
            module.draw(this, c, simple, dimmed);
            return;
        }
        int ink = dimmed ? Theme.alpha(Theme.TEXT_DIM, 0.4f) : Theme.TEXT;
        text.setTextAlign(android.graphics.Paint.Align.CENTER);
        text.setTypeface(Theme.BOLD);
        text.setTextSize(52);
        text.setColor(ink);
        drawFit(c, getContext().getString(R.string.GALLERY_RESTS), W / 2, H / 2 - 20, W - 160);
        text.setTypeface(Theme.REGULAR);
        text.setTextSize(36);
        text.setColor(dimmed ? ink : Theme.TEXT_DIM);
        drawFit(c, getContext().getString(budget.hot() ? R.string.GALLERY_HOT : R.string.GALLERY_SLOW), W / 2,
                H / 2 + 44, W - 160);
    }
}
