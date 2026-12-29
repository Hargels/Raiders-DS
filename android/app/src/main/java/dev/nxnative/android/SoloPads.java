// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import java.util.Arrays;
import java.util.HashMap;
import java.util.HashSet;
import java.util.Map;
import java.util.Set;
import java.util.TreeSet;

/**
 * One controller for the two players of a game that wants two (Orbitals). The controller stays player 1's to the host, and a second one that exists only here (ScreenPad.DEVICE) is player 2's;
 * what the player presses goes to one of them, or to both:
 *  SWITCH    to one at a time, and a tap of a button (or the companion's) changes which; held longer, that button is the game's as ever. What was held at that moment stays held for the one left
 *            behind, until the player comes back to them. While both sticks are clicked in, both get everything
 *  TOGETHER  to both, so they walk and press as one
 *  THUMBS    the left half of the controller to the first, the right half to the second: each half's stick walks, its four buttons are A, B, X and Y, its trigger ZR and its shoulder ZL
 * While both sit in the ship, SWITCH can give them a half each (seats): the left stick flies (it turns the ship too, which is the camera stick in the game) and the right one aims, ZL is the pilot's ZR and ZR the gunner's, L and R their
 * ZL, A, B, X and Y the pilot's and the arrows the gunner's
 * Off, everything passes as it came. No Android classes (the numbers are KeyEvent's and MotionEvent's): SoloPadsJvmTest
 */
final class SoloPads {
    static final int OFF = 0, SWITCH = 1, TOGETHER = 2, THUMBS = 3;
    static final int UP = 19, DOWN = 20, LEFT = 21, RIGHT = 22, A = 96, B = 97, X = 99, Y = 100, L1 = 102, R1 = 103, L2 = 104, R2 = 105, L3 = 106, R3 = 107, MINUS = 109;
    static final int AX = 0, AY = 1, AZ = 11, ARX = 12, ARY = 13, ARZ = 14, HATX = 15, HATY = 16, LT = 17, RT = 18, GAS = 22, BRAKE = 23;

    interface Out { boolean key(int device, int code, boolean down); boolean axes(int device, int[] axes, float[] values); }
    interface Later { void in(int ms, Runnable r); }
    static int LOOK = 900; private long tapSince;   // ms: R held longer than that and let go is no swap
    static final int TAP = 260;   // ms: a shorter press of the swap button is a tap

