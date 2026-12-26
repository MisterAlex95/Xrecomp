package fr.adserver.xrecomp;

import android.content.Context;
import android.graphics.Color;
import android.graphics.Typeface;
import android.text.TextUtils;
import android.util.TypedValue;
import android.widget.TextView;

/**
 * The launcher's look (XBA-41): colours, type and sizes. Every size is in design pixels of a 1920 x 1080 stage,
 * which LauncherActivity scales to the screen (Widgets.Stage); so a value here looks the same at 1280 x 720 and
 * at 1920 x 1080. System fonts only.
 */
final class Theme {
    private Theme() {}

    /** The design grid: scaled to fit the screen, wider or taller to match its shape (narrower down to DESIGN_MIN_W). */
    static final int DESIGN_W = 1920, DESIGN_H = 1080;
    /**
     * The stage is never narrower than this: on a 4:3 or square screen (a single-screen handheld) the content keeps
     * the screen's height scale and reflows into a narrower stage, instead of shrinking to fit 1920 across.
     */
    static final int DESIGN_MIN_W = 1280;

    // ---- Colours ------------------------------------------------------------------------------------------------
    // Stock: a deep green-black, one vivid green, warm off-white text. A game's theme (GameTheme, from its title
    // image: GamePalette) replaces the accent, its glows and the neutrals' hue; the text and the semantic colours
    // (OK, WARN, ERROR) never change. The tokens are mutable: apply() sets them all, on the UI thread, before any view
    // is built, and whoever applies a new set rebuilds its views (paints copy the colours when they are made). So no
    // « static final » copy or switch case of a colour token outside this class.
    static int BG_TOP, BG_BOTTOM, PANEL, PANEL_HI, LINE, LINE_SOFT, TEXT,
    /** A focused row's title: a step brighter than TEXT. */
               TEXT_BRIGHT, TEXT_DIM, TEXT_FAINT,
    /** The brand colour (focus, caps headers, values, the Play button); ACCENT_DEEP and ACCENT_FACE darker steps. */
               ACCENT, ACCENT_DEEP, ACCENT_FACE,
    /** A meter's empty track. */
               TRACK,
    /** Status, not brand: ready, done, connected. Always green, whatever the game's colours. */
               OK, WARN, ERROR,
    /** The face of a controller button glyph (A, B, ...), and the letter on it. */
               GLYPH_FACE, GLYPH_INK,
    /** The backdrop's two soft glows (stock: the accent). */
               GLOW, GLOW2;

    /** A full set of colour tokens (GamePalette.NAMES order). */
    static final class Colors {
        static final Colors STOCK = new Colors(GamePalette.STOCK);
        private final int[] v;

        Colors(int[] values) {
            if (values.length != GamePalette.COUNT)
                throw new IllegalArgumentException("expected " + GamePalette.COUNT + " colours");
            v = values.clone();
        }

        int get(int token) {
            return v[token];
        }

        int[] values() {
            return v.clone();
        }

        /** The same game's colours in the light look (GamePalette.light). */
        Colors light() {
            return new Colors(GamePalette.light(v));
        }

        @Override
        public boolean equals(Object o) {
            return o instanceof Colors && java.util.Arrays.equals(v, ((Colors)o).v);
        }

        @Override
        public int hashCode() {
            return java.util.Arrays.hashCode(v);
        }
    }

    /** Text and marks drawn on a picture or its dark pills: white in the dark look and the light one. */
    static final int ON_ART = 0xFFFFFFFF;

    private static Colors current;
    static {
        apply(Colors.STOCK);
    }

