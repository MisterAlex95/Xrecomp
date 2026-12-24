package fr.adserver.xrecomp;

import android.app.Activity;
import android.content.Context;
import android.util.Log;
import android.view.View;

/**
 * The launcher's second screen in a few calls (docs/android/app-shell.md « Dual screen »): owns the ":launcher"
 * process's CompanionScreen and shows LauncherPanel (Home, and the focused game on the library: art, title, one
 * action; the art alone on the other screens) or PreparingPanel (a Prepare runs). Wiring, in LauncherActivity:
 * <pre>
 *   companion = new LauncherCompanion(this, () -> onPlay());
 *   companion.libraryActions(() -> libraryPrimary(focusedEntry()));
 *   protected void onStart() { super.onStart(); companion.start(); }
 *   protected void onStop() { companion.stop(); super.onStop(); }
 *   // where Home is built:      companion.art(titleImage); companion.home(title, status, color, canPlay, label);
 *   // on the library:           companion.library(title, status, color, art, primaryLabel);
 *   // where Preparing is built: companion.preparing(titleId(), gameTitle(dir));
 *   // on the other screens:     companion.artOnly();
 * </pre>
 * Without home()/preparing() it shows Home with the remembered title. Hold-to-cancel on the Preparing panel sends
 * PrepareService's cancel itself.
 */
final class LauncherCompanion {
    private final Activity activity;
    private final LauncherPanel.Actions actions;
    private final CompanionScreen screen;
    private String title, status = "", tid;
    private int statusColor = Theme.TEXT_DIM;
    private android.graphics.Bitmap art;
    private boolean canPlay = true, preparing, artOnly;
    /** The first start's or Help's drawing instead of the game (GuidePanel). */
    private boolean guide;
    private Schema.Kind guideKind;
    private int guideFound;
    private String guideCaption, guideLeft, guideRight;
    private Runnable guideLeftAction, guideRightAction;
    /** Home's action label (Play, Prepare, Choose…); the library's (null: greyed). */
    private String homeAction, libraryAction;
    /** The focused library game instead of Home, and its action. */
    private boolean library;
    private Runnable libraryPrimary;
    /** The new interface's rows (RowsPanel) on the library, null: LauncherPanel. */
    private java.util.List<String> rowNames, rowCounts;
    private java.util.List<RowsPanel.Face> rowFaces;
    private int row, hue;
    private java.util.function.IntConsumer rowPick;
    private String prepareLine;
    /** The new interface: the game's page (its tiles, its main button), or the setting the pad is on. */
    private java.util.List<PagePanel.Tile> tiles = java.util.Collections.emptyList();
    private Runnable homeRun, browse;
    private ExplainPanel.Step step;
    private boolean explain, explainSteps;
    private String exTitle = "", exValue, exWhat, exExtra;
    private int exColor;
    private CompareView exCompare;

    /** Before home() or library(): what the page offers under its main button, and what that button does. */
    void page(java.util.List<PagePanel.Tile> tiles, int hue, Runnable main) {
        this.tiles = tiles;
        this.hue = hue;
        homeRun = main;
    }

    /** Once: how the Preparing panel lets the launcher be browsed, and how a setting takes a step. */
    void newUi(Runnable browse, ExplainPanel.Step step) {
        this.browse = browse;
        this.step = step;
    }

    /** The row the pad is on, in the settings and the other lists of the new interface. */
    void explain(String title, String value, boolean steps, String what, String extra, int extraColor,
                 CompareView compare) {
        if (preparing)
            return;
        exTitle = title;
        exValue = value;
        explainSteps = steps;
        exWhat = what;
        exExtra = extra;
        exColor = extraColor;
        exCompare = compare;
        explain = true;
        guide = false;
        library = false;
        artOnly = false;
        View v = screen.content();
        if (v instanceof ExplainPanel)
            fillExplain((ExplainPanel)v);
        else
            screen.rebuild();
    }

    private void fillExplain(ExplainPanel p) {
        p.set(exTitle, exValue, explainSteps, exWhat, exExtra, exColor, exCompare);
        p.preparing(prepareLine);
    }

