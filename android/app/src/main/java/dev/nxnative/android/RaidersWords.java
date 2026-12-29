// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import java.io.IOException;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/**
 * What the files of Splatoon Raiders say, for its companion: the places to raid with the Salmonids, rewards, scrolls and compasses of each, what the game's own field notes say about each
 * Salmonid, and the relics. In the language the game is played in, read while it runs from the copy it runs from; none of it is in the app. No Android classes: RaidersJvmTest runs it.
 */
final class RaidersWords {
    /** One of the game's files, whole and unpacked */
    interface Source { byte[] read(String path) throws IOException; }

    /** part: how far into the story a place is (0 the first islands ... 4 the last, AFTER); level: the Salmonids' there, and on the two harder settings (0: none) */
    static final int LAST = 4, AFTER = 5, RAID = 0, CRYSTAL = 1, RUINS = 2, DEN = 3, BOSS = 4, CHALLENGE = 5;
    static final class Place {
        String id, name, island = ""; int part, kind; final int[] level = new int[3]; final List<Foe> foes = new ArrayList<>(); final List<String> scrolls = new ArrayList<>(); final List<Place> compass = new ArrayList<>(); final List<Reward> rewards = new ArrayList<>();
        /** For a challenge: where its compass turns up */
        Place from;
    }
    /** what: relic, weapon, material, part, shards, gadget; key: its picture's name; tank: for one tank only ("" for all); how: 0 the first clear, 1 and 2 on the harder settings */
    static final class Reward { String what, key, name, tank = ""; int many, how; }
    static final class Foe { String id, name, does = "", beat = "", notes = "", drop = "", dropName = ""; int rank; final List<Place> at = new ArrayList<>(); }
    static final int LESSER = 0, BOSSES = 1, ELITE = 2, MYTHIC = 3;
    /** Something to build on the ship and what it takes; kind: SHIP a level of the ship, ROOM a facility on it, GADGET; ship: the ship's level it asks for */
    static final class Build { String id, name, says = "", tank = ""; int kind, ship = 1, shards; final List<Need> needs = new ArrayList<>(); }
    static final class Need { String key, name; int many; }
    static final int SHIP = 0, ROOM = 1, GADGET = 2; static final String[] TANKS = {"Agility", "Strength", "Technique"};
    static final class Relic { String id, name, power, says = ""; final List<Place> at = new ArrayList<>(); }

    final Map<String, Place> places = new LinkedHashMap<>(); final Map<String, Foe> foes = new LinkedHashMap<>(); final Map<String, Relic> relics = new LinkedHashMap<>(); final Map<String, String> scrolls = new LinkedHashMap<>(); final Map<String, Place> scrollAt = new HashMap<>();
    /** The challenges by the number the game keeps their compass under */
    final Map<Integer, String> challenges = new HashMap<>();
    /** In the order they can be built; the materials by their picture's name; the tanks' names by TANKS */
    final Map<String, Build> builds = new LinkedHashMap<>(); final Map<String, String> materials = new LinkedHashMap<>(), tanks = new HashMap<>();
    /** The game's own words for the harder settings, the kinds of Salmonids and what there is to do */
    final String[] harder = new String[3], ranks = new String[4], todo = new String[2]; final String language; String lacks = "";
    /** Its titles for a Salmonid's notes: what it does, how to beat it, more */
    final String[] notes = new String[3];

    /** The folder of the game's texts for a console language */
    static String folder(String l) { return "nl".equals(l) ? "EUnl" : WeaveWords.folder(l == null ? "en-US" : l); }

    private final Map<Integer, String> name = new HashMap<>(); private final Map<String, Map<String, String>> text = new HashMap<>();
    private static final String[] MSG = {"Glossary/DungeonName", "Glossary/General", "Glossary/IslandName", "Glossary/EnemyName", "Glossary/EnemyCategoryName", "Glossary/BossName", "Glossary/ItemName_EnemyMaterial", "Glossary/ItemName_General", "Glossary/ItemName_Relic", "Glossary/ItemName_Scrapbook", "Glossary/RelicPower", "Glossary/WeaponName", "Glossary/GadgetName", "Glossary/GadgetPartsType", "Glossary/SystemName", "CommonMsg/Collection/CollectionEnemy", "CommonMsg/Relic/RelicPowerExp", "CommonMsg/Dungeon/DungeonMission", "CommonMsg/Gadget/GadgetExp", "Glossary/CampShipFeatureName", "LayoutMsg/CampShip_UpgradeCampMenu_00", "LayoutMsg/CampShip_CollectionEnemy_00"};

