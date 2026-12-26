package fr.adserver.xrecomp;

import android.animation.Animator;
import android.animation.AnimatorListenerAdapter;
import android.animation.ValueAnimator;
import android.app.Activity;
import android.graphics.drawable.GradientDrawable;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.util.Log;
import android.view.Gravity;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.animation.DecelerateInterpolator;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.util.ArrayList;
import java.util.EnumMap;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.Executor;
import java.util.concurrent.Executors;
import java.util.function.LongSupplier;

/**
 * The in-game menu (docs/android/app-shell.md « In-game menu »): a drawer that slides in from the left over the game
 * (Eden / BananaNative style), in a View layer added over SDL's surface with addContentView (the surface is never
 * recreated). The launcher's look: a flush, flat sheet, text-only MenuRows with the gliding focus, its sounds and
 * haptics.
 *
 * <ul>
 *   <li>Opens by: Android Back (not a gamepad's: that one is the pad's Select for the game, as before), the
 *       gamepad's Guide / Mode button (the Xbox pad has none, so no game uses it), Select + Start held
 *       {@link MenuTriggers#COMBO_MS}, a swipe in from the left edge, or the companion panel's « Menu ».</li>
 *   <li>While open the game is held ({@link Host#hold}: the lifecycle's MENU reason, as in the background: the flip
 *       parks, the audio device pauses), and every key and joystick event goes to the drawer only. Opening releases
 *       in the game every key it saw go down and centres every stick it saw move, and the companion's buttons;
 *       closing releases the companion's again. A key whose down came while open acts on its release, so nothing of
 *       it reaches the game.</li>
 *   <li>Items: Resume, for a GBA, PS1 or N64 game Save state, Load state (four slots each) and Fast-forward
 *       (XBA-182, XBA-183; an Xbox title has Fast-forward too, XBA-240, and Save / Load state when its runtime
 *       says states are available, XBA-249: they load within the run that saved them, no automatic slot) and Cheats (XBA-197: each code On / Off, Add a code, Delete a code; written at once),
 *       Settings (performance overlay, game volume, bottom screen, a console game's scale and filter
 *       and the picture shader (XBA-206): all live; this game's language, widescreen and 480p, internal resolution,
 *       Vulkan driver and most Game settings: read at the start, so « Restart to apply » shows at the top once one
 *       of them changed (a second press restarts the game in a new process); Share log), Controls, Screenshot, Report a problem (XBA-339), Benchmark (game performance), Back to launcher (the game stays alive and held in the
 *       background; « Back to the home screen » in a game's own app, which has no launcher to show), Quit game (a second press within {@link #QUIT_ARM_MS} confirms). The header shows the game's
 *       title and « Paused · 0:42 played ».</li>
 * </ul>
 *
 * Everything native goes through {@link Host}, so the JVM tests drive it with a fake.
 */
final class GameMenu {
    /** What the menu needs from the game's activity. */
    interface Host {
        /** Holds (true) or lets go of (false) the game: MenuNative.nativeHold. */
        void hold(boolean on);

        /** Hands a (made-up) key event to SDL as if it had come from the device: releases. */
        void sendKeyToGame(KeyEvent e);

        /** Hands a (made-up) joystick event to SDL: centred sticks. */
        void sendMotionToGame(MotionEvent e);

        /** The menu took a touch gesture the game had seen begin: SDL gets an ACTION_CANCEL. */
        void cancelGameTouch(MotionEvent e);

        /** The companion panel's buttons released (input_overlay: nothing held). */
        void releaseOverlay();

        /** SDL's surface takes the input focus back. */
        void restoreGameFocus();

        /** True when the key event comes from a gamepad SDL reads (its Back is the pad's Select). */
        boolean fromGamepad(KeyEvent e);

        void setVolume(int percent);

        /** { fps x 100, draws }, or null. */
        int[] stats();

        boolean hasSecondScreen();

        void bottomScreenChanged();

        void screenshot();

        void shareLog();

        void backToLauncher();

        void quit();

        /** The on-screen pad (XBA-42): null when the game has none, else whether it shows now. */
        default Boolean touchShown() {
            return null;
        }

        /** Shows or hides the on-screen pad for the rest of the session (the menu's toggle). */
        default void setTouchShown(boolean on) {}

        /** Opens the touch layout editor over the held game (XBA-207); the menu has closed. */
        default void editTouchLayout() {}

        /** The menu opens (XBA-212: a touch layout editor left open over the game is cancelled first). */
        default void menuOpened() {}

        /** The launched GBA, PS1 or N64 game's mapping (ConsoleControls.effective), or null for an Xbox game. */
        default ConsolePadMap consoleMap() {
            return null;
        }

        /**
         * XBA-166: the discs of the PlayStation game being played (Ps1Discs: the current one marked), empty for any
         * other game or a single disc; « Change disc » shows with two or more.
         */
        default List<Ps1Discs.Disc> discs() {
            return java.util.Collections.emptyList();
        }

        /** XBA-166: puts that disc in the drive (MenuNative.nativePs1ChangeDisc); false when it cannot. */
        default boolean changeDisc(Ps1Discs.Disc d) {
            return false;
        }

        /**
         * XBA-182 / XBA-183: a GBA, PS1 or N64 game with save states runs (MenuNative.nativeStatesAvailable): the state
         * rows show. XBA-249: an Xbox title too, when its runtime says states are available.
         */
        default boolean statesSupported() {
            return false;
        }

        /**
         * XBA-249: the states survive the run (the automatic slot, « Resume where I left off »): a console game's do;
         * an Xbox title's when its runtime says so (XBA-250: generated code with resume entries; a state that cannot
         * be resumed in another run is then not written to the automatic slot, the runtime says why).
         */
        default boolean resumeSupported() {
            return statesSupported();
        }

        /**
         * XBA-258: the game's states would survive the run but its generated code has no resume entries (an Xbox
         * title prepared before XBA-250): a Prepare again turns « Resume where I left off » on.
         */
        default boolean resumeNeedsPrepare() {
            return false;
        }

        /** An Xbox title runs (no console ROM was launched). */
        default boolean xboxTitle() {
            return false;
        }

        /**
         * XBA-240: a game that fast-forwards without save states runs (an Xbox title: its guest clock runs faster):
         * the Fast-forward row shows.
         */
        default boolean fastForwardSupported() {
            return false;
        }

        /** XBA-182: when slot 1..4 was saved, Unix ms, or 0 when it has nothing loadable. */
        default long stateTime(int slot) {
            return 0;
        }

        /** XBA-182: the slot's thumbnail, { w, h, ARGB pixels... }, or null. */
        default int[] stateThumb(int slot) {
            return null;
        }

        /** XBA-182: saves the slot; 0 or a negative code (MenuNative.nativeStateSave). */
        default int saveState(int slot) {
            return STATE_NO_GAME;
        }

        /** XBA-182: loads the slot; 0 or a negative code. */
        default int loadState(int slot) {
            return STATE_NO_GAME;
        }

        /** XBA-182: whether fast-forward is on. */
        default boolean fastForward() {
            return false;
        }

        default void setFastForward(boolean on) {}

        /** The last quick save / load / resume: { seq, kind, slot, code } (MenuNative.nativeStateEvent), or null. */
        default int[] stateEvent() {
            return null;
        }

        /**
         * XBA-197: « Add a code » of the Cheats page: the dialog ({@link CheatsUi#add}); added(name) once the code is
         * saved.
         */
        default void addCheat(Console console, String key, java.util.function.Consumer<String> added) {}

        /**
         * The picture changed (its scale, filter or shader: {@link ConsoleVideo#LIVE_KEYS}), taken by the game at
         * once (MenuNative.nativeSetPicture).
         */
        default void setPicture(ConsoleVideo.Picture p) {}

        /**
         * « Restart to apply »: the game starts again in a new process (the launcher ends this one, as after the
         * title's own quick reboot), so the settings it reads once at its start take effect.
         */
        default void restartGame() {}

        /**
         * XBA-339: the game's frame now, as a picture file (the runtime's BMP, in the cache; the caller deletes it),
         * or null. Called off the UI thread.
         */
        default java.io.File captureFrame() {
            return null;
        }

        /** XBA-339: this process's log written to a file for a report, or null. Called off the UI thread. */
        default java.io.File reportLog() {
            return null;
        }

        /** XBA-339: the one-line dialog of Report a problem (ProblemReport.askText); done(text) on OK. */
        default void askReportText(String current, java.util.function.Consumer<String> done) {}

        /** The Benchmark's window starts at the game's next frame (MenuNative.nativeBenchMark). */
        default void benchMark() {}

        /** The game writes the Benchmark's summary to f at its next frame (MenuNative.nativeBenchTake). */
        default boolean benchTake(java.io.File f) {
            return false;
        }

        /** The optimisations the running game can turn off (MenuNative.nativeOptNames), for Compare; empty: none. */
        default List<String> optNames() {
            return List.of();
        }

        /** Exactly this one is off from now, « none »: every one on (MenuNative.nativeOptOff). */
        default boolean optOff(String name) {
            return false;
        }
    }

    /** The automatic slot (« Where you left off ») and the kinds of nativeStateEvent. */
    static final int AUTO_SLOT = 0, EV_SAVED = 1, EV_LOADED = 2, EV_RESUMED = 3, EV_SLOT = 4;

    /** XBA-182: the save state slots, and the native side's codes (menu_jni.c). */
    static final int SLOTS = 4;
    static final int STATE_OK = 0, STATE_NO_GAME = -1, STATE_EMPTY = -2, STATE_OTHER_GAME = -3, STATE_OTHER_VERSION = -4,
                     STATE_IO = -5, STATE_BAD_SLOT = -6, STATE_DAMAGED = -7, STATE_REFUSED = -8;
    /** The largest thumbnail the native side hands over (anything bigger is not one). */
    static final int THUMB_MAX_W = 160, THUMB_MAX_H = 120;

    static final long ANIM_MS = 200, QUIT_ARM_MS = 4000, FLASH_MS = 3000, PERF_TICK_MS = 500, SESSION_TICK_MS = 1000,
                      STATE_TICK_MS = 250;
    /** A Back within this long after a swipe opened the menu is the system's back gesture ending: ignored. */
    static final long SWIPE_BACK_GUARD_MS = 600;
    static final long NAV_FIRST_MS = 380, NAV_REPEAT_MS = 130;
    /** The drawer's width on the 1920 x 1080 design grid: a flush sheet against the left edge. */
    static final int DRAWER_W = 560;
    /** How far the panel reaches past the left edge (none: it is flush). */
    static final int HIDDEN = 0;
    static final int ROW_H = Theme.ROW_H;
    static final int VOLUME_STEP = 10;

    enum Page { MAIN, SETTINGS, CONTROLS, DISCS, SAVE_SLOTS, LOAD_SLOTS, GAME_SETTINGS, CHEATS, CHEATS_DELETE, REPORT,
                BENCH, BENCH_RESULT,
                /** The new interface: what its line of actions leaves out. */
                MORE }

    enum Item { RESUME, SETTINGS, CONTROLS, SCREENSHOT, SHARE_LOG, LAUNCHER, QUIT, PERF, VOLUME, BOTTOM, LANGUAGE,
                WIDESCREEN, P480, TOUCH, BACK, DISC, SCALE, FILTER, UPSCALE, VK_DRIVER, STATE_SAVE, STATE_LOAD,
                FAST_FORWARD, AUTO_RESUME, GAME_SETTINGS, GS_RESET, CHEATS, CHEAT_ADD, CHEAT_DELETE, SHADER,
                TOUCH_EDIT, RESTART, REPORT, REPORT_TEXT, REPORT_SHOT, REPORT_SEND, BENCH, BENCH_START, BENCH_COMPARE, BENCH_STOP,
                BENCH_SEND,
                /** The new interface's own: the settings opened on the picture or on the sound, and the MORE page. */
                PICTURE, SOUND, MORE }

    private final Activity activity;
    private final Host host;
    private final LongSupplier clock;
    private final long startedAt;
    private final Handler handler = new Handler(Looper.getMainLooper());
    private final UiFeedback feedback;

    final FrameLayout root;
    final View scrim;
    final FrameLayout content, drawer;
    final Widgets.Glide glide;
    /** The rows of the page: upright, or side by side in the new interface's band (cards()). */
    private LinearLayout list;
    private final LinearLayout listV, listH, listS;
    /** The saved games under the actions (the new interface). */
    private final android.widget.HorizontalScrollView scrollS;
    private final ScrollView scroll;
    private final android.widget.HorizontalScrollView scrollH;
    /** The new interface: a band at the bottom, the game in sight above it, instead of the drawer on the left. */
    private final boolean band;
    private final TextView titleV, sessionV, pageV, perfV;
    private final LinearLayout hints;
    private final FrameLayout flashBox;
    private final Widgets.Chip flashV;
    private final Map<Item, Widgets.MenuRow> rows = new EnumMap<>(Item.class);

    private boolean open, started, animate = true, launcherPending;
    private Page page = Page.MAIN;
    private List<Ps1Discs.Disc> discList;
    private String openedBy = "";
    private long openedAt, quitArmedAt = -1;
    /** XBA-197: the Delete a code row armed (its index, -1: none) and when. */
    private int cheatArmed = -1;
    private long cheatArmedAt;
    private boolean perfOn;
    /** The game's title ID for the per-title language (titleId()). */
    private boolean titleIdRead;
    private String titleIdValue;
    /** XBA-190: the game's hotkeys (its own, else every game's), read once; the combo listens to its menu chord. */
    private Hotkeys hotkeys;
    private int volume, volumeBeforeMute = 100;
    private ValueAnimator anim;
    /** The picture the game shows (what it started with, then each live change): a change is sent once. */
    private ConsoleVideo.Picture livePicture;
    /** What the game started with of the settings that are not live ({@link #restartSnapshot}). */
    private String restartBase;
    private long restartArmedAt = -1;
    /** XBA-340: the settings changed while the menu is open, one breadcrumb each when it closes. */
    final GameCrumbs.Pending crumbs = new GameCrumbs.Pending();
    /** XBA-340: the rewind and fast-forward chords, built with the hotkeys. */
    private GameCrumbs.Chords chords;
    /** XBA-339: Report a problem's draft: the line, the screenshot (ticked, its bytes), the report once gathered. */
    private String reportText = "";
    private boolean reportShotOn;
    private byte[] reportShot;
    private CrashReport reportDraft;
    /** A new page or a send: callbacks of an older one are dropped. */
    private int reportGen;
    private android.widget.ImageView reportPreview;
    private TextView reportSummary;
    /** Where the report's work runs (the log, the picture, the send): off the UI thread; tests run it in place. */
    Executor reportWork = REPORT_WORK;
    private static final Executor REPORT_WORK = Executors.newSingleThreadExecutor(r -> {
        Thread th = new Thread(r, "report-problem");
        th.setDaemon(true);
        return th;
    });

    /** Keys whose down went to the game and that are still held: released in the game when the menu opens. */
    private final Map<Integer, KeyEvent> held = new HashMap<>();
    /** Keys that went down while the menu was open: only their release acts. */
    private final Set<Integer> downWhileOpen = new HashSet<>();
    /** The last joystick event per device that went to the game: centred when the menu opens. */
    private final Map<Integer, MotionEvent> lastMotion = new HashMap<>();
    private final MenuTriggers.EdgeSwipe swipe;
    private final MenuTriggers.Combo combo = new MenuTriggers.Combo();
    private final Runnable comboFire = () -> {
        if (combo.held())
            open("Select+Start");
    };
    private int navDir;
    private final Runnable navRepeat = new Runnable() {
        @Override
        public void run() {
            if (open && navDir != 0) {
                navStep(navDir);
                handler.postDelayed(this, NAV_REPEAT_MS);
            }
        }
    };
    private final Runnable sessionTick = new Runnable() {
        @Override
        public void run() {
            updateSession();
            if (open)
                handler.postDelayed(this, SESSION_TICK_MS);
        }
    };
    private final Runnable perfTick = new Runnable() {
        @Override
        public void run() {
            updatePerf();
            if (perfOn && started)
                handler.postDelayed(this, PERF_TICK_MS);
        }
    };
    /** The quick save / load chords and the resume at the start: a message for each new native event. */
    private int stateSeq;
    private final Runnable stateTick = new Runnable() {
        @Override
        public void run() {
            pollStateEvent();
            if (started)
                handler.postDelayed(this, STATE_TICK_MS);
        }
    };
    private final Runnable flashEnd = this::hideFlash;
    private final Runnable quitDisarm = this::disarmQuit;
    private final Runnable restartDisarm = this::disarmRestart;