    private final Out out; private final Later later; private final int second;
    private int mode = OFF, main = Integer.MIN_VALUE, button = MINUS; private boolean on2, keep = true, both, tapping, passed; private int presses;   // both: the sticks are clicked in; tapping: the swap button is down and may still be a tap; passed: it was held and went to the game
    /** A button of the player's going down or up, and when (ms, the clock of SystemClock.uptimeMillis): the waiting one repeats them where the player pressed them */
    static final class Press { final int code; final boolean down; final long at; Press(int code, boolean down, long at) { this.code = code; this.down = down; this.at = at; } }
    private final java.util.ArrayDeque<Press> presses2 = new java.util.ArrayDeque<>(); private final Set<Integer> noted = new HashSet<>(); private final float[] pull = {0, 0};   // pull: the triggers (LT, RT) the waiting one pulls by itself
    private void note(int code, boolean d) { if (d ? !noted.add(code) : !noted.remove(code)) return; presses2.add(new Press(code, d, System.nanoTime() / 1000000)); while (presses2.size() > 64) presses2.poll(); }
    /** Whether the player holds that button now */
    synchronized boolean holds(int code) { return noted.contains(code); }
    /** What came since the last call */
    synchronized java.util.List<Press> said() { java.util.List<Press> l = new java.util.ArrayList<>(presses2); presses2.clear(); return l; }
    private int pilot = -1;   // which player flies while both seats are the one controller's; -1: not now
    synchronized int pilot() { return pilot; }
    /** player: 0 or 1 flies and the other has the gun, -1 as before. What is held is let go: it would be someone else's */
    synchronized void seats(int player) { if (mode != SWITCH) player = -1; if (player == pilot) return; release(); pilot = player; changed.run(); }
    /** In the seats: which player a button is for and which it is */
    private int[] seat(int c) {
        int gun = 1 - pilot; switch (c) {
            case L2: return new int[] {pilot, R2}; case L1: return new int[] {pilot, L2}; case R2: return new int[] {gun, R2}; case R1: return new int[] {gun, L2};
            case A: case B: case X: case Y: return new int[] {pilot, c}; case DOWN: return new int[] {gun, A}; case RIGHT: return new int[] {gun, B}; case LEFT: return new int[] {gun, X}; case UP: return new int[] {gun, Y}; case R3: return new int[] {gun, R3}; default: return new int[] {pilot, c};
        }
    }
    private final Set<Integer> down = new HashSet<>();   // what the fingers hold now
    @SuppressWarnings("unchecked") private final Set<Integer>[] sent = new Set[] {new TreeSet<Integer>(), new TreeSet<Integer>()};   // what each player holds in the game
    private final Set<Integer> left = new HashSet<>();   // what the waiting one held before both moved
    private int[] axes = {}; private float[] last = {}; private final float[] parked = {0, 0}; private final boolean[] mute = {false, false};   // the triggers (LT, RT): what the one left behind keeps, and which the other does not get before it is let go
    private java.util.function.IntConsumer orders = null; private final Set<Integer> eaten = new HashSet<>(); private boolean hatAway;   // an arrow with the swap button down is an order for the waiting one, not the game's
    private Runnable changed = () -> {}; private int pressed = -1; private long pressedAt;   // the last button the player pressed (OrbitalsPartner learns the one that jumps)