    /** Without the game's files, for the test */
    RaidersWords() { language = ""; }
    RaidersWords(Source from, String language) throws IOException {
        this.language = language; String[] want = new String[MSG.length]; for (int i = 0; i < want.length; i++) want[i] = MSG[i] + ".msbt";
        Map<String, byte[]> f = RaidersTable.files(from.read("Mals/" + folder(language) + ".Product.110.sarc.zs"), want);
        for (String m : MSG) { Map<String, String> t = new HashMap<>(); byte[] b = f.get(m + ".msbt"); if (b == null) throw new IOException("no " + m); WeaveTable.texts(b, t, m.endsWith("RelicPowerExp") ? 2 : m.endsWith("GadgetExp") ? 3 : -1); text.put(m.substring(m.lastIndexOf('/') + 1), t); for (String k : t.keySet()) { hashed(k); int cut = k.lastIndexOf('_'); if (cut > 0) hashed(k.substring(0, cut)); } }
        for (String s : new String[] {"Invalid", "Normal", "Hard", "VeryHard", "Common", "Rare", "Agility", "Strength", "Technique", "Relic", "Weapon", "EnemyMaterial", "Scrap", "Coin", "GadgetParts", "Gadget", "Default", "Zako", "Elite", "Boss"}) hashed(s);
        harder[0] = ""; harder[1] = t("SystemName", "Danger_Dry"); harder[2] = t("SystemName", "Danger_Hot"); String[] r = {"Zako", "Rare", "Elite", "Boss"}; for (int i = 0; i < 4; i++) ranks[i] = t("EnemyCategoryName", r[i]); todo[0] = t("DungeonMission", "Route"); todo[1] = t("DungeonMission", "Land"); for (int i = 0; i < 3; i++) notes[i] = t("CampShip_CollectionEnemy_00", "T_Title_0" + i); for (String k : TANKS) tanks.put(k, t("SystemName", "PlayerStyle_" + k + "_00"));
        for (String k : new java.util.TreeMap<>(text.get("ItemName_EnemyMaterial")).keySet()) if (!t("ItemName_EnemyMaterial", k).isEmpty()) materials.put(k, t("ItemName_EnemyMaterial", k));
        for (Map.Entry<String, String> e : new java.util.TreeMap<>(text.get("ItemName_Scrapbook")).entrySet()) if (!e.getValue().isEmpty() && !e.getKey().endsWith("_TwoLine")) scrolls.put(e.getKey(), e.getValue());
        foes(list(from, "CoopEnemyInfo")); relics(); Map<String, String> parts = new HashMap<>(); for (Map<?, ?> p : list(from, "GadgetPartsInfo")) parts.put(row(p), key(p.get("PartsType"))); places(list(from, "HuntDungeonInfo"), parts);
        try { builds(from); } catch (IOException | RuntimeException e) { lacks = "builds: " + e.getMessage(); }   // the companion does without
        try { for (Map<?, ?> m : list(from, "HuntChallengeDungeonInfo")) challenges.put(num(m.get("ChallengeDungeonId")), file(m.get("Dungeon"))); } catch (IOException | RuntimeException e) { lacks += (lacks.isEmpty() ? "" : "; ") + "challenges: " + e.getMessage(); }
        text.clear(); name.clear();
    }
    private void hashed(String s) { name.put(RaidersTable.hash(s), s); }
    private String t(String file, String k) { String s = k == null ? null : text.get(file).get(k); return s == null ? "" : s.replaceAll("\\s+", " ").replaceAll(" ([.,])", "$1").trim(); }
    /** The name behind a number of the tables, null for none */
    private String key(Object v) { String s = v instanceof Integer ? name.get(v) : null; return "Invalid".equals(s) ? null : s; }
    @SuppressWarnings("unchecked") private static List<Map<?, ?>> list(Source from, String n) throws IOException { Object o = RaidersTable.of(from.read("RSDB/" + n + ".Product.110.rstbl.byml.zs")); if (!(o instanceof List)) throw new IOException("the table " + n); return (List<Map<?, ?>>) o; }
    private static List<?> many(Map<?, ?> m, String k) { Object o = m.get(k); return o instanceof List ? (List<?>) o : Collections.emptyList(); }
    private static String row(Map<?, ?> m) { return file(m.get("__RowId")); }
    /** "Work/Gyml/X.spl__Y.gyml" is X */
    private static String file(Object v) { if (!(v instanceof String)) return ""; String s = (String) v; s = s.substring(s.lastIndexOf('/') + 1); int d = s.indexOf('.'); return d < 0 ? s : s.substring(0, d); }
    private static int num(Object v) { return v instanceof Number ? ((Number) v).intValue() : 0; }