    GameMenu(Activity activity, Host host, LongSupplier clock) {
        this.activity = activity;
        this.host = host;
        this.clock = clock;
        this.startedAt = clock.getAsLong();
        this.feedback = new UiFeedback(activity);
        float density = activity.getResources().getDisplayMetrics().density;
        swipe = new MenuTriggers.EdgeSwipe(20 * density);
        band = GameStore.newUi(activity);
        if (band)
            Theme.fit(activity, true);   // sizes for a finger

        root = new FrameLayout(activity);
        scrim = new View(activity);
        scrim.setBackground(new GradientDrawable(GradientDrawable.Orientation.LEFT_RIGHT,
                                                 new int[] { 0xA6000000, 0x66000000, 0x4D000000 }));
        scrim.setOnClickListener(v -> {
            feedback.play(UiFeedback.Cue.BACK, v);
            close();
        });
        scrim.setVisibility(View.GONE);
        root.addView(scrim, match());

        content = new FrameLayout(activity);
        content.setClipChildren(false);
        root.addView(new Widgets.Stage(activity, content), match());

        // The drawer: a flat sheet, flush with the left edge (dark under it too, over a bright game).
        drawer = new FrameLayout(activity);
        GradientDrawable under = new GradientDrawable();
        under.setColor(Theme.alpha(Theme.BG_BOTTOM, 0.7f));
        drawer.setBackground(new android.graphics.drawable.LayerDrawable(
                new android.graphics.drawable.Drawable[] { under, new Widgets.Panel(0) }));
        drawer.setClickable(true);   // touches on it never reach the game
        drawer.setPadding(HIDDEN + 64, Theme.S6 - Theme.S2, Theme.S4, Theme.MARGIN_BOTTOM);
        FrameLayout.LayoutParams dlp = band ? new FrameLayout.LayoutParams(-1, BAND_MAIN, Gravity.BOTTOM)
                : new FrameLayout.LayoutParams(DRAWER_W + HIDDEN, ViewGroup.LayoutParams.MATCH_PARENT);
        dlp.leftMargin = -HIDDEN;
        if (band) {
            drawer.setPadding(Theme.MARGIN_X, Theme.S3, Theme.MARGIN_X, footPad());
            drawer.setBackground(new Ground());
            scrim.setBackgroundColor(0x22000000);
        }
        drawer.setVisibility(View.GONE);
        content.addView(drawer, dlp);

        LinearLayout col = new LinearLayout(activity);
        col.setOrientation(LinearLayout.VERTICAL);
        col.setClipChildren(false);
        drawer.addView(col, match());

        // The header: the game's title, then « Paused · 0:42 played ».
        titleV = Theme.oneLine(Theme.text(activity, band ? Theme.T_TITLE : Theme.T_ROW, band ? Theme.BOLD : Theme.MEDIUM, Theme.TEXT));
        sessionV = Theme.oneLine(Theme.text(activity, band ? Theme.T_ROW - 2 : Theme.T_SMALL, Theme.REGULAR, Theme.TEXT_DIM));
        pageV = Theme.oneLine(Theme.label(activity, ""));
        LinearLayout head = new LinearLayout(activity);
        if (band) {   // one line: the title, the page or the time played, the hints
            head.setGravity(Gravity.CENTER_VERTICAL);
            titleV.setMaxWidth(Widgets.Stage.designWidth(activity) * 2 / 5);
            head.addView(titleV, new LinearLayout.LayoutParams(-2, -2));
            for (TextView t : new TextView[] { pageV, sessionV }) {
                LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(-2, -2);
                p.leftMargin = Theme.S4;
                head.addView(t, p);
            }
            col.addView(head, new LinearLayout.LayoutParams(-1, HEAD_H));
        } else {
            col.addView(titleV, new LinearLayout.LayoutParams(-1, -2));
            col.addView(sessionV, lpTop(-1, -2, Theme.S2));
            col.addView(pageV, lpTop(-1, -2, Theme.S5));
        }

        // The rows overflow sideways (their focus plates reach into the margin) but never up or down: a scrolled list
        // stays between the page title and the hints instead of running over them.
        scroll = new Widgets.FadingScroll(activity) {
            @Override
            protected void dispatchDraw(android.graphics.Canvas c) {
                c.save();
                c.clipRect(band ? -Theme.MARGIN_X : -getLeft(), getScrollY(), getWidth() + Theme.S6, getScrollY() + getHeight());
                super.dispatchDraw(c);
                c.restore();
            }
        };
        scroll.setVerticalScrollBarEnabled(false);
        scroll.setOverScrollMode(View.OVER_SCROLL_NEVER);
        scroll.setClipChildren(false);
        scroll.setClipToPadding(false);
        listV = new LinearLayout(activity);
        listV.setOrientation(LinearLayout.VERTICAL);
        listV.setClipChildren(false);
        scroll.addView(listV, new FrameLayout.LayoutParams(-1, -2));
        list = listV;
        listH = new LinearLayout(activity);
        listH.setClipChildren(false);
        scrollH = new android.widget.HorizontalScrollView(activity);
        scrollH.setHorizontalScrollBarEnabled(false);
        scrollH.setOverScrollMode(View.OVER_SCROLL_NEVER);
        scrollH.setClipChildren(false);
        scrollH.setClipToPadding(false);
        scrollH.addView(listH, new FrameLayout.LayoutParams(-2, -1));
        scrollH.setVisibility(View.GONE);
        LinearLayout.LayoutParams slp = new LinearLayout.LayoutParams(-1, 0, 1);
        slp.topMargin = Theme.S5 - Theme.S1;
        slp.leftMargin = -Theme.ROW_INSET;   // the rows' text on the header's edge, their focus plates in the margin
        if (band)
            slp.topMargin = Theme.S2;
        col.addView(scroll, slp);
        if (band) {
            LinearLayout.LayoutParams hl = new LinearLayout.LayoutParams(-1, 0, 1);
            hl.topMargin = Theme.S2;
            hl.rightMargin = -Theme.MARGIN_X;   // what goes on is cut by the screen, not by a margin
            scrollH.setPadding(0, 0, Theme.MARGIN_X, 0);
            drawer.setClipToPadding(false);
            drawer.setClipChildren(false);
            col.addView(scrollH, hl);
        }
        listS = new LinearLayout(activity);
        listS.setClipChildren(false);
        scrollS = new android.widget.HorizontalScrollView(activity);
        scrollS.setHorizontalScrollBarEnabled(false);
        scrollS.setOverScrollMode(View.OVER_SCROLL_NEVER);
        scrollS.setClipChildren(false);
        scrollS.setClipToPadding(false);
        scrollS.setPadding(0, 0, Theme.MARGIN_X, 0);
        scrollS.setFocusable(false);
        scrollS.addView(listS, new FrameLayout.LayoutParams(-2, -1));
        if (band) {
            LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(-1, SLOT_H);
            p.topMargin = Theme.S2;
            p.rightMargin = -Theme.MARGIN_X;
            col.addView(scrollS, p);
        }

        hints = new LinearLayout(activity);
        hints.setOrientation(LinearLayout.HORIZONTAL);
        hints.setGravity(Gravity.CENTER_VERTICAL);
        hints.addView(new Widgets.Hint(activity, "A", s(R.string.MENU_HINT_SELECT), v -> clickFocused()));
        LinearLayout.LayoutParams hlp = new LinearLayout.LayoutParams(-2, -2);
        hlp.leftMargin = Theme.S4;
        hints.addView(new Widgets.Hint(activity, "B", s(R.string.MENU_RESUME), v -> back()), hlp);
        col.addView(hints, new LinearLayout.LayoutParams(-1, Theme.FOOTER_H));

        glide = new Widgets.Glide(activity);
        content.addView(glide, match());

        // Over the game, with the menu closed too: the performance figures and short messages.
        perfV = Theme.text(activity, Theme.T_SMALL, Theme.MEDIUM, Theme.TEXT);
        perfV.setBackground(pill());
        perfV.setPadding(22, 12, 22, 12);
        if (band) {
            perfV.setTypeface(Theme.BOLD);
            perfV.setPadding(36, 16, 36, 16);
        }
        perfV.setVisibility(View.GONE);
        FrameLayout.LayoutParams flp = new FrameLayout.LayoutParams(-2, -2, Gravity.TOP | Gravity.END);
        flp.topMargin = 28;
        flp.rightMargin = 32;
        content.addView(perfV, flp);

        flashBox = new FrameLayout(activity);
        flashBox.setBackground(pill());
        flashBox.setPadding(6, 6, 6, 6);
        flashV = new Widgets.Chip(activity);
        flashBox.addView(flashV, new FrameLayout.LayoutParams(-2, -2));
        flashBox.setVisibility(View.GONE);
        FrameLayout.LayoutParams xlp = new FrameLayout.LayoutParams(-2, -2, Gravity.TOP | Gravity.CENTER_HORIZONTAL);
        xlp.topMargin = 36;
        content.addView(flashBox, xlp);

        root.getViewTreeObserver().addOnGlobalFocusChangeListener((was, now) -> {
            if (!open)
                return;
            if (was != null && now instanceof Widgets.MenuRow)
                feedback.play(UiFeedback.Cue.MOVE, now);
            if (quitArmedAt >= 0 && now != rows.get(Item.QUIT))
                disarmQuit();
            if (restartArmedAt >= 0 && now != rows.get(Item.RESTART))
                disarmRestart();
        });

        perfOn = GameStore.perfOverlay(activity);
        volume = GameStore.gameVolume(activity);
        if (volume > 0)
            volumeBeforeMute = volume;
        host.setVolume(volume);
        updatePerf();
        livePicture = currentPicture();
        restartBase = restartSnapshot();
    }

    GameMenu(Activity activity, Host host) {
        this(activity, host, SystemClock::uptimeMillis);
    }

    /** Puts the layer over the activity's content (SDL's layout): from onCreate, after SDLActivity's. */
    void attach() {
        activity.addContentView(root, match());
    }

    // ---- State -------------------------------------------------------------------------------------------------

    boolean isOpen() {
        return open;
    }

    Page page() {
        return page;
    }

    boolean perfOn() {
        return perfOn;
    }

    int volume() {
        return volume;
    }

    boolean quitArmed() {
        return quitArmedAt >= 0;
    }

    /** Tests: no slide (the drawer is in place at once). */
    void setAnimate(boolean on) {
        animate = on;
    }

    Widgets.MenuRow row(Item item) {
        return rows.get(item);
    }

    // ---- Lifecycle (from the activity) -------------------------------------------------------------------------

    void onStart() {
        started = true;
        if (!benchRunning && GamePerf.takeBenchPending(activity))   // « Start » without a state: this boot is measured
            beginBench("boot");
        syncPicture("start");   // back from the launcher, where its Game settings may have changed the picture
        handler.removeCallbacks(perfTick);
        if (perfOn)
            handler.post(perfTick);
        handler.removeCallbacks(stateTick);
        handler.post(stateTick);
    }

    /** After SDLActivity.onStop (the background hold is in place by then): a pending Back to launcher lets go. */
    void onStop() {
        started = false;
        handler.removeCallbacks(perfTick);
        handler.removeCallbacks(stateTick);
        // Back to launcher, Home, the screen off: the next start resumes here. Off the UI thread: an Xbox 360 state
        // took 2.3 s on the Thor, the whole time onStop held the UI thread (the runtime's lock orders it with a
        // start that comes meanwhile; the slot is written to a temporary file and renamed).
        saver.execute(() -> autoSave("background"));
        settleLauncher();
    }

    void onResume() {
        settleLauncher();
    }

    private void settleLauncher() {
        if (!launcherPending)
            return;
        launcherPending = false;
        host.hold(false);
    }

    void release() {
        handler.removeCallbacksAndMessages(null);
        feedback.release();
        for (MotionEvent m : lastMotion.values())
            m.recycle();
        lastMotion.clear();
    }

    // ---- Open / close ------------------------------------------------------------------------------------------

    void toggle(String why) {
        if (open)
            close();
        else
            open(why);
    }

    void open(String why) {
        if (open)
            return;
        open = true;
        openedBy = why;
        openedAt = clock.getAsLong();
        downWhileOpen.clear();
        Log.i(LauncherActivity.TAG, "shell: menu open (" + why + ")");
        GameCrumbs.menu(activity, true, why);
        if (chords != null)
            chords.reset();   // every key is released in the game below
        host.menuOpened();
        releaseGameInput();
        host.hold(true);
        launcherPending = false;
        disarmQuit();
        syncPicture("open");   // changed in the launcher's Game settings while the game waited: shown now
        flashBox.setVisibility(View.GONE);
        titleV.setText(gameTitle());
        updateSession();
        handler.removeCallbacks(sessionTick);
        handler.postDelayed(sessionTick, SESSION_TICK_MS);
        showPage(Page.MAIN, null);
        scrim.setVisibility(View.VISIBLE);
        drawer.setVisibility(View.VISIBLE);
        slide(true, null);
        feedback.play(UiFeedback.Cue.SELECT, drawer);
        // From a key: the focus on Resume. From a touch (swipe, panel): no focus until a key comes.
        if (!"swipe".equals(why) && !"panel".equals(why))
            focus(rows.get(Item.RESUME));
    }

    void close() {
        close(true);
    }

    private void close(boolean slideOut) {
        if (!open)
            return;
        open = false;
        Log.i(LauncherActivity.TAG, "shell: menu closed");
        crumbs.flush(activity);
        GameCrumbs.menu(activity, false, null);
        stopNav();
        disarmQuit();
        handler.removeCallbacks(sessionTick);
        downWhileOpen.clear();
        host.releaseOverlay();
        host.restoreGameFocus();
        host.hold(false);
        if (slideOut) {
            slide(false, null);
        } else {
            if (anim != null)
                anim.cancel();
            hideNow();
        }
    }

    private void hideNow() {
        drawer.setVisibility(View.GONE);
        scrim.setVisibility(View.GONE);
        shift(1);
        scrim.setAlpha(1);
    }

    /** The menu's place, from out of the screen (0) to in place (1). */
    private void shift(float t) {
        if (band)
            drawer.setTranslationY(bandH * (1 - t));
        else
            drawer.setTranslationX(-(DRAWER_W + HIDDEN) * (1 - t));
    }

    private void slide(boolean in, Runnable then) {
        if (anim != null)
            anim.cancel();
        if (!animate) {
            if (in) {
                shift(1);
                scrim.setAlpha(1);
            } else {
                hideNow();
            }
            if (then != null)
                then.run();
            return;
        }
        float from = in ? 0 : 1, to = in ? 1 : 0;
        float start = drawer.getVisibility() == View.VISIBLE && anim != null ? progress() : from;
        anim = ValueAnimator.ofFloat(start, to);
        anim.setDuration(ANIM_MS);
        anim.setInterpolator(new DecelerateInterpolator(1.6f));
        anim.addUpdateListener(a -> {
            float t = (float)a.getAnimatedValue();
            shift(t);
            scrim.setAlpha(t);
        });
        anim.addListener(new AnimatorListenerAdapter() {
            private boolean cancelled;

            @Override
            public void onAnimationCancel(Animator a) {
                cancelled = true;
            }

            @Override
            public void onAnimationEnd(Animator a) {
                if (cancelled)
                    return;
                if (!in)
                    hideNow();
                if (then != null)
                    then.run();
            }
        });
        shift(start);
        scrim.setAlpha(start);
        anim.start();
    }

    private float progress() {
        return band ? 1 - drawer.getTranslationY() / bandH : 1 + drawer.getTranslationX() / (DRAWER_W + HIDDEN);
    }

    /**
     * Before the game is held: every key the game saw go down gets its release, every stick it saw move is centred,
     * the companion's buttons are let go, and a Select + Start in progress is forgotten.
     */
    private void releaseGameInput() {
        long now = SystemClock.uptimeMillis();
        for (KeyEvent d : held.values())
            host.sendKeyToGame(KeyEvent.changeAction(KeyEvent.changeTimeRepeat(d, now, 0), KeyEvent.ACTION_UP));
        held.clear();
        for (MotionEvent m : lastMotion.values()) {
            MotionEvent z = centred(m, now);
            host.sendMotionToGame(z);
            z.recycle();
            m.recycle();
        }
        lastMotion.clear();
        combo.reset();
        handler.removeCallbacks(comboFire);
        host.releaseOverlay();
    }

    /** A joystick event from m's device with every axis at rest (sticks centred, triggers and hat released). */
    static MotionEvent centred(MotionEvent m, long now) {
        MotionEvent.PointerProperties[] pp = { new MotionEvent.PointerProperties() };
        pp[0].id = 0;
        pp[0].toolType = MotionEvent.TOOL_TYPE_UNKNOWN;
        MotionEvent.PointerCoords[] pc = { new MotionEvent.PointerCoords() };
        return MotionEvent.obtain(m.getDownTime(), now, MotionEvent.ACTION_MOVE, 1, pp, pc, 0, 0, 1f, 1f,
                                  m.getDeviceId(), 0, m.getSource(), 0);
    }

    // ---- Input -------------------------------------------------------------------------------------------------

