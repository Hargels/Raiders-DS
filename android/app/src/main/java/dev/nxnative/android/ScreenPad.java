// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.view.HapticFeedbackConstants;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;

/**
 * A whole controller on the second screen, for a player without one: two sticks that start where the thumb lands, the direction pad and every button. It is a controller of its own to the host
 * (Native.deviceAdded), so it takes the next free player as a paired one would, and joins a game's controller screen with L and R. Nothing is pressed while it is not plugged in
 */
final class ScreenPad extends View {
    /** Where its input goes: the running game, or a test's list */
    interface Host { int plug(int device, String name); void unplug(int device); boolean key(int device, int code, boolean down); void axes(int device, int[] axes, float[] values); int player(int device); }
    static final Host GAME = new Host() {
        @Override public int plug(int d, String n) { return Native.deviceAdded(d, n, false); }   // (by position, as the controllers it may share the player with: SoloPads)
        @Override public void unplug(int d) { Native.deviceRemoved(d); }
        @Override public boolean key(int d, int c, boolean down) { return Native.key(d, c, down); }
        @Override public void axes(int d, int[] a, float[] v) { Native.axes(d, a, v); }
        @Override public int player(int d) { return Native.devicePlayer(d); }
    };
    static final int DEVICE = 1_000_001;   // (Android's own device IDs are small)
    private static final int[] AXES = {MotionEvent.AXIS_X, MotionEvent.AXIS_Y, MotionEvent.AXIS_Z, MotionEvent.AXIS_RZ};
    private static final int LEFT = -2, RIGHT = -3, IDLE = -1;   // what a finger holds when it is no button

    private static final class Key { final int code; final String name; final float x, y, r; final boolean wide; boolean down; Key(int code, String name, float x, float y, float r, boolean wide) { this.code = code; this.name = name; this.x = x; this.y = y; this.r = r; this.wide = wide; } }
    /** x and y of the view's width and height, r of its width. The face buttons are Android's by their place: its B is on the right, where the Switch has A */
    private final Key[] keys = {
            new Key(KeyEvent.KEYCODE_BUTTON_L2, "ZL", .09f, .10f, .065f, true), new Key(KeyEvent.KEYCODE_BUTTON_L1, "L", .245f, .10f, .065f, true),
            new Key(KeyEvent.KEYCODE_BUTTON_SELECT, "\u2212", .41f, .10f, .040f, false), new Key(KeyEvent.KEYCODE_BUTTON_START, "+", .59f, .10f, .040f, false),
            new Key(KeyEvent.KEYCODE_BUTTON_R1, "R", .755f, .10f, .065f, true), new Key(KeyEvent.KEYCODE_BUTTON_R2, "ZR", .91f, .10f, .065f, true),
            new Key(KeyEvent.KEYCODE_BUTTON_Y, "X", .82f, .315f, .056f, false), new Key(KeyEvent.KEYCODE_BUTTON_A, "B", .82f, .605f, .056f, false),
            new Key(KeyEvent.KEYCODE_BUTTON_X, "Y", .70f, .46f, .056f, false), new Key(KeyEvent.KEYCODE_BUTTON_B, "A", .94f, .46f, .056f, false),
            new Key(KeyEvent.KEYCODE_DPAD_UP, "\u25B2", .39f, .70f, .037f, false), new Key(KeyEvent.KEYCODE_DPAD_DOWN, "\u25BC", .39f, .90f, .037f, false),
            new Key(KeyEvent.KEYCODE_DPAD_LEFT, "\u25C0", .30f, .80f, .037f, false), new Key(KeyEvent.KEYCODE_DPAD_RIGHT, "\u25B6", .48f, .80f, .037f, false),
            new Key(KeyEvent.KEYCODE_BUTTON_THUMBL, "LS", .08f, .88f, .040f, false), new Key(KeyEvent.KEYCODE_BUTTON_THUMBR, "RS", .92f, .88f, .040f, false)};
    private static final float LX = .19f, LY = .47f, RX = .70f, RY = .82f, THROW = .085f;   // the sticks' places at rest, and how far a thumb pushes one all the way