    SoloPads(Out out, int second, Later later) { this.out = out; this.second = second; this.later = later; }
    synchronized int mode() { return mode; }
    synchronized boolean second() { return on2; }
    synchronized boolean both() { return mode == TOGETHER || mode == SWITCH && both; }
    /** What the one left behind still holds, by name; "" for nothing */
    synchronized String kept() {
        if (mode != SWITCH || both) return ""; Set<String> n = new java.util.LinkedHashSet<>(); for (int k : sent[on2 ? 0 : 1]) n.add(name(k)); if (parked[0] > .3f) n.add("ZL"); if (parked[1] > .3f) n.add("ZR"); return String.join(" + ", n);
    }
    static String name(int k) { switch (k) { case A: return "B"; case B: return "A"; case X: return "Y"; case Y: return "X"; case L1: return "L"; case R1: return "R"; case L2: return "ZL"; case R2: return "ZR"; case L3: return "LS"; case R3: return "RS"; case MINUS: return "\u2212"; case UP: return "Up"; case DOWN: return "Down"; case LEFT: return "Left"; case RIGHT: return "Right"; default: return "+"; } }
    synchronized void onChange(Runnable r) { changed = r == null ? () -> {} : r; }
    synchronized void onOrder(java.util.function.IntConsumer o) { orders = o; }   // UP (follow), DOWN (stay), RIGHT (come), LEFT (use) or TAG, whatever button they are on
    // ---------- Shortcuts: what is told to the waiting one, and with which button: together with the swap button, or (+ ALONE) by itself ----------
    static final int TAG = 1000, ALONE = 4096; static final int[] ORDERS = {TAG, UP, DOWN, RIGHT, LEFT}; private final Map<Integer, Integer> cuts = new HashMap<>(); { cuts(""); }
    /** "order=button,…"; an order that is not in it has its own first one: tag the game's A, the rest the arrows */
    synchronized void cuts(String s) {
        cuts.clear(); for (int o : ORDERS) cuts.put(o == TAG ? B : o, o); if (s == null) return; for (String k : s.split(",")) { String[] w = k.split("="); try { if (w.length == 2) cut(Integer.parseInt(w[0]), Integer.parseInt(w[1])); } catch (NumberFormatException ignored) { /* not one of them */ } }
    }
    /** That order on that button; the order that was there takes the other's place */
    synchronized void cut(int o, int button) { boolean known = false; for (int k : ORDERS) known |= k == o; int was = on(o); if (!known || !may(button & ~ALONE) || was == button) return; Integer other = cuts.remove(button); cuts.remove(was); cuts.put(button, o); if (other != null) cuts.put(was, other); }
    synchronized int on(int o) { for (Map.Entry<Integer, Integer> e : cuts.entrySet()) if (e.getValue() == o) return e.getKey(); return -1; }
    synchronized String cuts() { StringBuilder b = new StringBuilder(); for (int o : ORDERS) b.append(b.length() > 0 ? "," : "").append(o).append('=').append(on(o)); return b.toString(); }
    private static boolean may(int c) { return c >= UP && c <= RIGHT || c == A || c == B || c == X || c == Y || c == L1 || c == R1 || c == L3 || c == R3 || c == MINUS; }
    private java.util.function.IntConsumer caught;
    /** The next button pressed is told here and goes nowhere else; null: no longer */
    synchronized void onNext(java.util.function.IntConsumer c) { caught = c; }
    private boolean caught(int c) {   // by itself only what the game can spare: the shoulders, the sticks and minus
        if (c == button) { tapping = false; return true; } if (!may(c)) return false; boolean held = button != 0 && down.contains(button), one = !held && (c == L1 || c == R1 || c == L3 || c == R3 || c == MINUS); if (!held && !one && button == 0) return true; java.util.function.IntConsumer t = caught; caught = null; t.accept(one ? c + ALONE : c); return true;
    }
    /** Whether the button for the orders is held */
    synchronized boolean asks() { return mode == SWITCH && button != 0 && swaps(button) && down.contains(button); }
    private boolean carry;
    /** Afloat the boost goes over with the finger that is on it: who is taken over flies on, who is left does not */
    synchronized void carry(boolean on) { carry = on; }
    synchronized void button(int code) { button = code; }   // 0: none, the companion's alone
    private boolean free = true;
    /** Whether the game is being played: R is the menus' own (it joins, and picks Omura), so it swaps only then */
    synchronized void playing(boolean p) { free = p; }
    private boolean swaps(int code) { return code == button && (code != R1 || free); }
    synchronized void keep(boolean k) { keep = k; }
    synchronized void mode(int m) { if (m == mode) return; release(); mode = m; pilot = -1; on2 = false; changed.run(); }

    /** Everything let go for both, the fingers' own state too: the in-game panel takes the controller, the game stops */
    synchronized void release() {
        for (int p = 0; p < 2; p++) { int d = p == 0 ? main : second; for (int k : sent[p]) if (p == 1 || main != Integer.MIN_VALUE) out.key(d, k, false); sent[p].clear(); }
        if (axes.length > 0) { float[] z = new float[axes.length]; if (main != Integer.MIN_VALUE) out.axes(main, axes, z); if (mode != OFF) out.axes(second, axes, z); }
        both = tapping = passed = false; down.clear(); last = new float[axes.length]; Arrays.fill(parked, 0); Arrays.fill(pull, 0); presses2.clear(); noted.clear(); Arrays.fill(mute, false);
    }
    /** A controller went: the next one used takes its place */
    synchronized void gone(int device) { if (device == main) { release(); main = Integer.MIN_VALUE; } }
    private boolean send(int p, int k, boolean d) { if (d ? !sent[p].add(k) : !sent[p].remove(k)) return true; return out.key(p == 0 ? main : second, k, d); }
    /** Only the first controller that is used is shared; another real one plays as it always does */
    private boolean mine(int device) { if (mode == OFF || device == second) return false; if (main == Integer.MIN_VALUE) main = device; return main == device; }