    /**
     * Every key event, before SDL (ShellActivity.dispatchKeyEvent). True: the menu took it and SDL must not see it;
     * false: on to SDL as usual.
     */
    boolean dispatchKey(KeyEvent e) {
        int k = e.getKeyCode();
        int action = e.getAction();
        boolean down = action == KeyEvent.ACTION_DOWN, up = action == KeyEvent.ACTION_UP;
        if (k == KeyEvent.KEYCODE_VOLUME_UP || k == KeyEvent.KEYCODE_VOLUME_DOWN || k == KeyEvent.KEYCODE_VOLUME_MUTE)
            return false;   // the system's
        if (!open) {
            boolean back = k == KeyEvent.KEYCODE_BACK && !host.fromGamepad(e);
            if (back || k == KeyEvent.KEYCODE_BUTTON_MODE) {
                if (down && e.getRepeatCount() == 0)
                    open(back ? "Back" : "Guide");
                return true;   // down and up: never the game's
            }
            if (down) {
                if (e.getRepeatCount() == 0)
                    held.put(k, new KeyEvent(e));   // the framework recycles e after dispatch
            } else if (up) {
                held.remove(k);
            }
            // A gamepad's Back is its Select for SDL (and so for the combo).
            int ck = k == KeyEvent.KEYCODE_BACK ? KeyEvent.KEYCODE_BUTTON_SELECT : k;
            hotkeys();   // the combo's chord (XBA-190), set on the first key
            if (e.getRepeatCount() == 0 && combo.key(ck, down, clock.getAsLong())) {
                handler.removeCallbacks(comboFire);
                if (combo.held())
                    handler.postDelayed(comboFire, MenuTriggers.COMBO_MS);
            }
            if (e.getRepeatCount() == 0 && (down || up) && chords != null) {   // XBA-340: rewind, fast-forward
                Hotkeys.Action a = chords.key(ck, down);
                if (a != null)
                    GameCrumbs.Chords.crumb(activity, a);
            }
            return false;
        }
        if (down) {
            if (k == KeyEvent.KEYCODE_BACK && "swipe".equals(openedBy)
                && clock.getAsLong() - openedAt < SWIPE_BACK_GUARD_MS)
                return true;   // the system's back gesture finishing the swipe that opened the menu
            if (e.getRepeatCount() == 0)
                downWhileOpen.add(k);
            keyDown(k);
        } else if (up) {
            if (downWhileOpen.remove(k) && !e.isCanceled())
                keyUp(k);
        }
        return true;
    }

    private void keyDown(int k) {
        switch (k) {
        case KeyEvent.KEYCODE_DPAD_UP:
            navStep(1);
            break;
        case KeyEvent.KEYCODE_DPAD_DOWN:
            navStep(2);
            break;
        case KeyEvent.KEYCODE_DPAD_LEFT:
            navStep(3);
            break;
        case KeyEvent.KEYCODE_DPAD_RIGHT:
            navStep(4);
            break;
        default:
            break;
        }
    }

    private void keyUp(int k) {
        switch (k) {
        case KeyEvent.KEYCODE_BUTTON_A:
        case KeyEvent.KEYCODE_DPAD_CENTER:
        case KeyEvent.KEYCODE_ENTER:
        case KeyEvent.KEYCODE_NUMPAD_ENTER:
        case KeyEvent.KEYCODE_SPACE:
            clickFocused();
            break;
        case KeyEvent.KEYCODE_BUTTON_B:
        case KeyEvent.KEYCODE_BACK:
        case KeyEvent.KEYCODE_ESCAPE:
            back();
            break;
        case KeyEvent.KEYCODE_BUTTON_START:
        case KeyEvent.KEYCODE_BUTTON_MODE:
            feedback.play(UiFeedback.Cue.BACK, drawer);
            close();
            break;
        default:
            break;
        }
    }

    /**
     * Every generic motion event (ShellActivity.dispatchGenericMotionEvent). Closed: joystick events go on to the game
     * and are remembered (to centre them at the next open). Open: the hat and the left stick move the focus (and
     * step a setting sideways), and nothing reaches the game.
     */
    boolean dispatchMotion(MotionEvent e) {
        boolean joy = (e.getSource() & InputDevice.SOURCE_CLASS_JOYSTICK) != 0;
        if (!open) {
            if (joy) {
                MotionEvent old = lastMotion.put(e.getDeviceId(), MotionEvent.obtain(e));
                if (old != null)
                    old.recycle();
                if (chords != null && e.getActionMasked() == MotionEvent.ACTION_MOVE) {   // XBA-340: L2 / R2 as axes
                    Hotkeys.Action a = chords.triggers(
                            Math.max(e.getAxisValue(MotionEvent.AXIS_LTRIGGER), e.getAxisValue(MotionEvent.AXIS_BRAKE)),
                            Math.max(e.getAxisValue(MotionEvent.AXIS_RTRIGGER), e.getAxisValue(MotionEvent.AXIS_GAS)));
                    if (a != null)
                        GameCrumbs.Chords.crumb(activity, a);
                }
            }
            return false;
        }
        if (joy && e.getActionMasked() == MotionEvent.ACTION_MOVE)
            joystick(e.getAxisValue(MotionEvent.AXIS_HAT_X), e.getAxisValue(MotionEvent.AXIS_HAT_Y),
                     e.getAxisValue(MotionEvent.AXIS_X), e.getAxisValue(MotionEvent.AXIS_Y));
        return true;
    }

    /** 1 up, 2 down, 3 left, 4 right; a direction steps at once, then repeats while held. */
    void joystick(float hatX, float hatY, float x, float y) {
        float vx = Math.abs(hatX) > Math.abs(x) ? hatX : x, vy = Math.abs(hatY) > Math.abs(y) ? hatY : y;
        int d = 0;
        if (Math.abs(vy) >= 0.5f && Math.abs(vy) >= Math.abs(vx))
            d = vy < 0 ? 1 : 2;
        else if (Math.abs(vx) >= 0.5f)
            d = vx < 0 ? 3 : 4;
        if (d == navDir)
            return;
        handler.removeCallbacks(navRepeat);
        navDir = d;
        if (d != 0) {
            navStep(d);
            handler.postDelayed(navRepeat, NAV_FIRST_MS);
        }
    }

    private void stopNav() {
        navDir = 0;
        handler.removeCallbacks(navRepeat);
    }

    private void navStep(int d) {
        if (list != listV) {   // side by side
            Widgets.MenuRow f = focused();
            if (d >= 3)
                move(d == 3 ? -1 : 1);
            else if (d == 1 && list == listS)
                back();
            else if (d == 2 && page == Page.MAIN && f != null && f == rows.get(Item.STATE_SAVE))
                onItem(Item.STATE_SAVE);
            else if (d == 2 && page == Page.MAIN && f != null && f == rows.get(Item.STATE_LOAD))
                onItem(Item.STATE_LOAD);
            return;
        }
        if (d == 1)
            move(-1);
        else if (d == 2)
            move(1);
        else
            stepFocused(d == 3 ? -1 : 1);
    }

    /**
     * Every touch event (ShellActivity.dispatchTouchEvent). Closed: a swipe in from the left edge opens the menu (the
     * game's touch is cancelled); anything else goes on. Open: the drawer's views take it (a tap on the dimmed game
     * closes the menu).
     */
    boolean dispatchTouch(MotionEvent e) {
        if (open && !swipe.taken())
            return false;
        MenuTriggers.Touch t = swipe.onTouch(e.getActionMasked(), e.getX(), e.getY(), root.getWidth());
        if (t == MenuTriggers.Touch.TAKE) {
            host.cancelGameTouch(e);
            open("swipe");
            return true;
        }
        return t == MenuTriggers.Touch.CONSUME;
    }

    // ---- Navigation --------------------------------------------------------------------------------------------

    private List<Widgets.MenuRow> focusables() {
        List<Widgets.MenuRow> out = new ArrayList<>();
        for (int i = 0; i < list.getChildCount(); i++) {
            View v = list.getChildAt(i);
            if (v instanceof Widgets.MenuRow && v.getVisibility() == View.VISIBLE)
                out.add((Widgets.MenuRow)v);
        }
        return out;
    }

    private Widgets.MenuRow focused() {
        View f = root.findFocus();
        return f instanceof Widgets.MenuRow ? (Widgets.MenuRow)f : null;
    }

    Widgets.MenuRow focusedRow() {
        return focused();
    }

    private void focus(View v) {
        if (v != null && !v.requestFocusFromTouch())
            v.requestFocus();
    }

    private void move(int dir) {
        List<Widgets.MenuRow> fs = focusables();
        if (fs.isEmpty())
            return;
        Widgets.MenuRow f = focused();
        int i = fs.indexOf(f);
        if (i < 0) {
            focus(fs.get(0));
            return;
        }
        int j = Math.max(0, Math.min(fs.size() - 1, i + dir));
        if (j != i)
            focus(fs.get(j));
    }

    private void stepFocused(int dir) {
        Widgets.MenuRow f = focused();
        if (f != null && f.cycler != null)
            f.cycler.step(dir);
    }

    private void clickFocused() {
        Widgets.MenuRow f = focused();
        if (f == null) {
            move(0);
            return;
        }
        f.performClick();
    }

    private void back() {
        if (!open)
            return;
        feedback.play(UiFeedback.Cue.BACK, drawer);
        if (page != Page.MAIN) {
            if (page == Page.GAME_SETTINGS) {
                showPage(Page.SETTINGS, Item.GAME_SETTINGS);
                return;
            }
            if (page == Page.CHEATS_DELETE) {
                showPage(Page.CHEATS, Item.CHEAT_DELETE);
                return;
            }
            Item from = page == Page.SETTINGS ? Item.SETTINGS : page == Page.DISCS ? Item.DISC
                        : page == Page.SAVE_SLOTS ? Item.STATE_SAVE : page == Page.LOAD_SLOTS ? Item.STATE_LOAD
                        : page == Page.CHEATS ? Item.CHEATS : page == Page.REPORT ? Item.REPORT
                        : page == Page.MORE ? Item.MORE
                        : band && (page == Page.BENCH || page == Page.BENCH_RESULT) ? Item.BENCH : Item.CONTROLS;
            home(from);
            return;
        }
        close();
    }

    // ---- Pages -------------------------------------------------------------------------------------------------

    /** The hints under the list: A Select, and B Resume on the main page, B Back on the others. */
    private void setBackHint(int label) {
        if (hints.getChildCount() > 1)
            hints.removeViewAt(1);
        LinearLayout.LayoutParams hlp = new LinearLayout.LayoutParams(-2, -2);
        hlp.leftMargin = Theme.S4;
        hints.addView(new Widgets.Hint(activity, "B", s(label), v -> back()), 1, hlp);
        if (!band)
            return;
        if (hints.getChildCount() > 2)
            hints.removeViewAt(2);
        if (page != Page.MAIN) {
            hlp = new LinearLayout.LayoutParams(-2, -2);
            hlp.leftMargin = Theme.S4;
            hints.addView(new Widgets.Hint(activity, "START", s(R.string.MENU_RESUME), v -> close()), hlp);
        }
    }

    /** Back to the page the item is on: the actions, or in the new interface MORE for what they leave out. */
    private void home(Item item) {
        if (!band) {
            showPage(Page.MAIN, item);
            return;
        }
        if (page == Page.SETTINGS && settingsFrom != null)
            item = settingsFrom;
        boolean main = item == Item.STATE_SAVE || item == Item.STATE_LOAD || item == Item.MORE || item == Item.PICTURE
                       || item == Item.SOUND;
        showPage(main ? Page.MAIN : Page.MORE, item);
    }

    /** The new interface: which action opened the settings. */
    private Item settingsFrom;

    /** The B hint's label (tests). */
    /** The rows of the page shown, in order (tests). */
    List<Widgets.MenuRow> rowsForTest() {
        return focusables();
    }

    String backHintForTest() {
        return ((Widgets.Hint)hints.getChildAt(1)).labelForTest();
    }