    private final Host host;
    private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF box = new RectF();
    private final int face, line, press, ink;
    private Typeface type = Typeface.DEFAULT_BOLD;
    private final int[] holds = new int[10];   // by pointer ID
    private final float[] ox = new float[2], oy = new float[2], sx = new float[2], sy = new float[2];
    private boolean plugged; boolean ticks = true;

    ScreenPad(Context c, Host host, int face, int line, int press, int ink) { super(c); this.host = host; this.face = face; this.line = line; this.press = press; this.ink = ink; java.util.Arrays.fill(holds, IDLE); setContentDescription("Controller for player 2"); }
    void type(Typeface t) { type = t; invalidate(); }

    boolean plugged() { return plugged; }
    /** The player it plays (1 to 8), 0 when it has none */
    int player() { int n = plugged ? host.player(DEVICE) : -1; return n + 1; }
    /** In or out; the player it got, 0 for none */
    int plug(boolean in) {
        if (in == plugged) return player();
        if (!in) { release(); plugged = false; host.unplug(DEVICE); invalidate(); return 0; }
        plugged = host.plug(DEVICE, "Second screen") >= 0; invalidate(); return player();
    }
    /** L and R together for a moment: how a controller joins on a game's controller screen */
    void join() {
        if (!plugged) return;
        host.key(DEVICE, KeyEvent.KEYCODE_BUTTON_L1, true); host.key(DEVICE, KeyEvent.KEYCODE_BUTTON_R1, true);
        postDelayed(() -> { if (plugged) { host.key(DEVICE, KeyEvent.KEYCODE_BUTTON_L1, false); host.key(DEVICE, KeyEvent.KEYCODE_BUTTON_R1, false); } }, 150);
    }
    /** Everything let go: the page left, the touch taken away */
    void release() {
        for (Key k : keys) if (k.down) { k.down = false; if (plugged) host.key(DEVICE, k.code, false); }
        java.util.Arrays.fill(holds, IDLE); boolean moved = false;
        for (int i = 0; i < 2; i++) { moved |= sx[i] != 0 || sy[i] != 0; sx[i] = sy[i] = 0; ox[i] = oy[i] = 0; }
        if (moved) sticks(); invalidate();
    }
    private void sticks() { if (plugged) host.axes(DEVICE, AXES, new float[] {sx[0], sy[0], sx[1], sy[1]}); }

    private int keyAt(float x, float y) {   // the nearest button whose reach the finger is in, a little wider than it is drawn
        float w = getWidth(), h = getHeight(), best = 1.35f; int at = IDLE;
        for (int i = 0; i < keys.length; i++) { Key k = keys[i]; float dx = Math.abs(x - k.x * w), dy = Math.abs(y - k.y * h), r = k.r * w, d = k.wide ? Math.max(dx / r, dy / (r * .8f)) : (float) Math.hypot(dx, dy) / r; if (d < best) { best = d; at = i; } }
        return at;
    }
    private void press(int i, boolean down) {
        Key k = keys[i]; if (k.down == down) return; k.down = down; host.key(DEVICE, k.code, down);
        if (down && ticks) performHapticFeedback(HapticFeedbackConstants.KEYBOARD_TAP);
    }
    private boolean held(int i) { for (int h : holds) if (h == i) return true; return false; }

