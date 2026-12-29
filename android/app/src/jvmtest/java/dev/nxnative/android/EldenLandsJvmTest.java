// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import java.util.HashSet;
import java.util.Set;

/** ELDEN RING's companion lists and sums (EldenLands), without a device: every step names a land and foe that exist, a land opens with its step, and the sums against numbers a player can check in the game */
public final class EldenLandsJvmTest {
    private static void ok(boolean b, String s) { if (!b) throw new AssertionError(s); }
    public static void main(String[] args) throws Exception {
        Set<String> done = new HashSet<>(), names = new HashSet<>();
        for (EldenLands.Step s : EldenLands.ROAD) { ok(EldenLands.LANDS.containsKey(s.land), s.id + " land"); ok(s.foe.isEmpty() || EldenLands.foe(s.foe) != null, s.id + " foe"); ok(names.add(s.id), s.id + " twice"); }
        for (EldenLands.Land l : EldenLands.LANDS.values()) { ok(l.from.isEmpty() || names.contains(l.from), l.id + " from " + l.from); ok(!l.foes.isEmpty(), l.id + " empty"); }
        ok(EldenLands.next(done, false).id.equals("margit") && EldenLands.next(done, true).id.equals("arm"), "the first steps");
        ok(EldenLands.open(EldenLands.LANDS.get("limgrave"), done) && !EldenLands.open(EldenLands.LANDS.get("altus"), done), "open at the start");
        done.add("step.lift"); ok(EldenLands.open(EldenLands.LANDS.get("altus"), done), "the plateau after the lift");
        done.add("stormveil.margit"); ok(EldenLands.next(done, false).id.equals("godrick"), "a foe beaten is its step done"); done.add("farum.duo"); ok(EldenLands.open(EldenLands.LANDS.get("farum"), done), "a land with a beaten foe is known");
        for (EldenLands.Land l : EldenLands.LANDS.values()) for (EldenLands.Foe f : l.foes) done.add(f.id); ok(EldenLands.greatRunes(done) == 7 && EldenLands.next(done, false) == null && EldenLands.next(done, true) == null, "all of it: " + EldenLands.greatRunes(done));
        ok(EldenLands.levelCost(1) == 673, "level 2 costs " + EldenLands.levelCost(1)); ok(EldenLands.cost(1, 3) == 673 + EldenLands.levelCost(2) && EldenLands.reach(1, 673) == 2 && EldenLands.reach(1, 672) == 1, "sums");
        int[] n = EldenLands.stones(0, 25, false); for (int i = 0; i < 8; i++) ok(n[i] == 12, "stones " + i); ok(n[8] == 1, "ancient"); n = EldenLands.stones(3, 5, false); ok(n[0] == 0 && n[1] == 6, "a part"); n = EldenLands.stones(0, 10, true); for (int x : n) ok(x == 1, "somber");
        // The map: every land has its mark inside the painting, the fragments their bits, and a place of the world's grid its place on it (Redmane Castle's square, on the painting's own)
        for (EldenLands.Land l : EldenLands.LANDS.values()) { EldenLands.Pin p = EldenLands.PINS.get(l.id); ok(p != null && p.x > 0 && p.x < 0.911f && p.y > 0 && p.y < 0.911f && p.realm.equals("M10") == l.shadow, l.id + " on the map"); }
        ok(Math.abs(EldenLands.across(51.5f) - 0.533f) < 0.001f && Math.abs(EldenLands.down(36.5f) - 0.622f) < 0.001f, "squares");
        Set<Integer> bag = new HashSet<>(java.util.Arrays.asList(8600, 8602, 8618, 8615, 2008601)); ok(EldenLands.fragments("M00", bag) == 0x2005 && EldenLands.fragments("M01", bag) == 4 && EldenLands.fragments("M10", bag) == 2, "fragments");
        for (int i = 8600; i <= 8618; i++) bag.add(i); ok((EldenLands.fragments("M00", bag) | 1 << 14) == EldenLands.WHOLE, "the whole map"); ok(EldenLands.MARK_STAMP.length == EldenLands.MARKS.size(), "stamps for the marks before");
        EldenItems t = EldenItems.of("w\t2000000\t1003\t7\t2\t0\nw\t2000100\t1004\t8\t2\t0\ng\t8600\t261\t1\t0\t1\nbroken\n"); ok(t.size == 3 && t.get('w', 2000103).icon == 1004 && t.get('w', 2000207).icon == 1003 && t.get('g', 1) == null && EldenItems.picture(261).equals("MENU_ItemIcon_00261.png"), "pictures");
        // The save's blocks of events: the corners of the rule
        int[][] c = {{0, 0}, {9, 9}, {60, 10}, {76, 26}, {110, 51}, {990, 139}, {1030290, 1848}, {1042360, 1848 + 12 * 280 + 7 * 7}, {1042361, -1}, {2041450, 140}, {2053440, 2100}, {2054370, 5740}, {2055390, 2107}, {2056390, 7147}, {2056530, 1834}, {10000, 11067}, {10007, 11073}, {10006, -1}, {30200, 11967}, {31150, 12192}, {1252380, 13686}, {5000000, -1}};
        for (int[] x : c) ok(EldenFlags.block(x[0]) == x[1], "block " + x[0] + ": " + EldenFlags.block(x[0]));
        byte[] save = new byte[EldenFlags.BYTES + 8]; save[4 + 26 * 125 + 101 / 8] = (byte) (1 << 7 - 101 % 8); ok(EldenFlags.on(save, 4, 76101) && !EldenFlags.on(save, 4, 76102) && !EldenFlags.on(save, 4, 0) && !EldenFlags.on(save, 4, 1062999999), "events");
        // The guide and the list of foes: whole, and every foe and land in them known
        EldenGuide g = EldenGuide.of(new String(java.nio.file.Files.readAllBytes(java.nio.file.Paths.get(args[0], "elden_guide.txt")), "UTF-8")); ok(g.all.size() >= 50 && !g.of('P').isEmpty() && !g.of('W').isEmpty() && !g.of('H').isEmpty() && !g.of('!').isEmpty(), "the guide's parts"); Set<String> twice = new HashSet<>();
        for (EldenGuide.Entry e : g.all) { ok(EldenLands.LANDS.containsKey(e.land) && !e.steps.isEmpty() && twice.add(e.id), e.title); for (EldenGuide.Step s : e.steps) { ok(twice.add(s.id), s.says); for (String f : s.foe) ok(EldenLands.foe(f) != null, e.title + ": " + f); } }
        EldenGuide.Entry ranni = g.of('P').get(0); Set<String> have = new HashSet<>(); Set<String> d2 = new HashSet<>(); have.add("Fingerslayer Blade"); for (EldenGuide.Step s : ranni.steps) if (EldenGuide.sees(s, have, d2)) d2.add(s.id); boolean[] b = EldenGuide.behind(ranni, d2); ok(b[0] && b[4] && !b[5] && EldenGuide.next(b) == 5 && EldenGuide.count(b) == 5, "a story goes in order");
        int foes = 0; for (String l : new String(java.nio.file.Files.readAllBytes(java.nio.file.Paths.get(args[0], "elden_foes.tsv")), "UTF-8").split("\n")) { if (l.startsWith("#")) continue; String[] f = l.split("\t", -1); ok(f.length == 4 && twice.add(f[0]) && EldenFlags.block(Integer.parseInt(f[0]) / 1000) >= 0 && (f[3].isEmpty() || EldenLands.foe(f[3]) != null && twice.add(f[3])), l); foes++; } ok(foes > 160, "foes");
        System.out.println("EldenLands: ok");
    }
}