    private void showPage(Page p, Item focusItem) {
        boolean hadFocus = focused() != null;
        page = p;
        list.removeAllViews();
        if (band)
            arrange(p);
        rows.clear();
        disarmQuit();
        disarmRestart();
        setBackHint(p == Page.MAIN ? R.string.MENU_RESUME : R.string.MENU_HINT_BACK);
        switch (p) {
        case MORE:
            pageV.setText(s(R.string.BAND_MORE));
            pageV.setVisibility(View.VISIBLE);
            row(Item.SETTINGS, s(R.string.MENU_SETTINGS));
            if (cheatsSupported())
                row(Item.CHEATS, s(R.string.CHEATS));
            row(Item.CONTROLS, s(R.string.MENU_CONTROLS));
            row(Item.SCREENSHOT, s(R.string.MENU_SCREENSHOT));
            if (discs().size() >= 2)
                row(Item.DISC, s(R.string.MENU_DISC));
            if (CrashReport.available(activity))
                row(Item.REPORT, s(R.string.REPORT_PROBLEM));
            if (AutoReports.possible(activity))
                row(Item.BENCH, s(R.string.BENCH));
            row(Item.LAUNCHER, s(TitleApp.ownTitleId(activity) != null ? R.string.MENU_LEAVE : R.string.MENU_LAUNCHER));
            break;
        case MAIN:
            pageV.setVisibility(View.GONE);
            if (band) {
                actions(null);
                break;
            }
            row(Item.RESUME, s(R.string.MENU_RESUME));
            boolean states = statesSupported();
            if (states) {   // XBA-182 / XBA-183: a GBA, PS1 or N64 game
                row(Item.STATE_SAVE, s(R.string.MENU_STATE_SAVE));
                row(Item.STATE_LOAD, s(R.string.MENU_STATE_LOAD));
            }
            if (states || fastForwardSupported()) {   // XBA-240: an Xbox title fast-forwards too
                Widgets.MenuRow ff = row(Item.FAST_FORWARD, s(R.string.MENU_FAST_FORWARD));
                ff.setChoices(new String[] { s(R.string.MENU_ON), s(R.string.MENU_OFF) });
                ff.cycler = dir -> toggleFastForward();
                updateValues();
            }
            if (cheatsSupported())   // XBA-197 / XBA-241: the game's cheat codes (GBA, PS1, N64, Xbox)
                row(Item.CHEATS, s(R.string.CHEATS));
            row(Item.SETTINGS, s(R.string.MENU_SETTINGS));
            row(Item.CONTROLS, s(R.string.MENU_CONTROLS));
            row(Item.SCREENSHOT, s(R.string.MENU_SCREENSHOT));
            if (discs().size() >= 2)   // XBA-166: a multi-disc PlayStation game
                row(Item.DISC, s(R.string.MENU_DISC));
            if (CrashReport.available(activity))   // XBA-339
                row(Item.REPORT, s(R.string.REPORT_PROBLEM));
            if (AutoReports.possible(activity))   // game performance: a game's own app cannot send
                row(Item.BENCH, s(R.string.BENCH));
            // A game's own app has no launcher to go back to: the row leaves to Android's home screen (the game
            // waits there as it would behind the launcher; the « Launcher » app shortcut still opens the settings).
            row(Item.LAUNCHER, s(TitleApp.ownTitleId(activity) != null ? R.string.MENU_LEAVE : R.string.MENU_LAUNCHER));
            list.addView(new View(activity), new LinearLayout.LayoutParams(-1, Theme.S3));   // Quit stands apart
            row(Item.QUIT, s(R.string.MENU_QUIT));
            break;
        case SETTINGS: {
            pageV.setText(s(R.string.MENU_SETTINGS));
            pageV.setVisibility(View.VISIBLE);
            restartRow();
            Widgets.MenuRow r = row(Item.PERF, s(R.string.MENU_PERF));
            r.setChoices(new String[] { s(R.string.MENU_ON), s(R.string.MENU_OFF) });
            r.cycler = dir -> setPerf(!perfOn);
            r = row(Item.VOLUME, s(R.string.MENU_VOLUME));
            r.setChoices(new String[] { volumeLabel(100), s(R.string.MENU_MUTED) });
            r.cycler = dir -> setVolume(volume + dir * VOLUME_STEP);
            // The automatic slot: a console game, an Xbox title with resume entries (XBA-250). XBA-258: the row is
            // always there, so the player knows the setting exists; a game that cannot resume says why.
            r = row(Item.AUTO_RESUME, s(R.string.MENU_RESUME_AUTO));
            if (resumeSupported()) {
                r.setChoices(new String[] { s(R.string.MENU_ON), s(R.string.MENU_OFF) });
                r.cycler = dir -> setAutoResume(!GameStore.autoResume(activity));
            } else {
                r.setSubtitle(resumeWhyNot());   // no value: the label and the reason keep the row's width
            }
            if (host.hasSecondScreen()) {
                r = row(Item.BOTTOM, s(R.string.MENU_BOTTOM));
                r.setChoices(new String[] { s(R.string.VAL_PANEL), s(R.string.VAL_BLACK), s(R.string.MENU_SCREEN_OFF) });
                r.cycler = this::stepBottom;
            }
            if (host.touchShown() != null) {   // the on-screen pad, for this session (XBA-158 / 168 / 174)
                r = row(Item.TOUCH, s(R.string.MENU_TOUCH));
                r.setChoices(new String[] { s(R.string.MENU_TOUCH_SHOWN), s(R.string.MENU_TOUCH_HIDDEN) });
                r.cycler = dir -> toggleTouch();
                row(Item.TOUCH_EDIT, s(R.string.MENU_TOUCH_EDIT));   // XBA-207: this game's layout, live
            }
            if (titleId() != null && Console.ofKey(titleId()) != Console.XBOX) {
                // XBA-181: a GBA, PS1 or N64 game's own scale and filter (ConsoleVideo), shown at once.
                r = row(Item.SCALE, s(R.string.MENU_SCALE));
                r.setChoices(consoleLabels(ConsoleVideo.Setting.SCALE));
                r.cycler = dir -> stepConsoleVideo(ConsoleVideo.Setting.SCALE, dir);
                r = row(Item.FILTER, s(R.string.MENU_FILTER));
                r.setChoices(consoleLabels(ConsoleVideo.Setting.FILTER));
                r.cycler = dir -> stepConsoleVideo(ConsoleVideo.Setting.FILTER, dir);
                if (ConsoleVideo.applies(ConsoleVideo.Setting.UPSCALE, Console.ofKey(titleId()))) {
                    // XBA-184: a PS1 or N64 game's internal resolution, after « Restart to apply ».
                    r = row(Item.UPSCALE, s(R.string.MENU_UPSCALE));
                    r.setChoices(consoleLabels(ConsoleVideo.Setting.UPSCALE));
                    r.cycler = dir -> stepConsoleVideo(ConsoleVideo.Setting.UPSCALE, dir);
                }
                if (vkDriverShown())
                    vkDriverRow();
            } else if (titleId() != null) {   // the Xbox's own settings: none of them means anything to a console
                r = row(Item.LANGUAGE, s(R.string.MENU_LANGUAGE));
                String[] labels = new String[GameLanguage.MENU_ORDER.length + 1];
                labels[0] = s(R.string.MENU_LANGUAGE_FOLLOW);
                for (int i = 0; i < GameLanguage.MENU_ORDER.length; i++)
                    labels[i + 1] = GameLanguage.NAMES[GameLanguage.MENU_ORDER[i]];
                r.setChoices(labels);
                r.cycler = this::stepLanguage;
                // XBA-134: this game's widescreen and 480p, as in Settings or its own.
                String[] video = { s(R.string.MENU_VIDEO_FOLLOW), s(R.string.MENU_ON), s(R.string.MENU_OFF) };
                r = row(Item.WIDESCREEN, s(R.string.MENU_WIDESCREEN));
                r.setChoices(video);
                r.cycler = dir -> stepVideo(GameVideo.Setting.WIDESCREEN, dir);
                r = row(Item.P480, s(R.string.MENU_480P));
                r.setChoices(video);
                r.cycler = dir -> stepVideo(GameVideo.Setting.P480, dir);
                // XBA-237: this game's internal resolution (the GPU renderer's), after « Restart to apply ».
                r = row(Item.UPSCALE, s(R.string.MENU_UPSCALE));
                r.setChoices(consoleLabels(ConsoleVideo.Setting.UPSCALE));
                r.cycler = dir -> stepConsoleVideo(ConsoleVideo.Setting.UPSCALE, dir);
                if (vkDriverShown())
                    vkDriverRow();
            }
            if (titleId() != null) {
                // XBA-206: the picture shader (XBA-195 / XBA-203: every console's window and the Xbox presenter), this
                // game's own in its GameSettings file, shown at once (MenuNative.nativeSetPicture).
                RecompConfig.Option sh = shaderOption();
                if (sh != null)
                    rows.put(Item.SHADER, gameOptionRow(sh, s(R.string.MENU_SHADER)));
            }
            if (titleId() != null)   // XBA-188: every Settings value, this game's own or as in Settings
                row(Item.GAME_SETTINGS, s(R.string.MENU_GAME_SETTINGS));
            row(Item.SHARE_LOG, s(R.string.MENU_SHARE_LOG));
            row(Item.BACK, s(R.string.MENU_BACK));
            updateValues();
            break;
        }
        case GAME_SETTINGS:
            pageV.setText(s(R.string.MENU_GAME_SETTINGS));
            pageV.setVisibility(View.VISIBLE);
            restartRow();
            kvRow(s(R.string.MENU_GS_NEXT_START), "");
            for (RecompConfig.Option o : GameSettings.options(Console.ofKey(titleId()), lsfgBuilt()))
                gameOptionRow(o, s(o.title));
            row(Item.GS_RESET, s(R.string.GS_RESET));
            row(Item.BACK, s(R.string.MENU_BACK));
            break;
        case CONTROLS:
            pageV.setText(s(R.string.MENU_CONTROLS));
            pageV.setVisibility(View.VISIBLE);
            int[][] kv = { { R.string.CTL_FACE, R.string.CTL_FACE_X },
                           { R.string.CTL_L1, R.string.CTL_L1_X }, { R.string.CTL_R1, R.string.CTL_R1_X },
                           { R.string.CTL_TRIGGERS, R.string.CTL_TRIGGERS_X },
                           { R.string.CTL_START, R.string.CTL_START_X }, { R.string.CTL_SELECT, R.string.CTL_SELECT_X },
                           { R.string.CTL_DPAD, R.string.CTL_DPAD_X }, { R.string.CTL_STICKS, R.string.CTL_STICKS_X } };
            ConsolePadMap cm = host.consoleMap();
            if (cm != null) {   // a GBA, PS1 or N64 game: its buttons and where they come from (XBA-158 / 168 / 174)
                hotkeyRows(cm.console);   // XBA-190: the menu chord and, with save states, the other hotkeys
                if (!cm.isDefault())
                    kvRow(s(R.string.MENU_CTL_REMAPPED),
                          activity.getString(R.string.MENU_CTL_REMAPPED_X, cm.changedCount()));
                for (int t = 0; t < cm.targetCount(); t++)
                    kvRow(ConsoleControls.sourcesLabel(activity, cm, t), s(ConsoleControls.targetLabel(cm.console, t)));
                for (int i = 0; i < cm.stick.length; i++)
                    kvRow(s(ControlsLabels.stick(cm.stick[i])), s(ConsoleControls.stickLabel(cm.console, i)));
                row(Item.BACK, s(R.string.MENU_BACK));
                break;
            }
            // XBA-131: the player's remapping (the launcher's Controls), first: each changed control, then the usual list.
            String own = GameSettings.raw(activity, titleId(), PadMapping.KEY);   // XBA-188: the title's own first
            PadMapping map = own != null ? PadMapping.parse(own)
                                         : PadMapping.load(RecompConfig.load(GameStore.externalFilesDir(activity)));
            if (!map.isDefault()) {
                kvRow(s(R.string.MENU_CTL_REMAPPED),
                      activity.getString(R.string.MENU_CTL_REMAPPED_X, map.changedCount()));
                for (PadMapping.Control c : PadMapping.Control.values()) {
                    if (map.get(c) != c.def)
                        kvRow(s(ControlsLabels.source(map.get(c))), s(ControlsLabels.control(c)));
                }
            }
            hotkeyRows(Console.XBOX);   // XBA-190 / 240 / 249: the menu chord, fast-forward, with states the others
            for (int[] r : kv)
                kvRow(s(r[0]), s(r[1]));
            row(Item.BACK, s(R.string.MENU_BACK));
            break;
        case CHEATS:
        case CHEATS_DELETE: {
            boolean del = p == Page.CHEATS_DELETE;
            pageV.setText(s(del ? R.string.CHEATS_DELETE : R.string.CHEATS));
            pageV.setVisibility(View.VISIBLE);
            cheatArmed = -1;
            Cheats cheats = Cheats.load(activity.getFilesDir(), titleId());
            kvRow(s(cheats.list.isEmpty() ? R.string.CHEATS_NONE : R.string.CHEATS_LIVE), "");
            for (int i = 0; i < cheats.list.size(); i++)
                cheatRow(cheats.list.get(i), i, del);
            if (!del) {
                row(Item.CHEAT_ADD, s(R.string.CHEATS_ADD));
                if (!cheats.list.isEmpty())
                    row(Item.CHEAT_DELETE, s(R.string.CHEATS_DELETE));
            }
            row(Item.BACK, s(R.string.MENU_BACK));
            break;
        }
        case REPORT:
            reportPage();
            break;
        case BENCH:
            benchPage();
            break;
        case BENCH_RESULT:
            benchResultPage();
            break;
        case DISCS:
            pageV.setText(s(R.string.MENU_DISC));
            pageV.setVisibility(View.VISIBLE);
            for (Ps1Discs.Disc d : discs())
                discRow(d);
            row(Item.BACK, s(R.string.MENU_BACK));
            break;
        case SAVE_SLOTS:
        case LOAD_SLOTS:
            if (band) {
                actions(p);
                break;
            }
            pageV.setText(s(p == Page.SAVE_SLOTS ? R.string.MENU_STATE_SAVE : R.string.MENU_STATE_LOAD));
            pageV.setVisibility(View.VISIBLE);
            if (p == Page.LOAD_SLOTS && host.stateTime(AUTO_SLOT) > 0)   // « Where you left off », when there is one
                slotRow(AUTO_SLOT, false);
            for (int slot = 1; slot <= SLOTS; slot++)
                slotRow(slot, p == Page.SAVE_SLOTS);
            row(Item.BACK, s(R.string.MENU_BACK));
            break;
        }
        scroll.scrollTo(0, 0);
        scrollH.scrollTo(0, 0);
        scrollS.scrollTo(0, 0);
        if (hadFocus || focusItem != null) {
            Widgets.MenuRow target = focusItem != null ? rows.get(focusItem) : null;
            if (target == null) {
                List<Widgets.MenuRow> fs = focusables();
                target = p == Page.CONTROLS ? rows.get(Item.BACK) : fs.isEmpty() ? null : fs.get(0);
            }
            if (hadFocus || p == Page.MAIN)
                focus(target);
        }
    }

    private Widgets.MenuRow row(Item item, String title) {
        Widgets.MenuRow r = new Widgets.MenuRow(activity);
        r.set(title, null);
        r.onPress = () -> feedback.play(UiFeedback.Cue.SELECT, r);
        r.setOnClickListener(v -> onItem(item));
        rows.put(item, r);
        if (list == listH && page == Page.MORE)
            r.setCard(icon(item));
        else if (list == listH)
            r.setAction(icon(item), item == Item.QUIT);
        list.addView(r, rowParams());
        return r;
    }

    // ---- The band (the new interface) --------------------------------------------------------------------------

    /** The band's parts: the title's line, the actions, the saved games under them, MORE's cards, a list. */
    static final int HEAD_H = 76, ACTION_H = 128, SLOT_H = 160, CARD_H = 190, LIST_H = 560, CARD_W = 208, SLOT_W = 330;
    static final int BAND_MAIN = HEAD_H + ACTION_H + SLOT_H;
    private int bandH = BAND_MAIN;

    private static int footPad() {
        return Math.max(0, (112 - Theme.FOOTER_H) / 2);
    }

    private static int stageW(Activity a) {
        return Widgets.Stage.designWidth(a) - 2 * Theme.MARGIN_X;
    }

    /** The band's ground: the game's picture melts into it, no edge. */
    private static final class Ground extends Widgets.SimpleDrawable {
        private final android.graphics.Paint p = new android.graphics.Paint();

        @Override
        protected void onBoundsChange(android.graphics.Rect b) {
            int g = Theme.BG_BOTTOM;
            p.setShader(new android.graphics.LinearGradient(0, b.top, 0, b.top + 110,
                    new int[] { Theme.alpha(g, 0), Theme.alpha(g, 0.72f), Theme.alpha(g, 0.95f) },
                    new float[] { 0, 0.55f, 1 }, android.graphics.Shader.TileMode.CLAMP));
        }

        @Override
        public void draw(android.graphics.Canvas c) {
            c.drawRect(getBounds(), p);
        }
    }

    /**
     * The new interface's main page: one line of actions, and under it the saved games with their pictures. Save and
     * Load (A, or down) go to the places, which stay in sight the whole time; slots: the page whose places are chosen
     * from, null on the main one, where a touched place only opens Load on it.
     */
    private void actions(Page slots) {
        boolean states = statesSupported();
        row(Item.RESUME, s(R.string.MENU_RESUME));
        if (states) {
            row(Item.STATE_SAVE, s(R.string.BAND_SAVE)).setLit(slots == Page.SAVE_SLOTS);
            row(Item.STATE_LOAD, s(R.string.BAND_LOAD)).setLit(slots == Page.LOAD_SLOTS);
        }
        if (states || fastForwardSupported()) {
            row(Item.FAST_FORWARD, s(R.string.BAND_FAST)).cycler = dir -> toggleFastForward();
            updateValues();
        }
        row(Item.PICTURE, s(R.string.BAND_PICTURE));
        row(Item.SOUND, s(R.string.BAND_SOUND));
        row(Item.MORE, s(R.string.BAND_MORE));
        row(Item.QUIT, s(R.string.BAND_QUIT));
        int n = listH.getChildCount(), w = stageW(activity) / Math.max(6, n);
        for (int i = 0; i < n; i++) {
            listH.getChildAt(i).getLayoutParams().width = w;
            ((Widgets.MenuRow)listH.getChildAt(i)).setStacked(w < 200);   // a narrow stage: all the names under their icons
        }
        if (!states)
            return;
        list = listS;
        if (slots != Page.SAVE_SLOTS && host.stateTime(AUTO_SLOT) > 0)
            slotRow(AUTO_SLOT, false);
        for (int slot = 1; slot <= SLOTS; slot++)
            slotRow(slot, slots == Page.SAVE_SLOTS);
        if (slots == null) {
            for (int i = 0; i < listS.getChildCount(); i++) {
                View v = listS.getChildAt(i);
                int at = i;
                v.setFocusable(false);
                v.setOnClickListener(x -> {
                    showPage(Page.LOAD_SLOTS, null);
                    focus(listS.getChildAt(at));
                });
            }
            list = listH;
        }
    }

    private void arrange(Page p) {
        boolean main = p == Page.MAIN || p == Page.SAVE_SLOTS || p == Page.LOAD_SLOTS, cards = main || p == Page.MORE;
        boolean slots = main && statesSupported();
        list = cards ? listH : listV;
        listV.removeAllViews();
        listH.removeAllViews();
        listS.removeAllViews();
        scroll.setVisibility(cards ? View.GONE : View.VISIBLE);
        scrollH.setVisibility(cards ? View.VISIBLE : View.GONE);
        scrollS.setVisibility(slots ? View.VISIBLE : View.GONE);
        sessionV.setVisibility(main ? View.VISIBLE : View.GONE);
        bandH = drawer.getPaddingTop() + footPad() + Theme.FOOTER_H + HEAD_H + 2 * Theme.S2
                + (main ? ACTION_H + (slots ? SLOT_H : 0) : cards ? CARD_H : LIST_H);
        drawer.getLayoutParams().height = bandH;
        drawer.requestLayout();
    }

    private LinearLayout.LayoutParams rowParams() {
        if (list == listV)
            return new LinearLayout.LayoutParams(-1, band ? Theme.ROW_H : ROW_H);
        int slots = SLOTS + (page != Page.SAVE_SLOTS && host.stateTime(AUTO_SLOT) > 0 ? 1 : 0);
        LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(
                list == listS ? Math.max(SLOT_W, (stageW(activity) - (slots - 1) * Theme.S2) / slots) : CARD_W, -1);
        p.rightMargin = list == listS || page == Page.MORE ? Theme.S2 : 0;
        return p;
    }

    private static Widgets.Icon icon(Item i) {
        switch (i) {
        case RESUME:
            return Widgets.Icon.PLAY;
        case STATE_SAVE:
            return Widgets.Icon.SAVE;
        case STATE_LOAD:
            return Widgets.Icon.LOAD;
        case FAST_FORWARD:
            return Widgets.Icon.FAST;
        case PICTURE:
            return Widgets.Icon.PICTURE;
        case SOUND:
            return Widgets.Icon.SOUND;
        case MORE:
            return Widgets.Icon.MORE;
        case CHEATS:
            return Widgets.Icon.KEY;
        case SETTINGS:
            return Widgets.Icon.SLIDERS;
        case CONTROLS:
            return Widgets.Icon.PAD;
        case SCREENSHOT:
            return Widgets.Icon.CAMERA;
        case DISC:
            return Widgets.Icon.DISC;
        case REPORT:
            return Widgets.Icon.SHARE;
        case BENCH:
            return Widgets.Icon.BARS;
        case LAUNCHER:
            return Widgets.Icon.HOME;
        case QUIT:
            return Widgets.Icon.POWER;
        default:
            return Widgets.Icon.BACK;
        }
    }

    /** XBA-166: the discs, read once (the folder is listed the first time the menu opens). */
    private List<Ps1Discs.Disc> discs() {
        if (discList == null) {
            List<Ps1Discs.Disc> d;
            try {
                d = host.discs();
            } catch (RuntimeException e) {
                Log.w(LauncherActivity.TAG, "shell: menu: the discs cannot be listed", e);
                d = null;
            }
            discList = d != null ? d : new ArrayList<>();
            if (discList.size() >= 2)
                Log.i(LauncherActivity.TAG, "shell: menu: " + discList.size() + " discs: " + discList);
        }
        return discList;
    }

    /** A disc of the Change disc page: its file name, « In the drive » under the one playing. */
    private void discRow(Ps1Discs.Disc d) {
        Widgets.MenuRow r = new Widgets.MenuRow(activity);
        r.set(d.name, null);
        if (d.current)
            r.setSubtitle(s(R.string.MENU_DISC_PLAYING));
        r.onPress = () -> feedback.play(UiFeedback.Cue.SELECT, r);
        r.setOnClickListener(v -> chooseDisc(d));
        list.addView(r, rowParams());
    }