    private void foes(List<Map<?, ?>> l) {
        for (Map<?, ?> m : l) {
            Foe f = new Foe(); f.id = key(m.get("Type")); f.name = t("EnemyName", f.id); if (f.id == null || f.name.isEmpty()) continue; String r = key(m.get("Category")); f.rank = "Boss".equals(r) ? MYTHIC : "Elite".equals(r) ? ELITE : "Rare".equals(r) ? BOSSES : LESSER;
            f.does = notes(f.id + "_Behavior_00"); f.beat = notes(f.id + "_Defeat_00"); f.notes = (notes(f.id + "_Habitat_01") + "\n" + notes(f.id + "_Habitat_02")).trim(); String d = key(m.get("DropMaterial")); if (d != null) { f.drop = d + "_00"; f.dropName = t("ItemName_EnemyMaterial", f.drop); if (f.dropName.isEmpty()) f.drop = ""; } foes.put(f.id, f);
        }
    }
    /** The game's notes, one a line: it begins each with a dot of its own */
    private String notes(String k) { StringBuilder s = new StringBuilder(); for (String p : t("CollectionEnemy", k).split("\u30FB")) if (!p.trim().isEmpty()) s.append(s.length() > 0 ? "\n" : "").append(p.trim()); return s.toString(); }

    /** A relic's text without the numbers the game puts in itself, as they grow with the relic's level */
    private String plain(String s) {
        String h = String.valueOf(WeaveTable.HOLE); s = s.replaceAll(" ?[(\uFF08]" + h + "[)\uFF09]", ""); if (language.startsWith("en")) s = s.replaceAll(",? up to a max of " + h, "").replaceAll("by " + h + " sec", "a little"); return s.replaceAll(" ?" + h, "").replaceAll("\\s+", " ").trim();
    }
    private void relics() {
        for (String k : new java.util.TreeMap<>(text.get("RelicPower")).keySet()) {
            Relic r = new Relic(); r.id = k; r.power = t("RelicPower", k); r.name = t("ItemName_Relic", k + "_lv00"); r.says = plain(t("RelicPowerExp", k + "_lv1")); if (r.power.isEmpty() || r.name.isEmpty()) continue; relics.put(k, r);
        }
    }

