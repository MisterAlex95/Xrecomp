package fr.adserver.xrecomp;

import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;

/**
 * What the player presses on the pad, for the bottom screen's panels: noted as the events go by, never taken. The
 * names are the pad's own (A is the button Android calls A), whatever the game makes of them.
 */
final class PadWatch {
    static final int A = 1, B = 1 << 1, X = 1 << 2, Y = 1 << 3, L1 = 1 << 4, R1 = 1 << 5, SELECT = 1 << 6, START = 1 << 7,
                     L3 = 1 << 8, R3 = 1 << 9, UP = 1 << 10, DOWN = 1 << 11, LEFT = 1 << 12, RIGHT = 1 << 13,
                     L2 = 1 << 14, R2 = 1 << 15;
    private static final int[][] KEYS = {
        { KeyEvent.KEYCODE_BUTTON_A, A }, { KeyEvent.KEYCODE_BUTTON_B, B }, { KeyEvent.KEYCODE_BUTTON_X, X },
        { KeyEvent.KEYCODE_BUTTON_Y, Y }, { KeyEvent.KEYCODE_BUTTON_L1, L1 }, { KeyEvent.KEYCODE_BUTTON_R1, R1 },
        { KeyEvent.KEYCODE_BUTTON_SELECT, SELECT }, { KeyEvent.KEYCODE_BUTTON_START, START },
        { KeyEvent.KEYCODE_BUTTON_THUMBL, L3 }, { KeyEvent.KEYCODE_BUTTON_THUMBR, R3 },
        { KeyEvent.KEYCODE_DPAD_UP, UP }, { KeyEvent.KEYCODE_DPAD_DOWN, DOWN }, { KeyEvent.KEYCODE_DPAD_LEFT, LEFT },
        { KeyEvent.KEYCODE_DPAD_RIGHT, RIGHT }, { KeyEvent.KEYCODE_BUTTON_L2, L2 }, { KeyEvent.KEYCODE_BUTTON_R2, R2 } };
    private static final float PRESSED = 0.3f;

    private int keys, hat;
    /** Sticks -1..1, Y down; triggers 0..1. */
    float lx, ly, rx, ry, lt, rt;
    /** Goes up at every change: a panel draws again only then. */
    int version;

    /** Everything held now, the triggers and the cross as an axis too. */
    int held() {
        return keys | hat | (lt > PRESSED ? L2 : 0) | (rt > PRESSED ? R2 : 0);
    }

    void key(KeyEvent e) {
        if (e.getRepeatCount() > 0)
            return;
        for (int[] k : KEYS)
            if (k[0] == e.getKeyCode()) {
                int now = e.getAction() == KeyEvent.ACTION_DOWN ? keys | k[1] : keys & ~k[1];
                if (now != keys)
                    version++;
                keys = now;
                return;
            }
    }

    void motion(MotionEvent e) {
        if (!e.isFromSource(InputDevice.SOURCE_JOYSTICK))
            return;
        float hx = e.getAxisValue(MotionEvent.AXIS_HAT_X), hy = e.getAxisValue(MotionEvent.AXIS_HAT_Y);
        hat = (hx < -0.5f ? LEFT : hx > 0.5f ? RIGHT : 0) | (hy < -0.5f ? UP : hy > 0.5f ? DOWN : 0);
        lx = e.getAxisValue(MotionEvent.AXIS_X);
        ly = e.getAxisValue(MotionEvent.AXIS_Y);
        rx = e.getAxisValue(MotionEvent.AXIS_Z);
        ry = e.getAxisValue(MotionEvent.AXIS_RZ);
        // One pair or the other, by device.
        lt = Math.max(e.getAxisValue(MotionEvent.AXIS_LTRIGGER), e.getAxisValue(MotionEvent.AXIS_BRAKE));
        rt = Math.max(e.getAxisValue(MotionEvent.AXIS_RTRIGGER), e.getAxisValue(MotionEvent.AXIS_GAS));
        version++;
    }

    /** The window lost the pad: the releases go elsewhere. */
    void clear() {
        keys = hat = 0;
        lx = ly = rx = ry = lt = rt = 0;
        version++;
    }
}
