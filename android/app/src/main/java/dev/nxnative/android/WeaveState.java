// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.time.LocalDate;
import java.time.temporal.ChronoUnit;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/**
 * Fire Emblem: Fortune's Weave as it is being played, for its companion: what few_companion.c read, taken apart, and what follows from it with the game's own rules (WeaveWords). What a name
 * is stored under is from "Fortune's Weave save editing" (CC BY 4.0) and the game's code. No Android classes: WeaveJvmTest runs it.
 */
final class WeaveState {
    static final int[] SUPPORT = {0, 400, 1400, 2400, 3200};   // the points a support level begins at: 1 to 5
    static final int OFFERED = 1, TAKEN = 2, REPORT = 3, DONE = 4, MISSED = 5; static final int ESHMEL = 9;

    /** skill: the experience in each of WeaveWords.SKILLS; gear: what they carry, by its name's hash */
    static final class Unit { int person, job, force, level, hp, spirit; final int[] skill = new int[13], gear = new int[6]; }
    /** Skill ranks 1 to 12 (E, E+, D ... S+) begin at these */
    static final int[] RANK = {0, 20, 35, 80, 220, 440, 690, 910, 1215, 1510, 1960, 2560}; static final String[] LETTER = {"-", "E", "E+", "D", "D+", "C", "C+", "B", "B+", "A", "A+", "S", "S+"};
    int route, part, chapter, difficulty, scene, gold, renown, karma, hour, minute, dueHour, dueMinute; LocalDate day, due; String language;
    final Map<Integer, Integer> vars = new HashMap<>(), points = new HashMap<>(), levels = new HashMap<>(), bag = new HashMap<>(), sides = new HashMap<>(), quests = new HashMap<>(), spots = new HashMap<>(); final List<Unit> units = new ArrayList<>(), foes = new ArrayList<>();

    /** null: not a picture of the game */
    static WeaveState of(ByteBuffer b, int size) {
        b.order(ByteOrder.LITTLE_ENDIAN); if (size < 48 || b.getInt(0) != 0x32574546) return null; WeaveState s = new WeaveState(); s.route = b.get(4); s.part = b.get(5); s.chapter = b.get(6); s.difficulty = b.get(7); s.scene = b.get(8); s.gold = b.getInt(12); s.renown = b.getInt(16); s.karma = b.getInt(20);
        s.day = date(b, 24); s.hour = b.get(28); s.minute = b.get(29); s.due = date(b, 32); s.dueHour = b.get(36); s.dueMinute = b.get(37); if (s.day == null || s.route < 0 || s.route > 9) return null; StringBuilder l = new StringBuilder(); for (int i = 40; i < 48 && b.get(i) != 0; i++) l.append((char) b.get(i)); s.language = l.toString();
        int[] o = {48}; int n = list(b, o, size, 8); if (n < 0) return null; for (int i = 0; i < n; i++) s.vars.put(b.getInt(o[0] + i * 8), b.getInt(o[0] + 4 + i * 8)); o[0] += n * 8;
        if ((n = list(b, o, size, 8)) < 0) return null; for (int i = 0; i < n; i++) { int k = b.getInt(o[0] + i * 8); s.points.put(k, b.getShort(o[0] + 4 + i * 8) & 0xffff); s.levels.put(k, (int) b.get(o[0] + 6 + i * 8)); } o[0] += n * 8;
        if ((n = list(b, o, size, 64)) < 0) return null; for (int i = 0; i < n; i++) { int a = o[0] + i * 64; Unit u = new Unit(); u.person = b.getInt(a); u.job = b.getInt(a + 4); u.force = b.get(a + 8); u.level = b.get(a + 9) & 255; u.hp = b.get(a + 10) & 255; u.spirit = b.get(a + 11); for (int k = 0; k < 13; k++) u.skill[k] = b.getShort(a + 12 + k * 2) & 0xffff; for (int k = 0; k < 6; k++) u.gear[k] = b.getInt(a + 40 + k * 4); s.units.add(u); } o[0] += n * 64;
        if ((n = list(b, o, size, 8)) < 0) return null; for (int i = 0; i < n; i++) s.bag.merge(b.getInt(o[0] + i * 8), b.getShort(o[0] + 4 + i * 8) & 0xffff, Integer::sum); o[0] += n * 8;
        for (Map<Integer, Integer> m : java.util.Arrays.asList(s.sides, s.quests, s.spots)) { if ((n = list(b, o, size, 8)) < 0) return null; for (int i = 0; i < n; i++) m.put(b.getInt(o[0] + i * 8), b.get(o[0] + 4 + i * 8) & 255 | (b.get(o[0] + 5 + i * 8) & 255) << 8); o[0] += n * 8; }
        if ((n = list(b, o, size, 12)) < 0) return null; for (int i = 0; i < n; i++) { int a = o[0] + i * 12; Unit u = new Unit(); u.person = b.getInt(a); u.job = b.getInt(a + 4); u.force = b.get(a + 8); u.level = b.get(a + 9) & 255; u.hp = b.get(a + 10) & 255; s.foes.add(u); } o[0] += n * 12;
        return s;
    }
    private static int list(ByteBuffer b, int[] o, int size, int each) { if (o[0] + 4 > size) return -1; int n = b.getInt(o[0]); o[0] += 4; return n < 0 || (long) n * each > size - o[0] ? -1 : n; }
    private static LocalDate date(ByteBuffer b, int o) { int y = b.getShort(o) & 0xffff, m = b.get(o + 2), d = b.get(o + 3); try { return y < 1000 ? null : LocalDate.of(y, m, d); } catch (java.time.DateTimeException e) { return null; } }

