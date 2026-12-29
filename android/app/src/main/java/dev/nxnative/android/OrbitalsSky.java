// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.PriorityQueue;

/**
 * Where the two have flown in space (Orbitals), as places some 2 m apart, and from where the little robot was seen to be filled up by the beam. So the one with the beam cannon finds round a hull and to a window the player has
 * used. Kept for the level. No Android classes: OrbitalsPartnerJvmTest
 */
final class OrbitalsSky {
    static final class Place { final double x, y, z; final List<Integer> to = new ArrayList<>(4); Place(double x, double y, double z) { this.x = x; this.y = y; this.z = z; } }
    private static final double STEP = 200, BESIDE = 270; private static final int MOST = 6000, HITS = 400;
    final List<Place> all = new ArrayList<>(); final List<double[]> hits = new ArrayList<>();   // hits: {x, y, z of the shooter, x, y, z of the robot}
    int size() { return all.size() + hits.size(); }
    void clear() { all.clear(); hits.clear(); }
    static double far(double x, double y, double z) { return Math.sqrt(x * x + y * y + z * z); }
    int near(double x, double y, double z, double most) { int by = -1; for (int i = 0; i < all.size(); i++) { Place p = all.get(i); double d = far(p.x - x, p.y - y, p.z - z); if (d < most) { most = d; by = i; } } return by; }
    /** Someone afloat there who came from the place from (-1: not known): the place they are at now */
    int at(int from, double x, double y, double z) {
        if (from >= 0 && from < all.size()) { Place p = all.get(from); double d = far(p.x - x, p.y - y, p.z - z); if (d < STEP) return from; if (d > 900) from = -1; } else from = -1;
        int n = near(x, y, z, STEP * .7); if (n < 0) { if (all.size() >= MOST) return from; n = all.size(); all.add(new Place(x, y, z)); for (int i = 0; i < n; i++) { Place p = all.get(i); if (far(p.x - x, p.y - y, p.z - z) < BESIDE) link(i, n); } } if (from >= 0 && from != n) link(from, n); return n;
    }
    private void link(int a, int b) { if (!all.get(a).to.contains(b)) all.get(a).to.add(b); if (!all.get(b).to.contains(a)) all.get(b).to.add(a); }
    void hit(double x, double y, double z, double rx, double ry, double rz) { for (double[] h : hits) if (far(h[0] - x, h[1] - y, h[2] - z) < 150 && far(h[3] - rx, h[4] - ry, h[5] - rz) < 150) return; if (hits.size() >= HITS) hits.remove(0); hits.add(new double[] {x, y, z, rx, ry, rz}); }
    /** From where the robot there can be reached: a place it was reached from before (window), or the flown one that is nearest to it (spot). shut: places it could not be reached from. Null: none known */
    double[] window(double x, double y, double z, double rx, double ry, double rz, List<double[]> shut) {
        double[] by = null; double best = 1e9; for (double[] h : hits) { double r = far(h[3] - rx, h[4] - ry, h[5] - rz), m = far(h[0] - x, h[1] - y, h[2] - z); double o = far(h[0] - rx, h[1] - ry, h[2] - rz), v = m + 2 * r + .5 * o; if (r < 600 && o < 3600 && v < best && open(h, shut)) { best = v; by = h; } } return by;
    }
    double[] spot(double x, double y, double z, double rx, double ry, double rz, List<double[]> shut) {
        double[] by = null; double best = 1e9;
        for (Place p : all) { double r = far(p.x - rx, p.y - ry, p.z - rz), m = far(p.x - x, p.y - y, p.z - z); double[] q = {p.x, p.y, p.z}; if (r > 250 && r < 3500 && r + .35 * m < best && open(q, shut)) { best = r + .35 * m; by = q; } } return by;
    }
    private static boolean open(double[] p, List<double[]> shut) { for (double[] s : shut) if (far(s[0] - p[0], s[1] - p[1], s[2] - p[2]) < 330) return false; return true; }
    /** The way there over the places flown, without the first; null when there is none */
    List<double[]> way(double x, double y, double z, double tx, double ty, double tz) {
        int from = near(x, y, z, 700), to = near(tx, ty, tz, 700); if (from < 0 || to < 0) return null; int n = all.size(); double[] g = new double[n]; Arrays.fill(g, 1e18); int[] by = new int[n]; g[from] = 0; by[from] = -1; PriorityQueue<double[]> q = new PriorityQueue<>((a, b) -> Double.compare(a[0], b[0])); q.add(new double[] {0, from});
        while (!q.isEmpty()) { double[] e = q.poll(); int k = (int) e[1]; if (e[0] > g[k]) continue; if (k == to) break; Place p = all.get(k); for (int j : p.to) { Place o = all.get(j); double c = g[k] + far(p.x - o.x, p.y - o.y, p.z - o.z); if (c < g[j]) { g[j] = c; by[j] = k; q.add(new double[] {c, j}); } } }
        if (g[to] > 1e17) return null; ArrayList<double[]> r = new ArrayList<>(); for (int k = to; k >= 0 && k != from; k = by[k]) { Place p = all.get(k); r.add(new double[] {p.x, p.y, p.z}); } java.util.Collections.reverse(r); return r;
    }
    /** A line each: P x y z | L from to | H the six numbers of a hit */
    String save() {
        StringBuilder b = new StringBuilder(); for (Place p : all) b.append(String.format(java.util.Locale.ROOT, "P %.0f %.0f %.0f\n", p.x, p.y, p.z)); for (int i = 0; i < all.size(); i++) for (int j : all.get(i).to) if (j > i) b.append("L ").append(i).append(' ').append(j).append('\n');
        for (double[] h : hits) b.append(String.format(java.util.Locale.ROOT, "H %.0f %.0f %.0f %.0f %.0f %.0f\n", h[0], h[1], h[2], h[3], h[4], h[5])); return b.toString();
    }
    void load(String s) {
        clear(); try { for (String l : s.split("\n")) { String[] w = l.split(" "); double[] v = new double[w.length]; for (int i = 1; i < w.length; i++) v[i] = Double.parseDouble(w[i]); if (w[0].equals("P") && all.size() < MOST) all.add(new Place(v[1], v[2], v[3])); else if (w[0].equals("L")) { int a = (int) v[1], c = (int) v[2]; if (a >= 0 && c >= 0 && a < all.size() && c < all.size()) link(a, c); } else if (w[0].equals("H")) hits.add(new double[] {v[1], v[2], v[3], v[4], v[5], v[6]}); } } catch (RuntimeException e) { clear(); }
    }
}