    /** Sets every colour token. UI thread, before the views that use them are built (rebuild them after). */
    static void apply(Colors c) {
        current = c;
        BG_TOP = c.get(GamePalette.BG_TOP);
        BG_BOTTOM = c.get(GamePalette.BG_BOTTOM);
        PANEL = c.get(GamePalette.PANEL);
        PANEL_HI = c.get(GamePalette.PANEL_HI);
        LINE = c.get(GamePalette.LINE);
        LINE_SOFT = c.get(GamePalette.LINE_SOFT);
        TEXT = c.get(GamePalette.TEXT);
        TEXT_BRIGHT = c.get(GamePalette.TEXT_BRIGHT);
        TEXT_DIM = c.get(GamePalette.TEXT_DIM);
        TEXT_FAINT = c.get(GamePalette.TEXT_FAINT);
        ACCENT = c.get(GamePalette.ACCENT);
        ACCENT_DEEP = c.get(GamePalette.ACCENT_DEEP);
        ACCENT_FACE = c.get(GamePalette.ACCENT_FACE);
        TRACK = c.get(GamePalette.TRACK);
        OK = c.get(GamePalette.OK);
        WARN = c.get(GamePalette.WARN);
        ERROR = c.get(GamePalette.ERROR);
        GLYPH_FACE = c.get(GamePalette.GLYPH_FACE);
        GLYPH_INK = c.get(GamePalette.GLYPH_INK);
        GLOW = c.get(GamePalette.GLOW);
        GLOW2 = c.get(GamePalette.GLOW2);
    }

    /** Back to the stock colours. */
    static void reset() {
        apply(Colors.STOCK);
    }

    static boolean isStock() {
        return current.equals(Colors.STOCK);
    }

    static Colors current() {
        return current;
    }

    /** A colour from hue (degrees), saturation and value (0..1), opaque. */
    static int hsv(float h, float s, float v) {
        return Color.HSVToColor(new float[] { ((h % 360) + 360) % 360, s, v });
    }

    static int alpha(int color, float a) {
        int al = Math.max(0, Math.min(255, Math.round(Color.alpha(color) * a)));
        return (color & 0x00FFFFFF) | al << 24;
    }

    /** The colour with full opacity. */
    static int opaque(int color) {
        return color | 0xFF000000;
    }

    /** a mixed with b (k = 0: a, 1: b), opaque. */
    static int blend(int a, int b, float k) {
        int out = 0xFF000000;
        for (int sh = 16; sh >= 0; sh -= 8)
            out |= Math.round((a >> sh & 0xff) * (1 - k) + (b >> sh & 0xff) * k) << sh;
        return out;
    }

    // ---- Type ---------------------------------------------------------------------------------------------------
    // « Calm » (docs/android/app-shell.md « Look and motion »): five sizes, two weights, nothing below T_SMALL, no caps
    // style. Secondary text is TEXT_DIM; TEXT_FAINT only says « disabled ».
    static final Typeface REGULAR = Typeface.create("sans-serif", Typeface.NORMAL);
    static final Typeface MEDIUM = Typeface.create("sans-serif-medium", Typeface.NORMAL);

    /** The new interface's headings, tabs and main actions. */
    static final Typeface BOLD = Typeface.create("sans-serif", Typeface.BOLD);

    /** A game's name in the new interface, over its picture. */
    static final float T_HERO = 88;
    static final float T_DISPLAY = 64, T_TITLE = 40, T_ROW = 34, T_BODY = 28;
    /** 28 in the new interface: nothing smaller than Body there. */
    static float T_SMALL = 24;
    /** The hints' labels (between Small and Body: they are read at a glance). */
    static final float T_HINT = 26;

    // ---- Layout -------------------------------------------------------------------------------------------------
    /** The spacing scale: every gap is one of these. */
    static final int S1 = 8, S2 = 16, S3 = 24, S4 = 32, S5 = 48, S6 = 96;
    static int MARGIN_X = 96;
    static final int MARGIN_TOP = S5, MARGIN_BOTTOM = S3;
    /** The top bar (a screen's title, Settings' tabs) and the one footer line (the note left, the hints right). */
    static int TOP_BAR_H = 96, FOOTER_H = 72;
    /** A list row (label and value), its focus plate's corner, the art tiles' corner. */
    static int ROW_H = 88;
    static final int ROW_RADIUS = 16, ART_RADIUS = 24;
    /** A row's text starts this far inside its focus plate: lists sit this much left of the margin. */
    static final int ROW_INSET = 32;
    /** Home: the art tile; a button (Play and the pills next to it). */
    static final int ART = 400;
    static int BUTTON_H = 96;
    /** The art tile on a narrow stage, above the title (Widgets.HeroRow). */
    static final int ART_COMPACT = 240;
    /** The quiet right column of a list screen (the focused row's description). */
    static final int DESC_W = 600;
    /** The new interface's plates and buttons: their corner, and the focus frame around them (its gap and line). */
    static final int PLATE_RADIUS = 22, FRAME_GAP = 6, FRAME_W = 6;
    /** An overlay's corner (the in-game menu's flash and overlay pills keep their own). */
    static final int RADIUS = 22;

