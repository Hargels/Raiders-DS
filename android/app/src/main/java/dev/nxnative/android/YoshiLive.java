// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import java.util.Collections;
import java.util.HashMap;
import java.util.HashSet;
import java.util.Map;
import java.util.Set;

/** What the running game says of the player's progress in the Mysterious Book (yos_companion.c), as lines of words: {@code chapter World1}, {@code place PansySan}, {@code found <discovery>}, {@code flowers PansySan 101}, {@code name PansySan <what the player calls it>} */
final class YoshiLive {
    static final YoshiLive NONE = new YoshiLive(); String chapter, place; final Set<String> found = new HashSet<>(); final Map<String, String> flowers = new HashMap<>(), called = new HashMap<>();
    static YoshiLive of(String s) {
        YoshiLive l = new YoshiLive(); if (s == null) return l;
        for (String q : s.split("\n")) { int i = q.indexOf(' '); if (i < 0) continue; String k = q.substring(0, i), v = q.substring(i + 1), a = v; int j = v.indexOf(' '); String r = j < 0 ? "" : v.substring(j + 1); if (j >= 0) a = v.substring(0, j);
            switch (k) { case "chapter": l.chapter = v; break; case "place": l.place = v; break; case "found": l.found.add(v); break; case "flowers": l.flowers.put(a, r); break; case "name": if (!r.isEmpty()) l.called.put(a, r); break; default: } }
        return l;
    }
    int stars(Iterable<YoshiBook.Find> in) { int n = 0; for (YoshiBook.Find f : in) if (found.contains(f.id)) n += f.stars; return n; }
    int finds(YoshiBook.Place p) { int n = 0; for (YoshiBook.Find f : p.finds) if (found.contains(f.id)) n++; return n; }
    int flowers(YoshiBook.Place p) { String s = flowers.get(p.creature); int n = 0; if (s != null) for (int i = 0; i < s.length(); i++) if (s.charAt(i) == '1') n++; return n; }
    boolean met(YoshiBook.Place p) { return p.creature.equals(place) || finds(p) > 0; }
}
