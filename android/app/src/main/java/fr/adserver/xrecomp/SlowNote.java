package fr.adserver.xrecomp;

import android.app.Activity;
import android.graphics.drawable.GradientDrawable;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.util.Log;
import android.view.Gravity;
import android.view.View;
import android.widget.FrameLayout;
import android.widget.TextView;

import java.util.function.IntSupplier;

/**
 * XRECOMP-13: « Not prepared: running at 7 % speed. Prepare it for a playable speed. » over an unprepared console
 * game that runs far below speed (SlowSpeed decides), at the top of the screen for {@link #SHOW_MS}, once per run.
 * Without it a heavy game interpreted on a slow phone (a GameCube disc at 7 %) looks broken: a black screen for
 * minutes before its first picture. The UI thread polls the live speed every {@link #POLL_MS} (one lock-free copy):
 * the game's threads are never waited on. Not touchable, under the menu and the touch pad (docs/android/app-shell.md
 * « Speed note »).
 */
final class SlowNote {
    static final long POLL_MS = 1000, SHOW_MS = 12_000;

    private final Activity activity;
    private final IntSupplier speed;
    private final SlowSpeed slow = new SlowSpeed();
    private final Handler handler = new Handler(Looper.getMainLooper());
    private final FrameLayout root;
    private final TextView text;
    private final Runnable tick = this::poll;
    private final Runnable hide = this::detach;

    SlowNote(Activity a, IntSupplier speed) {
        activity = a;
        this.speed = speed;
        root = new FrameLayout(a);
        root.setClickable(false);
        root.setFocusable(false);
        text = Theme.body(a, "");
        text.setGravity(Gravity.CENTER);
        text.setPadding(Theme.S3, Theme.S2, Theme.S3, Theme.S2);
        GradientDrawable bg = new GradientDrawable();
        bg.setColor(0xC0000000);
        bg.setCornerRadius(Theme.S2);
        text.setBackground(bg);
        FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(FrameLayout.LayoutParams.WRAP_CONTENT,
                                                                   FrameLayout.LayoutParams.WRAP_CONTENT,
                                                                   Gravity.CENTER_HORIZONTAL | Gravity.TOP);
        lp.topMargin = Theme.S4;
        lp.leftMargin = lp.rightMargin = Theme.S4;
        root.addView(text, lp);
        root.setVisibility(View.GONE);
    }

    /** Added to the activity's content (before the touch pad and the menu: under them) and polling. */
    void attach() {
        activity.addContentView(root, new FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT,
                                                                   FrameLayout.LayoutParams.MATCH_PARENT));
        handler.postDelayed(tick, POLL_MS);
    }

    void detach() {
        handler.removeCallbacks(tick);
        handler.removeCallbacks(hide);
        root.setVisibility(View.GONE);
    }

    private void poll() {
        int pct;
        try {
            pct = speed.getAsInt();
        } catch (UnsatisfiedLinkError | RuntimeException e) {
            pct = -1;
        }
        int show = slow.update(SystemClock.uptimeMillis(), pct);
        if (show > 0) {
            Log.i(LauncherActivity.TAG, "shell: not prepared, running at " + show + " % speed: note shown");
            text.setText(activity.getString(R.string.SLOW_UNPREPARED, show));
            root.setVisibility(View.VISIBLE);
            handler.postDelayed(hide, SHOW_MS);
        }
        if (!slow.said())
            handler.postDelayed(tick, POLL_MS);
    }
}
