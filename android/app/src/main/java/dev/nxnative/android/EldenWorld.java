// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;

/**
 * Where ELDEN RING's sites of grace, great foes, places and things to find are, out of the running game's own tables (Native.eldWorld; a table: kind, rows, the length of a row, their numbers, the
 * rows). Where in a row what lies is the game's own definition (paramdef.paramdefbnd). A point of a dungeon is brought to the world outside by the table the game's map uses for it.
 * No Android in here (EldenWorldJvmTest)
 */
final class EldenWorld {
    /** A spot of the map: realm "" when it has none. land: the group the game's own list of graces puts what is near under */
    static class Spot { int id, flag; String name = "", land = "", realm = ""; float u, v; int order; }
    static final class Foe extends Spot { String place = "", known = ""; }
    /** One thing lying about or left behind (kind as the items': g w p t a). how: 0 lies there, 1 a foe has it, 2 is sold */
    static final class Find extends Spot { char kind; int item, how; }
    final List<Spot> graces = new ArrayList<>(), places = new ArrayList<>(); final List<Foe> foes = new ArrayList<>(); final List<Find> finds = new ArrayList<>(); final List<String> lands = new ArrayList<>();
    private final Map<Long, List<Find>> byItem = new HashMap<>(); private final Map<Integer, List<float[]>> conv = new HashMap<>();

    private static final class Table { int rows, size; int[] ids; ByteBuffer b; int at(int r, int o) { return r * size + o; } int i(int r, int o) { return b.getInt(at(r, o)); } int s(int r, int o) { return b.getShort(at(r, o)) & 0xFFFF; } int c(int r, int o) { return b.get(at(r, o)) & 255; } float f(int r, int o) { return b.getFloat(at(r, o)); } }

