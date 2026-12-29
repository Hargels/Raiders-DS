// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import java.io.IOException;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashMap;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;

/**
 * What the files of Fire Emblem: Fortune's Weave say, for its companion: the people, what they like, what each route asks before they join, gifts and materials and where those are found, the
 * calendar, subquests and paralogues, in the language the game is played in. Read while the game runs from the copy it runs from; none of it is in the app. Names in the game's tables are
 * Japanese and are the keys here. No Android classes: WeaveJvmTest runs it.
 */
final class WeaveWords {
    /** One of the game's files, whole and unpacked */
    interface Source { byte[] read(String path) throws IOException; }
    static final int LOVES = 3, LIKES = 2, FINE = 1, POOR = 0; static final String[] FOOD = {"meat", "fish", "vegetables"}, TASTE = {"sweet", "spicy", "bitter", "unusual"};

    static final class Person {
        String key, name, title = "", about = "", likes = "", dislikes = "", hobby = ""; int hash, month, day, serial; String rid; final Set<String> love = new HashSet<>(), hate = new HashSet<>(), loveKind = new HashSet<>(), hateKind = new HashSet<>(); final int[] food = new int[3], taste = new int[4];
        /** In battle: how often of a hundred a level raises each value (GROWS), which skills come easy (1) or hard (-1) to them (SKILLS), what they learn, and the classes the game has in mind for them, the first one first */
        final int[] grow = new int[9], good = new int[13]; final List<Learn> learns = new ArrayList<>(); String[] path = {}, lists = {};
        /** What a route asks before they join, by the route's number */
        final Map<Integer, Ask> ask = new HashMap<>();
        /** How well a gift goes down: the game's own rule. On their birthday anything does; then the things they love or can't stand; then more of the kinds they like than of those they don't */
        int feels(Item i, int month, int day) { if (this.month == month && this.day == day) return LOVES; if (love.contains(i.id)) return LOVES; if (hate.contains(i.id)) return POOR; int n = 0; for (String k : i.kinds) { if (loveKind.contains(k)) n++; if (hateKind.contains(k)) n--; } return n > 0 ? LIKES : n < 0 ? POOR : FINE; }
    }
    static final class Ask { int support, renown; String[] flags = {}, hints = {}; }
    static final class Item { String id, name, says = "", icon; int hash, use, food = -1, bonus; String[] kinds = {}; final Map<String, Integer> hits = new HashMap<>(); boolean gift; final List<Find> at = new ArrayList<>(); }
    /** An ability or an art, and what it takes: a level, or a skill (SKILLS) at a rank (1 to 12: E, E+, D ... S+) */
    static final class Learn { String name; int level, skill, rank; }
    /** A class; types: what it counts as when a weapon is good against something (TYPES) */
    static final class Job { String key, name = ""; int hash, rank; final int[] grow = new int[9]; final Set<String> types = new HashSet<>(); }
    /** What the game opens at the start of a chapter's free time, by the names of its variables */
    static final class Opens { int part, chapter, route; String[] flags = {}, only = {}; }
    /** One of the tips the game shows while it loads, and what has to be so before it does */
    static final class Tip { String title, says; String[] when = {}; }
    static final String[] GROWS = {"HP", "力", "魔力", "技", "速さ", "幸運", "守備", "魔防", "魅力"}, SKILLS = {"剣", "槍", "斧", "弓", "格闘", "黒魔", "白魔", "特殊", "歩兵", "騎兵", "重装", "飛行", "指揮"}, TYPES = {"騎兵", "飛行", "重装", "獣", "冥魔", "竜", "歩兵"};
    /** Where a thing turns up on the world map, in how many of a hundred tries; first: only the first time */
    static final class Find { String spot; int chance; boolean first; }
    static final class Spot { String key, name, region = ""; int hash; }
    static final class Quest { String key, name = "", says = "", goal = "", client = "", kind = ""; int hash, year, month, day, endPart, endChapter, gold, renown; String[] to = {}, bring = {}, reward = {}; int many; boolean one; String[] any = {}; }
    static final class Side { String key, name = "", says = "", who, by, spot, flag, taken; int hash, routes, hour; final int[] accept = new int[4], start = new int[4]; int[] route = {}, acceptM = {}, acceptD = {}, startM = {}, startD = {}; int gold, renown; String[] reward = {}; }
    static final class Day { String name, says, icon; int kind, month, day, part; int[][] week; }
    static final class Dish { String name; int zones, renown, food, taste, bit; }
    static final class Talk { String key, a, b; int rank, part, chapter, route; String[] flags = {}; }