    /** The variables the companion has looked at so far (one thread asks): the game keeps some 25,000 of them, most of no interest here */
    private static final java.util.TreeSet<Integer> asked = new java.util.TreeSet<>();
    /** Changes with everything the companion shows, not with every hit point */
    int sign() { int h = java.util.Objects.hash(route, part, chapter, gold, renown, day, hour, due, dueHour, points, bag, sides, quests, spots); for (int k : asked) h = 31 * h + vars.getOrDefault(k, 0); for (Unit u : units) h = 31 * h + u.person * 7 + u.force * 1000 + u.level * 64 + u.spirit + 31 * java.util.Arrays.hashCode(u.skill) + java.util.Arrays.hashCode(u.gear) + u.job; int f = 0; for (Unit u : foes) f += u.job * 31 + u.level; return 31 * h + f; }
    int var(String name) { int k = WeaveTable.hash(name); asked.add(k); return vars.getOrDefault(k, 0); }
    /** The game keeps the day something is possible again as yyyymmdd */
    static int stamp(LocalDate d) { return d.getYear() * 10000 + d.getMonthValue() * 100 + d.getDayOfMonth(); }
    static LocalDate day(int stamp) { try { return LocalDate.of(stamp / 10000, stamp / 100 % 100, stamp % 100); } catch (java.time.DateTimeException e) { return null; } }
    boolean waits(String name) { return var(name) > stamp(day); }

    /** What was read, in a line for the log: one look says whether it can be right */
    String told(WeaveWords w) {
        int met = 0, joined = 0, on = 0; StringBuilder o = new StringBuilder(), q = new StringBuilder(), d = new StringBuilder(), p = new StringBuilder(); for (WeaveWords.Person k : w.people.values()) { if (met(k)) met++; if (joined(k)) joined++; int n = points(lord(w), k); if (n > 0 && p.length() < 200) p.append(' ').append(k.name).append(' ').append(n); }
        java.util.Set<String> f = new java.util.TreeSet<>(); for (WeaveWords.Opens k : w.opens) f.addAll(java.util.Arrays.asList(k.flags)); for (String k : f) if (var(k) > 0) o.append(' ').append(k.replace("機能開放_", ""));
        for (Map.Entry<Integer, Integer> e : quests.entrySet()) { WeaveWords.Quest k = w.quests.get(e.getKey()); if (q.length() < 300) q.append(" [").append(k == null ? "?" : k.name).append(' ').append(e.getValue() & 255).append(']'); } for (WeaveWords.Side k : w.sides) if (sides.containsKey(k.hash)) d.append(' ').append(sides.get(k.hash) & 255); for (WeaveWords.Spot k : w.spots.values()) if (knows(k)) on++;
        return "read: " + vars.size() + " variables, " + met + " people met, " + joined + " joined; open:" + o + "; supports:" + p + "; " + quests.size() + " quests" + q + "; paralogues" + d + "; " + on + " of " + spots.size() + " places known; " + bag.size() + " kinds of things";
    }