    static EldenWorld of(byte[] d, Map<Integer, String> names, String foeList) {
        Map<Character, Table> t = new HashMap<>(); ByteBuffer b = ByteBuffer.wrap(d).order(ByteOrder.LITTLE_ENDIAN); int o = 0;
        while (o + 12 <= d.length) { Table x = new Table(); char k = (char) b.getInt(o); x.rows = b.getInt(o + 4); x.size = b.getInt(o + 8); o += 12; x.ids = new int[x.rows]; for (int i = 0; i < x.rows; i++) x.ids[i] = b.getInt(o + 4 * i); o += 4 * x.rows; x.b = ByteBuffer.wrap(d, o, x.rows * x.size).slice().order(ByteOrder.LITTLE_ENDIAN); o += x.rows * x.size; t.put(k, x); }
        EldenWorld w = new EldenWorld(); w.read(t, names, foeList); return w;
    }
    private void read(Map<Character, Table> t, Map<Integer, String> names, String foeList) {
        Table c = t.get('C'); for (int i = 0; i < c.rows; i++) conv.computeIfAbsent(c.c(i, 4) << 8 | c.c(i, 5), k -> new ArrayList<>()).add(new float[] {c.c(i, 6), c.f(i, 8), c.f(i, 0x10), c.c(i, 0x14), c.c(i, 0x15), c.c(i, 0x16), c.f(i, 0x18), c.f(i, 0x20)});
        // The graces, and the lists the game shows them in
        Table s = t.get('S'), g = t.get('B'); Map<Integer, String> group = new HashMap<>(); Map<Integer, Integer> order = new HashMap<>();
        for (int i = 0; i < s.rows; i++) { group.put(s.ids[i], name(names, s.i(i, 4))); order.put(s.ids[i], s.s(i, 8) * 1000 + s.s(i, 0xa)); }
        Set<Integer> had = new HashSet<>();
        for (int i = 0; i < g.rows; i++) {
            Spot x = new Spot(); x.id = g.ids[i]; x.flag = g.i(i, 4); x.name = name(names, g.i(i, 0x30)); if (x.flag <= 0 || x.name.isEmpty() || !had.add(x.flag)) continue;
            int sub = g.i(i, 0x14); x.land = group.getOrDefault(sub, ""); x.order = order.getOrDefault(sub, 1 << 20) * 1000 + g.s(i, 0xe); put(x, g.c(i, 0x20), g.c(i, 0x21), g.c(i, 0x22), g.f(i, 0x24), g.f(i, 0x2c)); int m = g.c(i, 0x1e); if (!x.realm.isEmpty() && (m & 7) != 0) x.realm = (m & 2) != 0 ? "M01" : (m & 4) != 0 ? "M10" : "M00"; graces.add(x);
        }
        graces.sort((p, q) -> Integer.compare(p.order, q.order)); for (Spot x : graces) if (!x.land.isEmpty() && !lands.contains(x.land)) lands.add(x.land);
        Table p = t.get('P'); had.clear();
        for (int i = 0; i < p.rows; i++) { Spot x = new Spot(); x.id = p.ids[i]; x.name = name(names, p.i(i, 0x30)); if (x.name.isEmpty()) continue; x.flag = p.i(i, 4); x.order = p.s(i, 0xc); put(x, p.c(i, 0x20), p.c(i, 0x21), p.c(i, 0x22), p.f(i, 0x24), p.f(i, 0x2c)); int m = p.c(i, 0x18); if (!x.realm.isEmpty() && (m & 7) != 0) x.realm = (m & 2) != 0 ? "M01" : (m & 4) != 0 ? "M10" : "M00"; if (!x.realm.isEmpty()) places.add(x); }
        // The great foes: the game's table has their flag and place, this app's list the names (a flag, a name, a place, which of the road's foes it is)
        Map<Integer, String[]> who = new HashMap<>(); for (String l : foeList.split("\n")) { String[] f = l.split("\t", -1); if (f.length >= 4 && !l.startsWith("#")) who.put(Integer.parseInt(f[0]), f); }
        Table a = t.get('G'); Map<Integer, Foe> seen = new HashMap<>();
        for (int i = 0; i < a.rows; i++) { int flag = a.i(i, 0x44); if (flag <= 0 || seen.containsKey(flag)) continue; Foe x = new Foe(); x.id = a.ids[i]; x.flag = flag; if (a.c(i, 0x54) != 0) put(x, a.c(i, 0x54), a.c(i, 0x55), a.c(i, 0x56), a.f(i, 0x48), a.f(i, 0x50)); if (x.realm.isEmpty()) square(x, flag / 10000 * 10000, flag); seen.put(flag, x); }
        for (Map.Entry<Integer, String[]> e : who.entrySet()) if (!seen.containsKey(e.getKey())) { Foe x = new Foe(); x.id = x.flag = e.getKey(); square(x, x.flag, x.flag); seen.put(x.flag, x); }
        for (Foe x : seen.values()) { String[] f = who.get(x.flag); if (f != null) { x.name = f[1]; x.place = f[2]; x.known = f[3]; } near(x); if (x.place.isEmpty()) x.place = around(x); foes.add(x); }
        foes.sort((q, r) -> q.order != r.order ? Integer.compare(q.order, r.order) : Integer.compare(q.flag, r.flag));
        // What can be found
        finds(t.get('L'), 0); finds(t.get('E'), 1); Table h = t.get('H'); Set<Long> sold = new HashSet<>(); char[] kinds = {'w', 'p', 't', 'g', 'a'};
        for (int i = 0; i < h.rows; i++) { int k = h.c(i, 0x17), id = h.i(i, 0); if (k > 4 || id <= 0 || h.ids[i] < 100000 || h.i(i, 4) == 0 || !sold.add((long) kinds[k] << 32 | id)) continue; Find x = new Find(); x.kind = kinds[k]; x.item = id; x.how = 2; x.flag = 0; add(x); }
    }
    private void finds(Table t, int how) {
        char[] kinds = {' ', 'g', 'w', 'p', 't', 'a'}; Set<Long> had = new HashSet<>();
        for (int i = 0; i < t.rows; i++) for (int k = 0; k < 8; k++) {
            int item = t.i(i, 4 * k), cat = t.i(i, 0x20 + 4 * k); if (item <= 0 || cat < 1 || cat > 5) continue; int flag = t.i(i, 0x60 + 4 * k); if (flag <= 0) flag = t.i(i, 0x80); if (flag <= 0 && how == 1) continue;
            if (flag > 0 && !had.add((long) flag << 32 ^ (long) cat << 28 ^ item)) continue; Find x = new Find(); x.id = t.ids[i]; x.kind = kinds[cat]; x.item = item; x.flag = flag; x.how = how; if (how == 0) square(x, x.id, 0); add(x);
        }
    }
    private void add(Find x) { near(x); finds.add(x); byItem.computeIfAbsent((long) x.kind << 32 | x.item, k -> new ArrayList<>()).add(x); }
    List<Find> of(char kind, int item) { return byItem.getOrDefault((long) kind << 32 | item, new ArrayList<>()); }