    private void places(List<Map<?, ?>> l, Map<String, String> parts) {
        Map<String, List<String>> maps = new LinkedHashMap<>(); List<Place> all = new ArrayList<>();
        for (Map<?, ?> m : l) {
            Place p = new Place(); p.id = row(m); p.name = t("DungeonName", p.id); if (p.name.isEmpty() || p.id.startsWith("ph5_fort") && !p.id.equals("ph5_fort01") || p.id.startsWith("ph6")) continue;
            if (p.id.equals("ph5_fort01")) p.name = t("General", "EndlessDungeon");
            Object lv = m.get("Lv"); if (lv instanceof Map) for (Map.Entry<?, ?> e : ((Map<?, ?>) lv).entrySet()) { String k = key(e.getKey()); int i = "Normal".equals(k) ? 0 : "Hard".equals(k) ? 1 : "VeryHard".equals(k) ? 2 : -1; if (i >= 0) p.level[i] = num(e.getValue()); } for (int i = 1; i < 3; i++) if (p.level[i] <= p.level[0]) p.level[i] = 0;
            String is = key(m.get("Island")); p.island = t("IslandName", is); p.kind = p.id.startsWith("C_") ? CHALLENGE : p.id.startsWith("mini") ? DEN : p.id.contains("boss") ? BOSS : p.id.contains("fort") || p.id.equals("ph0_04") ? RUINS : p.id.contains("land") ? CRYSTAL : RAID;
            p.part = p.id.startsWith("ph5") || p.level[0] > 40 ? AFTER : is != null && is.startsWith("Ph") ? Math.min(LAST, is.charAt(2) - '0') : p.id.startsWith("ph") ? Math.min(LAST, p.id.charAt(2) - '0') : AFTER;
            if (p.kind != CHALLENGE) for (Object e : many(m, "EnemyIcons")) { Foe f = foes.get(key(e)); if (f != null && !p.foes.contains(f)) { p.foes.add(f); f.at.add(p); } }
            for (Object s : many(m, "DropScrap")) { String k = key(s); if (scrolls.containsKey(k)) { p.scrolls.add(k); scrollAt.put(k, p); } } List<String> c = new ArrayList<>(); for (Object s : many(m, "DropChallengeMap")) c.add(file(s)); maps.put(p.id, c);
            String[] at = {"ClearReward", "ClearRewardHard", "ClearRewardVeryHard", "ClearRewardAgility", "ClearRewardStrength", "ClearRewardTechnique"}, tank = {"", "", "", "Agility", "Strength", "Technique"};
            for (int i = 0; i < at.length; i++) for (Object o : many(m, at[i])) if (o instanceof Map) { Reward w = reward((Map<?, ?>) o, parts); if (w == null) continue; w.how = i < 3 ? i : 0; w.tank = i < 3 ? "" : t("SystemName", "PlayerStyle_" + tank[i] + "_00"); p.rewards.add(w); if (w.what.equals("relic")) { Relic r = relics.get(w.key); if (r != null && !r.at.contains(p)) r.at.add(p); } }
            same(p.rewards); all.add(p);
        }
        all.sort((a, b) -> a.part != b.part ? a.part - b.part : a.level[0] != b.level[0] ? a.level[0] - b.level[0] : a.id.compareTo(b.id)); for (Place p : all) places.put(p.id, p);
        for (Map.Entry<String, List<String>> e : maps.entrySet()) for (String c : e.getValue()) { Place p = places.get(e.getKey()), q = places.get(c); if (p == null || q == null) continue; p.compass.add(q); q.from = p; q.part = p.part; }
        for (Foe f : foes.values()) f.at.sort((a, b) -> a.level[0] - b.level[0]); for (Relic r : relics.values()) r.at.sort((a, b) -> a.level[0] - b.level[0]);
    }
    /** What every tank gets alike is no reward of a tank */
    private static void same(List<Reward> l) {
        for (int i = 0; i < l.size(); i++) { Reward a = l.get(i); if (a.tank.isEmpty()) continue; List<Reward> as = new ArrayList<>(); for (Reward b : l) if (!b.tank.isEmpty() && b.what.equals(a.what) && b.key.equals(a.key) && b.many == a.many && b.how == a.how) as.add(b); if (as.size() == 3) { a.tank = ""; as.remove(a); l.removeAll(as); } }
    }
    // ---------- The ship ----------
    private void builds(Source from) throws IOException {
        String cs = "Gyml/Singleton/spl__CampSeqParam.spl__CampSeqParam.bgyml", gc = "Gyml/Singleton/spl__GadgetCreateParam.spl__GadgetCreateParam.bgyml"; Map<String, byte[]> f = RaidersTable.files(from.read("Pack/SingletonParam.pack.zs"), cs, gc); if (f.size() != 2) throw new IOException("the ship's tables");
        Map<?, ?> seq = (Map<?, ?>) RaidersTable.of(f.get(cs)), cost = (Map<?, ?>) seq.get("FeatureReleaseNeedResource"); List<?> levels = many(seq, "ShipLvData"); List<Build> l = new ArrayList<>();
        for (int i = 1; i < levels.size(); i++) {
            Map<?, ?> m = (Map<?, ?>) levels.get(i); if (i > 1) { Build b = need(new Build(), m.get("NeedResource")); b.id = "ship_" + i; b.kind = SHIP; b.ship = i - 1; b.name = t("CampShip_UpgradeCampMenu_00", "Feature-Ship_000") + " " + i; b.says = t("CampShip_UpgradeCampMenu_00", "T_Explain_00-Feature-Ship_00" + (i - 2)); if (b.shards > 0 || !b.needs.isEmpty()) l.add(b); }
            for (Object o : many(m, "AvailableFeature")) { String k = key(o); if (k == null) continue; Object c = null; for (Map.Entry<?, ?> e : cost.entrySet()) if (k.equals(key(e.getKey()))) c = e.getValue(); Build b = need(new Build(), c); b.id = "room_" + k; b.kind = ROOM; b.ship = i; b.name = t("CampShipFeatureName", k); b.says = t("CampShip_UpgradeCampMenu_00", "T_Explain_00-Feature-" + k + "_000"); if (!b.name.isEmpty()) l.add(b); }
        }
        Map<Integer, String> tank = new HashMap<>(); for (Map<?, ?> m : list(from, "CoopGadgetInfo")) tank.put(num(m.get("Type")), key(m.get("Style")));
        List<Build> g = new ArrayList<>(); for (Map.Entry<?, ?> e : ((Map<?, ?>) ((Map<?, ?>) RaidersTable.of(f.get(gc))).get("Elem")).entrySet()) {
            String k = key(e.getKey()); if (k == null) continue; Map<?, ?> m = (Map<?, ?>) e.getValue(); Build b = need(new Build(), m.get("NeedResource")); b.id = k; b.kind = GADGET; b.ship = Math.max(1, num(m.get("CampShipLv"))); b.name = t("GadgetName", k); b.says = t("GadgetExp", k).replace(String.valueOf(WeaveTable.HOLE), language.startsWith("en") ? "the stick" : "").replace("  ", " "); String s = tank.get(num(e.getKey())); b.tank = java.util.Arrays.asList(TANKS).contains(s) ? s : ""; if (!b.name.isEmpty() && !b.tank.isEmpty()) g.add(b);
        }
        g.sort((a, b) -> a.ship != b.ship ? a.ship - b.ship : a.shards != b.shards ? a.shards - b.shards : a.name.compareTo(b.name)); l.addAll(g); for (Build b : l) builds.put(b.id, b);
    }
    private Build need(Build b, Object o) {
        if (!(o instanceof Map)) return b; Map<?, ?> m = (Map<?, ?>) o; b.shards = num(m.get("CoinNum"));
        for (Object x : many(m, "EnemyMaterial")) { Map<?, ?> k = (Map<?, ?>) x; String t = key(k.get("Type")); if (t == null) continue; Need n = new Need(); n.key = t + ("Rare".equals(key(k.get("Rarity"))) ? "_01" : "_00"); n.name = t("ItemName_EnemyMaterial", n.key); n.many = num(k.get("Num")); if (!n.name.isEmpty()) b.needs.add(n); }
        return b;
    }
    /** Who drops a material */
    List<Foe> drops(String material) { List<Foe> l = new ArrayList<>(); for (Foe f : foes.values()) if (f.drop.equals(material)) l.add(f); l.sort((a, b) -> a.rank - b.rank); return l; }
    /** Where a material comes from, the best first: a den full of the one who drops it, then the places where the most of its kind wait, the easier first (not the first islands: a cleared one closes); for one no Salmonid drops, the first clears that give it */
    List<Place> sources(String material) {
        List<Foe> from = drops(material); Map<Place, Integer> n = new LinkedHashMap<>();
        for (Place p : places.values()) { int k = 0; if (p.part == 0) continue; if (from.isEmpty()) { for (Reward r : p.rewards) if (r.how == 0 && r.key.equals(material)) k = 1; } else { for (Foe f : p.foes) if (from.contains(f)) k++; if (k > 0 && p.kind == DEN) k += 10; } if (k > 0) n.put(p, k); }
        List<Place> l = new ArrayList<>(n.keySet()); l.sort((a, b) -> !n.get(a).equals(n.get(b)) ? n.get(b) - n.get(a) : a.level[0] - b.level[0]); return l;
    }