    final Map<String, Person> people = new LinkedHashMap<>(); final Map<Integer, Person> byHash = new HashMap<>(); final Map<String, Item> items = new HashMap<>(); final Map<Integer, Item> itemBy = new HashMap<>(); final Map<String, Spot> spots = new HashMap<>(); final Map<Integer, Quest> quests = new HashMap<>(); final List<Side> sides = new ArrayList<>();
    final List<Day> days = new ArrayList<>(); final List<Dish> dishes = new ArrayList<>(), training = new ArrayList<>(); final List<Talk> talks = new ArrayList<>(); final Map<Integer, Job> jobs = new HashMap<>(); final Map<String, Job> jobBy = new HashMap<>(); final List<Opens> opens = new ArrayList<>(); final List<Tip> tips = new ArrayList<>(); final int[][] renown;   // {level, the part it needs, points in all}
    final Set<Integer> letters = new HashSet<>(); final String language; String lacks = ""; private final Map<String, String> text = new HashMap<>(60000); private final Source from;
    static final String[] ROUTE = {"", "カイ", "ディートリヒ", "セオドラ", "レダ", "ベルトラン", "タリムーン", "オルヘル", "アナトリア", "イシュマール"};

    /** The folder of the game's texts for a console language */
    static String folder(String l) { switch (l) { case "ja": return "JPja"; case "en-GB": return "EUen"; case "fr": return "EUfr"; case "fr-CA": return "USfr"; case "de": return "EUde"; case "it": return "EUit"; case "es": return "EUes"; case "es-419": return "USes"; case "ko": return "KRko"; case "zh-Hans": case "zh-CN": return "CNzh"; case "zh-Hant": case "zh-TW": return "TWzh"; default: return "USen"; } }

    WeaveWords(Source from, String language) throws IOException {
        this.from = from; this.language = language; for (String f : new String[] {"Person", "Roster", "Item", "Quest", "Spot", "BattleTitle", "System_Notice", "System_Facility", "ScoutInfo"}) WeaveTable.texts(from.read("Msg/" + folder(language) + "/" + f + ".msbt.zst"), text);
        items(); people(); renown = renown(); for (int i = 0; i < 9; i++) try { if (i == 0) spots(); else if (i == 1) quests(); else if (i == 2) sides(); else if (i == 3) days(); else if (i == 4) meals(); else if (i == 5) jobs(); else if (i == 6) opens(); else if (i == 7) learns(); else tips(); } catch (IOException | RuntimeException e) { lacks += (lacks.isEmpty() ? "" : "; ") + new String[] {"places", "quests", "paralogues", "calendar", "meals", "classes", "what opens", "abilities", "tips"}[i] + ": " + e.getMessage(); }   // the companion does without
        for (int c = 32; c < 0x180; c++) letters.add(c); for (int c : new int[] {0x2013, 0x2014, 0x2018, 0x2019, 0x201C, 0x201D, 0x2026, 0x2022, 0x00D7, 0x00B7}) letters.add(c); for (String v : text.values()) v.codePoints().forEach(letters::add); text.clear();
    }
    private Map<String, WeaveTable> table(String n) throws IOException { return WeaveTable.of(from.read("GameData/" + n + ".bin")); }
    private static WeaveTable sheet(Map<String, WeaveTable> m, String n) throws IOException { WeaveTable t = m.get(n); if (t == null) throw new IOException("no sheet " + n); return t; }
    private String t(String k) { String s = k == null ? null : text.get(k); return s == null ? "" : s; }