    private void chooseDisc(Ps1Discs.Disc d) {
        if (d.current) {
            close();
            return;
        }
        Log.i(LauncherActivity.TAG, "shell: menu: change disc to " + d.name + " (" + d.spec + ")");
        if (!host.changeDisc(d)) {
            Log.w(LauncherActivity.TAG, "shell: menu: change disc failed: " + d.spec);
            flash(s(R.string.MENU_DISC_FAILED), false);
            return;
        }
        List<Ps1Discs.Disc> now = new ArrayList<>();
        for (Ps1Discs.Disc x : discList)
            now.add(new Ps1Discs.Disc(x.name, x.spec, x.number, x == d));
        discList = now;
        GameCrumbs.disc(activity, d.number);
        close();
        flash(activity.getString(R.string.MENU_DISC_DONE, d.number), true);
    }

    // ---- Cheats (XBA-197) ----------------------------------------------------------------------------------------

    /**
     * A game runs whose cheat codes can be changed while it plays: every console (GBA, PS1, N64, GameCube: XBA-264,
     * Action Replay / Gecko codes; an Xbox title's codes too, XBA-241).
     */
    private boolean cheatsSupported() {
        return titleId() != null;   // every console; an Xbox title's codes too (XBA-241)
    }

    /**
     * One cheat of the Cheats page (On / Off: A or left / right, written at once, the runtime reads the file again by
     * itself), or of Delete a code (A arms, A again within {@link #QUIT_ARM_MS} deletes).
     */
    private void cheatRow(Cheats.Cheat c, int index, boolean delete) {
        Widgets.MenuRow r = new Widgets.MenuRow(activity);
        r.set(c.name, null);
        r.setSubtitle(c.lines.isEmpty() ? null : c.lines.get(0) + (c.lines.size() > 1 ? " …" : ""));
        r.onPress = () -> feedback.play(UiFeedback.Cue.SELECT, r);
        if (delete) {
            r.setOnClickListener(v -> {
                if (cheatArmed != index || clock.getAsLong() - cheatArmedAt > QUIT_ARM_MS) {
                    cheatArmed = index;
                    cheatArmedAt = clock.getAsLong();
                    r.setValue(s(R.string.CHEATS_DELETE_ARM));
                    r.invalidate();
                    return;
                }
                Cheats cheats = Cheats.load(activity.getFilesDir(), titleId());
                cheats.remove(index);
                boolean ok = cheats.save();
                Log.i(LauncherActivity.TAG, "shell: menu: cheat \"" + c.name + "\" deleted for " + titleId()
                                            + (ok ? "" : " (not saved)"));
                showPage(cheats.list.isEmpty() ? Page.CHEATS : Page.CHEATS_DELETE, null);
                flash(ok ? activity.getString(R.string.CHEATS_DELETED, c.name) : s(R.string.CHEATS_SAVE_FAILED), ok);
            });
        } else {
            r.setChoices(new String[] { s(R.string.MENU_ON), s(R.string.MENU_OFF) });
            r.setValue(s(c.enabled ? R.string.MENU_ON : R.string.MENU_OFF));
            Runnable toggle = () -> {
                Cheats cheats = Cheats.load(activity.getFilesDir(), titleId());
                cheats.toggle(index);
                boolean ok = cheats.save();
                boolean on = index < cheats.list.size() && cheats.list.get(index).enabled;
                GameCrumbs.cheat(activity, on);
                r.setValue(s(on ? R.string.MENU_ON : R.string.MENU_OFF));
                r.invalidate();
                Log.i(LauncherActivity.TAG, "shell: menu: cheat \"" + c.name + "\" " + (on ? "on" : "off") + " for "
                                            + titleId() + (ok ? "" : " (not saved)"));
                if (!ok)
                    flash(s(R.string.CHEATS_SAVE_FAILED), false);
            };
            r.cycler = dir -> {
                toggle.run();
                feedback.play(UiFeedback.Cue.MOVE, r);
            };
            r.setOnClickListener(v -> toggle.run());
        }
        list.addView(r, rowParams());
    }

    // ---- Report a problem (XBA-339) ------------------------------------------------------------------------------

    private android.graphics.Bitmap reportPreviewBitmap;

    /** A setting choice's value for its breadcrumb (GameCrumbs.value keeps it only when it is a known word). */
    static String firstValue(RecompConfig.Choice c) {
        for (String v : c.values)
            if (v != null)
                return v;
        return null;
    }

    /** The page opens empty: the line to write, the screenshot unticked; the log is gathered meanwhile. */
    private void openReport() {
        int gen = ++reportGen;
        reportText = "";
        reportShotOn = false;
        reportShot = null;
        reportPreviewBitmap = null;
        reportDraft = null;
        showPage(Page.REPORT, Item.REPORT_TEXT);
        String key = titleId(), title = key == null ? null : gameTitle();
        Log.i(LauncherActivity.TAG, "shell: menu: report a problem");
        reportWork.execute(() -> {
            java.io.File log;
            try {
                log = host.reportLog();
            } catch (RuntimeException e) {
                log = null;
            }
            CrashReport r = ProblemReport.build(activity, ProblemReport.FROM_GAME, key, title, "", log,
                                                LogProvider.gameLogFile(activity).getName(), null);
            handler.post(() -> {
                if (gen != reportGen)
                    return;
                reportDraft = r;
                updateReport();
            });
        });
    }

    /** The Report page: what it sends, the line, Add a screenshot (its preview under it), the summary, Send. */
    private void reportPage() {
        pageV.setText(s(R.string.REPORT_PROBLEM));
        pageV.setVisibility(View.VISIBLE);
        TextView explain = Theme.text(activity, Theme.T_SMALL, Theme.REGULAR, Theme.TEXT_DIM,
                                      s(R.string.REPORT_PROBLEM_EXPLAIN));
        explain.setMaxLines(6);
        explain.setEllipsize(android.text.TextUtils.TruncateAt.END);
        explain.setLineSpacing(0, 1.15f);
        explain.setPadding(Theme.ROW_INSET, 0, Theme.ROW_INSET, Theme.S2);
        list.addView(explain, new LinearLayout.LayoutParams(-1, -2));
        row(Item.REPORT_TEXT, s(R.string.REPORT_PROBLEM_TEXT));
        Widgets.MenuRow shot = row(Item.REPORT_SHOT, s(R.string.REPORT_PROBLEM_SHOT));
        shot.setChoices(new String[] { s(R.string.MENU_ON), s(R.string.MENU_OFF) });
        shot.cycler = dir -> setReportShot(!reportShotOn);
        reportPreview = new android.widget.ImageView(activity);
        reportPreview.setAdjustViewBounds(true);
        reportPreview.setScaleType(android.widget.ImageView.ScaleType.FIT_START);
        reportPreview.setMaxHeight(220);
        reportPreview.setPadding(Theme.ROW_INSET, Theme.S1, Theme.ROW_INSET, Theme.S1);
        list.addView(reportPreview, new LinearLayout.LayoutParams(-1, -2));
        reportSummary = Theme.text(activity, Theme.T_SMALL, Theme.REGULAR, Theme.TEXT, "");
        reportSummary.setMaxLines(5);
        reportSummary.setEllipsize(android.text.TextUtils.TruncateAt.END);
        reportSummary.setLineSpacing(0, 1.15f);
        reportSummary.setPadding(Theme.ROW_INSET, Theme.S2, Theme.ROW_INSET, Theme.S2);
        list.addView(reportSummary, new LinearLayout.LayoutParams(-1, -2));
        row(Item.REPORT_SEND, s(R.string.REPORT_SEND));
        row(Item.BACK, s(R.string.MENU_BACK));
        updateReport();
    }

    private void updateReport() {
        if (page != Page.REPORT)
            return;
        Widgets.MenuRow r = rows.get(Item.REPORT_TEXT);
        if (r != null)
            r.setSubtitle(reportText.isEmpty() ? s(R.string.REPORT_PROBLEM_TEXT_NONE) : reportText);
        r = rows.get(Item.REPORT_SHOT);
        if (r != null) {
            r.setValue(s(reportShotOn ? R.string.MENU_ON : R.string.MENU_OFF));
            r.setSubtitle(s(!reportShotOn ? R.string.REPORT_PROBLEM_SHOT_SUB
                            : reportShot == null ? R.string.REPORT_PROBLEM_SHOT_TAKING : R.string.REPORT_PROBLEM_SHOT_SUB));
        }
        boolean shown = reportShotOn && reportPreviewBitmap != null;
        if (reportPreview != null) {
            reportPreview.setImageBitmap(shown ? reportPreviewBitmap : null);
            reportPreview.setVisibility(shown ? View.VISIBLE : View.GONE);
        }
        if (reportDraft != null) {
            reportDraft.feedback = reportText;
            ProblemReport.setShot(reportDraft, reportShotOn ? reportShot : null);
        }
        if (reportSummary != null)
            reportSummary.setText(reportDraft == null ? s(R.string.REPORT_PROBLEM_PREPARING) : reportDraft.summary());
        r = rows.get(Item.REPORT_SEND);
        if (r != null) {
            r.setDim(!reportReady());
            r.invalidate();
        }
    }

    /** Send applies: a line, the log gathered, and the picture taken when it is ticked. */
    private boolean reportReady() {
        return !reportText.isEmpty() && reportDraft != null && (!reportShotOn || reportShot != null);
    }

    private void askReportText() {
        int gen = reportGen;
        host.askReportText(reportText, text -> {
            if (gen != reportGen)
                return;
            reportText = ProblemReport.clean(text);
            updateReport();
            if (open && page == Page.REPORT && !reportText.isEmpty())
                focus(rows.get(Item.REPORT_SHOT));
        });
    }

    /** Ticked: the frame is taken now (off the UI thread), and the exact picture that would be sent is shown. */
    void setReportShot(boolean on) {
        reportShotOn = on;
        reportShot = null;
        reportPreviewBitmap = null;
        updateReport();
        if (!on)
            return;
        int gen = reportGen;
        reportWork.execute(() -> {
            byte[] jpeg;
            try {
                jpeg = ProblemReport.jpegFromFile(host.captureFrame());
            } catch (RuntimeException e) {
                jpeg = null;
            }
            byte[] j = jpeg;
            android.graphics.Bitmap pv = ProblemReport.preview(j);
            handler.post(() -> {
                if (gen != reportGen || !reportShotOn)
                    return;
                if (j == null || pv == null) {
                    reportShotOn = false;
                    updateReport();
                    flash(s(R.string.REPORT_PROBLEM_SHOT_NONE), false);
                    return;
                }
                reportShot = j;
                reportPreviewBitmap = pv;
                updateReport();
            });
        });
    }

    private void sendReport() {
        if (reportText.isEmpty()) {
            flash(s(R.string.REPORT_PROBLEM_NO_TEXT), false);
            askReportText();
            return;
        }
        if (!reportReady()) {
            feedback.play(UiFeedback.Cue.ERROR, rows.get(Item.REPORT_SEND));
            return;
        }
        CrashReport r = reportDraft;
        r.feedback = reportText;
        ProblemReport.setShot(r, reportShotOn ? reportShot : null);
        reportGen++;
        reportDraft = null;
        reportText = "";
        reportShotOn = false;
        reportShot = null;
        reportPreviewBitmap = null;
        Log.i(LauncherActivity.TAG, "shell: menu: report a problem: sending" + (r.image != null ? " with a screenshot" : ""));
        home(Item.REPORT);
        flash(s(R.string.REPORT_SENDING), true);
        reportWork.execute(() -> {
            boolean ok = r.send(activity);
            handler.post(() -> flash(s(ok ? R.string.REPORT_SENT : R.string.REPORT_NOT_SENT), ok));
        });
    }

    /** The report waiting to be sent on the Report page (tests). */
    CrashReport reportDraftForTest() {
        return reportDraft;
    }

    // ---- Benchmark (game performance) ----------------------------------------------------------------------------

    private boolean benchRunning;
    private int benchGen;
    private String benchState;
    private GamePerf.Summary benchResult;
    private long benchStartedAt;

    /**
     * Compare: the same state played once per pass, each with one of the game's optimisations off or all on (« none »),
     * there and back (GamePerf.comparePlan), so every setting is measured twice and a device that warms up weighs on
     * both alike. Null: no comparison.
     */
    private List<String> cmpPlan;
    private final List<GamePerf.Summary> cmpDone = new ArrayList<>();
    private String cmpId;
    private int cmpSlot, cmpTries;
    private long cmpSavedAt;
    private boolean benchSettling;   // the seconds after the load, before the window counts
    static final int CMP_LOAD_TRIES = 10;

    /** The newest save state: its slot (the automatic one included), or -1 without one. */
    private int newestSlot() {
        if (!statesSupported())
            return -1;
        int best = -1;
        long when = 0;
        for (int slot = AUTO_SLOT; slot <= SLOTS; slot++) {
            long t = host.stateTime(slot);
            if (t > when) {
                when = t;
                best = slot;
            }
        }
        return best;
    }

    /** What it does, where it starts from (the newest state, or the boot), Start. */
    private void benchPage() {
        pageV.setText(s(R.string.BENCH));
        pageV.setVisibility(View.VISIBLE);
        TextView explain = Theme.text(activity, Theme.T_SMALL, Theme.REGULAR, Theme.TEXT_DIM, s(R.string.BENCH_EXPLAIN));
        explain.setMaxLines(4);
        explain.setLineSpacing(0, 1.15f);
        explain.setPadding(Theme.ROW_INSET, 0, Theme.ROW_INSET, Theme.S2);
        list.addView(explain, new LinearLayout.LayoutParams(-1, -2));
        if (benchRunning) {
            row(Item.BENCH_STOP, s(R.string.BENCH_STOP));
            row(Item.BACK, s(R.string.MENU_BACK));
            return;
        }
        Widgets.MenuRow start = row(Item.BENCH_START, s(R.string.BENCH_START));
        int slot = newestSlot();
        start.setSubtitle(slot >= 0 ? activity.getString(R.string.BENCH_FROM_STATE,
                                                         slotTime(activity, host.stateTime(slot), System.currentTimeMillis()))
                                    : s(R.string.BENCH_FROM_BOOT));
        int passes = GamePerf.comparePlan(host.optNames()).size();
        if (passes > 0)
            row(Item.BENCH_COMPARE, s(R.string.BENCH_COMPARE)).setSubtitle(
                slot >= 0 ? activity.getString(R.string.BENCH_COMPARE_SUB, passes, compareMinutes(passes))
                          : s(R.string.BENCH_COMPARE_NO_STATE));
        row(Item.BACK, s(R.string.MENU_BACK));
    }

    /** Start: the newest state is loaded (none: the game restarts and its boot is measured), fast-forward off. */
    private void startBench() {
        cmpPlan = null;   // a comparison's result left unsent
        cmpDone.clear();
        int slot = newestSlot();
        if (slot < 0) {
            Log.i(LauncherActivity.TAG, "shell: menu: benchmark from boot (no save state): restarting");
            GamePerf.setBenchPending(activity);
            GameStore.requestFreshStart(activity);   // a boot, not the automatic slot the stop saves
            host.restartGame();
            return;
        }
        String key = titleId();
        String hash = GamePerf.stateHash(key, slot, host.stateTime(slot), host.stateThumb(slot));
        int code = host.loadState(slot);
        Log.i(LauncherActivity.TAG, "shell: menu: benchmark from slot " + slot + ": " + code);
        GameCrumbs.state(activity, false, slot, code, "menu");
        if (code != STATE_OK) {
            close();
            flash(stateError(code, slot, false), false);
            return;
        }
        close();
        beginBench(hash);
    }

    /** About how long the passes take, in minutes, rounded up. */
    static int compareMinutes(int passes) {
        return (int)Math.ceil(passes * (GamePerf.BENCH_SECONDS + GamePerf.SETTLE_SECONDS + 3) / 60);
    }

    private void startCompare() {
        int slot = newestSlot();
        List<String> plan = GamePerf.comparePlan(host.optNames());
        if (slot < 0 || plan.isEmpty()) {
            flash(s(R.string.BENCH_COMPARE_NO_STATE), false);
            return;
        }
        cmpPlan = plan;
        cmpDone.clear();
        cmpId = Long.toHexString(0x100000000L | new java.util.Random().nextInt() & 0xffffffffL).substring(1);
        cmpSlot = slot;
        cmpSavedAt = host.stateTime(slot);
        cmpTries = 0;
        benchResult = null;
        benchRunning = true;
        int gen = ++benchGen;
        close();
        comparePass(gen);
    }

