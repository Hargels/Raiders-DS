// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Comparator;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/** Pokopia as it is being played, for its companion: what pkp_companion.c read, taken apart and put in order. Without Android, for its test */
final class PokopiaState {
    static final int CHARAS = PokopiaFiles.CHARAS; static final float BLOCK = 100;   // the game's units to a block
    static final int SEEN = 1, DONE = 2;   // a list's entry: seen (or found, or known of), and done

    /** Where everyone is now */
    static final class Live {
        boolean camera, online, visitor, turned; int area, sky, language; float day, x, y, z, wayX, wayZ; int n; int[] who; float[] at; final List<Hiding> hiding = new ArrayList<>();
        /** null: not a picture of the game */
        static Live of(ByteBuffer b, int size) {
            b.order(ByteOrder.LITTLE_ENDIAN); if (size < 44 || b.getInt(0) != 0x314C4B50) return null; Live l = new Live(); int f = b.getInt(4); if ((f & 1) == 0) return null;
            l.camera = (f & 2) != 0; l.online = (f & 4) != 0; l.visitor = (f & 8) != 0; l.turned = (f & 32) != 0; l.area = b.get(8) & 255; l.sky = b.get(9) & 255; l.language = b.get(10) & 255; l.day = b.getFloat(12);
            l.x = b.getFloat(16); l.y = b.getFloat(20); l.z = b.getFloat(24); float face = b.getFloat(28); l.wayX = b.getFloat(32); l.wayZ = b.getFloat(36); if (!l.camera) { l.wayX = (float) Math.sin(face); l.wayZ = (float) Math.cos(face); }
            l.n = b.getInt(40); if (l.n < 0 || l.n > 256 || size < 44 + l.n * 16) return null; l.who = new int[l.n]; l.at = new float[l.n * 3];
            for (int i = 0; i < l.n; i++) { int o = 44 + i * 16; l.who[i] = b.getShort(o) & 0xffff; for (int k = 0; k < 3; k++) l.at[i * 3 + k] = b.getFloat(o + 4 + k * 4); }
            int o = 44 + l.n * 16, h = o + 4 <= size ? b.getInt(o) : 0; o += 4;
            for (int i = 0; i < h && o + 20 <= size; i++, o += 20) { Hiding x = new Hiding(); x.who = b.getShort(o) & 0xffff; x.habitat = b.getShort(o + 2) & 0xffff; x.spot = b.getShort(o + 4) & 0xffff; x.x = b.getFloat(o + 8); x.y = b.getFloat(o + 12); x.z = b.getFloat(o + 16); l.hiding.add(x); }
            return l;
        }
    }
    /** One the game has chosen for a habitat and not shown yet: what makes the grass shake */
    static final class Hiding { int who, habitat, spot; float x, y, z; }
    /** A habitat that stands in the area; lives: who has it as a home, 0 nobody */
    static final class Spot { int number, habitat, lives; float x, y, z; }
    static final class Box { int type, number, slots; final float[] at = new float[3]; int[] item, count; boolean is(Box b) { return b != null && type == b.type && number == b.number; } }
    static final class Job { int who, recipe, wanted, made, taken; boolean done; float left; int ready() { return Math.max(0, (done ? wanted : made) - taken); }   /* (a finished one may still count one short) */ }

