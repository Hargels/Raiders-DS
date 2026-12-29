// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.List;
import java.util.PriorityQueue;

/**
 * Where the two have walked so far (Orbitals), as places some 50 cm apart and what leads from one to the next: a walk, both ways, or a crossing of the player's (OrbitalsPartner.Move), one way. So the partner
 * finds to the player also after the two changed places, when called from another floor, or when the player went a long way round. Forgotten when the level goes. No Android classes: OrbitalsPartnerJvmTest
 */
final class OrbitalsWays {
    static final class Link { final int to; final double cost; final OrbitalsPartner.Move move; boolean shut; Link(int to, double cost, OrbitalsPartner.Move move) { this.to = to; this.cost = cost; this.move = move; } }
    static final class Place { boolean led; final double x, y, z; final List<Link> links = new ArrayList<>(4); Place(double x, double y, double z) { this.x = x; this.y = y; this.z = z; } }
    private static final int MOST = 12000; private static final double STEP = 50, SAME = 35, BESIDE = 95, LEVEL = 45, CELL = 100;
    final List<Place> all = new ArrayList<>(); private final HashMap<Long, int[]> grid = new HashMap<>();

    /** The level went. The ship's inside is at the same place in every level (some 100 km up), so what is known of it stays; without: all of it goes */
    static final double SHIP = 5e6;
    void clear() { boolean ship = true; for (Place p : all) if (p.z <= SHIP) { ship = false; break; } if (ship) return; String s = save(); all.clear(); grid.clear(); load(s); cleared++; }
    int cleared;   // how often the level's part went
    /** The ship's inside as text, a line each: P x y z | L from to | M from to x y z dx dy speed rx ry rz ex ey ez off took aims, keys;, way; */
    String save() { return save(true); }
    /** ship: the ship's inside; else the level's own places */
    String save(boolean ship) {
        int[] n = new int[all.size()]; int k = 0; StringBuilder b = new StringBuilder(); for (int i = 0; i < n.length; i++) { Place p = all.get(i); n[i] = p.z > SHIP == ship ? k++ : -1; if (n[i] >= 0) b.append(String.format(java.util.Locale.ROOT, "P %.0f %.0f %.0f%s\n", p.x, p.y, p.z, p.led ? " 1" : "")); }
        for (int i = 0; i < n.length; i++) if (n[i] >= 0) for (Link l : all.get(i).links) if (n[l.to] >= 0) {
            if (l.move == null) { b.append("L ").append(n[i]).append(' ').append(n[l.to]).append('\n'); continue; } OrbitalsPartner.Move m = l.move; b.append("M ").append(n[i]).append(' ').append(n[l.to]); for (double v : new double[] {m.x, m.y, m.z, m.dx, m.dy, m.speed, m.rx, m.ry, m.rz, m.ex, m.ey, m.ez, m.off, m.took, m.aims ? 1 : 0}) b.append(String.format(java.util.Locale.ROOT, " %.3f", v));
            b.append(" K"); for (long[] q : m.keys) b.append(' ').append(q[0]).append(' ').append(q[1]).append(' ').append(q[2]); b.append(" W"); for (double[] q : m.way) for (double v : q) b.append(String.format(java.util.Locale.ROOT, " %.1f", v)); b.append('\n');
        } return b.toString();
    }
    /** Onto what is there (nothing, or it is not taken); a line that does not fit ends it */
    void load(String s) {
        if (!all.isEmpty() || s == null) return; add(s); }
    /** The same, beside what is there */
    void add(String s) {
        final int base = all.size(); try { for (String l : s.split("\n")) {
            String[] w = l.split(" "); if (w[0].equals("P")) { Place p = new Place(Double.parseDouble(w[1]), Double.parseDouble(w[2]), Double.parseDouble(w[3])); p.led = w.length > 4; if (all.size() >= MOST) return; all.add(p); put(all.size() - 1); continue; } if (w.length < 3) continue;
            int a = base + Integer.parseInt(w[1]), b = base + Integer.parseInt(w[2]); if (a < base || b < base || a >= all.size() || b >= all.size()) continue; if (w[0].equals("L")) { Place p = all.get(a), q = all.get(b); p.links.add(new Link(b, Math.hypot(Math.hypot(p.x - q.x, p.y - q.y), p.z - q.z), null)); continue; } if (!w[0].equals("M")) continue;
            double[] v = new double[15]; for (int i = 0; i < 15; i++) v[i] = Double.parseDouble(w[3 + i]); OrbitalsPartner.Move m = new OrbitalsPartner.Move(); m.open = false; m.x = v[0]; m.y = v[1]; m.z = v[2]; m.dx = v[3]; m.dy = v[4]; m.speed = v[5]; m.rx = v[6]; m.ry = v[7]; m.rz = v[8]; m.ex = v[9]; m.ey = v[10]; m.ez = v[11]; m.off = (long) v[12]; m.took = (long) v[13]; m.aims = v[14] != 0;
            int i = 19; for (; i + 2 < w.length && !w[i].equals("W"); i += 3) m.keys.add(new long[] {Long.parseLong(w[i]), Long.parseLong(w[i + 1]), Long.parseLong(w[i + 2])}); for (i++; i + 5 < w.length; i += 6) { double[] q = new double[6]; for (int j = 0; j < 6; j++) q[j] = Double.parseDouble(w[i + j]); m.way.add(q); } cross(a, b, m);
        } } catch (RuntimeException e) { all.clear(); grid.clear(); cleared++; }
    }
    private void put(int n) { Place p = all.get(n); grid.merge(cell(of(p.x), of(p.y)), new int[] {n}, (a, b) -> { int[] c = Arrays.copyOf(a, a.length + 1); c[a.length] = b[0]; return c; }); }
    private static long cell(long x, long y) { return x << 32 ^ y & 0xffffffffL; }
    private static long of(double v) { return (long) Math.floor(v / CELL); }
    /** The nearest place within so much, on that level; -1 for none */
    int near(double x, double y, double z, double most, double level) {
        int by = -1, r = (int) Math.ceil(most / CELL); long cx = of(x), cy = of(y); for (long i = cx - r; i <= cx + r; i++) for (long j = cy - r; j <= cy + r; j++) { int[] c = grid.get(cell(i, j)); if (c != null) for (int k : c) { Place p = all.get(k); double d = Math.hypot(p.x - x, p.y - y); if (d < most && Math.abs(p.z - z) < level) { most = d; by = k; } } } return by;
    }
    /** Someone on the ground there, who came from the place from (-1: not on foot): the place they are at now */
    int at(int from, double x, double y, double z) {
        if (from >= 0) { Place p = all.get(from); if (Math.hypot(p.x - x, p.y - y) < STEP && Math.abs(p.z - z) < LEVEL) return from; }
        int n = near(x, y, z, SAME, LEVEL); if (n < 0) { if (all.size() >= MOST) return from; n = add(x, y, z); } if (from >= 0 && from != n) walk(from, n); return n;
    }
    private int add(double x, double y, double z) {
        int n = all.size(), r = 1; Place p = new Place(x, y, z); all.add(p); long cx = of(x), cy = of(y);
        for (long i = cx - r; i <= cx + r; i++) for (long j = cy - r; j <= cy + r; j++) { int[] c = grid.get(cell(i, j)); if (c != null) for (int k : c) { Place q = all.get(k); if (Math.hypot(q.x - x, q.y - y) < BESIDE && Math.abs(q.z - z) < LEVEL) walk(k, n); } }
        put(n); return n;
    }
    private Link link(int a, int b) { for (Link l : all.get(a).links) if (l.to == b && l.move == null) return l; return null; }
    private void walk(int a, int b) { Place p = all.get(a), q = all.get(b); double d = Math.hypot(Math.hypot(p.x - q.x, p.y - q.y), p.z - q.z); Link l = link(a, b); if (l == null) all.get(a).links.add(new Link(b, d, null)); else l.shut = false; if (link(b, a) == null) all.get(b).links.add(new Link(a, d, null)); }
    void cross(int a, int b, OrbitalsPartner.Move m) { if (a < 0 || b < 0 || a == b) return; List<Link> l = all.get(a).links; l.removeIf(k -> k.to == b && k.move != null); Place p = all.get(a), q = all.get(b); l.add(new Link(b, Math.hypot(p.x - q.x, p.y - q.y) * 1.3 + 250, m)); }
    /** They could not get along there: another way is looked for, until someone walks it again */
    void shut(int a, int b, OrbitalsPartner.Move m) { if (a >= 0 && b >= 0) for (Link l : all.get(a).links) if (l.to == b && l.move == m) l.shut = true; }
    void open() { for (Place p : all) for (Link l : p.links) l.shut = false; }
    /** The nearest place on that level from which there is a way to the place to, for someone who stands where nothing is known; -1 for none */
    int entry(double x, double y, double z, int to, double most) {
        if (to < 0) return -1; int n = all.size(); List<List<Integer>> back = new ArrayList<>(n); for (int i = 0; i < n; i++) back.add(null); for (int i = 0; i < n; i++) for (Link l : all.get(i).links) if (!l.shut) { if (back.get(l.to) == null) back.set(l.to, new ArrayList<>(4)); back.get(l.to).add(i); }
        boolean[] got = new boolean[n]; int[] q = new int[n]; int a = 0, b = 0, by = -1; q[b++] = to; got[to] = true; while (a < b) { int k = q[a++]; Place p = all.get(k); double d = Math.hypot(p.x - x, p.y - y); if (d < most && Math.abs(p.z - z) < 130) { most = d; by = k; } if (back.get(k) != null) for (int i : back.get(k)) if (!got[i]) { got[i] = true; q[b++] = i; } } return by;
    }
    /** The last the player found of the level's places (not the ship's) there is a way to from there, for one who is to go ahead; -1 for none */
    int last(int from, double most) {
        if (from < 0) return -1; int n = all.size(), a = 0, b = 0, by = -1; boolean[] got = new boolean[n]; int[] q = new int[n]; q[b++] = from; got[from] = true; Place f = all.get(from); while (a < b) { int k = q[a++]; Place p = all.get(k); if (k > by && p.led && p.z <= SHIP && Math.hypot(p.x - f.x, p.y - f.y) < most) by = k; for (Link l : p.links) if (!l.shut && !got[l.to]) { got[l.to] = true; q[b++] = l.to; } } return by;
    }
    /** The shortest way from one place to another: what to take, in order; null when none is known */
    List<int[]> way(int from, int to, double[] length) {
        if (from < 0 || to < 0) return null; int n = all.size(); double[] g = new double[n]; Arrays.fill(g, 1e18); int[] by = new int[n], over = new int[n]; g[from] = 0; by[from] = -1; Place t = all.get(to);
        PriorityQueue<double[]> q = new PriorityQueue<>((a, b) -> Double.compare(a[0], b[0])); q.add(new double[] {0, from, 0});
        while (!q.isEmpty()) {
            double[] e = q.poll(); int k = (int) e[1]; if (e[2] > g[k]) continue; if (k == to) break; List<Link> ls = all.get(k).links;
            for (int i = 0; i < ls.size(); i++) { Link l = ls.get(i); double c = g[k] + l.cost; if (l.shut || c >= g[l.to]) continue; g[l.to] = c; by[l.to] = k; over[l.to] = i; Place p = all.get(l.to); q.add(new double[] {c + Math.hypot(p.x - t.x, p.y - t.y), l.to, c}); }
        }
        if (g[to] > 1e17) return null; length[0] = g[to]; ArrayList<int[]> r = new ArrayList<>(); for (int k = to; k != from; k = by[k]) r.add(new int[] {by[k], over[k]}); java.util.Collections.reverse(r); return r;
    }
}