    @Override public boolean onTouchEvent(MotionEvent e) {
        if (!plugged) return false;
        int a = e.getActionMasked(), n = e.getActionIndex(), id = e.getPointerId(n);
        if (a == MotionEvent.ACTION_CANCEL) { release(); return true; }
        if (a == MotionEvent.ACTION_DOWN || a == MotionEvent.ACTION_POINTER_DOWN) {
            if (id >= holds.length) return true;
            float x = e.getX(n), y = e.getY(n); int k = keyAt(x, y);
            if (k >= 0) { holds[id] = k; press(k, true); }
            else { int s = x < getWidth() * .55f ? 0 : 1; if (!held(s == 0 ? LEFT : RIGHT)) { holds[id] = s == 0 ? LEFT : RIGHT; ox[s] = x; oy[s] = y; sx[s] = sy[s] = 0; } }
        } else if (a == MotionEvent.ACTION_MOVE) {
            boolean moved = false;
            for (int i = 0; i < e.getPointerCount(); i++) {
                int q = e.getPointerId(i); if (q >= holds.length) continue; int h = holds[q]; float x = e.getX(i), y = e.getY(i);
                if (h == LEFT || h == RIGHT) {
                    int s = h == LEFT ? 0 : 1; float r = THROW * getWidth(), dx = (x - ox[s]) / r, dy = (y - oy[s]) / r, d = (float) Math.hypot(dx, dy);
                    if (d > 1) { ox[s] += (dx - dx / d) * r; oy[s] += (dy - dy / d) * r; dx /= d; dy /= d; }   // past its end the stick comes along, so turning back answers at once
                    sx[s] = dx; sy[s] = dy; moved = true;
                } else if (h >= 0) { int k = keyAt(x, y); if (k >= 0 && k != h) { holds[q] = k; if (!held(h)) press(h, false); press(k, true); } }   // a thumb rolled from one button onto the next
            }
            if (moved) sticks();
        } else if (a == MotionEvent.ACTION_UP || a == MotionEvent.ACTION_POINTER_UP) {
            int h = id < holds.length ? holds[id] : IDLE; if (id < holds.length) holds[id] = IDLE;
            if (h >= 0) { if (!held(h)) press(h, false); }
            else if (h == LEFT || h == RIGHT) { int s = h == LEFT ? 0 : 1; sx[s] = sy[s] = 0; sticks(); }
            if (a == MotionEvent.ACTION_UP) release();
        }
        invalidate(); return true;
    }
    @Override protected void onDetachedFromWindow() { release(); super.onDetachedFromWindow(); }

    @Override protected void onDraw(Canvas c) {
        float w = getWidth(), h = getHeight(), th = w * .0045f; p.setTypeface(type); p.setTextAlign(Paint.Align.CENTER); int dim = plugged ? 255 : 95;
        for (int i = 0; i < 2; i++) {
            boolean on = held(i == 0 ? LEFT : RIGHT); float x = on ? ox[i] : (i == 0 ? LX : RX) * w, y = on ? oy[i] : (i == 0 ? LY : RY) * h, r = (i == 0 ? .13f : .095f) * w, k = THROW * w;
            p.setStyle(Paint.Style.FILL); p.setColor(face); p.setAlpha(dim * 3 / 5); c.drawCircle(x, y, r, p); p.setStyle(Paint.Style.STROKE); p.setStrokeWidth(th); p.setColor(line); p.setAlpha(dim); c.drawCircle(x, y, r, p);
            p.setStyle(Paint.Style.FILL); p.setColor(on ? press : line); p.setAlpha(dim); c.drawCircle(x + sx[i] * k, y + sy[i] * k, r * .46f, p);
        }
        for (Key k : keys) {
            float x = k.x * w, y = k.y * h, r = k.r * w;
            p.setStyle(Paint.Style.FILL); p.setColor(k.down ? press : face); p.setAlpha(dim); if (k.wide) { box.set(x - r, y - r * .62f, x + r, y + r * .62f); c.drawRoundRect(box, r * .4f, r * .4f, p); } else c.drawCircle(x, y, r, p);
            p.setStyle(Paint.Style.STROKE); p.setStrokeWidth(th); p.setColor(line); p.setAlpha(dim); if (k.wide) c.drawRoundRect(box, r * .4f, r * .4f, p); else c.drawCircle(x, y, r, p);
            p.setStyle(Paint.Style.FILL); p.setColor(k.down ? face : ink); p.setAlpha(dim); p.setTextSize(r * (k.wide ? .62f : k.name.length() > 1 ? .72f : .95f)); c.drawText(k.name, x, y - (p.ascent() + p.descent()) / 2, p);
        }
    }
}