    // ---------- Time ----------
    /** A turn is six hours. How many are left until the deadline, below 0 when there is none */
    int turns() { if (due == null) return -1; long a = ChronoUnit.DAYS.between(day, due) * 24 + dueHour - hour / 6 * 6; return a < 0 ? 0 : (int) (a / 6); }
    int zone() { return Math.min(3, hour / 6); }
    /** The day the week's actions come back: the next Sunday */
    LocalDate sunday() { return day.plusDays(7 - day.getDayOfWeek().getValue() % 7); }

    // ---------- People ----------
    boolean joined(WeaveWords.Person p) { if (var("加入_" + p.key) > 0) return true; for (Unit u : units) if (u.person == p.hash) return true; return false; }
    boolean met(WeaveWords.Person p) { return var("面識_" + p.key) > 0 || var("開示_" + p.key) > 0 || joined(p); }
    WeaveWords.Person lord(WeaveWords w) { return w.people.get(WeaveWords.ROUTE[route]); }
    Unit unit(WeaveWords.Person p) { for (Unit u : units) if (u.person == p.hash) return u; return null; }
    private static <T> T pair(Map<Integer, T> m, String a, String b) { if (a == null || b == null) return null; T v = m.get(WeaveTable.pair(a + "_" + b)); return v != null ? v : m.get(WeaveTable.pair(b + "_" + a)); }
    int points(WeaveWords.Person a, WeaveWords.Person b) { Integer v = a == null || b == null ? null : pair(points, a.rid, b.rid); return v == null ? 0 : v; }
    static int level(int points) { int l = 1; for (int i = 1; i < 5; i++) if (points >= SUPPORT[i]) l = i + 1; return l; }
    int level(WeaveWords.Person a, WeaveWords.Person b) { Integer v = a == null || b == null ? null : pair(levels, a.rid, b.rid); return v != null && v >= 1 && v <= 5 ? v : level(points(a, b)); }
    /** How far to the next level, 0 to 1; 1 at the top */
    static float way(int points) { int l = level(points); return l >= 5 ? 1 : (points - SUPPORT[l - 1]) / (float) (SUPPORT[l] - SUPPORT[l - 1]); }
    int renownLevel(WeaveWords w) { int l = 1; for (int[] r : w.renown) if (r[1] <= Math.max(1, part) && renown >= r[2]) l = Math.max(l, r[0]); return l; }
    /** Points still missing for the next renown level, 0 at the top */
    int renownLeft(WeaveWords w) { int l = renownLevel(w); for (int[] r : w.renown) if (r[0] == l + 1 && r[1] <= Math.max(1, part)) return r[2] - renown; return 0; }

    static final int WITH_YOU = 0, READY = 1, WORK = 2, STORY = 3, NEVER = 4;
    /** Where someone stands: with you, ready to be asked, something still missing, waiting for the story, or not on this route */
    int stands(WeaveWords.Person p, WeaveWords w) {
        if (joined(p) || p == lord(w)) return WITH_YOU; WeaveWords.Ask a = p.ask.get(route); if (a == null) return NEVER; if (!open(a)) return STORY; return level(lord(w), p) >= a.support && renownLevel(w) >= a.renown ? READY : WORK;
    }
    /** What the story still has to do first is done */
    boolean open(WeaveWords.Ask a) { for (String f : a.flags) if (var(f) <= 0) return false; return true; }
    boolean canGift(WeaveWords.Person p) { return !waits("贈答_" + p.key); }