    /** The next pass: its optimisation off, the state loaded (the game held), then the settling seconds. */
    private void comparePass(int gen) {
        if (gen != benchGen || cmpPlan == null)
            return;
        if (open || !started) {   // the player looks at the menu, or is away: the pass waits
            handler.postDelayed(() -> comparePass(gen), 1000);
            return;
        }
        int pass = cmpDone.size();
        if (host.stateTime(cmpSlot) != cmpSavedAt || !host.optOff(cmpPlan.get(pass))) {
            endCompare(s(R.string.BENCH_COMPARE_STOPPED));   // the state was saved over: not the same scene any more
            return;
        }
        host.hold(true);
        int code = host.loadState(cmpSlot);
        host.hold(false);
        if (code == STATE_REFUSED && ++cmpTries < CMP_LOAD_TRIES) {   // a moment the game cannot be loaded at
            handler.postDelayed(() -> comparePass(gen), 1000);
            return;
        }
        Log.i(LauncherActivity.TAG, "shell: menu: compare pass " + (pass + 1) + "/" + cmpPlan.size() + " off="
                                    + cmpPlan.get(pass) + " slot " + cmpSlot + ": " + code);
        GameCrumbs.state(activity, false, cmpSlot, code, "compare");
        if (code != STATE_OK) {
            endCompare(stateError(code, cmpSlot, false));
            return;
        }
        cmpTries = 0;
        beginBench(GamePerf.stateHash(titleId(), cmpSlot, cmpSavedAt, host.stateThumb(cmpSlot)));
        benchSettling = true;
        flash(activity.getString(R.string.BENCH_COMPARE_PASS, pass + 1, cmpPlan.size()), true);
    }

    /** The comparison ends without a result (why: shown). */
    private void endCompare(String why) {
        stopBench();
        flash(why, false);
    }

    /** What runs stops: nothing kept, every optimisation on again. */
    private void stopBench() {
        benchGen++;
        benchRunning = false;
        benchSettling = false;
        if (cmpPlan != null)
            host.optOff("none");
        cmpPlan = null;
        cmpDone.clear();
        GamePerf.benchFile(activity).delete();
    }

    /** The Benchmark's window starts now; a tick each second asks the game for its figures until 60 s are played. */
    void beginBench(String state) {
        try {
            host.setFastForward(false);
        } catch (RuntimeException e) {
            // a game without fast-forward
        }
        java.io.File f = GamePerf.benchFile(activity);
        f.delete();
        benchRunning = true;
        benchSettling = false;
        benchState = state;
        benchResult = null;
        benchStartedAt = clock.getAsLong();
        int gen = ++benchGen;
        host.benchMark();
        flash(s(R.string.BENCH_RUNNING), true);
        handler.postDelayed(() -> benchTick(gen), 1000);
    }

    /** At most this long on the wall clock (a game held in the menu or the background counts no time). */
    static final long BENCH_GIVE_UP_MS = 15 * 60_000L;

    private void benchTick(int gen) {
        if (gen != benchGen || !benchRunning)
            return;
        java.io.File f = GamePerf.benchFile(activity);
        GamePerf.Summary sum = GamePerf.read(f);
        if (benchSettling && sum != null && sum.bench && sum.seconds >= GamePerf.SETTLE_SECONDS) {
            if (cmpPlan != null && GamePerf.dropUnplayed(cmpPlan, cmpDone.size(), sum)) {
                nextPass();
                return;
            }
            benchSettling = false;   // the pass's window starts here
            f.delete();
            host.benchMark();
            handler.postDelayed(() -> benchTick(gen), 1000);
            return;
        }
        if (!benchSettling && sum != null && sum.bench && sum.seconds >= GamePerf.BENCH_SECONDS) {
            benchDone(sum);
            return;
        }
        if (clock.getAsLong() - benchStartedAt > BENCH_GIVE_UP_MS) {
            if (cmpPlan != null) {
                endCompare(s(R.string.BENCH_NO_FIGURES));
                return;
            }
            benchRunning = false;
            flash(s(R.string.BENCH_NO_FIGURES), false);
            return;
        }
        host.benchTake(f);
        handler.postDelayed(() -> benchTick(gen), 1000);
    }

    /** 60 s played: the result, in the menu, with Send. */
    void benchDone(GamePerf.Summary sum) {
        GamePerf.benchFile(activity).delete();
        GamePerf.heat(sum, PanelView.batteryTemp(activity), PanelView.thermal(activity));
        if (cmpPlan != null) {
            passDone(sum);
            return;
        }
        benchRunning = false;
        if (sum.guestFps <= 0 && sum.shownFps <= 0) {
            flash(s(R.string.BENCH_NO_FIGURES), false);
            return;
        }
        benchResult = sum;
        Log.i(LauncherActivity.TAG, "shell: menu: benchmark: " + GamePerf.resultLine(sum));
        if (!open)
            open("benchmark");
        showPage(Page.BENCH_RESULT, Item.BENCH_SEND);
    }

    private void passDone(GamePerf.Summary sum) {
        if (sum.guestFps <= 0) {
            endCompare(s(R.string.BENCH_NO_FIGURES));
            return;
        }
        if (GamePerf.dropUnplayed(cmpPlan, cmpDone.size(), sum)) {
            nextPass();
            return;
        }
        cmpDone.add(sum);
        GamePerf.comparison(sum, cmpId, cmpDone.size());
        Log.i(LauncherActivity.TAG, "shell: menu: compare pass " + cmpDone.size() + ": " + GamePerf.resultLine(sum));
        nextPass();
    }

    /** The next pass, or the result after the last. */
    private void nextPass() {
        if (cmpDone.size() < cmpPlan.size()) {
            comparePass(benchGen);
            return;
        }
        benchRunning = false;
        host.optOff("none");
        if (!open)
            open("benchmark");
        showPage(Page.BENCH_RESULT, Item.BENCH_SEND);
    }

    private void benchResultPage() {
        pageV.setText(s(R.string.BENCH));
        pageV.setVisibility(View.VISIBLE);
        TextView result = Theme.text(activity, Theme.T_BODY, Theme.MEDIUM, Theme.TEXT,
                                     cmpPlan != null ? GamePerf.compareText(cmpPlan, cmpDone, s(R.string.BENCH_ALL_ON),
                                                                            s(R.string.BENCH_WITHOUT), s(R.string.BENCH_WITH))
                                     : benchResult == null ? "" : GamePerf.resultLine(benchResult));
        result.setPadding(Theme.ROW_INSET, Theme.S1, Theme.ROW_INSET, Theme.S2);
        list.addView(result, new LinearLayout.LayoutParams(-1, -2));
        TextView explain = Theme.text(activity, Theme.T_SMALL, Theme.REGULAR, Theme.TEXT_DIM,
                                      s(R.string.BENCH_SEND_EXPLAIN));
        explain.setMaxLines(4);
        explain.setLineSpacing(0, 1.15f);
        explain.setPadding(Theme.ROW_INSET, 0, Theme.ROW_INSET, Theme.S2);
        list.addView(explain, new LinearLayout.LayoutParams(-1, -2));
        if (benchResult != null || cmpPlan != null)
            row(Item.BENCH_SEND, s(R.string.BENCH_SEND));
        row(Item.BACK, s(R.string.MENU_BACK));
    }

    /** Send (the consent): one post, never queued, whatever « Send reports automatically » says. */
    private void sendBench() {
        List<GamePerf.Summary> sums = cmpPlan != null ? new ArrayList<>(cmpDone)
                                      : benchResult != null ? List.of(benchResult) : List.of();
        if (sums.isEmpty())
            return;
        benchResult = null;
        cmpPlan = null;
        cmpDone.clear();
        String key = titleId(), state = benchState;
        home(Item.BENCH);
        flash(s(R.string.REPORT_SENDING), true);
        reportWork.execute(() -> {
            boolean ok = true;
            try {
                for (GamePerf.Summary sum : sums)
                    ok &= CrashReport.sendOnce(activity, GamePerf.benchEnvelope(activity, sum, key, state,
                                                                                System.currentTimeMillis()));
            } catch (RuntimeException e) {
                ok = false;
            }
            boolean sent = ok;
            Log.i(LauncherActivity.TAG, "shell: menu: benchmark result " + (sent ? "sent" : "not sent"));
            handler.post(() -> flash(s(sent ? R.string.REPORT_SENT : R.string.BENCH_NOT_SENT), sent));
        });
    }

    /** Tests: the Benchmark is measuring. */
    boolean benchRunningForTest() {
        return benchRunning;
    }

    // ---- Save states and fast-forward (XBA-182) ----------------------------------------------------------------

    private boolean statesSupported() {
        try {
            return host.statesSupported();
        } catch (RuntimeException e) {
            Log.w(LauncherActivity.TAG, "shell: menu: save states unknown", e);
            return false;
        }
    }

    private boolean fastForwardSupported() {
        try {
            return host.fastForwardSupported();
        } catch (RuntimeException e) {
            Log.w(LauncherActivity.TAG, "shell: menu: fast-forward unknown", e);
            return false;
        }
    }

    /**
     * A slot of the Save state or Load state page: « Slot N », the time it was saved or « Empty » under it, its
     * thumbnail at the right. Read each time the page shows, so a fresh save is there the next time.
     */
    private void slotRow(int slot, boolean save) {
        long when = host.stateTime(slot);
        Widgets.MenuRow r = new Widgets.MenuRow(activity);
        r.set(slot == AUTO_SLOT ? s(band ? R.string.PAGE_SAVE_AUTO : R.string.MENU_STATE_AUTO) : activity.getString(band ? R.string.PAGE_SAVE_N : R.string.MENU_STATE_SLOT, slot),
              null);
        r.setSubtitle(when > 0 ? slotTime(activity, when, System.currentTimeMillis()) : s(R.string.MENU_STATE_EMPTY));
        if (when > 0)
            r.setThumb(thumbBitmap(host.stateThumb(slot)));
        else if (!save)
            r.setDim(true);   // nothing to load
        r.onPress = () -> feedback.play(UiFeedback.Cue.SELECT, r);
        r.setOnClickListener(v -> {
            if (save)
                saveSlot(slot);
            else
                loadSlot(slot, when > 0, r);
        });
        if (list == listS)
            r.setSlot();
        list.addView(r, rowParams());
    }

    /** The second screen's Save and Load: as the menu's slots, with their message on the main screen. */
    void panelSlot(int slot, boolean save) {
        if (save)
            saveSlot(slot);
        else
            loadSlot(slot, true, null);
    }

    void panelFastForward() {
        toggleFastForward();
    }

    boolean statesOffered() {
        return statesSupported();
    }

    /** As the menu's row: with save states, or for a title that fast-forwards without them. */
    boolean fastForwardOffered() {
        return statesSupported() || fastForwardSupported();
    }

    /** The volume the sound comes back to. */
    int volumeBeforeMute() {
        return volumeBeforeMute > 0 ? volumeBeforeMute : 100;
    }

    private void saveSlot(int slot) {
        int code = host.saveState(slot);
        Log.i(LauncherActivity.TAG, "shell: menu: save state slot " + slot + ": " + code);
        GameCrumbs.state(activity, true, slot, code, "menu");
        close();
        if (code == STATE_OK)
            flash(activity.getString(R.string.MENU_STATE_SAVED, slot), true);
        else
            flash(stateError(code, slot, true), false);
    }

    private void loadSlot(int slot, boolean filled, Widgets.MenuRow r) {
        if (!filled) {
            feedback.play(UiFeedback.Cue.ERROR, r);
            flash(activity.getString(R.string.MENU_STATE_EMPTY_SLOT, slot), false);
            return;
        }
        int code = host.loadState(slot);
        Log.i(LauncherActivity.TAG, "shell: menu: load state slot " + slot + ": " + code);
        GameCrumbs.state(activity, false, slot, code, "menu");
        close();
        if (code == STATE_OK)
            flash(slot == AUTO_SLOT ? s(R.string.MENU_STATE_RESUMED)
                                    : activity.getString(R.string.MENU_STATE_LOADED, slot), true);
        else
            flash(stateError(code, slot, false), false);
    }

    // ---- Quick save / load and resuming ------------------------------------------------------------------------

    /** « Resume where I left off » applies: a game whose states survive the run, and the setting on. */
    private boolean autoResumes() {
        return GameStore.autoResume(activity) && resumeSupported();
    }

    private boolean xboxTitle() {
        try {
            return host.xboxTitle();
        } catch (RuntimeException e) {
            return false;
        }
    }

    private boolean resumeSupported() {
        try {
            return host.resumeSupported();
        } catch (RuntimeException e) {
            return false;
        }
    }

    /**
     * XBA-258: why this game does not resume where the player left off: an Xbox title prepared before its code had
     * resume entries (a Prepare again gives them), else a game whose states cannot be kept.
     */
    String resumeWhyNot() {
        boolean prepare;
        try {
            prepare = host.resumeNeedsPrepare();
        } catch (RuntimeException e) {
            prepare = false;
        }
        return s(prepare ? R.string.MENU_RESUME_WHY_PREPARE : R.string.MENU_RESUME_WHY_GAME);
    }

    /** Saves the automatic slot when resuming applies (leaving the game: quit, background, back to launcher). */
    /** Where onStop's automatic save runs: one thread, in order (tests run it in place). */
    Executor saver = SAVER;
    private static final Executor SAVER = Executors.newSingleThreadExecutor(r -> {
        Thread th = new Thread(r, "auto-save");
        th.setDaemon(true);
        return th;
    });

    void autoSave(String why) {
        // XBA-265: an Xbox title asks its runtime even when it cannot resume: the runtime writes why beside the slot
        // (save/xbox-<TID>/auto.why, no capture then), which the title's Home shows.
        if (!autoResumes() && !(GameStore.autoResume(activity) && xboxTitle()))
            return;
        long t0 = SystemClock.elapsedRealtime();
        int code = host.saveState(AUTO_SLOT);
        GameCrumbs.state(activity, true, AUTO_SLOT, code, "auto");
        Log.i(LauncherActivity.TAG, "shell: menu: automatic slot (" + why + "): " + code + " in "
              + (SystemClock.elapsedRealtime() - t0) + " ms");
    }

    void setAutoResume(boolean on) {
        GameStore.setAutoResume(activity, on);
        Log.i(LauncherActivity.TAG, "shell: menu: resume where I left off " + (on ? "on" : "off"));
        updateValues();
    }

    /** A message for each new quick save / load (the pad chords) or resume (the start), from the native side. */
    void pollStateEvent() {
        int[] ev;
        try {
            ev = host.stateEvent();
        } catch (RuntimeException e) {
            return;
        }
        if (ev == null || ev.length < 4 || ev[0] == stateSeq)
            return;
        stateSeq = ev[0];
        int kind = ev[1], slot = ev[2], code = ev[3];
        Log.i(LauncherActivity.TAG, "shell: state event " + kind + " slot " + slot + ": " + code);
        if (kind == EV_SAVED || kind == EV_LOADED || kind == EV_RESUMED)   // XBA-340
            GameCrumbs.state(activity, kind == EV_SAVED, kind == EV_RESUMED ? AUTO_SLOT : slot, code,
                             kind == EV_RESUMED ? "resume" : "hotkey");
        if (kind == EV_SLOT)   // XBA-190: the slot_next / slot_prev hotkeys
            flash(activity.getString(R.string.HK_SLOT_EVENT, slot), true);
        else if (kind == EV_RESUMED)
            flash(s(code == STATE_OK ? R.string.MENU_STATE_RESUMED : R.string.MENU_STATE_RESUME_FAILED),
                  code == STATE_OK);
        else if (code == STATE_OK)
            flash(activity.getString(kind == EV_SAVED ? R.string.MENU_STATE_SAVED : R.string.MENU_STATE_LOADED, slot),
                  true);
        else
            flash(stateError(code, slot, kind == EV_SAVED), false);
    }

    /** The message for a native code that is not STATE_OK. */
    private String stateError(int code, int slot, boolean save) {
        switch (code) {
        case STATE_EMPTY:
            return activity.getString(R.string.MENU_STATE_EMPTY_SLOT, slot);
        case STATE_OTHER_GAME:
            return activity.getString(R.string.MENU_STATE_ERR_OTHER_GAME, slot);
        case STATE_OTHER_VERSION:
            return activity.getString(R.string.MENU_STATE_ERR_VERSION, slot);
        case STATE_IO:
            return activity.getString(save ? R.string.MENU_STATE_ERR_WRITE : R.string.MENU_STATE_ERR_READ, slot);
        case STATE_DAMAGED:
            return activity.getString(R.string.MENU_STATE_ERR_DAMAGED, slot);
        case STATE_NO_GAME:
            return s(R.string.MENU_STATE_ERR_NO_GAME);
        case STATE_REFUSED:   // XBA-249: an Xbox title not at a point the state loads at (or a capture not possible now)
            return s(save ? R.string.MENU_STATE_ERR_NOT_NOW : R.string.MENU_STATE_ERR_REFUSED);
        default:
            return activity.getString(save ? R.string.MENU_STATE_SAVE_FAILED : R.string.MENU_STATE_LOAD_FAILED, slot);
        }
    }

    /** A slot's save time: the time alone today (« 14:32 »), else the date and the time, in the device's format. */
    static String slotTime(android.content.Context c, long when, long now) {
        java.util.Calendar a = java.util.Calendar.getInstance(), b = java.util.Calendar.getInstance();
        a.setTimeInMillis(when);
        b.setTimeInMillis(now);
        java.util.Date d = new java.util.Date(when);
        String time = android.text.format.DateFormat.getTimeFormat(c).format(d);
        if (a.get(java.util.Calendar.YEAR) == b.get(java.util.Calendar.YEAR)
            && a.get(java.util.Calendar.DAY_OF_YEAR) == b.get(java.util.Calendar.DAY_OF_YEAR))
            return time;
        return android.text.format.DateFormat.getMediumDateFormat(c).format(d) + " " + time;
    }