    /** What the save knows */
    static final class Save {
        boolean online, visitor, goals; int coins, area, claim, items; double played; int[] bag, many; byte[] dex, habitat, recipe, dish, item;
        final int[] home = new int[CHARAS], kind = new int[CHARAS]; final boolean[] here = new boolean[CHARAS]; final float[] at = new float[CHARAS * 3]; final List<Job> jobs = new ArrayList<>(); final List<Box> boxes = new ArrayList<>(); final List<Spot> spots = new ArrayList<>();
        static Save of(ByteBuffer b, int size) {
            b.order(ByteOrder.LITTLE_ENDIAN); if (size < 32 || b.getInt(0) != 0x31534B50) return null; Save s = new Save(); int f = b.getInt(4); s.online = (f & 4) != 0; s.visitor = (f & 8) != 0; s.goals = (f & 16) != 0;
            s.coins = b.getInt(8); s.played = b.getDouble(12); s.area = b.get(20) & 255; s.claim = b.getInt(24); s.items = b.getInt(28); int o = 32; if (s.items < 0 || s.items > PokopiaFiles.ITEMS || size < 32 + 520 + 1024 + 512 + 1500 + 101 + s.items + CHARAS * 32 + 4) return null;
            s.bag = new int[130]; s.many = new int[130]; for (int i = 0; i < 130; i++, o += 4) { s.bag[i] = b.getShort(o) & 0xffff; s.many[i] = b.getShort(o + 2) & 0xffff; }
            s.dex = bytes(b, o, 1024); o += 1024; s.habitat = bytes(b, o, 512); o += 512; s.recipe = bytes(b, o, 1500); o += 1500; s.dish = bytes(b, o, 101); o += 101; s.item = bytes(b, o, s.items); o += s.items;
            for (int c = 0; c < CHARAS; c++, o += 32) {
                s.kind[c] = b.get(o) & 255; s.home[c] = b.get(o + 1) & 255; float x = b.getFloat(o + 8), y = b.getFloat(o + 12), z = b.getFloat(o + 16);
                boolean parked = Math.abs(x - 96850) < 1 && Math.abs(z - 96850) < 1 || x == 0 && y == 0 && z == 0 || !(Math.abs(x) < 2e5f && Math.abs(y) < 2e5f && Math.abs(z) < 2e5f);
                s.here[c] = !parked && b.get(o + 4) != 0 && b.get(o + 5) != 0; s.at[c * 3] = x; s.at[c * 3 + 1] = y; s.at[c * 3 + 2] = z;
                Job j = new Job(); j.who = c; j.recipe = b.getShort(o + 20) & 0xffff; j.wanted = b.get(o + 22) & 255; j.made = b.get(o + 23) & 255; j.taken = b.get(o + 24) & 255; j.done = b.get(o + 25) != 0; j.left = b.getFloat(o + 28);
                if (j.recipe > 0 && j.recipe < 1500 && j.wanted > 0 && j.made <= j.wanted && j.taken <= j.made && j.taken < j.wanted && j.left >= 0 && j.left < 1e7f) s.jobs.add(j);
            }
            int n = b.getInt(o); o += 4;
            for (int i = 0; i < n && o + 14 <= size; i++) {
                Box x = new Box(); x.type = b.get(o) & 255; x.number = b.getShort(o + 2) & 0xffff; for (int k = 0; k < 3; k++) x.at[k] = (b.getShort(o + 4 + k * 2) & 0xffff) * BLOCK + (k == 1 ? 0 : -102400 + BLOCK / 2);
                x.slots = b.getShort(o + 10) & 0xffff; int used = b.getShort(o + 12) & 0xffff; o += 14; if (o + used * 4 > size) break; x.item = new int[used]; x.count = new int[used];
                for (int q = 0; q < used; q++, o += 4) { x.item[q] = b.getShort(o) & 0xffff; x.count[q] = b.getShort(o + 2) & 0xffff; } s.boxes.add(x);
            }
            n = o + 4 <= size ? b.getInt(o) : 0; o += 4;
            for (int i = 0; i < n && o + 20 <= size; i++, o += 20) { Spot x = new Spot(); x.number = b.getShort(o) & 0xffff; x.habitat = b.getShort(o + 2) & 0xffff; x.x = b.getFloat(o + 4); x.y = b.getFloat(o + 8); x.z = b.getFloat(o + 12); x.lives = b.getShort(o + 16) & 0xffff; if (x.habitat > 0 && x.habitat < 501) s.spots.add(x); }
            s.jobs.sort(Comparator.comparingInt((Job j) -> j.done || j.ready() > 0 ? 0 : 1).thenComparingDouble(j -> j.left)); return s;
        }
        private static byte[] bytes(ByteBuffer b, int at, int n) { byte[] r = new byte[n]; for (int i = 0; i < n; i++) r[i] = b.get(at + i); return r; }
        /** A Pokedex place, a habitat, a recipe, a dish: 0, SEEN or DONE */
        int dex(int k) { int v = k > 0 && k < 1024 ? dex[k] : 0; return (v & 3) == 3 ? DONE : (v & 8) != 0 ? SEEN : 0; }
        /** A Pokedex number: done when any of its forms is */
        int dex(int k, PokopiaFiles f) { int v = 0; for (int i : f.forms[f.first[k]]) v = Math.max(v, dex(i)); return v; }
        int habitat(int k) { int v = k > 0 && k < 512 ? habitat[k] : 0; return (v & 2) != 0 ? DONE : v & SEEN; }
        int recipe(int k) { return k > 0 && k < 1500 && (recipe[k] & 2) != 0 ? DONE : 0; }
        int used() { int n = 0; for (int i = 0; i < 120; i++) if (bag[i] > 0) n++; return n; }
    }

    /** An item: how many there are, in the bag and in each box that holds it */
    static final class Pile { final int item; int bag, stacks, boxed; final List<Box> in = new ArrayList<>(); final List<Integer> each = new ArrayList<>(); Pile(int item) { this.item = item; } int all() { return bag + boxed; } }
    static List<Pile> piles(Save s) {
        Map<Integer, Pile> m = new HashMap<>();
        for (int i = 0; i < s.bag.length; i++) if (s.bag[i] > 0) { Pile p = m.computeIfAbsent(s.bag[i], Pile::new); p.bag += s.many[i]; p.stacks++; }
        for (Box b : s.boxes) { Map<Integer, Integer> t = new java.util.TreeMap<>(); for (int i = 0; i < b.item.length; i++) t.merge(b.item[i], b.count[i], Integer::sum); for (Map.Entry<Integer, Integer> e : t.entrySet()) { Pile p = m.computeIfAbsent(e.getKey(), Pile::new); p.boxed += e.getValue(); p.in.add(b); p.each.add(e.getValue()); } }
        return new ArrayList<>(m.values());
    }

