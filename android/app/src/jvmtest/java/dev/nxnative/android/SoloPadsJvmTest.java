// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.Locale;

/** One controller for two players: who gets what */
public final class SoloPadsJvmTest {
    private static final int P1 = 10, P2 = 99; private static final List<String> log = new ArrayList<>(); private static Runnable held;
    private static final int[] AX = {0, 1, 11, 14, 17, 18};
    private static SoloPads pads() {
        log.clear();
        return new SoloPads(new SoloPads.Out() {
            @Override public boolean key(int d, int c, boolean x) { log.add((d == P1 ? "1" : d == P2 ? "2" : "o") + (x ? "+" : "-") + c); return true; }
            @Override public boolean axes(int d, int[] a, float[] v) { StringBuilder b = new StringBuilder(d == P1 ? "1:" : d == P2 ? "2:" : "o:"); for (float f : v) b.append(String.format(Locale.ROOT, " %.1f", f)); log.add(b.toString()); return true; }
        }, P2, (ms, r) -> held = r);
    }
    private static void is(String what, String... want) { if (!log.equals(Arrays.asList(want))) throw new AssertionError(what + ": " + log + " for " + Arrays.asList(want)); log.clear(); }
    public static void main(String[] x) {
        SoloPads s = pads(); s.key(P1, SoloPads.A, true); s.key(P1, SoloPads.MINUS, true); is("off passes everything", "1+96", "1+109");
        s = pads(); s.mode(SoloPads.SWITCH); s.key(P1, SoloPads.B, true); s.key(P1, SoloPads.B, false); s.key(P1, SoloPads.MINUS, true); s.key(P1, SoloPads.MINUS, false); s.key(P1, SoloPads.B, true); s.key(P1, SoloPads.B, false); is("a change", "1+97", "1-97", "2+97", "2-97");
        s = pads(); s.mode(SoloPads.SWITCH); s.key(P1, SoloPads.R1, true); s.key(P1, SoloPads.MINUS, true); s.key(P1, SoloPads.MINUS, false); s.key(P1, SoloPads.R1, false); is("held through a change", "1+103"); if (!s.kept().equals("R")) throw new AssertionError(s.kept());
        s.key(P1, SoloPads.R1, true); s.key(P1, SoloPads.R1, false); is("the same button for the other", "2+103", "2-103"); s.key(P1, SoloPads.MINUS, true); s.key(P1, SoloPads.MINUS, false); if (!s.second()) is("let go on coming back", "1-103"); else throw new AssertionError("who");
        s = pads(); s.mode(SoloPads.SWITCH); s.key(P1, SoloPads.R1, true); s.change(); s.change(); is("still held on coming back"  , "1+103"); s.key(P1, SoloPads.R1, false); is("then let go", "1-103");
        s = pads(); s.keep(false); s.mode(SoloPads.SWITCH); s.key(P1, SoloPads.R1, true); s.change(); is("nothing kept", "1+103", "1-103");
        // sticks rest at a change, a pulled trigger stays with the one left behind and does not reach the other before it is let go
        // R, which only the menus use: swaps however long it was down, gives orders with the arrows, and is the menus' own while nothing is played; in the seats it is the gunner's
        { final List<Integer> said = new ArrayList<>(); s = pads(); held = null; s.button(SoloPads.R1); s.onOrder(said::add); s.mode(SoloPads.SWITCH); s.key(P1, SoloPads.R1, true); if (held != null) throw new AssertionError("waits for a long press"); s.key(P1, SoloPads.R1, false); is("R swaps"); if (!s.second()) throw new AssertionError("R did not swap");
          s.key(P1, SoloPads.R1, true); s.key(P1, SoloPads.UP, true); s.key(P1, SoloPads.UP, false); s.key(P1, SoloPads.R1, false); is("an order"); if (!s.second() || said.size() != 1) throw new AssertionError("R with an arrow: " + said);
          s.key(P1, SoloPads.R1, true); s.key(P1, SoloPads.R1, false); s.playing(false); s.key(P1, SoloPads.R1, true); s.key(P1, SoloPads.R1, false); is("the menus' own", "1+103", "1-103"); if (s.second()) throw new AssertionError("swapped in a menu"); s.playing(true); s.key(P1, SoloPads.R1, true); s.playing(false); s.key(P1, SoloPads.R1, false); is("begun in play"); if (!s.second()) throw new AssertionError("lost a swap");
          s.playing(true); s.change(); s.seats(0); log.clear(); s.key(P1, SoloPads.R1, true); s.key(P1, SoloPads.R1, false); is("the gunner's", "2+104", "2-104"); }
        s = pads(); s.mode(SoloPads.SWITCH); s.key(P1, SoloPads.R1, true); s.change(); is("left holding", "1+103"); s.drop(); is("and let go", "1-103"); if (!s.kept().isEmpty()) throw new AssertionError(s.kept());
        s = pads(); s.mode(SoloPads.SWITCH); s.axes(P1, AX, new float[] {1, 0, 0, 0, 0, 1}); s.change(); is("a trigger kept", "1: 1.0 0.0 0.0 0.0 0.0 1.0", "1: 0.0 0.0 0.0 0.0 0.0 1.0", "2: 1.0 0.0 0.0 0.0 0.0 0.0"); if (!s.kept().equals("ZR")) throw new AssertionError(s.kept());
        s.axes(P1, AX, new float[] {0, 0, 0, 0, 0, 1}); s.axes(P1, AX, new float[6]); s.axes(P1, AX, new float[] {0, 0, 0, 0, 0, 1}); is("the other's trigger", "2: 0.0 0.0 0.0 0.0 0.0 0.0", "2: 0.0 0.0 0.0 0.0 0.0 0.0", "2: 0.0 0.0 0.0 0.0 0.0 1.0");
        s.axes(P1, AX, new float[6]); log.clear(); s.change(); is("the trigger let go on coming back", "2: 0.0 0.0 0.0 0.0 0.0 0.0", "1: 0.0 0.0 0.0 0.0 0.0 0.0");
        // the swap button held longer is the game's; both sticks in move both, and the waiting one goes back to what they held
        s = pads(); s.button(SoloPads.L3); s.mode(SoloPads.SWITCH); s.key(P1, SoloPads.L3, true); held.run(); s.key(P1, SoloPads.L3, false); is("held", "1+106", "1-106"); if (s.second()) throw new AssertionError("a held press swapped"); Runnable old = held; s.key(P1, SoloPads.L3, true); s.key(P1, SoloPads.L3, false); old.run(); held.run(); is("a tap"); if (!s.second()) throw new AssertionError("a tap did not swap");
        s = pads(); s.button(SoloPads.L3); s.mode(SoloPads.SWITCH); s.key(P1, SoloPads.R1, true); s.change(); s.key(P1, SoloPads.R1, false); s.key(P1, SoloPads.L3, true); s.key(P1, SoloPads.R3, true); held.run(); s.key(P1, SoloPads.B, true); is("both sticks in", "1+103", "1+97", "2+97"); if (!s.both() || !s.second()) throw new AssertionError("both");
        s.key(P1, SoloPads.L3, false); s.key(P1, SoloPads.R3, false); s.key(P1, SoloPads.B, false); is("sticks out", "1-97", "2-97"); if (s.both() || !s.second() || !s.kept().equals("R")) throw new AssertionError("after both: " + s.kept());
        s = pads(); s.button(SoloPads.MINUS); s.mode(SoloPads.SWITCH); s.key(P1, SoloPads.R3, true); s.key(P1, SoloPads.L3, true); s.axes(P1, AX, new float[] {1, 0, 0, 0, 0, 0}); s.key(P1, SoloPads.L3, false); is("both walk", "1+107", "1-107", "2: 1.0 0.0 0.0 0.0 0.0 0.0", "1: 1.0 0.0 0.0 0.0 0.0 0.0", "2: 0.0 0.0 0.0 0.0 0.0 0.0");
        // both in the ship's seats: player 2 flies with the left half, player 1 aims with the right one, each on the stick the game wants it on
        s = pads(); s.button(SoloPads.L3); s.mode(SoloPads.SWITCH); s.axes(P1, AX, new float[] {1, 0, 0, 0, 0, 0}); s.key(P1, SoloPads.R1, true); log.clear(); s.seats(1); is("what was held is let go", "1-103", "1: 0.0 0.0 0.0 0.0 0.0 0.0", "2: 0.0 0.0 0.0 0.0 0.0 0.0"); s.key(P1, SoloPads.R1, false); is("and stays so");
        s.axes(P1, AX, new float[] {.5f, -1, .2f, .3f, 1, 0}); is("a stick each", "1: 0.0 0.0 0.2 0.3 0.0 0.0", "2: 0.2 -1.0 0.2 0.0 0.0 1.0"); s.key(P1, SoloPads.X, true); s.axes(P1, AX, new float[] {-1, 0, 0, 0, 0, 0}); s.key(P1, SoloPads.X, false); is("a dodge to the side", "2+99", "1: 0.0 0.0 0.0 0.0 0.0 0.0", "2: -1.0 0.0 0.0 0.0 0.0 0.0", "2-99"); s.axes(P1, AX, new float[] {-1, 0, 0, 0, 0, 0}); is("a turn", "1: 0.0 0.0 0.0 0.0 0.0 0.0", "2: -0.3 0.0 -0.7 0.0 0.0 0.0"); s.axes(P1, AX, new float[] {0, 0, 0, 0, 0, 1}); is("the gun's trigger", "1: 0.0 0.0 0.0 0.0 0.0 1.0", "2: 0.0 0.0 0.0 0.0 0.0 0.0");
        s.key(P1, SoloPads.L2, true); s.key(P1, SoloPads.R2, true); s.key(P1, SoloPads.L1, true); s.key(P1, SoloPads.R1, true); s.key(P1, SoloPads.X, true); s.key(P1, SoloPads.DOWN, true); is("the buttons", "2+105", "1+105", "2+104", "1+104", "2+99", "1+96"); s.key(P1, SoloPads.L3, true); s.key(P1, SoloPads.L3, false); s.change(); is("no swap there"); if (s.drive(1, 0, 0, 0)) throw new AssertionError("nobody waits in the ship");
        s.seats(-1); log.clear(); s.key(P1, SoloPads.A, true); is("one of them again", "1+96"); s.mode(SoloPads.TOGETHER); s.seats(0); if (s.pilot() != -1) throw new AssertionError("only by turns");
        // the waiting one walks by itself: only their stick, a trigger they hold stays, and nothing once both move or they are taken over
        s = pads(); s.mode(SoloPads.SWITCH); s.axes(P1, AX, new float[] {0, 0, 0, 0, 0, 1}); s.change(); log.clear(); if (!s.drive(.5f, -1, 0, 0)) throw new AssertionError("drive"); is("driven", "1: 0.5 -1.0 0.0 0.0 0.0 1.0"); s.drive(SoloPads.A, true); s.drive(SoloPads.A, false); s.drive(SoloPads.B, false); is("their jump", "1+96", "1-96");
        s.drive(SoloPads.A, true); log.clear(); s.change(); if (!log.contains("1-96")) throw new AssertionError("a jump let go at a change: " + log); s = pads(); s.mode(SoloPads.TOGETHER); if (s.drive(1, 0, 0, 0) || !log.isEmpty()) throw new AssertionError("nobody waits");
        s = pads(); s.mode(SoloPads.SWITCH); s.axes(P1, AX, new float[6]); log.clear(); s.drive(0, 0, .5f, -1); is("their camera", "2: 0.0 0.0 0.5 -1.0 0.0 0.0");
        log.clear(); s.drive(SoloPads.R2, true); s.drive(0, 0, 0, 0); s.drive(SoloPads.R2, false); s.drive(0, 0, 0, 0); is("their trigger", "2+105", "2: 0.0 0.0 0.0 0.0 0.0 1.0", "2-105", "2: 0.0 0.0 0.0 0.0 0.0 0.0");
        s.said(); s.key(P1, SoloPads.A, true); s.key(P1, SoloPads.A, false); s.axes(P1, AX, new float[] {0, 0, 0, 0, 0, 1}); s.axes(P1, AX, new float[6]); String w = ""; for (SoloPads.Press p : s.said()) w += (p.down ? "+" : "-") + p.code; if (!w.equals("+96-96+105-105") || !s.said().isEmpty()) throw new AssertionError("what was pressed: " + w); s.release(); log.clear();
        // an arrow with the swap button down is an order: neither the arrow nor a swap reaches the game; the same as an axis, until it is back in the middle; alone it is the game's
        {   // shortcuts: R and A tags, A alone is the game's; another button, one by itself, two that change places, and what is kept
            final List<Integer> said = new ArrayList<>(), got = new ArrayList<>(); s = pads(); held = null; s.button(SoloPads.R1); s.onOrder(said::add); s.mode(SoloPads.SWITCH); s.playing(true); s.key(P1, SoloPads.R1, true); s.key(P1, SoloPads.B, true); s.key(P1, SoloPads.B, false); s.key(P1, SoloPads.R1, false);
            if (!said.equals(Arrays.asList(SoloPads.TAG)) || s.second() || !log.isEmpty()) throw new AssertionError("a tag: " + said + log); s.key(P1, SoloPads.B, true); s.key(P1, SoloPads.B, false); if (said.size() != 1 || log.isEmpty()) throw new AssertionError("A alone: " + said + log); log.clear();
            s.onNext(got::add); s.key(P1, SoloPads.R1, true); s.key(P1, SoloPads.X, true); s.key(P1, SoloPads.X, false); s.key(P1, SoloPads.R1, false); s.onNext(got::add); s.key(P1, SoloPads.R3, true); s.key(P1, SoloPads.R3, false); if (!got.equals(Arrays.asList(SoloPads.X, SoloPads.R3 + SoloPads.ALONE)) || !log.isEmpty() || s.second() || said.size() != 1) throw new AssertionError("caught: " + got + log);
            s.cut(SoloPads.TAG, got.get(1)); s.key(P1, SoloPads.R3, true); s.key(P1, SoloPads.R3, false); if (said.size() != 2 || said.get(1) != SoloPads.TAG || !log.isEmpty()) throw new AssertionError("by itself: " + said + log); s.cut(SoloPads.TAG, SoloPads.UP); if (s.on(SoloPads.TAG) != SoloPads.UP || s.on(SoloPads.UP) != SoloPads.R3 + SoloPads.ALONE) throw new AssertionError("change places: " + s.cuts());
            String kept = s.cuts(); s.cuts(""); if (s.on(SoloPads.TAG) != SoloPads.B) throw new AssertionError("the first ones: " + s.cuts()); s.cuts(kept); if (!s.cuts().equals(kept)) throw new AssertionError("kept: " + s.cuts() + " for " + kept); s.cuts("x=1,,1000=5"); if (s.on(SoloPads.TAG) != SoloPads.B) throw new AssertionError("nonsense: " + s.cuts());
            // R held for a look and let go: no change
            s = pads(); s.button(SoloPads.R1); s.mode(SoloPads.SWITCH); s.playing(true); int look = SoloPads.LOOK; SoloPads.LOOK = 0; s.key(P1, SoloPads.R1, true); if (!s.asks()) throw new AssertionError("held"); s.key(P1, SoloPads.R1, false); SoloPads.LOOK = look; if (s.second() || !log.isEmpty()) throw new AssertionError("a long R changed over: " + log); s.key(P1, SoloPads.R1, true); s.key(P1, SoloPads.R1, false); if (!s.second()) throw new AssertionError("a short R did not"); log.clear();
            // the boost goes over with the finger, afloat only
            s = pads(); s.button(SoloPads.R1); s.mode(SoloPads.SWITCH); s.playing(true); s.carry(true); s.key(P1, SoloPads.A, true); log.clear(); s.change(); if (!s.kept().isEmpty() || log.size() != 2) throw new AssertionError("the boost goes along: " + log + s.kept()); s.key(P1, SoloPads.A, false); if (log.size() != 3) throw new AssertionError("and ends: " + log); log.clear();
        }
        final List<Integer> told = new ArrayList<>(); s = pads(); s.button(SoloPads.L3); s.onOrder(told::add); s.mode(SoloPads.SWITCH); s.key(P1, SoloPads.L3, true); s.key(P1, SoloPads.UP, true); s.key(P1, SoloPads.UP, false); s.key(P1, SoloPads.L3, false); if (!told.equals(Arrays.asList(SoloPads.UP)) || !log.isEmpty() || s.second()) throw new AssertionError("an order: " + told + log);
        s.key(P1, SoloPads.UP, true); s.key(P1, SoloPads.UP, false); is("the game's own arrow", "1+19", "1-19"); int[] hat = {0, 1, 15, 16}; s.key(P1, SoloPads.L3, true); s.axes(P1, hat, new float[] {0, 0, 0, 1}); s.axes(P1, hat, new float[] {0, 0, 0, 1}); s.key(P1, SoloPads.L3, false); s.axes(P1, hat, new float[] {0, 0, 0, 1}); s.axes(P1, hat, new float[4]); s.axes(P1, hat, new float[] {0, 0, 1, 0});
        is("the arrows as an axis", "1: 0.0 0.0 0.0 0.0", "1: 0.0 0.0 0.0 0.0", "1: 0.0 0.0 0.0 0.0", "1: 0.0 0.0 0.0 0.0", "1: 0.0 0.0 1.0 0.0"); if (told.size() != 2 || told.get(1) != SoloPads.DOWN || s.second()) throw new AssertionError("an order by axis: " + told);
        s = pads(); s.mode(SoloPads.TOGETHER); s.key(P1, SoloPads.B, true); s.axes(P1, new int[] {0, 1}, new float[] {0, 1}); is("together", "1+97", "2+97", "2: 0.0 1.0", "1: 0.0 1.0");
        s = pads(); s.mode(SoloPads.THUMBS); s.axes(P1, AX, new float[] {1, 0, 0, -1, 0, 1}); s.key(P1, SoloPads.RIGHT, true); s.key(P1, SoloPads.B, true); s.key(P1, SoloPads.R1, true); is("one for each thumb", "2: 0.0 -1.0 1.0", "1: 1.0 0.0 0.0", "1+97", "2+97", "2+104");
        s.release(); if (log.size() != 5 || !log.contains("1-97") || !log.contains("2-97") || !log.contains("2-104")) throw new AssertionError("release: " + log);
        s = pads(); s.mode(SoloPads.TOGETHER); s.key(P1, SoloPads.B, true); log.clear(); s.key(7, SoloPads.B, true); is("another controller plays as ever", "o+97"); s.key(P1, SoloPads.B, true); is("a repeat"); s.mode(SoloPads.OFF); if (!log.contains("1-97") || !log.contains("2-97")) throw new AssertionError("off: " + log);
        System.out.println("ok");
    }
}
