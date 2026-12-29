// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.HashMap;
import java.util.Map;
import java.util.Set;
import java.util.TreeSet;

/** What the running game knows of the player's progress in Splatoon Raiders, as spl_companion.c writes it, in the companion's own words. No Android classes: RaidersJvmTest runs it. */
final class RaidersState {
    int level, shards, points, ship; /** the place gone to last, null for none, and the most further part that was reached */ String last; int reach;
    /** What is done, as the companion keeps it: a place's id, a scroll's, "map_" and a challenge, "relic_", "build_" */
    final Set<String> done = new TreeSet<>(); /** places the game has opened, and those cleared on the two harder settings ("1/id", "2/id") */ final Set<String> ready = new TreeSet<>(), harder = new TreeSet<>();
    final Map<String, Integer> has = new HashMap<>(); int unknown;

    static RaidersState of(ByteBuffer b, int n, RaidersWords w) throws IOException {
        if (n < 32 || n > b.capacity()) throw new IOException("the progress, " + n + " bytes"); b = b.duplicate().order(ByteOrder.LITTLE_ENDIAN); b.position(0).limit(n); if (b.getInt() != 0x314C5053) throw new IOException("the progress's head");
        RaidersState s = new RaidersState(); Map<Integer, String> name = new HashMap<>(); for (String k : w.places.keySet()) name.put(RaidersTable.hash(k), k);
        try {
            s.level = b.getInt(); s.shards = Math.max(0, b.getInt()); s.points = b.getInt(); s.ship = b.getInt(); s.last = name.get(b.getInt()); b.getInt();
            for (int i = b.getInt(); i > 0; i--) {
                String k = name.get(b.getInt()); int[] f = {b.get(), b.get(), b.get(), b.get()}; if (k == null) continue; RaidersWords.Place p = w.places.get(k); boolean clear = ((f[0] | f[1] | f[2]) & 2) != 0, been = ((f[0] | f[1] | f[2]) & 3) != 0;
                if (clear) s.done.add(k); if (f[3] != 0) s.ready.add(k); for (int h = 1; h < 3; h++) if ((f[h] & 2) != 0) s.harder.add(h + "/" + k); if (been && p.kind != RaidersWords.CHALLENGE) s.reach = Math.max(s.reach, p.part);
                if (clear && p.kind == RaidersWords.BOSS || clear && k.equals("ph0_04")) s.reach = Math.max(s.reach, Math.min(RaidersWords.AFTER, p.part + 1));   // the way on opens
            }
            name.clear(); for (String k : w.relics.keySet()) name.put(RaidersTable.hash(k), k); for (int i = b.getInt(); i > 0; i--) { String k = name.get(b.getInt()); b.getInt(); if (k != null) s.done.add("relic_" + k); else s.unknown++; }
            name.clear(); for (String k : w.scrolls.keySet()) name.put(RaidersTable.hash(k), k); for (int i = b.getInt(); i > 0; i--) { String k = name.get(b.getInt()); if (b.getInt() == 0) continue; if (k != null) s.done.add(k); else s.unknown++; }
            for (int i = b.getInt(); i > 0; i--) { String k = w.challenges.get(b.getInt()); if (b.getInt() != 0) if (k != null) s.done.add("map_" + k); else s.unknown++; }
            name.clear(); for (String k : w.materials.keySet()) if (k.length() > 3) name.put(RaidersTable.hash(k.substring(0, k.length() - 3)), k.substring(0, k.length() - 3)); for (int i = b.getInt(); i > 0; i--) { String k = name.get(b.getInt()); int rare = b.getInt(), many = b.getInt(); if (k != null) s.has.put(k + (rare == 1 ? "_01" : "_00"), Math.max(0, many)); else s.unknown++; }
            name.clear(); for (RaidersWords.Build x : w.builds.values()) name.put(RaidersTable.hash(x.id.startsWith("room_") ? x.id.substring(5) : x.id), x.id); for (int turn = 0; turn < 2; turn++) for (int i = b.getInt(); i > 0; i--) { String k = name.get(b.getInt()); if (k != null) s.done.add("build_" + k); }
        } catch (java.nio.BufferUnderflowException e) { throw new IOException("the progress is cut short"); }
        for (RaidersWords.Build x : w.builds.values()) if (x.kind == RaidersWords.SHIP && x.ship < s.ship) s.done.add("build_" + x.id); return s;
    }
    int has(String material) { Integer n = has.get(material); return n == null ? 0 : n; }
    /** All it takes is there */
    boolean enough(RaidersWords.Build b) { if (shards < b.shards) return false; for (RaidersWords.Need n : b.needs) if (has(n.key) < n.many) return false; return true; }
    /** Whether anything the screen shows differs */
    boolean same(RaidersState o) { return o != null && level == o.level && shards == o.shards && ship == o.ship && reach == o.reach && done.equals(o.done) && has.equals(o.has) && ready.equals(o.ready) && harder.equals(o.harder) && java.util.Objects.equals(last, o.last); }
    /** For the log */
    @Override public String toString() { int p = 0, r = 0, s = 0, m = 0, b = 0; for (String k : done) if (k.startsWith("relic_")) r++; else if (k.startsWith("map_")) m++; else if (k.startsWith("build_")) b++; else if (k.startsWith("Scrap_")) s++; else p++; return "level " + level + ", ship " + ship + ", " + shards + " shards, " + p + " places cleared, " + s + " scrolls, " + m + " compasses, " + r + " relics, " + b + " built, " + has.size() + " materials, part " + reach + ", last at " + last + ", opened " + ready.size() + (unknown > 0 ? ", " + unknown + " without a name" : ""); }
}