    static final class Gift { WeaveWords.Item item; int have, feels; }
    /** What you have that they'd like, the best first; all: also what goes down so-so */
    List<Gift> gifts(WeaveWords.Person p, WeaveWords w, boolean all) {
        List<Gift> l = new ArrayList<>(); for (Map.Entry<Integer, Integer> e : bag.entrySet()) { WeaveWords.Item i = w.itemBy.get(e.getKey()); if (i == null || !i.gift || e.getValue() <= 0) continue; int f = p.feels(i, day.getMonthValue(), day.getDayOfMonth()); if (!all && f < WeaveWords.LIKES) continue; Gift g = new Gift(); g.item = i; g.have = e.getValue(); g.feels = f; l.add(g); }
        l.sort((a, b) -> a.feels != b.feels ? b.feels - a.feels : a.item.bonus != b.item.bonus ? b.item.bonus - a.item.bonus : a.item.name.compareTo(b.item.name)); return l;
    }
    /** How many days until their birthday */
    int birthday(WeaveWords.Person p) { if (p.month < 1 || p.day < 1) return 999; try { LocalDate d = LocalDate.of(day.getYear(), p.month, Math.min(p.day, java.time.YearMonth.of(day.getYear(), p.month).lengthOfMonth())); if (d.isBefore(day)) d = d.plusYears(1); return (int) ChronoUnit.DAYS.between(day, d); } catch (java.time.DateTimeException e) { return 999; } }

    // ---------- The opening chapters ----------
    /** A condition as the game writes it: a variable, or "2部", "カイ篇", "7章以降"; ! turns it round */
    boolean holds(String c) {
        if (c.startsWith("!")) return !holds(c.substring(1)); if (c.endsWith("篇")) return route > 0 && route < 10 && c.equals(WeaveWords.ROUTE[route] + "篇");
        if (c.matches("[0-9]部")) return part == c.charAt(0) - '0'; if (c.matches("[0-9]+章以降")) return chapter >= Integer.parseInt(c.substring(0, c.indexOf('章'))); return var(c) > 0;
    }
    /** The chapters of this part that still open something, and what, in the game's names; "機能開放_" left out */
    java.util.TreeMap<Integer, List<String>> road(WeaveWords w) {
        java.util.TreeMap<Integer, List<String>> m = new java.util.TreeMap<>(); Map<String, Integer> at = new java.util.LinkedHashMap<>(); if (part != 1) return m;
        for (WeaveWords.Opens o : w.opens) { boolean on = o.part == part && (o.route == 0 || o.route == route); for (String c : o.only) on &= holds(c); if (on) for (String f : o.flags) if (f.startsWith("機能開放_") && var(f) <= 0) at.merge(f.substring(5), o.chapter, Math::min); }
        for (Map.Entry<String, Integer> e : at.entrySet()) if (e.getValue() >= chapter) m.computeIfAbsent(e.getValue(), k -> new ArrayList<>()).add(e.getKey()); return m;
    }
    /** Before the first free time: no week yet, only the story and its battles */
    boolean opening() { return part == 0 || part == 1 && chapter < 6 && var("機能開放_宿屋") <= 0 && var("機能開放_案内板") <= 0 && var("機能開放_市場") <= 0; }
    /** The chapter the free time begins in, 0 when that is not known */
    int free(WeaveWords w) { for (Map.Entry<Integer, List<String>> e : road(w).entrySet()) if (e.getValue().contains("案内板") || e.getValue().contains("宿屋")) return e.getKey(); return 0; }
    /** What only a route has to do, in the order it opens */
    static List<String> own(WeaveWords w, int route) { List<WeaveWords.Opens> o = new ArrayList<>(); for (WeaveWords.Opens k : w.opens) if (k.part == 1 && k.route == route) o.add(k); o.sort((a, b) -> a.chapter - b.chapter); List<String> l = new ArrayList<>(); for (WeaveWords.Opens k : o) for (String f : k.flags) { boolean other = false; for (WeaveWords.Opens q : w.opens) if (q.part == 1 && q.route != route) other |= java.util.Arrays.asList(q.flags).contains(f); String n = f.replace("機能開放_", ""); if (!other && !l.contains(n)) l.add(n); } return l; }
    /** The tips about what the game has explained already */
    List<WeaveWords.Tip> tips(WeaveWords w) { List<WeaveWords.Tip> l = new ArrayList<>(); for (WeaveWords.Tip t : w.tips) { boolean on = true; for (String c : t.when) on &= holds(c); if (on) l.add(t); } return l; }