    /** The native thumbnail { w, h, ARGB pixels... } as a bitmap; null when there is none or it does not add up. */
    static android.graphics.Bitmap thumbBitmap(int[] t) {
        if (t == null || t.length < 2)
            return null;
        int w = t[0], h = t[1];
        if (w <= 0 || h <= 0 || w > THUMB_MAX_W || h > THUMB_MAX_H || t.length < 2 + w * h)
            return null;
        return android.graphics.Bitmap.createBitmap(t, 2, w, w, h, android.graphics.Bitmap.Config.ARGB_8888);
    }

    private void toggleFastForward() {
        boolean on = !host.fastForward();
        host.setFastForward(on);
        Log.i(LauncherActivity.TAG, "shell: menu: fast-forward " + (on ? "on" : "off"));
        GameCrumbs.fastForward(activity, GameCrumbs.onOff(on), "menu");
        updateValues();
    }

    /** A line of the Controls table: the device's control, what the game gets. */
    /**
     * XBA-190: the game's hotkeys (Hotkeys: its own, else every game's), read once. The combo listens to their menu
     * chord from then on.
     */
    Hotkeys hotkeys() {
        if (hotkeys == null) {
            try {
                hotkeys = Hotkeys.effective(activity, GameStore.externalFilesDir(activity), titleId());
            } catch (RuntimeException e) {
                hotkeys = new Hotkeys();
            }
            combo.setChord(hotkeys.get(Hotkeys.Action.MENU));
            Console con = Console.ofKey(titleId());
            chords = new GameCrumbs.Chords(hotkeys, con, rewindOn(con));
        }
        return hotkeys;
    }

    /** XBA-194: rewind runs (RECOMP_REWIND as the game started: « 1 », « 0 », unset = on but for the Xbox 360). */
    private static boolean rewindOn(Console con) {
        String v;
        try {
            v = android.system.Os.getenv(RecompConfig.ENV_REWIND);
        } catch (RuntimeException e) {
            v = null;
        }
        return v == null || v.trim().isEmpty() ? con != Console.X360 : "1".equals(v.trim());
    }

    /** The Controls page's hotkey lines: Back, the menu chord, then each hotkey a game of console c has and uses. */
    private void hotkeyRows(Console c) {
        kvRow(s(R.string.CTL_MENU), s(R.string.CTL_MENU_X));
        Hotkeys h = hotkeys();
        for (Hotkeys.Action a : Hotkeys.actions(c, statesSupported())) {
            Hotkeys.Chord ch = h.get(a);
            if (!ch.isNone())
                kvRow(Hotkeys.chordLabel(activity, ch), s(Hotkeys.label(a)));
        }
    }

    private void kvRow(String key, String value) {
        if (value == null || value.isEmpty()) {   // a note alone (Game settings' first line): whole, two lines at most
            TextView k = Theme.text(activity, Theme.T_SMALL, Theme.REGULAR, Theme.TEXT_DIM, key);
            k.setMaxLines(2);
            k.setEllipsize(android.text.TextUtils.TruncateAt.END);
            k.setLineSpacing(0, 1.15f);
            k.setPadding(Theme.ROW_INSET, Theme.S1, Theme.ROW_INSET, Theme.S2);
            list.addView(k, new LinearLayout.LayoutParams(-1, -2));
            return;
        }
        LinearLayout l = new LinearLayout(activity);
        l.setOrientation(LinearLayout.HORIZONTAL);
        l.setGravity(Gravity.CENTER_VERTICAL);
        l.setPadding(Theme.ROW_INSET, Theme.S1, Theme.ROW_INSET, Theme.S1);
        l.setMinimumHeight(60);
        TextView k = Theme.oneLine(Theme.text(activity, Theme.T_BODY, Theme.MEDIUM, Theme.TEXT, key));
        l.addView(k, new LinearLayout.LayoutParams(0, -2, 1));
        TextView v = Theme.text(activity, Theme.T_SMALL, Theme.REGULAR, Theme.TEXT_DIM, value);
        v.setMaxLines(2);
        v.setEllipsize(android.text.TextUtils.TruncateAt.END);
        v.setLineSpacing(0, 1.15f);
        v.setGravity(Gravity.END);
        l.addView(v, new LinearLayout.LayoutParams(0, -2, 1.6f));
        list.addView(l, new LinearLayout.LayoutParams(-1, -2));
    }

    private void onItem(Item item) {
        switch (item) {
        case RESUME:
            close();
            break;
        case SETTINGS:
            settingsFrom = Item.SETTINGS;
            showPage(Page.SETTINGS, Item.PERF);
            break;
        case SOUND:
            settingsFrom = item;
            showPage(Page.SETTINGS, Item.VOLUME);
            break;
        case PICTURE: {
            settingsFrom = item;
            showPage(Page.SETTINGS, Item.PERF);
            for (Item i : new Item[] { Item.WIDESCREEN, Item.SCALE, Item.UPSCALE, Item.SHADER })
                if (rows.get(i) != null) {
                    focus(rows.get(i));
                    break;
                }
            break;
        }
        case MORE:
            showPage(Page.MORE, null);
            break;
        case CONTROLS:
            showPage(Page.CONTROLS, Item.BACK);
            break;
        case DISC:
            showPage(Page.DISCS, null);
            break;
        case REPORT:
            openReport();
            break;
        case REPORT_TEXT:
            askReportText();
            break;
        case REPORT_SHOT:
            setReportShot(!reportShotOn);
            break;
        case REPORT_SEND:
            sendReport();
            break;
        case BENCH:
            showPage(Page.BENCH, Item.BENCH_START);
            break;
        case BENCH_START:
            startBench();
            break;
        case BENCH_COMPARE:
            startCompare();
            break;
        case BENCH_STOP:
            stopBench();
            close();
            break;
        case BENCH_SEND:
            sendBench();
            break;
        case SCREENSHOT:
            // Closed first: the player sees the game the picture is of (the BMP is the game's frame alone anyway).
            Log.i(LauncherActivity.TAG, "shell: menu: screenshot");
            close();
            handler.postDelayed(host::screenshot, animate ? ANIM_MS + 20 : 0);
            break;
        case SHARE_LOG:
            Log.i(LauncherActivity.TAG, "shell: menu: share log");
            host.shareLog();
            break;
        case LAUNCHER:
            backToLauncher();
            break;
        case QUIT:
            quitPressed();
            break;
        case PERF:
            setPerf(!perfOn);
            break;
        case VOLUME:
            setVolume(volume == 0 ? volumeBeforeMute : 0);
            break;
        case BOTTOM:
            stepBottom(1);
            break;
        case LANGUAGE:
            stepLanguage(1);
            break;
        case WIDESCREEN:
            stepVideo(GameVideo.Setting.WIDESCREEN, 1);
            break;
        case P480:
            stepVideo(GameVideo.Setting.P480, 1);
            break;
        case SCALE:
            stepConsoleVideo(ConsoleVideo.Setting.SCALE, 1);
            break;
        case FILTER:
            stepConsoleVideo(ConsoleVideo.Setting.FILTER, 1);
            break;
        case UPSCALE:
            stepConsoleVideo(ConsoleVideo.Setting.UPSCALE, 1);
            break;
        case VK_DRIVER:
            stepVkDriver(1);
            break;
        case TOUCH:
            toggleTouch();
            break;
        case TOUCH_EDIT:
            Log.i(LauncherActivity.TAG, "shell: menu: edit touch layout");
            close(false);
            host.editTouchLayout();
            break;
        case STATE_SAVE:
            showPage(Page.SAVE_SLOTS, null);
            break;
        case STATE_LOAD:
            showPage(Page.LOAD_SLOTS, null);
            break;
        case FAST_FORWARD:
            toggleFastForward();
            break;
        case AUTO_RESUME:
            if (resumeSupported())
                setAutoResume(!GameStore.autoResume(activity));
            else
                flash(resumeWhyNot(), false);   // XBA-258
            break;
        case GAME_SETTINGS:
            showPage(Page.GAME_SETTINGS, null);
            break;
        case CHEATS:
            showPage(Page.CHEATS, null);
            break;
        case CHEAT_ADD: {
            String key = titleId();
            Console con = Console.ofKey(key);
            Log.i(LauncherActivity.TAG, "shell: menu: add a cheat code for " + key);
            host.addCheat(con, key, name -> {
                showPage(Page.CHEATS, Item.CHEAT_ADD);
                flash(activity.getString(R.string.CHEATS_ADDED, name), true);
            });
            break;
        }
        case CHEAT_DELETE:
            showPage(Page.CHEATS_DELETE, null);
            break;
        case GS_RESET:
            GameSettings.reset(activity.getFilesDir(), titleId());
            Log.i(LauncherActivity.TAG, "shell: menu: game settings of " + titleId() + " reset to Settings");
            afterChange();
            showPage(Page.GAME_SETTINGS, Item.GS_RESET);
            flash(s(R.string.GS_RESET_DONE), true);
            break;
        case RESTART:
            restartPressed();
            break;
        case BACK:
            back();
            break;
        }
    }

    /**
     * The game stays alive (the runtime maps its memory once per process: a new start would mean a new process) and
     * held: the drawer goes at once, the MENU hold stays until onStop, where the background hold has taken over, so
     * the game never runs in between. The launcher's Play brings this task back, and the game goes on.
     */
    private void backToLauncher() {
        Log.i(LauncherActivity.TAG, "shell: menu: back to launcher (the game waits)");
        open = false;
        crumbs.flush(activity);
        GameCrumbs.menu(activity, false, null);
        stopNav();
        disarmQuit();
        handler.removeCallbacks(sessionTick);
        downWhileOpen.clear();
        if (anim != null)
            anim.cancel();
        hideNow();
        host.releaseOverlay();
        host.restoreGameFocus();
        launcherPending = true;
        host.backToLauncher();
    }

    /**
     * Quits the game the way every quit must: the panel's buttons let go, the automatic slot saved when resuming
     * applies (the process ends in host.quit, so onStop's save never runs), then the native quit. The menu's confirmed
     * Quit and the bottom screen's held Quit both come here.
     */
    void quitNow() {
        crumbs.flush(activity);
        host.releaseOverlay();
        autoSave("quit");
        host.quit();
    }

    private void quitPressed() {
        long now = clock.getAsLong();
        if (quitArmedAt >= 0 && now - quitArmedAt <= QUIT_ARM_MS) {
            Log.i(LauncherActivity.TAG, "shell: menu: quit (confirmed)");
            quitNow();
            return;
        }
        quitArmedAt = now;
        Widgets.MenuRow r = rows.get(Item.QUIT);
        if (r != null) {
            r.setTitle(s(R.string.MENU_QUIT_CONFIRM));
            r.setSubtitle(s(autoResumes() ? R.string.MENU_QUIT_CONFIRM_KEPT : R.string.MENU_QUIT_CONFIRM_SUB));
            if (band)
                sessionV.setText(r.subtitle);   // a card has no room for it
        }
        feedback.play(UiFeedback.Cue.ERROR, r);
        handler.removeCallbacks(quitDisarm);
        handler.postDelayed(quitDisarm, QUIT_ARM_MS);
    }

    private void disarmQuit() {
        if (quitArmedAt < 0)
            return;
        quitArmedAt = -1;
        handler.removeCallbacks(quitDisarm);
        Widgets.MenuRow r = rows.get(Item.QUIT);
        if (r != null) {
            r.setTitle(s(band ? R.string.BAND_QUIT : R.string.MENU_QUIT));
            if (band)
                updateSession();
            r.setSubtitle(null);
        }
    }

    // ---- Settings page -----------------------------------------------------------------------------------------

    void setPerf(boolean on) {
        perfOn = on;
        GameStore.setPerfOverlay(activity, on);
        Log.i(LauncherActivity.TAG, "shell: menu: performance overlay " + (on ? "on" : "off"));
        handler.removeCallbacks(perfTick);
        updatePerf();
        if (on && started)
            handler.postDelayed(perfTick, PERF_TICK_MS);
        updateValues();
    }

    void setVolume(int v) {
        v = Math.max(0, Math.min(100, v));
        if (v == volume)
            return;
        volume = v;
        if (v > 0)
            volumeBeforeMute = v;
        host.setVolume(v);
        GameStore.setGameVolume(activity, v);
        updateValues();
    }

    private void stepBottom(int dir) {
        GameStore.BottomScreen[] all = GameStore.BottomScreen.values();
        GameStore.BottomScreen cur = GameStore.bottomScreen(activity);
        GameStore.BottomScreen next = all[((cur.ordinal() + dir) % all.length + all.length) % all.length];
        GameStore.setBottomScreen(activity, next);
        Log.i(LauncherActivity.TAG, "shell: menu: bottom screen " + next);
        host.bottomScreenChanged();
        updateValues();
    }

    /** True when this APK has frame generation (R.bool.xba_lsfg; LauncherActivity's test override too). */
    private boolean lsfgBuilt() {
        return LauncherActivity.lsfgBuiltOverride != null ? LauncherActivity.lsfgBuiltOverride
                                                          : activity.getResources().getBoolean(R.bool.xba_lsfg);
    }

    /**
     * XBA-188: one option of Game settings (GameSettings): « As in Settings (<value>) », then each choice, saved at
     * once; a picture option (ConsoleVideo.LIVE_KEYS) is shown at once, any other waits for « Restart to apply »;
     * the « This game » badge when it differs from Settings'.
     */
    private Widgets.MenuRow gameOptionRow(RecompConfig.Option o, String title) {
        RecompConfig set = RecompConfig.load(GameStore.externalFilesDir(activity));
        RecompConfig own = GameSettings.load(activity, titleId()).view();
        GameSettings.setPosition(own, o, 0);   // what the row follows once it has no value of its own
        boolean driven = profiled() && GameProfile.drives(own, Console.ofKey(titleId()), lsfgBuilt(), o);
        RecompConfig cfg = driven ? GameProfile.base(set, own, Console.ofKey(titleId()), lsfgBuilt()) : set;
        int gi = GameSettings.globalIndex(cfg, o);
        String[] labels = new String[o.choices.length + 1];
        labels[0] = activity.getString(driven ? R.string.ROM_OPT_PROFILE : R.string.ROM_OPT_FOLLOW, s(gi < 0 ? R.string.VAL_CUSTOM : o.choices[gi].label));
        for (int i = 0; i < o.choices.length; i++)
            labels[i + 1] = s(o.choices[i].label);
        Widgets.MenuRow r = new Widgets.MenuRow(activity);
        r.set(title, null);
        r.setChoices(labels);
        Runnable refresh = () -> {
            RecompConfig game = GameSettings.load(activity, titleId());
            int pos = GameSettings.position(cfg, game, o);
            r.setValue(pos < 0 ? s(R.string.VAL_CUSTOM) : labels[pos]);
            r.setBadge(GameSettings.differs(cfg, game, o) ? s(R.string.GS_BADGE) : null, Theme.ACCENT);
            r.invalidate();
        };
        refresh.run();
        r.cycler = dir -> {
            RecompConfig game = GameSettings.load(activity, titleId());
            int pos = GameSettings.step(GameSettings.position(cfg, game, o), o, dir);
            GameSettings.setPosition(game, o, pos);
            GameSettings.save(game);
            crumbs.option(o.keys[0], pos <= 0 ? null : firstValue(o.choices[pos - 1]));
            refresh.run();
            feedback.play(UiFeedback.Cue.MOVE, r);
            Log.i(LauncherActivity.TAG, "shell: menu: " + String.join("+", o.keys) + " " + (pos == 0 ? "as in Settings"
                                        : activity.getResources().getResourceEntryName(o.choices[pos - 1].label))
                                        + " for " + titleId() + (ConsoleVideo.isLive(o) ? " (live)" : " (restart)"));
            afterChange();
        };
        r.setOnClickListener(v -> r.cycler.step(1));
        list.addView(r, rowParams());
        return r;
    }

    // ---- Live picture, Restart to apply -------------------------------------------------------------------------

    /** After a setting changed: the picture's keys go to the game at once, the others show « Restart to apply ». */
    private void afterChange() {
        syncPicture("menu");
        updateRestart();
    }

    /** The picture the game's settings give now (ConsoleVideo.livePicture). */
    private ConsoleVideo.Picture currentPicture() {
        String key = titleId();
        Console con = key == null ? Console.XBOX : Console.ofKey(key);
        return ConsoleVideo.livePicture(con, RecompConfig.load(GameStore.externalFilesDir(activity)),
                                        key == null ? null : played(key, con));
    }

    /** The profile (GameProfile) counts with the new interface only. */
    private boolean profiled() {
        return titleId() != null && GameStore.newUi(activity);
    }

    /** The game's values as it plays: its own, then its profile's. */
    private RecompConfig played(String key, Console con) {
        RecompConfig game = GameSettings.load(activity, key);
        return profiled() ? GameProfile.play(game, con, lsfgBuilt()) : game;
    }

    /** Sends the picture to the game when it is not the one it shows. */
    private void syncPicture(String why) {
        ConsoleVideo.Picture p = currentPicture();
        if (p.equals(livePicture))
            return;
        livePicture = p;
        Log.i(LauncherActivity.TAG, "shell: menu: picture applied live (" + why + "): " + p);
        host.setPicture(p);
    }