    private void fillPage(PagePanel p) {
        String action = library ? libraryAction : homeAction != null ? homeAction : activity.getString(R.string.PLAY);
        p.game(title, status, statusColor, art, hue, !library && !canPlay ? null : action);
        p.tiles(tiles);
        p.preparing(prepareLine);
    }

    /** Before library(): the rows' names, what they hold, the current one, and what a tap on one does. */
    void rows(java.util.List<String> names, java.util.List<String> counts, java.util.List<RowsPanel.Face> faces, int current, int hue,
              java.util.function.IntConsumer pick) {
        rowNames = names;
        rowCounts = counts;
        rowFaces = faces;
        row = current;
        this.hue = hue;
        rowPick = pick;
    }

    void noRows() {
        rowNames = null;
    }

    /** The game being prepared, on the rows' panel (null: none). */
    void prepareLine(String line) {
        prepareLine = line;
        View v = screen.content();
        if (v instanceof RowsPanel)
            ((RowsPanel)v).preparing(line);
        else if (v instanceof BoardPanel)
            ((BoardPanel)v).preparing(line);
    }

    private void fillRows(RowsPanel p) {
        p.rows(rowNames, rowCounts, rowFaces, row);
        p.game(title, status, statusColor, art, hue, libraryAction);
        p.preparing(prepareLine);
    }

    LauncherCompanion(Activity activity, LauncherPanel.Actions actions) {
        this.activity = activity;
        this.actions = actions;
        this.title = GameStore.chosenTitle(activity);
        screen = new CompanionScreen(activity, "launcher", this::create, null);
    }

    void start() {
        screen.start();
    }

    void stop() {
        screen.stop();
    }

    CompanionScreen screen() {
        return screen;
    }

    /** The player acts on the screen above: the panel below is looked at too. */
    void wake() {
        if (screen.content() instanceof PanelView)
            ((PanelView)screen.content()).wake();
    }

    /** Home: its title and status, Play greyed when it cannot start. */
    void home(String title, String status, int statusColor, boolean canPlay) {
        home(title, status, statusColor, canPlay, null);
    }

    /** Home, with its action's label (null: Play). */
    void home(String title, String status, int statusColor, boolean canPlay, String action) {
        this.title = title == null ? "" : title;
        this.status = status == null ? "" : status;
        this.statusColor = statusColor;
        this.canPlay = canPlay;
        homeAction = action;
        boolean was = preparing || library || guide || explain;
        explain = false;
        guide = false;
        preparing = false;
        library = false;
        artOnly = false;
        View v = screen.content();
        if (!was && !Theme.newUi && v instanceof LauncherPanel)
            fill((LauncherPanel)v);
        else if (!was && Theme.newUi && v instanceof PagePanel)
            fillPage((PagePanel)v);
        else
            screen.rebuild();
    }

    /** The library's action: the focused game's primary one (set once, before library()). */
    void libraryActions(Runnable primary) {
        libraryPrimary = primary;
    }

    /** The library: the focused game (title "" for none), its state, its art (null: none) and action (null: greyed). */
    void library(String title, String status, int statusColor, android.graphics.Bitmap art, String action) {
        this.title = title == null ? "" : title;
        this.status = status == null ? "" : status;
        this.statusColor = statusColor;
        this.art = art;
        libraryAction = action;
        boolean was = library && !preparing && !guide && !explain;
        explain = false;
        guide = false;
        library = true;
        preparing = false;
        artOnly = false;
        View v = screen.content();
        if (was && rowNames != null && v instanceof RowsPanel)
            fillRows((RowsPanel)v);
        else if (was && rowNames == null && v instanceof PagePanel)
            fillPage((PagePanel)v);
        else if (was && rowNames == null && v instanceof LauncherPanel)
            fill((LauncherPanel)v);
        else
            screen.rebuild();
    }

    boolean libraryForTest() {
        return library && !preparing;
    }

    /** Any other screen (Settings, Storage…): the art alone. */
    void artOnly() {
        if (preparing)
            return;   // a running Prepare keeps its panel
        artOnly = true;
        if (guide || explain) {
            guide = false;
            explain = false;
            screen.rebuild();
            return;
        }
        View v = screen.content();
        if (v instanceof LauncherPanel)
            ((LauncherPanel)v).setArtOnly(true);
        else if (v instanceof RowsPanel || v instanceof PagePanel) {
            library = false;
            screen.rebuild();
        }
    }