    // ---------- Battle ----------
    static int rank(int exp) { int r = 1; for (int i = 1; i < 12; i++) if (exp >= RANK[i]) r = i + 1; return r; }
    boolean battle() { if (foes.isEmpty()) return false; for (Unit u : units) if (u.force == 0) return true; return false; }
    /** The foes that count as something a weapon can be good against, and who of yours on the map carries one; hits: 2 when it doubles the might, 3 when it triples it */
    static final class Kind { String type; int foes, hits; final List<WeaveWords.Person> by = new ArrayList<>(); }
    List<Kind> kinds(WeaveWords w) {
        List<Kind> l = new ArrayList<>(); for (String t : WeaveWords.TYPES) { Kind k = new Kind(); k.type = t; for (Unit f : foes) { WeaveWords.Job j = w.jobs.get(f.job); if (j != null && j.types.contains(t)) k.foes++; } if (k.foes == 0 || t.equals("歩兵")) continue;
            for (Unit u : units) if (u.force == 0) { int best = 0; for (int g : u.gear) { WeaveWords.Item i = w.itemBy.get(g); if (i != null) best = Math.max(best, i.hits.getOrDefault(t, 0)); } WeaveWords.Person p = w.byHash.get(u.person); if (best == 0 || p == null) continue; k.hits = Math.max(k.hits, best); k.by.add(p); } l.add(k); }
        l.sort((a, b) -> b.foes - a.foes); return l;
    }
    static final class Next { WeaveWords.Learn learn; int missing; }
    /** What someone learns soonest: by their level and by the skills they use or are good at */
    List<Next> next(WeaveWords.Person p, Unit u) {
        List<Next> l = new ArrayList<>(); java.util.Set<Integer> had = new java.util.HashSet<>(); WeaveWords.Learn up = null; for (WeaveWords.Learn k : p.learns) if (k.rank == 0 && k.level > u.level && (up == null || k.level < up.level)) up = k;
        for (int s = 0; s < 13; s++) { if (u.skill[s] <= 0 && p.good[s] <= 0) continue; int r = rank(u.skill[s]); WeaveWords.Learn n = null; for (WeaveWords.Learn k : p.learns) if (k.rank > r && k.skill == s && (n == null || k.rank < n.rank)) n = k; if (n == null) continue; Next x = new Next(); x.learn = n; x.missing = RANK[n.rank - 1] - u.skill[s]; l.add(x); }
        l.sort((a, b) -> a.missing - b.missing); if (up != null) { Next x = new Next(); x.learn = up; x.missing = up.level - u.level; l.add(0, x); } return l;
    }