    /** One on the radar: a Pokemon, or a box (who below 0) */
    static final class Blip {
        final int who; final Box box; float x, y, z, tx, ty, tz, right, ahead, up; boolean fresh, moving; int habitat;   /* (above 0: it hides at one) */ Blip(int who, Box box) { this.who = who; this.box = box; }
        float far() { return (float) Math.sqrt(right * right + ahead * ahead + up * up); }
        /** Where it is from the player, in blocks: to the right, ahead and up as the camera looks */
        void turn(float px, float py, float pz, float wx, float wz, boolean turned) { float dx = (x - px) / BLOCK, dz = (z - pz) / BLOCK; right = (dz * wx - dx * wz) * (turned ? -1 : 1); ahead = dx * wx + dz * wz; up = (y - py) / BLOCK; }
        boolean is(Blip b) { return b != null && who == b.who && (box == null ? b.box == null : box.is(b.box)); }
    }
    /** Everyone in the area with a name: where they stand, or where the game last had the ones it does not have out now. fresh: not in the Pokedex yet */
    static List<Blip> around(Live l, Save s, PokopiaFiles f) {
        List<Blip> r = new ArrayList<>(); boolean[] out = new boolean[CHARAS];
        for (int i = 0; i < l.n; i++) { int c = l.who[i]; if (c < 0 || c >= CHARAS || out[c] || f.chara[c].isEmpty()) continue; out[c] = true; Blip b = new Blip(c, null); b.x = l.at[i * 3]; b.y = l.at[i * 3 + 1]; b.z = l.at[i * 3 + 2]; b.moving = true; r.add(b); }
        if (s != null && s.area == l.area) for (int c = 0; c < CHARAS; c++) if (s.here[c] && !out[c] && !f.chara[c].isEmpty()) { Blip b = new Blip(c, null); b.x = s.at[c * 3]; b.y = s.at[c * 3 + 1]; b.z = s.at[c * 3 + 2]; r.add(b); }
        for (Hiding h : l.hiding) if (h.who > 0 && h.who < CHARAS && !out[h.who] && !f.chara[h.who].isEmpty()) { out[h.who] = true; r.removeIf(b -> b.who == h.who); Blip b = new Blip(h.who, null); b.x = h.x; b.y = h.y; b.z = h.z; b.habitat = h.habitat; r.add(b); }
        for (Blip b : r) { b.tx = b.x; b.ty = b.y; b.tz = b.z; }
        for (Blip b : r) b.fresh = s != null && f.place[b.who] > 0 && s.dex(f.place[b.who], f) != DONE;
        return r;
    }
    /** What the radar shows: everyone, only those that hide (WILD), only those not in the Pokedex yet (NEW) */
    static final int ALL = 0, WILD = 1, NEW = 2;
    static List<Blip> only(List<Blip> l, int what) { if (what == ALL) return l; List<Blip> r = new ArrayList<>(); for (Blip b : l) if (b.box != null || (what == WILD ? b.habitat > 0 : b.fresh)) r.add(b); return r; }
    /** Whether the game's own list has it at that habitat: a check on what was read */
    static boolean comes(Hiding h, PokopiaFiles f) { for (int[] x : f.comes) if (x[1] == h.habitat && f.first[x[0]] == f.first[f.place[h.who]]) return true; return f.comes.isEmpty(); }
    /** Who may still come to a habitat and is not in the Pokedex: their places, the most common first */
    static List<Integer> could(int habitat, Save s, PokopiaFiles f) {
        Map<Integer, Integer> h = new java.util.LinkedHashMap<>(); for (int[] x : f.comes) if (x[1] == habitat && s.dex(f.first[x[0]], f) != DONE) h.merge(f.first[x[0]], x[2], Math::max);
        List<Integer> k = new ArrayList<>(h.keySet()); k.sort((x, y) -> h.get(y) - h.get(x)); return k;
    }
    static void turn(List<Blip> l, float px, float py, float pz, float wx, float wz, boolean turned) { for (Blip b : l) b.turn(px, py, pz, wx, wz, turned); Collections.sort(l, Comparator.comparingDouble(Blip::far)); }

    static String blocks(double d) { long n = Math.round(d); return n == 1 ? "1 block" : n + " blocks"; }
    static String clock(double seconds) { long t = (long) Math.ceil(seconds); return t >= 3600 ? t / 3600 + "h " + t / 60 % 60 + "m" : t >= 60 ? t / 60 + "m " + t % 60 + "s" : t + "s"; }
    /** The first letters the names begin with, in order: the strip to jump by */
    static List<String> initials(List<String> names) { java.util.TreeSet<String> t = new java.util.TreeSet<>(); for (String n : names) t.add(initial(n)); return new ArrayList<>(t); }
    static String initial(String n) { if (n.isEmpty()) return "#"; int c = Character.toUpperCase(n.codePointAt(0)); if (!Character.isLetter(c)) return "#"; String s = java.text.Normalizer.normalize(new String(Character.toChars(c)), java.text.Normalizer.Form.NFD); return s.isEmpty() ? "#" : c < 0x250 ? s.substring(0, 1) : new String(Character.toChars(c)); }
}