    /** A number that begins with its map's: ten digits 1xxzz... of the Lands Between's squares and 2xxzz... of the Shadow's, eight of a dungeon's (area, number) */
    private void square(Spot x, int id, int more) {
        if (id >= 1000000000) { int m = id / 10000, area = m / 10000 == 10 || m / 10000 == 12 || m / 10000 == 11 ? 60 : m / 10000 == 20 || m / 10000 == 22 ? 61 : 0; if (area != 0) put(x, area, m / 100 % 100, m % 100, 0, 0); }
        else if (id >= 10000000 && id < 60000000) { int area = id / 1000000, no = id / 10000 % 100; List<float[]> l = conv.get(area << 8 | no); if (l != null && !l.isEmpty()) put(x, area, no, (int) l.get(0)[0], l.get(0)[1], l.get(0)[2]); }
    }
    /** Put a point of a map on the painting, through as many steps as the game's table takes to the open world */
    void put(Spot s, int area, int block, int region, float x, float z) {
        String below = area == 12 ? "M01" : null;
        for (int step = 0; step < 4 && area != 60 && area != 61; step++) {
            List<float[]> l = conv.get(area << 8 | block); if (l == null) return; float[] c = null; for (float[] y : l) if (c == null || y[0] == region && c[0] != region) c = y;
            x = c[6] + x - c[1]; z = c[7] + z - c[2]; area = (int) c[3]; block = (int) c[4]; region = (int) c[5];
        }
        if (area != 60 && area != 61) return; s.realm = area == 61 ? "M10" : below != null ? below : "M00"; s.u = EldenLands.across(block + 0.5f + x / 256f); s.v = EldenLands.down(region + 0.5f + z / 256f);
    }
    static float far(Spot a, Spot b) { return a.realm.equals(b.realm) ? (float) Math.hypot(a.u - b.u, a.v - b.v) : Float.MAX_VALUE; }
    static Spot nearest(Spot x, List<? extends Spot> l) { Spot best = null; float d = Float.MAX_VALUE; if (x.realm.isEmpty()) return null; for (Spot s : l) { float f = far(x, s); if (f < d) { d = f; best = s; } } return best; }
    private void near(Spot x) { Spot g = nearest(x, graces); if (g != null) { x.land = g.land; x.order = g.order / 1000000; } else x.order = 1 << 20; }
    /** Words for where something is: the place of the map it lies at, or the grace it is near */
    String around(Spot x) {
        Spot p = nearest(x, places), g = nearest(x, graces); float a = p == null ? 9 : far(x, p), b = g == null ? 9 : far(x, g); float close = 0.6f / 45f;
        return a < close && a <= b ? p.name : b < close * 2.5f ? "Near " + g.name : p != null && a < 3f / 45f ? "Around " + p.name : x.land;
    }
    /** A place or a grace by its name */
    Spot called(String name) { for (Spot s : graces) if (s.name.equals(name) && !s.realm.isEmpty()) return s; for (Spot s : places) if (s.name.equals(name)) return s; return null; }
    private static String name(Map<Integer, String> n, int id) { String s = id <= 0 ? null : n.get(id); return s == null || s.startsWith("[ERROR]") || s.equals("%null%") ? "" : s.trim(); }
    String says() { int a = 0, f = 0; for (Spot g : graces) if (g.realm.isEmpty()) a++; for (Foe x : foes) if (x.name.isEmpty()) f++; return graces.size() + " graces (" + a + " without a place), " + foes.size() + " foes (" + f + " without a name), " + places.size() + " places, " + finds.size() + " finds, lands " + Arrays.toString(lands.toArray()); }
}