    private void items() throws IOException {
        WeaveTable t = sheet(table("Item"), "アイテム");
        for (int r = 0; r < t.rows; r++) {
            if (t.id[r] == null) continue; boolean thing = t.num(r, "種類") == 14; Item i = new Item(); i.id = t.id[r]; i.hash = WeaveTable.hash(i.id); i.name = t(t.str(r, "名前")); if (i.name.isEmpty()) continue; i.says = t(t.str(r, "ヘルプ")); i.use = t.num(r, "用途"); i.icon = t.str(r, "アイコン名"); i.gift = thing && i.use == 19; i.bonus = t.num(r, "レア度"); i.kinds = t.strs(r, "分類"); if (thing && i.use == 20) i.food = t.num(r, "素材"); if (!thing && t.has("装備スキル")) for (String s : t.strs(r, "装備スキル")) for (String k : TYPES) if (s.equals("SID_" + k + "有効")) i.hits.merge(k, 2, Math::max); else if (s.equals("SID_" + k + "特効")) i.hits.put(k, 3); items.put(i.id, i); itemBy.put(i.hash, i);
        }
    }
    private void people() throws IOException {
        WeaveTable t = sheet(table("Person"), "個人"), f = sheet(table("Profile"), "プロフィール"); Map<String, Integer> at = new HashMap<>(); for (int r = 0; r < f.rows; r++) if (f.id[r] != null) at.putIfAbsent(f.id[r], r);
        for (int r = 0; r < t.rows; r++) {
            if (t.id[r] == null || t.num(r, "通し番号") == 0) continue; Person p = new Person(); p.key = t.id[r].substring(4); p.hash = WeaveTable.hash(t.id[r]); p.name = t(t.str(r, "名前")); p.serial = t.num(r, "通し番号"); p.rid = t.str(r, "支援関係"); if (p.name.isEmpty()) continue;
            Integer q = at.get(t.str(r, "プロフィール")); if (q != null) {
                p.month = f.num(q, "月"); p.day = f.num(q, "日"); p.title = t(f.str(q, "肩書")); p.likes = t(f.str(q, "好きなもの")); p.dislikes = t(f.str(q, "嫌いなもの")); p.hobby = t(f.str(q, "趣味")); p.about = t(f.str(q, "スカウト紹介文"));
                p.love.addAll(Arrays.asList(f.strs(q, "贈り物_好"))); p.hate.addAll(Arrays.asList(f.strs(q, "贈り物_嫌"))); p.loveKind.addAll(Arrays.asList(f.strs(q, "分類_好"))); p.hateKind.addAll(Arrays.asList(f.strs(q, "分類_嫌")));
                String[] a = {"肉", "魚", "野菜"}, b = {"甘味", "辛味", "苦味", "珍味"}; for (int i = 0; i < 3; i++) p.food[i] = f.num(q, a[i]); for (int i = 0; i < 4; i++) p.taste[i] = f.num(q, b[i]);
            }
            if (t.has("技能習得")) { p.lists = t.strs(r, "技能習得"); p.path = t.strs(r, "後期デフォルト兵種"); for (int i = 0; i < 9; i++) p.grow[i] = t.num(r, GROWS[i] + "#5"); for (int i = 0; i < 13; i++) p.good[i] = Integer.signum(t.num(r, SKILLS[i] + (i == 9 ? "" : "#2"))); }
            people.put(p.key, p); byHash.put(p.hash, p);
        }
        Map<String, WeaveTable> m = table("Reliance"); WeaveTable s = sheet(m, "スカウト"); Person p = null;
        for (int r = 0; r < s.rows; r++) { if (s.id[r] != null) p = people.get(s.id[r].substring(4)); if (p == null) continue; Ask a = new Ask(); a.support = s.num(r, "支援レベル"); a.renown = s.num(r, "名声レベル"); a.flags = s.strs(r, "必要フラグ"); a.hints = s.strs(r, "匂わせフラグ段階"); p.ask.put(s.num(r, "ルート"), a); }
        s = sheet(m, "支援会話"); for (int r = 0; r < s.rows; r++) { if (s.id[r] == null) continue; Talk k = new Talk(); k.key = s.id[r]; k.a = s.str(r, "対象１"); k.b = s.str(r, "対象２"); if (k.a == null || k.b == null) continue; k.a = k.a.substring(4); k.b = k.b.substring(4); k.rank = s.num(r, "ランク"); k.part = s.num(r, "部"); k.chapter = s.num(r, "章"); k.route = s.num(r, "ルート"); k.flags = s.strs(r, "フラグ"); talks.add(k); }
    }
    private void jobs() throws IOException {
        Map<String, String> m = new HashMap<>(); WeaveTable.texts(from.read("Msg/" + folder(language) + "/Job.msbt.zst"), m); WeaveTable t = sheet(table("Job"), "兵種");
        for (int r = 0; r < t.rows; r++) { if (t.id[r] == null) continue; Job j = new Job(); j.key = t.id[r]; j.hash = WeaveTable.hash(j.key); j.name = say(m.get(t.str(r, "名前"))); j.rank = t.num(r, "ランク"); for (int i = 0; i < 9; i++) j.grow[i] = t.has(GROWS[i] + "#5") ? t.num(r, GROWS[i] + "#5") : 0; for (String s : t.strs(r, "属性スキル")) for (String k : TYPES) if (s.equals("SID_" + k)) j.types.add(k); jobs.put(j.hash, j); jobBy.put(j.key, j); }
    }
    private void opens() throws IOException {
        WeaveTable t = sheet(table("Chapter"), "フラグ開放"); for (int r = 0; r < t.rows; r++) { Opens o = new Opens(); o.part = t.num(r, "部"); o.chapter = t.num(r, "章"); o.route = t.num(r, "ルート"); o.only = t.strs(r, "条件フラグ"); o.flags = t.strs(r, "利用許可フラグ"); if (o.chapter > 0) opens.add(o); }
    }
    /** What each of the people learns by level and by skill; the list everyone shares comes last */
    private void learns() throws IOException {
        Map<String, String> m = new HashMap<>(), name = new HashMap<>(); WeaveTable.texts(from.read("Msg/" + folder(language) + "/Skill.msbt.zst"), m); WeaveTable s = sheet(table("Skill"), "スキル"), t = sheet(table("Growth"), "技能習得"); Map<String, List<Integer>> of = new HashMap<>(); String at = null; Set<String> want = new HashSet<>();
        for (int r = 0; r < t.rows; r++) { if (t.id[r] != null) at = t.id[r]; of.computeIfAbsent(at, k -> new ArrayList<>()).add(r); want.add(t.str(r, "スキル")); }
        for (int r = 0; r < s.rows; r++) if (s.id[r] != null && want.contains(s.id[r])) { String n = m.get(s.str(r, "名前")); Item i = items.get(s.str(r, "強制装備")); n = n != null && !n.isEmpty() ? n : i == null ? "" : i.name; if (n.isEmpty()) continue; String id = s.id[r]; int lv = id.indexOf("ＬＶ"); if (lv > 0 && lv + 2 < id.length()) n += " " + (char) (id.charAt(lv + 2) - 0xFF10 + 48); else if (id.endsWith("＋") && !n.endsWith("+")) n += "+"; name.put(id, say(n)); }   // the game puts the number in itself
        for (Person p : people.values()) for (int own = 1; own >= 0; own--) for (String l : p.lists) if (l.equals("LID_汎用") == (own == 0)) for (int r : of.getOrDefault(l, new ArrayList<>())) { Learn k = new Learn(); k.name = name.get(t.str(r, "スキル")); if (k.name == null) continue; k.level = t.num(r, "レベル"); k.skill = t.num(r, "技能タイプ"); k.rank = t.num(r, "技能レベル"); if (k.skill < 13 && (k.level > 1 || k.rank > 0)) p.learns.add(k); }
    }
    /** The tips of the game, without those that show a button, a picture or a word only the game can put in */
    private void tips() throws IOException {
        Map<String, String> m = new HashMap<>(); WeaveTable.texts(from.read("Msg/" + folder(language) + "/Tips.msbt.zst"), m, true); WeaveTable t = sheet(table("Tutorial"), "TIPS");
        for (int r = 0; r < t.rows; r++) { Tip k = new Tip(); k.title = m.get(t.str(r, "種類に応じたパラメータ1")); k.says = m.get(t.str(r, "種類に応じたパラメータ2")); if (k.title == null || k.says == null || t.num(r, "種類") != 0) continue; boolean hole = false; for (int c : (k.title + k.says).toCharArray()) hole |= c >= 0xE000 && c < 0xF900; for (int i = 1; i <= 3; i++) hole |= t.num(r, "条件" + i + "種類") == 2; if (hole || k.says.length() < 20) continue; List<String> w = new ArrayList<>(); for (int i = 1; i <= 3; i++) if (t.num(r, "条件" + i + "種類") == 1 && t.str(r, "条件" + i + "パラメータ") != null) w.add(t.str(r, "条件" + i + "パラメータ")); k.when = w.toArray(new String[0]); say(k.title); say(k.says); tips.add(k); }
    }
    /** A text the companion shows: its letters are wanted too */
    private String say(String s) { if (s == null) return ""; s.codePoints().forEach(letters::add); return s; }
    private int[][] renown() throws IOException { WeaveTable t = sheet(table("Reward"), "名声"); int[][] a = new int[t.rows][]; int sum = 0; for (int r = 0; r < t.rows; r++) a[r] = new int[] {t.num(r, "LV"), t.num(r, "必要部"), sum += t.num(r, "必要経験")}; return a; }
    private void spots() throws IOException {
        Map<String, WeaveTable> m = table("Gmap"); WeaveTable t = sheet(m, "スポット"); for (int r = 0; r < t.rows; r++) { if (t.id[r] == null) continue; Spot s = new Spot(); s.key = t.id[r]; s.hash = WeaveTable.hash(s.key); s.name = t(t.str(r, "名前")); if (!s.name.isEmpty()) spots.put(s.key, s); }
        t = sheet(m, "探索"); String at = null; for (int r = 0; r < t.rows; r++) { if (t.id[r] != null) at = t.id[r].startsWith("E_") ? t.id[r].substring(2) : null; String c = t.str(r, "候補"); Item i = c == null ? null : items.get("IID_" + c); if (at == null || i == null || !spots.containsKey(at) || t.strs(r, "初回条件").length > 0) continue; Find f = new Find(); f.spot = at; f.chance = t.num(r, "確率"); f.first = t.num(r, "初回") != 0; if (f.chance > 0 || f.first) i.at.add(f); }
        for (Item i : items.values()) i.at.sort((a, b) -> b.chance - a.chance);
    }
    private void quests() throws IOException {
        Map<String, WeaveTable> m = table("Subquest"); WeaveTable t = sheet(m, "サブクエスト"), k = sheet(m, "納品アイテム種類"); Map<String, String[]> any = new HashMap<>(); Map<String, String> of = new HashMap<>(); for (int r = 0; r < k.rows; r++) if (k.id[r] != null) { any.put(k.id[r], k.strs(r, "アイテム")); of.put(k.id[r], t(k.str(r, "名前"))); }
        for (int r = 0; r < t.rows; r++) {
            if (t.id[r] == null) continue; Quest q = new Quest(); q.key = t.id[r]; q.hash = WeaveTable.hash(q.key); q.name = t(t.str(r, "名前")); if (q.name.isEmpty()) continue; q.says = t(t.str(r, "内容")); q.goal = t(t.str(r, "達成条件")); q.client = t(t.str(r, "依頼人")); q.to = t.strs(r, "目的地"); q.year = t.num(r, "終了(年)"); q.month = t.num(r, "終了(月)"); q.day = t.num(r, "終了(日)"); q.endPart = t.num(r, "終了(部)"); q.endChapter = t.num(r, "終了(章)");
            q.bring = t.strs(r, "納品アイテム"); q.many = Math.max(1, t.num(r, "納品数")); q.one = t.num(r, "AND/OR") == 1; q.any = any.getOrDefault(t.str(r, "納品アイテム種類"), new String[0]); q.kind = of.getOrDefault(t.str(r, "納品アイテム種類"), ""); q.gold = t.num(r, "金"); q.renown = t.num(r, "名声"); q.reward = t.strs(r, "アイテム"); quests.put(q.hash, q);
        }
    }
    private void sides() throws IOException {
        WeaveTable t = sheet(table("SideStory"), "外伝"); for (int r = 0; r < t.rows; r++) {
            if (t.id[r] == null) continue; Side s = new Side(); s.key = t.id[r]; s.hash = WeaveTable.hash(s.key); s.name = t(t.str(r, "名前")); s.says = t(t.str(r, "内容")); s.who = cut(t.str(r, "対象者")); s.by = cut(t.str(r, "会話対象")); s.spot = t.str(r, "スポット"); s.routes = t.num(r, "発生するルート"); s.hour = t.num(r, "時刻"); s.flag = t.str(r, "フラグ"); s.taken = t.str(r, "受注フラグ"); String[] c = {"開始(月)", "開始(日)", "終了(月)", "終了(日)"}; for (int i = 0; i < 4; i++) { s.accept[i] = t.num(r, c[i]); s.start[i] = t.num(r, c[i] + "#2"); }
            s.route = t.nums(r, "ルート"); s.acceptM = t.nums(r, "受注終了（月）"); s.acceptD = t.nums(r, "受注終了（日）"); s.startM = t.nums(r, "発生終了（月）"); s.startD = t.nums(r, "発生終了（日）"); s.gold = t.num(r, "金"); s.renown = t.num(r, "名声"); s.reward = t.strs(r, "アイテム"); sides.add(s);
        }
    }
    private static String cut(String p) { return p == null ? null : p.startsWith("PID_") ? p.substring(4) : p; }
    private void days() throws IOException {
        Map<String, WeaveTable> m = table("Calendar"); WeaveTable t = sheet(m, "カレンダー詳細"), d = sheet(m, "カレンダー"); Map<String, Day> by = new HashMap<>(); String[] w = {"日", "月", "火", "水", "木", "金", "土"};
        for (int r = 0; r < t.rows; r++) { Day k = new Day(); k.name = t(t.str(r, "名前")); k.says = t(t.str(r, "詳細")); k.kind = t.num(r, "種類"); k.icon = t.str(r, "アイコン"); if (t.id[r] == null || k.name.isEmpty()) continue; by.put(t.id[r], k); k.week = new int[7][]; boolean weekly = false; for (int i = 0; i < 7; i++) { k.week[i] = t.nums(r, "第○" + w[i] + "曜日"); weekly |= k.week[i].length > 0; } if (weekly) days.add(k); }
        for (int r = 0; r < d.rows; r++) { Day f = by.get(d.str(r, "祭り")); if (f == null) continue; Day k = new Day(); k.name = f.name; k.says = f.says; k.kind = f.kind; k.icon = f.icon; k.month = d.num(r, "月"); k.day = d.num(r, "日"); k.part = d.num(r, "部"); days.add(k); }
    }
    private void meals() throws IOException {
        Map<String, WeaveTable> m = table("Facility"); WeaveTable t = sheet(m, "料理"); for (int r = 0; r < t.rows; r++) { Dish d = new Dish(); d.name = t(t.str(r, "名前")); d.zones = t.num(r, "スケジュール"); d.renown = t.num(r, "名声レベル"); d.food = t.num(r, "素材"); d.taste = t.num(r, "味"); d.bit = r; dishes.add(d); }
        t = sheet(m, "訓練場"); for (int r = 0; r < t.rows; r++) { Dish d = new Dish(); d.name = t(t.str(r, "名前")); d.renown = t.num(r, "名声レベル"); d.bit = r; training.add(d); }
    }
}