    // ---------- The week ----------
    static final int LOCKED = 0, FREE = 1, SOME = 2, USED = 3;
    static final class Week { String icon, name; int state; LocalDate back; final List<WeaveWords.Dish> did = new ArrayList<>(), now = new ArrayList<>(); }
    /** What can be done once a week in the city, as far as it is open */
    List<Week> week(WeaveWords w) {
        List<Week> l = new ArrayList<>(); String[][] a = {{"Hotel", "Inn meals", "宿屋", "食事"}, {"Arena", "Training", "訓練所", "訓練"}, {"Temple", "Temple", "奉仕活動", "奉仕"}, {"Theater", "Theater", "劇場", "劇場"}, {"Thermae", "Thermae", "テルマエ", "風呂"}, {"Perch", "Pale Raven", "止まり木", "止木"}}; int fame = renownLevel(w);
        for (int i = 0; i < a.length; i++) {
            Week k = new Week(); k.icon = "IconFacility_" + a[i][0]; k.name = a[i][1]; if (i == 5 && (route == ESHMEL || part == 2) || var("機能開放_" + a[i][2]) <= 0) continue; int until = var("拠点_" + a[i][3] + "_日時"), used = i < 2 ? var("拠点_" + a[i][3] + "_使用") : 0; boolean on = until > stamp(day); k.back = on ? day(until) : null;
            if (i >= 2) k.state = on ? USED : FREE; else for (WeaveWords.Dish d : i == 0 ? w.dishes : w.training) { boolean did = on && d.bit < 32 && (used >>> d.bit & 1) != 0; if (did) k.did.add(d); if (i == 0 && d.renown <= fame && (d.zones >> zone() & 1) != 0 && !did) k.now.add(d); }
            if (i < 2) k.state = k.did.isEmpty() ? FREE : i == 0 && k.now.isEmpty() ? USED : SOME; l.add(k);
        }
        return l;
    }
    /** The dish that suits two at a table best: what it is made of and how it tastes */
    static int suits(WeaveWords.Dish d, WeaveWords.Person p) { return (d.food >= 0 && d.food < 3 ? p.food[d.food] : 0) + (d.taste >= 0 && d.taste < 4 ? p.taste[d.taste] : 0); }

    // ---------- What comes ----------
    static final int EVENT = 0, BIRTHDAY = 1, PARALOGUE = 2, DEADLINE = 3, RESET = 4;
    static final class Date { int kind, in; LocalDate day; String name, note = ""; WeaveWords.Person who; WeaveWords.Side side; WeaveWords.Day what; }
    List<Date> coming(WeaveWords w, int days) {
        List<Date> l = new ArrayList<>();
        for (int i = 0; i <= days; i++) {
            LocalDate d = day.plusDays(i); int wd = d.getDayOfWeek().getValue() % 7;
            for (WeaveWords.Day k : w.days) { boolean hit = k.month > 0 ? k.month == d.getMonthValue() && k.day == d.getDayOfMonth() && (k.part == 0 || k.part == part) : k.week != null && k.week[wd].length > 0 && k.week[wd][0] == 99 && k.kind != 5; if (hit) { Date e = add(l, EVENT, d, i, k.name); e.note = k.says; e.what = k; } }
            for (WeaveWords.Person p : w.people.values()) if (p.month == d.getMonthValue() && p.day == d.getDayOfMonth() && p.serial < 100 && met(p)) add(l, BIRTHDAY, d, i, p.name).who = p;
            if (due != null && d.equals(due)) add(l, DEADLINE, d, i, "Deadline");
        }
        for (WeaveWords.Side s : w.sides) { Story t = story(s); if (t == null || t.next == null) continue; int in = (int) ChronoUnit.DAYS.between(day, t.next); if (in >= 0 && in <= days) { Date e = add(l, PARALOGUE, t.next, in, s.name); e.side = s; } }
        l.sort((a, b) -> a.in != b.in ? a.in - b.in : b.kind - a.kind); return l;
    }
    private static Date add(List<Date> l, int kind, LocalDate d, int in, String name) { Date e = new Date(); e.kind = kind; e.day = d; e.in = in; e.name = name; l.add(e); return e; }

    static final class Story { WeaveWords.Side side; int state; LocalDate opens, closes, starts, ends, next; }
    /** A paralogue on this route: where it stands and the days that matter; null: not on this route, or not in this part */
    Story story(WeaveWords.Side s) {
        if (route < 1 || route > 8 || part != 1 || (s.routes >> route - 1 & 1) == 0) return null; Story t = new Story(); t.side = s; t.state = sides.getOrDefault(s.hash, 0) & 255; int y = day.getYear(); int[] a = s.accept.clone(), b = s.start.clone();
        for (int i = 0; i < s.route.length; i++) if (s.route[i] == route) { if (i < s.acceptM.length && i < s.acceptD.length && s.acceptM[i] > 0) { a[2] = s.acceptM[i]; a[3] = s.acceptD[i]; } if (i < s.startM.length && i < s.startD.length && s.startM[i] > 0) { b[2] = s.startM[i]; b[3] = s.startD[i]; } }
        t.opens = on(y, a[0], a[1]); t.closes = on(y, a[2], a[3]); t.starts = on(y, b[0], b[1]); t.ends = on(y, b[2], b[3]); if (t.state == DONE || t.state == MISSED) return t;
        if (t.state == 0 && t.closes != null && day.isAfter(t.closes)) { t.state = MISSED; return t; }
        t.next = t.state >= TAKEN ? t.starts != null && t.starts.isAfter(day) ? t.starts : t.ends != null ? t.ends : t.starts : t.opens != null && t.opens.isAfter(day) ? t.opens : t.closes != null ? t.closes : t.opens; return t;
    }
    private static LocalDate on(int y, int m, int d) { try { return m < 1 || d < 1 ? null : LocalDate.of(y, m, d); } catch (java.time.DateTimeException e) { return null; } }