    private Reward reward(Map<?, ?> m, Map<String, String> parts) {
        Reward w = new Reward(); w.many = Math.max(1, num(m.get("Num"))); String k;
        if ((k = key(m.get("Relic"))) != null && relics.containsKey(k)) { w.what = "relic"; w.key = k; w.name = relics.get(k).name; w.many = 1; }
        else if ((k = key(m.get("WeaponType"))) != null) { w.what = "weapon"; w.key = k; w.name = t("WeaponName", k); w.many = 1; }
        else if ((k = key(m.get("GadgetType"))) != null) { w.what = "gadget"; w.key = k; w.name = t("GadgetName", k); w.many = 1; }
        else if ((k = key(m.get("EnemyMaterial"))) != null) { w.what = "material"; w.key = k + ("Mystic".equals(k) ? "_01" : "_00"); w.name = t("ItemName_EnemyMaterial", w.key); }
        else if ((k = parts.get(file(m.get("GadgetParts")))) != null) { w.what = "part"; w.key = k; w.name = t("GadgetPartsType", k); w.many = 1; }
        else if ("Coin".equals(key(m.get("Type")))) { w.what = "shards"; w.key = ""; w.name = t("ItemName_General", "Coin"); }
        else return null;
        return w.name.isEmpty() ? null : w;
    }
}