    /**
     * What the game read at its start of everything that is not live: its environment (GameSettings.runEnv) but the
     * picture keys, an unset key as recomp.cfg has it (the runtime reads that file at its start; an empty value and
     * none are the same default), and an N64 game's
     * Vulkan driver. « Restart to apply » shows while it differs from the one taken when the game started.
     */
    private String restartSnapshot() {
        String key = titleId();
        if (key == null)
            return "";
        Console con = Console.ofKey(key);
        RecompConfig cfg = RecompConfig.load(GameStore.externalFilesDir(activity));
        RecompConfig game = played(key, con);
        GameSettings.Env env = GameSettings.runEnv(con, cfg, game, Locale.getDefault(), lsfgBuilt());
        StringBuilder b = new StringBuilder();
        for (String[] kv : env.vars) {
            if (ConsoleVideo.isLive(kv[0]) || kv[0].equals(GameSettings.SKIP_ENV))
                continue;
            // Unset: the game's « default », else recomp.cfg's line; « » and none are both the runtime's default.
            String v = kv[1] != null ? kv[1] : game.has(kv[0]) || cfg == null ? null : cfg.get(kv[0]);
            if (v != null && v.trim().isEmpty())
                v = null;
            b.append(kv[0]).append('=').append(v).append('\n');
        }
        if (vkDriverShown())
            b.append("vk=").append(VkDrivers.of(activity).gameChoice(key));
        return b.toString();
    }

    /** True while a setting the game reads at its start differs from what it started with. */
    boolean restartPending() {
        return restartBase != null && !restartBase.equals(restartSnapshot());
    }

    /** « Restart to apply », at the top of Settings and Game settings, shown while a change waits for it. */
    private void restartRow() {
        if (titleId() == null)
            return;
        Widgets.MenuRow r = row(Item.RESTART, s(R.string.MENU_RESTART_APPLY));
        r.setSubtitle(s(R.string.MENU_RESTART_APPLY_SUB));
        r.setVisibility(restartPending() ? View.VISIBLE : View.GONE);
    }

    private void updateRestart() {
        Widgets.MenuRow r = rows.get(Item.RESTART);
        if (r == null)
            return;
        boolean on = restartPending();
        if (!on)
            disarmRestart();
        if (on == (r.getVisibility() == View.VISIBLE))
            return;
        r.setVisibility(on ? View.VISIBLE : View.GONE);
        // the row comes or goes above the one selected: that one stays in sight
        Widgets.MenuRow f = focused();
        if (f != null)
            f.post(() -> f.requestRectangleOnScreen(new android.graphics.Rect(0, 0, f.getWidth(), f.getHeight()), true));
    }

    /** A second press within {@link #QUIT_ARM_MS} restarts (the automatic slot saved first when resuming applies). */
    private void restartPressed() {
        long now = clock.getAsLong();
        if (restartArmedAt >= 0 && now - restartArmedAt <= QUIT_ARM_MS) {
            Log.i(LauncherActivity.TAG, "shell: menu: restart to apply (confirmed)");
            crumbs.flush(activity);
            host.releaseOverlay();
            autoSave("restart");
            host.restartGame();
            return;
        }
        restartArmedAt = now;
        Widgets.MenuRow r = rows.get(Item.RESTART);
        if (r != null) {
            r.setTitle(s(R.string.MENU_RESTART_CONFIRM));
            r.setSubtitle(s(autoResumes() ? R.string.MENU_RESTART_KEPT : R.string.MENU_QUIT_CONFIRM_SUB));
        }
        feedback.play(UiFeedback.Cue.ERROR, r);
        handler.removeCallbacks(restartDisarm);
        handler.postDelayed(restartDisarm, QUIT_ARM_MS);
    }

    private void disarmRestart() {
        if (restartArmedAt < 0)
            return;
        restartArmedAt = -1;
        handler.removeCallbacks(restartDisarm);
        Widgets.MenuRow r = rows.get(Item.RESTART);
        if (r != null) {
            r.setTitle(s(R.string.MENU_RESTART_APPLY));
            r.setSubtitle(s(R.string.MENU_RESTART_APPLY_SUB));
        }
    }

    /** Settings' « Picture shader » option (RECOMP_SHADER), or null. */
    String panelFilter() {
        return (livePicture != null ? livePicture : currentPicture()).shader;   // no file read at each drawing
    }

    /** The bottom screen's Filters: this game's own value, on at once. */
    void panelFilter(String name) {
        RecompConfig.Option o = shaderOption();
        if (o == null || titleId() == null)
            return;
        RecompConfig game = GameSettings.load(activity, titleId());
        for (int i = 0; i < o.choices.length; i++) {
            String v = firstValue(o.choices[i]);
            if (name.equals(v == null ? FilterPictures.NONE : v)) {
                GameSettings.setPosition(game, o, i + 1);
                GameSettings.save(game);
                crumbs.option(o.keys[0], v);
                Log.i(LauncherActivity.TAG, "shell: panel: filter " + name + " for " + titleId());
                afterChange();
                return;
            }
        }
    }

    static RecompConfig.Option shaderOption() {
        for (RecompConfig.Option o : RecompConfig.OPTIONS)
            if (o.title == R.string.OPT_CSHADER)
                return o;
        return null;
    }

    /**
     * The running game's title ID, read once: a GBA, PS1 or N64 game's library key, else the Xbox game's from its XBE
     * (GameLanguage.runningTitleId, XBA-181); null hides the per-game rows (nothing to key a choice on).
     */
    String titleId() {
        if (!titleIdRead) {
            titleIdRead = true;
            titleIdValue = GameLanguage.runningTitleId(activity);
        }
        return titleIdValue;
    }

    private String[] consoleLabels(ConsoleVideo.Setting which) {
        String[] out = new String[which.values.length + 1];
        out[0] = s(R.string.MENU_VIDEO_FOLLOW);
        for (int i = 0; i < which.values.length; i++)
            out[i + 1] = s(which.labels[i]);
        return out;
    }

    /**
     * A console game's scale, filter (XBA-181) or internal resolution (XBA-184): remembered per game; scale and filter
     * shown at once, the resolution after « Restart to apply ».
     */
    private void stepConsoleVideo(ConsoleVideo.Setting which, int dir) {
        String v = ConsoleVideo.next(which, ConsoleVideo.gameChoice(activity, titleId(), which), dir);
        ConsoleVideo.setGameChoice(activity, titleId(), which, v);
        if (which == ConsoleVideo.Setting.UPSCALE)
            crumbs.option(which.env, v);
        else
            crumbs.named("setting", which == ConsoleVideo.Setting.SCALE ? "scale"
                                    : which == ConsoleVideo.Setting.FILTER ? "filter" : "other", v);
        Log.i(LauncherActivity.TAG, "shell: menu: " + which.env + " " + (v == null ? "as in Settings" : v)
                                    + " for " + titleId() + (ConsoleVideo.isLive(which.env) ? " (live)" : " (restart)"));
        updateValues();
        afterChange();
    }

    /** An N64 or Xbox game in XRecomp (a game's own app follows XRecomp's choice, VkDriverShare: no row there). */
    private boolean vkDriverShown() {
        return titleId() != null && VkDrivers.usedBy(Console.ofKey(titleId())) && TitleApp.ownTitleId(activity) == null;
    }

    /** « Vulkan driver »: the driver of this game's Vulkan renderer, its own or as in Settings. */
    private void vkDriverRow() {
        Widgets.MenuRow r = row(Item.VK_DRIVER, s(R.string.MENU_VK_DRIVER));
        VkDrivers drivers = VkDrivers.of(activity);
        List<String> choices = VkDriverStore.gameChoices(drivers.list());
        String[] labels = new String[choices.size()];
        for (int i = 0; i < labels.length; i++)
            labels[i] = VkDriverStore.gameChoiceLabel(activity, drivers, choices.get(i));
        r.setChoices(labels);
        r.cycler = this::stepVkDriver;
    }

    /** This game's Vulkan driver (VkDrivers.setGameChoice): remembered per game, after « Restart to apply ». */
    private void stepVkDriver(int dir) {
        String v = VkDriverStore.stepGameChoice(VkDrivers.of(activity), titleId(), dir);
        crumbs.named("renderer", "vk_driver", v == null ? null : "other");   // never the driver's name
        Log.i(LauncherActivity.TAG, "shell: menu: vulkan driver " + (v == null ? "as in Settings" : v)
                                    + " for " + titleId() + " (restart)");
        updateValues();
        afterChange();
    }

    /** The Vulkan driver row's value: the game's choice, and a short warning when that driver went wrong last time. */
    private String vkDriverLabel() {
        VkDrivers drivers = VkDrivers.of(activity);
        String label = VkDriverStore.gameChoiceLabel(activity, drivers, drivers.gameChoice(titleId()));
        VkDrivers.Driver d = drivers.resolve(titleId());
        int badge = d == null ? 0 : VkDriverStore.lastStartBadge(VkDriverStore.lastStart(drivers, d.id), false);
        return badge == 0 ? label : label + " · " + s(badge);
    }

    /** The Language row's position: 0 = as in Settings, then GameLanguage.MENU_ORDER. */
    private int languagePos() {
        int idx = GameLanguage.indexOf(GameLanguage.titleChoice(activity, titleId()));
        for (int i = 0; i < GameLanguage.MENU_ORDER.length; i++) {
            if (GameLanguage.MENU_ORDER[i] == idx)
                return i + 1;
        }
        return 0;
    }

    /** This game's language (XBA-77): remembered per title ID, after « Restart to apply » (read at the start). */
    private void stepLanguage(int dir) {
        int n = GameLanguage.MENU_ORDER.length + 1;
        int pos = ((languagePos() + dir) % n + n) % n;
        String code = pos == 0 ? null : GameLanguage.CODES[GameLanguage.MENU_ORDER[pos - 1]];
        GameLanguage.setTitleChoice(activity, titleId(), code);
        crumbs.named("setting", "language", code == null ? null : "other");
        Log.i(LauncherActivity.TAG, "shell: menu: language " + (code == null ? "as in Settings" : code)
                                    + " for " + titleId() + " (restart)");
        updateValues();
        afterChange();
    }

    /** This game's widescreen or 480p (XBA-134): remembered per title ID, after « Restart to apply ». */
    private void stepVideo(GameVideo.Setting which, int dir) {
        Boolean on = GameVideo.next(GameVideo.titleChoice(activity, titleId(), which), dir);
        GameVideo.setTitleChoice(activity, titleId(), which, on);
        crumbs.named("setting", which == GameVideo.Setting.WIDESCREEN ? "widescreen" : "p480",
                     on == null ? null : GameCrumbs.onOff(on));
        Log.i(LauncherActivity.TAG, "shell: menu: " + which.env + " "
                                    + (on == null ? "as in Settings" : on ? "on" : "off")
                                    + " for " + titleId() + " (restart)");
        updateValues();
        afterChange();
    }

    private String videoLabel(GameVideo.Setting which) {
        Boolean on = GameVideo.titleChoice(activity, titleId(), which);
        return s(on == null ? R.string.MENU_VIDEO_FOLLOW : on ? R.string.MENU_ON : R.string.MENU_OFF);
    }

    private void toggleTouch() {
        Boolean on = host.touchShown();
        if (on == null)
            return;
        host.setTouchShown(!on);
        Log.i(LauncherActivity.TAG, "shell: menu: on-screen pad " + (on ? "hidden" : "shown"));
        updateValues();
    }

    private void updateValues() {
        Widgets.MenuRow r = rows.get(Item.PERF);
        if (r != null)
            r.setValue(s(perfOn ? R.string.MENU_ON : R.string.MENU_OFF));
        r = rows.get(Item.VOLUME);
        if (r != null)
            r.setValue(volume == 0 ? s(R.string.MENU_MUTED) : volumeLabel(volume));
        r = rows.get(Item.BOTTOM);
        if (r != null) {
            GameStore.BottomScreen b = GameStore.bottomScreen(activity);
            int label = b == GameStore.BottomScreen.PANEL ? R.string.VAL_PANEL
                        : b == GameStore.BottomScreen.BLACK ? R.string.VAL_BLACK : R.string.MENU_SCREEN_OFF;
            r.setValue(s(label));
        }
        r = rows.get(Item.LANGUAGE);
        if (r != null) {
            int pos = languagePos();
            r.setValue(pos == 0 ? s(R.string.MENU_LANGUAGE_FOLLOW)
                                : GameLanguage.NAMES[GameLanguage.MENU_ORDER[pos - 1]]);
        }
        r = rows.get(Item.WIDESCREEN);
        if (r != null)
            r.setValue(videoLabel(GameVideo.Setting.WIDESCREEN));
        r = rows.get(Item.P480);
        if (r != null)
            r.setValue(videoLabel(GameVideo.Setting.P480));
        for (ConsoleVideo.Setting cv : ConsoleVideo.Setting.values()) {
            if (cv == ConsoleVideo.Setting.FRAMEGEN)
                continue;   // Home › Options only (XBA-186): no in-game row
            r = rows.get(cv == ConsoleVideo.Setting.SCALE ? Item.SCALE
                         : cv == ConsoleVideo.Setting.FILTER ? Item.FILTER : Item.UPSCALE);
            if (r != null)
                r.setValue(s(ConsoleVideo.label(cv, ConsoleVideo.gameChoice(activity, titleId(), cv))));
        }
        r = rows.get(Item.VK_DRIVER);
        if (r != null)
            r.setValue(vkDriverLabel());
        r = rows.get(Item.FAST_FORWARD);
        if (r != null)
            r.setValue(s(host.fastForward() ? R.string.MENU_ON : R.string.MENU_OFF));
        if (r != null && band)
            r.setLit(host.fastForward());
        r = rows.get(Item.AUTO_RESUME);
        if (r != null)
            r.setValue(!resumeSupported() ? null
                       : s(GameStore.autoResume(activity) ? R.string.MENU_ON : R.string.MENU_OFF));
        r = rows.get(Item.TOUCH);
        Boolean touch = host.touchShown();
        if (r != null && touch != null)
            r.setValue(s(touch ? R.string.MENU_TOUCH_SHOWN : R.string.MENU_TOUCH_HIDDEN));
    }

    private String volumeLabel(int v) {
        return activity.getString(R.string.MENU_PERCENT, v);
    }

    // ---- Header, overlay, messages -----------------------------------------------------------------------------

    long sessionMs() {
        return clock.getAsLong() - startedAt;
    }

    String gameTitle() {
        // A GBA, PS1 or N64 game: its own title. The chosen Xbox game's (chosenTitle) stays remembered while one
        // runs and is not this game's.
        String t = GameStore.launchedRom(activity) != null ? GameStore.launchedRomTitle(activity)
                                                           : GameStore.chosenTitle(activity);
        return t == null || t.isEmpty() ? s(R.string.app_name) : t;
    }

    private void updateSession() {
        sessionV.setText(activity.getString(R.string.MENU_STATUS, hoursMinutes(clock.getAsLong() - startedAt)));
    }

    /** « 0:42 », « 1:05 »: hours and minutes. */
    static String hoursMinutes(long ms) {
        long m = Math.max(0, ms) / 60_000;
        return String.format(Locale.ROOT, "%d:%02d", m / 60, m % 60);
    }

    private void updatePerf() {
        if (!perfOn) {
            perfV.setVisibility(View.GONE);
            return;
        }
        int[] st = host.stats();
        String text;
        if (st == null || st[0] <= 0) {
            text = s(R.string.PANEL_FPS_NONE);
        } else {
            float fps = st[0] / 100f;
            text = activity.getString(R.string.PANEL_FPS, String.format(Locale.ROOT, "%.1f", fps),
                                      String.format(Locale.ROOT, "%.1f", 1000f / fps));
        }
        perfV.setText(text);
        perfV.setVisibility(View.VISIBLE);
    }

    String perfText() {
        return perfV.getVisibility() == View.VISIBLE ? perfV.getText().toString() : null;
    }

    /** A short message at the top of the screen (« Saved … »), for FLASH_MS, over the game or the menu. */
    void flash(String text, boolean ok) {
        flashV.set(text, ok ? Theme.OK : Theme.WARN);
        flashBox.setVisibility(View.VISIBLE);
        handler.removeCallbacks(flashEnd);
        handler.postDelayed(flashEnd, FLASH_MS);
        if (ok)
            feedback.play(UiFeedback.Cue.DONE, null);
    }

    private void hideFlash() {
        flashBox.setVisibility(View.GONE);
    }

    String flashText() {
        return flashBox.getVisibility() == View.VISIBLE ? flashV.label() : null;
    }

    // ---- Helpers -----------------------------------------------------------------------------------------------

    private String s(int id) {
        return activity.getString(id);
    }

    private static FrameLayout.LayoutParams match() {
        return new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT);
    }

    private static LinearLayout.LayoutParams lpTop(int w, int h, int top) {
        LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(w, h);
        p.topMargin = top;
        return p;
    }

    private static GradientDrawable pill() {
        GradientDrawable g = new GradientDrawable();
        g.setColor(Theme.alpha(Theme.BG_BOTTOM, 0.8f));
        g.setCornerRadius(30);
        return g;
    }
}