    synchronized boolean key(int device, int code, boolean d) {
        if (!mine(device)) return out.key(device, code, d);
        if (d) { if (!down.add(code)) return true; pressed = code; pressedAt = System.nanoTime(); } else down.remove(code);
        if (eaten.remove(code) && !d) return true;
        if (d && caught != null && mode == SWITCH && caught(code)) { eaten.add(code); return true; }
        if (pilot >= 0) { if (code == button && code != R1) return true; int[] t = seat(code); return send(t[0], t[1], d); }   // (the swap button rests: there is nobody to swap to)
        if (mode == SWITCH) {
            if (d && order(code)) { eaten.add(code); return true; }
            boolean stick = code == L3 || code == R3;
            if (stick && d && down.contains(L3) && down.contains(R3)) { tapping = false; for (int k : new int[] {L3, R3}) send(on2 ? 1 : 0, k, false); together(true); return true; }
            if (both) { if (stick) { if (!d) together(false); return true; } send(0, code, d); return send(1, code, d); }
            if (swaps(code) || code == button && !d && tapping) {
                if (d) { tapSince = System.nanoTime(); tapping = true; passed = false; int n = ++presses; if (code != R1) later.in(TAP, () -> held(n)); return true; }
                if (tapping) { tapping = false; if (code == R1 && System.nanoTime() - tapSince > LOOK * 1000000L) return true; change(); return true; }   // (held to see what a tag would take, and let go: no change)
                if (!passed) return true; passed = false;   // (held: its release goes to the game below)
            }
            note(code, d); int p = on2 ? 1 : 0; if (d) return send(p, code, true); if (sent[p].contains(code)) return send(p, code, false); return true;   // (let go after a change: the one left behind keeps it)
        }
        if (mode == TOGETHER) { send(0, code, d); return send(1, code, d); }
        int[] t = half(code); return t == null ? send(0, code, d) : send(t[0], t[1], d);
    }
    /** A button that is an order, with the swap button down or by itself: true when it was one */
    private boolean order(int code) {
        if (orders == null || both || code == button || code == L3 && down.contains(R3) || code == R3 && down.contains(L3)) return false; boolean held = button != 0 && swaps(button) && down.contains(button); Integer o = held ? cuts.get(code) : null; if (o == null && free) o = cuts.get(code + ALONE); if (o == null) return false; if (held) tapping = false; orders.accept(o); return true;
    }
    private synchronized void held(int n) { if (!tapping || n != presses || mode != SWITCH) return; tapping = false; passed = true; send(on2 ? 1 : 0, button, true); }
    /** Both sticks clicked in, or let go: the waiting one joins with what is pressed now, and then rests again with only what they were left holding */
    private void together(boolean on) {
        if (both == on) return; both = on; int w = on2 ? 0 : 1, dev = w == 0 ? main : second;
        if (on) { left.clear(); left.addAll(sent[w]); for (int k : new HashSet<>(down)) if (k != L3 && k != R3) send(w, k, true); if (axes.length > 0) out.axes(dev, axes, last.clone()); }
        else { for (int k : new HashSet<>(sent[w])) if (!left.contains(k)) send(w, k, false); if (axes.length > 0) out.axes(dev, axes, rest()); }
        changed.run();
    }
    private float[] rest() { float[] r = new float[axes.length]; put(r, LT, BRAKE, Math.max(parked[0], pull[0])); put(r, RT, GAS, Math.max(parked[1], pull[1])); return r; }
    /** Which player and which button a button of either half is; null for + and −, which stay the first's */
    static int[] half(int c) {
        switch (c) {
            case DOWN: return new int[] {0, A}; case RIGHT: return new int[] {0, B}; case LEFT: return new int[] {0, X}; case UP: return new int[] {0, Y}; case L1: return new int[] {0, L2}; case L2: return new int[] {0, R2}; case L3: return new int[] {0, L3};
            case A: case B: case X: case Y: return new int[] {1, c}; case R1: return new int[] {1, L2}; case R2: return new int[] {1, R2}; case R3: return new int[] {1, L3}; default: return null;
        }
    }
    // ---------- The waiting one walks by itself (OrbitalsPartner) ----------
    synchronized int pressed() { return pressed; }
    synchronized long pressedAgo() { return (System.nanoTime() - pressedAt) / 1000000; }
    /** Which device is the waiting one's; -1 when nobody waits, or their controller is not known yet */
    private int waiting() { int w = on2 ? 0 : 1; return mode != SWITCH || both || pilot >= 0 || w == 0 && main == Integer.MIN_VALUE ? -1 : w; }
    /** The waiting one's walking stick (y up is negative) and the camera's; a trigger they were left holding stays. False when nobody waits */
    synchronized boolean drive(float x, float y, float lx, float ly) {
        int w = waiting(); if (w < 0) return false; if (axes.length == 0) { axes = new int[] {AX, AY, AZ, ARZ}; last = new float[4]; }
        boolean z = has(AZ); float[] r = rest(); put(r, AX, AX, x); put(r, AY, AY, y); put(r, z ? AZ : ARX, z ? AZ : ARX, lx); put(r, z ? ARZ : ARY, z ? ARZ : ARY, ly); return out.axes(w == 0 ? main : second, axes, r);
    }
    synchronized boolean drive(int code, boolean d) { int w = waiting(); if (code == L2 || code == R2) pull[code == L2 ? 0 : 1] = d && w >= 0 ? 1 : 0; return w >= 0 && (d || sent[w].contains(code)) && send(w, code, d); }
    /** The player's walking stick (x, y; up is negative) */
    synchronized float[] stick() { return axes.length == 0 ? new float[2] : new float[] {value(AX), value(AY)}; }
    /** What the waiting one was left holding, let go */
    synchronized void drop() { int w = waiting(); if (w < 0) return; for (int k : new HashSet<>(sent[w])) send(w, k, false); Arrays.fill(parked, 0); if (axes.length > 0) out.axes(w == 0 ? main : second, axes, rest()); }
    /** The other player's turn */
    synchronized void change() {
        if (mode != SWITCH || both || pilot >= 0) return; int from = on2 ? 1 : 0, to = 1 - from; Arrays.fill(pull, 0); presses2.clear(); noted.clear();
        if (!keep) for (int k : new HashSet<>(sent[from])) send(from, k, false);
        for (int k : new HashSet<>(sent[to])) if (!down.contains(k)) send(to, k, false);   // back with the one who was holding: what is not held by a finger is let go
        if (carry && down.contains(A)) { send(from, A, false); send(to, A, true); }
        float lt = at(last, LT, BRAKE), rt = at(last, RT, GAS); float[] had = parked.clone(); parked[0] = keep && lt > .3f && !mute[0] ? lt : 0; parked[1] = keep && rt > .3f && !mute[1] ? rt : 0;
        mute[0] = lt > .3f && had[0] <= .3f; mute[1] = rt > .3f && had[1] <= .3f; on2 = !on2;
        if (axes.length > 0) { out.axes(from == 0 ? main : second, axes, rest()); out.axes(to == 0 ? main : second, axes, masked(last)); }
        changed.run();
    }
    private float at(float[] v, int a, int b) { float m = 0; for (int i = 0; i < axes.length && i < v.length; i++) if (axes[i] == a || axes[i] == b) m = Math.max(m, v[i]); return m; }
    private void put(float[] v, int a, int b, float x) { for (int i = 0; i < axes.length; i++) if (axes[i] == a || axes[i] == b) v[i] = x; }
    private float[] masked(float[] v) { float[] o = v.clone(); if (mute[0]) put(o, LT, BRAKE, 0); if (mute[1]) put(o, RT, GAS, 0); return o; }