    // ---------- Quests ----------
    static final class Need { String name; WeaveWords.Item item; final List<WeaveWords.Item> any = new ArrayList<>(); int have, want; }
    static final class Task { WeaveWords.Quest q; int state; final List<Need> needs = new ArrayList<>(); LocalDate ends; int left = 999; boolean ready; }
    List<Task> tasks(WeaveWords w) {
        List<Task> l = new ArrayList<>(); for (Map.Entry<Integer, Integer> e : quests.entrySet()) {
            WeaveWords.Quest q = w.quests.get(e.getKey()); int st = e.getValue() & 255; if (q == null || st < OFFERED || st > REPORT) continue; Task t = new Task(); t.q = q; t.state = st; t.ends = q.year > 1000 ? on(q.year, q.month, q.day) : null; if (t.ends != null) t.left = (int) ChronoUnit.DAYS.between(day, t.ends);
            for (int i = 0; i < q.bring.length; i++) { WeaveWords.Item k = w.items.get(q.bring[i]); if (k == null) continue; Need n = new Need(); n.item = k; n.name = k.name; n.have = bag.getOrDefault(k.hash, 0); n.want = q.many; t.needs.add(n); }
            if (q.any.length > 0) { Need n = new Need(); for (String s : q.any) { WeaveWords.Item k = w.items.get(s); if (k == null) continue; n.any.add(k); n.have += bag.getOrDefault(k.hash, 0); } if (!n.any.isEmpty()) { n.item = n.any.get(0); n.name = q.kind.isEmpty() ? "Any of " + n.any.size() + " kinds" : q.kind; n.want = q.many; t.needs.add(n); } }
            t.ready = st == REPORT || st == TAKEN && !t.needs.isEmpty(); for (Need n : t.needs) if (st != REPORT && n.have < n.want) t.ready = false; l.add(t);
        }
        l.sort((a, b) -> a.ready != b.ready ? a.ready ? -1 : 1 : a.state != b.state ? (a.state == OFFERED ? 1 : b.state == OFFERED ? -1 : 0) : a.left != b.left ? a.left - b.left : a.q.name.compareTo(b.q.name)); return l;
    }
    /** Support conversations of people with you that wait to be watched */
    List<WeaveWords.Talk> talks(WeaveWords w) {
        List<WeaveWords.Talk> l = new ArrayList<>(); for (WeaveWords.Talk t : w.talks) { WeaveWords.Person a = w.people.get(t.a), b = w.people.get(t.b); if (a == null || b == null || t.part > part || t.part == part && t.chapter > chapter || t.route != 0 && t.route != route || var(t.key) > 0 || !joined(a) || !joined(b) || level(a, b) <= t.rank) continue; boolean ok = true; for (String f : t.flags) ok &= var(f) > 0; if (ok) l.add(t); }
        l.sort((a, b) -> a.rank - b.rank); return l;
    }
    /** The spot is on the player's map */
    boolean knows(WeaveWords.Spot s) { return s != null && (spots.getOrDefault(s.hash, 0) & 255) >= 2; }
    boolean visited(WeaveWords.Spot s) { return s != null && (spots.getOrDefault(s.hash, 0) >> 8 & 1) != 0; }
}
