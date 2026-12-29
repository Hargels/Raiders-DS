// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;

/**
 * ELDEN RING's records: everything there is to light, beat, own and gather, and what of it the player has. What there is comes from the game's tables (EldenWorld, EldenItems) and its names, what is done
 * from the save's own events and the bag and the chest; a player's tick (done: "own.<key>") counts too
 */
final class EldenBook {
    static final int GRACES = 0, FOES = 1;
    static final class Entry { String key = "", name = "", where = "", group = "", known = ""; char kind = ' '; int item, how; boolean done, byGame; EldenWorld.Spot spot; long order; }
    static final class Shelf { final String name, sign; final List<Entry> all = new ArrayList<>(); int done; Shelf(String name, String sign) { this.name = name; this.sign = sign; } }
    final List<Shelf> shelves = new ArrayList<>(); final Set<String> landsSeen = new HashSet<>();

    /** Names of goods by kind: k -> id -> name */
    interface Names { Map<Integer, String> of(char kind); }

    static EldenBook of(EldenWorld w, EldenItems items, Names names, EldenState s, Set<String> done) {
        EldenBook b = new EldenBook(); Shelf g = b.add("Sites of Grace", "MENU_MAP_01_Bonfire.png"), f = b.add("Great foes", "MENU_MAP_Enemy_02.png");
        for (EldenWorld.Spot x : w.graces) { Entry e = new Entry(); e.key = "g" + x.flag; e.name = x.name; e.group = x.land; e.spot = x; e.byGame = s != null && s.flag(x.flag); put(g, e, done); if (e.done) b.landsSeen.add(x.land); }
        for (EldenWorld.Foe x : w.foes) { Entry e = new Entry(); e.key = "f" + x.flag; e.name = x.name.isEmpty() ? "A great foe" : x.name; e.where = x.place; e.group = x.land; e.known = x.known; e.spot = x; e.byGame = s != null && s.flag(x.flag) || !x.known.isEmpty() && done.contains(x.known); put(f, e, done); }
        Map<Integer, String> weapon = names.of('w'), goods = names.of('g');
        b.own(w, items, "Weapons and shields", "MENU_Tab_07.png", 'w', weapon, i -> i % 10000 == 0 && i != 110000 && (i < 50000000 || i >= 60000000), 0, s, done);
        b.own(w, items, "Armour", "MENU_Tab_10.png", 'p', names.of('p'), i -> i >= 40000, 0, s, done);
        b.own(w, items, "Talismans", "MENU_Tab_17.png", 't', names.of('t'), i -> true, 0, s, done);
        b.own(w, items, "Ashes of War", "MENU_Tab_15.png", 'a', names.of('a'), i -> true, 0, s, done);
        b.own(w, items, "Sorceries", "MENU_Tab_18.png", 'g', goods, i -> true, 1 << 5 | 1 << 17, s, done);
        b.own(w, items, "Incantations", "MENU_Tab_18.png", 'g', goods, i -> true, 1 << 16 | 1 << 18, s, done);
        b.own(w, items, "Spirits", "MENU_FL_Buddy_01.png", 'g', goods, i -> i % 1000 == 0, 1 << 7 | 1 << 8, s, done);
        b.own(w, items, "Crystal Tears", "MENU_ItemIcon_00609.png", 'g', goods, i -> true, 1 << 10, s, done);
        String[][] each = {{"Golden Seeds", "Golden Seed"}, {"Sacred Tears", "Sacred Tear"}, {"Memory Stones", "Memory Stone"}, {"Talisman Pouches", "Talisman Pouch"}, {"Map fragments", "Map: *"}, {"Whetblades", "* Whetblade"}, {"Cookbooks", "*Cookbook*"}, {"Bell Bearings", "*Bell Bearing*"}, {"Stonesword Keys", "Stonesword Key"}, {"Larval Tears", "Larval Tear"}, {"Deathroot", "Deathroot"}, {"Scadutree Fragments", "Scadutree Fragment"}, {"Revered Spirit Ashes", "Revered Spirit Ash"}};
        for (String[] n : each) b.gather(w, n[0], n[1], goods, s, done);
        b.shelves.removeIf(x -> x.all.isEmpty()); return b;
    }
    private Shelf add(String n, String sign) { Shelf x = new Shelf(n, sign); shelves.add(x); return x; }
    private static void put(Shelf s, Entry e, Set<String> done) { e.done = e.byGame || done.contains("own." + e.key); if (e.done) s.done++; s.all.add(e); }
    interface Which { boolean is(int id); }
    private void own(EldenWorld w, EldenItems items, String name, String sign, char kind, Map<Integer, String> names, Which which, int sorts, EldenState s, Set<String> done) {
        Shelf x = add(name, sign); Map<String, Entry> by = new LinkedHashMap<>(); Set<Integer> has = new HashSet<>();
        if (s != null) { if (kind == 'w') for (int i : s.ownedWeapons) has.add(i / 10000 * 10000); else has.addAll(kind == 'p' ? s.ownedArmour : kind == 't' ? s.ownedTalismans : kind == 'a' ? s.ownedAshes : s.goods.keySet()); if (kind == 'g') has.addAll(s.chestGoods); if (sorts == (1 << 7 | 1 << 8)) { Set<Integer> base = new HashSet<>(); for (int i : has) base.add(i / 1000 * 1000); has = base; } }
        List<Integer> ids = new ArrayList<>(names.keySet()); ids.sort(null);
        for (int id : ids) {
            String n = names.get(id); EldenItems.Item t = items.get(kind, id); if (t == null || !which.is(id) || n.isEmpty() || n.startsWith("[") || n.contains("ERROR") || n.endsWith("(Altered)") || sorts != 0 && (t.more < 0 || t.more > 30 || (sorts >> t.more & 1) == 0)) continue;
            boolean mine = has.contains(id); Entry e = by.get(n); if (e != null) { if (mine && !e.byGame) { e.byGame = e.done = true; x.done++; } continue; }
            e = new Entry(); e.key = "" + kind + id; e.name = n.startsWith("Ash of War: ") ? n.substring(12) : n; e.kind = kind; e.item = id; e.order = ((long) t.group << 32) + t.sort; EldenWorld.Find best = null;
            for (EldenWorld.Find f : w.of(kind, id)) { if (f.flag > 0 && s != null && s.flag(f.flag)) mine = true; if (best == null || f.how < best.how || f.how == best.how && best.realm.isEmpty() && !f.realm.isEmpty()) best = f; }
            if (best != null) { e.how = best.how; e.where = words(w, best); if (best.how == 0 && !best.realm.isEmpty()) { e.spot = best; e.group = best.land; } }
            e.byGame = mine; put(x, e, done); by.put(n, e);
        }
        x.all.sort((a, c) -> Long.compare(a.order, c.order));
    }
    private void gather(EldenWorld w, String name, String like, Map<Integer, String> goods, EldenState s, Set<String> done) {
        Shelf x = null; Set<Integer> had = new HashSet<>(); String core = like.replace("*", ""); boolean many = like.contains("*");
        for (Map.Entry<Integer, String> g : goods.entrySet()) {
            String n = g.getValue(); if (many ? !n.contains(core) : !n.equals(core)) continue;
            for (EldenWorld.Find f : w.of('g', g.getKey())) { if (f.flag <= 0 || f.how == 2 || !had.add(f.flag)) continue; if (x == null) x = add(name, null); Entry e = new Entry(); e.key = "e" + f.flag; e.kind = 'g'; e.item = g.getKey(); e.name = n; e.how = f.how; e.where = words(w, f); e.group = f.land; e.order = f.order; if (!f.realm.isEmpty()) e.spot = f; e.byGame = s != null && s.flag(f.flag); put(x, e, done); }
        }
        if (x != null) x.all.sort((a, c) -> a.order != c.order ? Long.compare(a.order, c.order) : a.name.equals(c.name) ? a.key.compareTo(c.key) : a.name.compareTo(c.name));
    }
    static String words(EldenWorld w, EldenWorld.Find f) { return f.how == 2 ? "Sold by a merchant" : f.how == 1 ? "A foe carries it" : f.realm.isEmpty() ? "From someone you meet, or a reward" : w.around(f); }
}