    /** The game's title image (null: none); shown at once, and with the next home(). */
    void art(android.graphics.Bitmap b) {
        art = b;
        View v = screen.content();
        if (v instanceof LauncherPanel)
            ((LauncherPanel)v).setArt(b);
        else if (v instanceof PagePanel)
            ((PagePanel)v).art(b);
        else if (v instanceof PreparingPanel)
            ((PreparingPanel)v).art(b, hue);
    }

    /** A Prepare runs for titleId: the Preparing panel, which follows status.json on its own. */
    void preparing(String titleId, String title) {
        boolean same = preparing && titleId != null && titleId.equals(tid);
        tid = titleId;
        if (title != null)
            this.title = title;
        preparing = true;
        library = false;
        artOnly = false;
        explain = false;
        guide = false;
        if (!same)
            screen.rebuild();
    }

    /**
     * The first start or Help: kind's drawing (count for LOOP), a caption, two touch actions (a null label: none).
     * A running Prepare keeps its panel.
     */
    void guide(Schema.Kind kind, int found, String caption, String left, Runnable leftAction, String right,
               Runnable rightAction) {
        if (preparing)
            return;
        guideKind = kind;
        guideFound = found;
        guideCaption = caption;
        guideLeft = left;
        guideLeftAction = leftAction;
        guideRight = right;
        guideRightAction = rightAction;
        boolean was = guide;
        guide = true;
        explain = false;
        library = false;
        artOnly = false;
        View v = screen.content();
        if (was && v instanceof GuidePanel)
            fillGuide((GuidePanel)v);
        else
            screen.rebuild();
    }

    boolean guideForTest() {
        return guide;
    }

    private void fillGuide(GuidePanel p) {
        p.set(guideKind, guideFound, guideCaption, guideLeft, guideLeftAction, guideRight, guideRightAction);
    }

    private void fill(LauncherPanel p) {
        p.setArt(art);
        p.set(title, status, statusColor, library ? libraryAction != null : canPlay);
        p.setAction(library ? libraryAction : homeAction != null ? homeAction : activity.getString(R.string.PLAY));
        if (!library && !canPlay)
            p.button(LauncherPanel.PLAY).enabled = false;
        p.setArtOnly(artOnly);
    }

    private View create(Context c) {
        if (preparing) {
            String id = tid;
            PreparingPanel p = new PreparingPanel(c, title, PreparingPanel.files(activity, id), () -> {
                Log.i(LauncherActivity.TAG, "launcher: companion: prepare cancel (held)");
                try {
                    activity.startService(PrepareService.cancelIntent(activity, id));
                } catch (RuntimeException e) {
                    Log.w(LauncherActivity.TAG, "launcher: cannot reach the Prepare service", e);
                }
            });
            if (Theme.newUi && browse != null)
                p.browse(browse);
            p.art(art, hue);
            return p;
        }
        if (guide) {
            GuidePanel g = new GuidePanel(c);
            fillGuide(g);
            return g;
        }
        if (explain) {
            ExplainPanel x = new ExplainPanel(c, d -> {
                if (step != null)
                    step.by(d);
            });
            fillExplain(x);
            return x;
        }
        if (library && rowNames != null) {
            RowsPanel r = new RowsPanel(c, () -> {
                if (libraryPrimary != null)
                    libraryPrimary.run();
            }, i -> {
                if (rowPick != null)
                    rowPick.accept(i);
            });
            fillRows(r);
            return r;
        }
        if (Theme.newUi && !artOnly) {
            PagePanel g = new PagePanel(c, () -> {
                Runnable r = library ? libraryPrimary : homeRun;
                if (r != null)
                    r.run();
                else if (actions != null)
                    actions.play();
            });
            fillPage(g);
            return g;
        }
        LauncherPanel p = new LauncherPanel(c, () -> {
            if (library) {
                if (libraryPrimary != null)
                    libraryPrimary.run();
            } else if (actions != null) {
                actions.play();
            }
        });
        fill(p);
        return p;
    }
}