    synchronized boolean axes(int device, int[] have, float[] values) {
        if (!mine(device)) return out.axes(device, have, values);
        axes = have; last = Arrays.copyOf(values, have.length);
        if (pilot >= 0) {
            boolean z = has(AZ); float[] f = new float[have.length], g = new float[have.length]; // the ship turns with the pilot's camera stick: the left stick to the side turns, gently near the middle, and moves sideways a little; with the dodge button held it is all sideways, so a dodge goes there
            float side = value(AX), more = Math.max(0, Math.abs(side) - .14f) / .86f, turn = down.contains(X) ? 0 : Math.signum(side) * more * (float) Math.sqrt(more) * .7f; put(f, AX, AX, down.contains(X) ? side : side * .3f); put(f, AY, AY, value(AY)); put(f, z ? AZ : ARX, z ? AZ : ARX, turn); put(f, RT, GAS, at(last, LT, BRAKE)); put(g, z ? AZ : ARX, z ? AZ : ARX, value(z ? AZ : ARX)); put(g, z ? ARZ : ARY, z ? ARZ : ARY, value(z ? ARZ : ARY)); put(g, RT, GAS, at(last, RT, GAS));
            if (has(HATX)) { float x = value(HATX), y = value(HATY); int[] c = {LEFT, RIGHT, UP, DOWN}; boolean[] on = {x < -.5f, x > .5f, y < -.5f, y > .5f}; for (int i = 0; i < 4; i++) if (!down.contains(c[i])) { int[] t = seat(c[i]); send(t[0], t[1], on[i]); } }
            out.axes(pilot == 0 ? second : main, have, g); return out.axes(pilot == 0 ? main : second, have, f);
        }
        if (mode == SWITCH && has(HATX)) {   // (the arrows as an axis)
            float x = value(HATX), y = value(HATY); boolean out = Math.abs(x) > .5f || Math.abs(y) > .5f; if (!out) hatAway = false; else if (!hatAway) { int c = y < -.5f ? UP : y > .5f ? DOWN : x < 0 ? LEFT : RIGHT; hatAway = caught != null && caught(c) || order(c); }
            if (hatAway) { put(last, HATX, HATX, 0); put(last, HATY, HATY, 0); }
        }
        if (mode == SWITCH) { if (at(last, LT, BRAKE) < .2f) mute[0] = false; if (at(last, RT, GAS) < .2f) mute[1] = false; if (!both) for (int i = 0; i < 2; i++) { float v = mute[i] ? 0 : i == 0 ? at(last, LT, BRAKE) : at(last, RT, GAS); int c = i == 0 ? L2 : R2; if (v > .5f) note(c, true); else if (v < .3f && !down.contains(c)) note(c, false); } if (both) out.axes(on2 ? main : second, have, last.clone()); return out.axes(on2 ? second : main, have, masked(last)); }
        if (mode == TOGETHER) { out.axes(second, have, last.clone()); return out.axes(main, have, last.clone()); }
        // each half: its stick is the left one, its trigger the right one; the direction pad as buttons when the controller has it as an axis
        boolean z = has(AZ); float[] l = {value(AX), value(AY), at(last, LT, BRAKE)}, r = {value(z ? AZ : ARX), value(z ? ARZ : ARY), at(last, RT, GAS)}; int[] a = {AX, AY, RT};
        if (has(HATX)) { hat(LEFT, value(HATX) < -.5f); hat(RIGHT, value(HATX) > .5f); hat(UP, value(HATY) < -.5f); hat(DOWN, value(HATY) > .5f); }
        out.axes(second, a, r); return out.axes(main, a, l);
    }
    private void hat(int code, boolean d) { int[] t = half(code); send(t[0], t[1], d); }
    private boolean has(int a) { for (int x : axes) if (x == a) return true; return false; }
    private float value(int a) { for (int i = 0; i < axes.length; i++) if (axes[i] == a) return last[i]; return 0; }
}
