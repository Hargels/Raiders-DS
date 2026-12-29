// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import java.util.ArrayList;
import java.util.List;
import java.util.Set;

/** ELDEN RING's ways, people and things worth knowing (assets/companion/elden_guide.txt, where its form is written down), and how far the player is with each. No Android in here (EldenLandsJvmTest) */
final class EldenGuide {
    static final class Step { String says = "", at = "", map = "", id = ""; final List<String> has = new ArrayList<>(), foe = new ArrayList<>(); }
    static final class Entry { char kind; String title = "", line = "", land = "", id = ""; final List<Step> steps = new ArrayList<>(); }
    final List<Entry> all = new ArrayList<>();
    static EldenGuide of(String text) {
        EldenGuide g = new EldenGuide(); Entry e = null;
        for (String l : text.split("\n")) {
            if (l.length() < 3 || l.charAt(0) == '#') continue; String[] f = l.substring(2).split(" \\| ");
            if (l.charAt(0) != '-') { e = new Entry(); e.kind = l.charAt(0); e.title = f[0].trim(); e.line = f.length > 1 ? f[1].trim() : ""; e.land = f.length > 2 ? f[2].trim() : ""; e.id = e.kind + "." + e.title; g.all.add(e); continue; }
            if (e == null) continue; Step s = new Step(); s.says = f[0].trim(); s.id = "guide." + e.id + "." + Integer.toHexString(s.says.hashCode());
            for (int i = 1; i < f.length; i++) { int k = f[i].indexOf('='); if (k < 0) continue; String a = f[i].substring(0, k).trim(), v = f[i].substring(k + 1).trim(); if (a.equals("at")) s.at = v; else if (a.equals("map")) s.map = v; else if (a.equals("has")) s.has.add(v); else if (a.equals("foe")) s.foe.add(v); }
            e.steps.add(s);
        }
        return g;
    }
    List<Entry> of(char kind) { List<Entry> l = new ArrayList<>(); for (Entry e : all) if (e.kind == kind) l.add(e); return l; }
    /** Done by itself: an item of it was in the bag once, or its foe is beaten; a player's own tick is done.contains(id) */
    static boolean sees(Step s, Set<String> names, Set<String> done) { for (String h : s.has) if (names.contains(h)) return true; for (String f : s.foe) if (done.contains(f)) return true; return false; }
    /** Which steps are behind the player. A person's story goes in order, so what comes before a step that is done is done too; a way or a hint may have several beginnings */
    static boolean[] behind(Entry e, Set<String> done) { boolean[] b = new boolean[e.steps.size()]; boolean later = false; for (int i = b.length - 1; i >= 0; i--) { b[i] = done.contains(e.steps.get(i).id); if (e.kind == 'P') { later |= b[i]; b[i] |= later; } } return b; }
    static int count(boolean[] b) { int n = 0; for (boolean x : b) if (x) n++; return n; }
    static int next(boolean[] b) { for (int i = 0; i < b.length; i++) if (!b[i]) return i; return -1; }
}