    // ---- The new interface: sizes that follow the screen -----------------------------------------------------------
    // docs/android/app-shell.md « The new interface ». Set before the views are built (fit), like the colours.

    /** The least height of what a finger touches, in dp, and the most design pixels it may ask for. */
    static final int TOUCH_DP = 48, TOUCH_MAX = 156;
    /** The stage's design width on a screen held upright. */
    static final int PORTRAIT_W = 1080;
    /** The new interface is on; portrait: its stage stands upright now. */
    static boolean newUi, portrait;

    /** The narrowest stage for a window of w x h pixels: PORTRAIT_W upright (new interface), else DESIGN_MIN_W. */
    static int minW(int w, int h) {
        return newUi && upright(w, h) ? PORTRAIT_W : DESIGN_MIN_W;
    }

    private static boolean upright(int w, int h) {
        return h > w * 1.2f;   // a square screen stays a landscape stage
    }

    /**
     * The sizes for a window of w x h pixels (cutout left out) at density: today's in the interface of before; in the
     * new one, rows, buttons, tabs and hints are at least TOUCH_DP tall for real, whatever the screen's size.
     */
    static void fit(boolean on, int w, int h, float density) {
        newUi = on;
        portrait = on && upright(w, h);
        int touch = 0;
        if (on) {
            float scale = Math.min(Math.max(1, w) / (float)minW(w, h), Math.max(1, h) / (float)DESIGN_H);
            touch = Math.min(TOUCH_MAX, (int)Math.ceil(TOUCH_DP * density / scale));
        }
        ROW_H = Math.max(88, touch);
        BUTTON_H = Math.max(96, touch);
        TOP_BAR_H = Math.max(96, touch);
        FOOTER_H = Math.max(72, touch);
        T_SMALL = on ? T_BODY : 24;
        MARGIN_X = portrait ? S5 : 96;
    }

    /** fit() for the activity's window as it is now. */
    static void fit(android.app.Activity a, boolean on) {
        android.view.WindowMetrics m = a.getWindowManager().getCurrentWindowMetrics();
        android.graphics.Insets i = m.getWindowInsets().getInsets(android.view.WindowInsets.Type.displayCutout());
        fit(on, m.getBounds().width() - i.left - i.right, m.getBounds().height() - i.top - i.bottom,
            a.getResources().getDisplayMetrics().density);
    }

    // ---- Motion -------------------------------------------------------------------------------------------------
    /** A new screen fades in and slides in from the side it comes from (ANIM_SLIDE design pixels). */
    static final long ANIM_SCREEN_MS = 150;
    static final int ANIM_SLIDE = 40;
    /** The focus highlight glides from the row it leaves to the row it reaches. */
    static final long ANIM_GLIDE_MS = 150;
    /** A row's own focus change (title brightness, scale). */
    static final long ANIM_FOCUS_MS = 140;
    /** A setting's value pulses when it changes. */
    static final long ANIM_TICK_MS = 160;
    /** The focused row is drawn this much bigger. */
    static final float FOCUS_SCALE = 1.02f;

    /** A text view in design pixels. */
    static TextView text(Context c, float size, Typeface face, int color) {
        return styled(new TextView(c), size, face, color);
    }

    static TextView styled(TextView t, float size, Typeface face, int color) {
        t.setTextSize(TypedValue.COMPLEX_UNIT_PX, size);
        t.setTypeface(face);
        t.setTextColor(color);
        t.setIncludeFontPadding(false);
        return t;
    }

    static TextView text(Context c, float size, Typeface face, int color, CharSequence s) {
        TextView t = text(c, size, face, color);
        t.setText(s);
        return t;
    }

    /** A group label (a Storage game's name): Small, sentence case, TEXT_DIM. */
    static TextView label(Context c, CharSequence s) {
        return text(c, T_SMALL, MEDIUM, TEXT_DIM, s);
    }


    static TextView oneLine(TextView t) {
        t.setSingleLine(true);
        t.setEllipsize(TextUtils.TruncateAt.END);
        return t;
    }

    static TextView body(Context c, CharSequence s) {
        TextView t = text(c, T_BODY, REGULAR, TEXT_DIM, s);
        t.setLineSpacing(0, 1.3f);
        return t;
    }
}
