// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.function.Predicate;

/**
 * What the Mysterious Book has to say, read out of the player's own copy (the game's tables and its text in the player's language): the chapters and the stars each asks for, the habitats of a chapter with
 * their Smiley Flowers, and every discovery with its stars, the game's own hint, its caption and the name of its drawing. Plain Java without Android, so that tests can read files with it.
 * The tables are cooked packages of Unreal Engine 5.4: a name table, then rows of "unversioned" properties, which say only which fields are there and which of them are zero
 */
final class YoshiBook {
    static final String[] TABLES = {"AchievementsDataTable", "CourseDataTable", "CharacterUnitDataTable", "WorldDataTable"};
    /** art: its small picture in colour; ink: the large drawing of it, lines and wash (YoshiArt.compose); size: how much of a page the book gives it, 0 to 3; group: it stands with others on a page that has a title of its own */
    static final class Find { String id, creature, art, ink; boolean group; int stars, no, size; final List<String> kin = new ArrayList<>(); }
    static final class Place { String id, creature; int flowers, no; Chapter in; final List<Find> finds = new ArrayList<>(); String icon; int stars() { int n = 0; for (Find f : finds) n += f.stars; return n; } }
    static final class Chapter { String id, open, closed; int no, need; final List<Place> places = new ArrayList<>(); }
    final List<Chapter> chapters = new ArrayList<>(); final Map<String, Place> places = new LinkedHashMap<>(); final Map<String, Find> finds = new LinkedHashMap<>(); Map<String, String> text = Collections.emptyMap();
    /** The names a player gave the creatures, by the creature's own (from the running game) */
    volatile Map<String, String> called = Collections.emptyMap(); boolean spaced = true;

    /** tables: TABLES' packages in that order; words: the text of a language, or null */
    static YoshiBook of(byte[][] tables, byte[] words) throws IOException {
        YoshiBook b = new YoshiBook(); if (words != null) b.text = text(words, k -> k.endsWith("_Name") || k.endsWith("_Hint") || k.endsWith("_descript") || k.endsWith("_FlavorText1") || k.endsWith("_FlavorText2") || k.contains("_GroupAchievement") && k.endsWith("_CaptionText"));
        Pack w = new Pack(tables[3]); w.rows((id, r) -> { if (!id.startsWith("World")) return; Chapter c = new Chapter(); c.id = id; try { c.no = Integer.parseInt(id.substring(5)); } catch (NumberFormatException e) { return; } c.need = num(r[1]); c.open = last(r[7]); c.closed = last(r[8]); b.chapters.add(c); },
                E8, INT, new Object[] {ASSET}, ASSET, SOFT, SOFT, SOFT, SOFT, SOFT, SOFT, new Object[] {SOFT}, INT);
        Collections.sort(b.chapters, (x, y) -> x.no - y.no); Map<String, Chapter> by = new HashMap<>(); for (Chapter c : b.chapters) by.put(c.id, c);
        Object many = new Object[] {ID}; Pack c = new Pack(tables[1]);
        c.rows((id, r) -> { if (!id.endsWith("_Course")) return; Place p = new Place(); p.id = id; p.creature = id.substring(0, id.length() - 7); p.no = num(r[0]); p.flowers = num(r[2]); b.places.put(p.creature, p); },
                INT, new Object[][] {{STR}}, INT, E8, SOFT, SOFT, SOFT, SOFT, new Object[] {new Object[][] {{ID, INT}}}, new Object[][] {{many, SOFT, many}}, many, many, INT, NAME, many, many, new Object[][] {{FLOAT, FLOAT}});
        // of a creature only the first fields are wanted, and what follows them is long: its rows are found by how each one begins (its name, then the same 14 fields)
        Pack h = new Pack(tables[2]); for (int i = h.start; i < h.d.length - 12; i++) {
            if ((h.d[i + 8] & 255) != 0x80 || h.d[i + 9] != 0x1D || h.b.getInt(i) < 0 || h.b.getInt(i) >= h.names.length || h.b.getInt(i + 4) != 0) continue; h.b.position(i); String id = h.name(); Object[] r;
            try { r = h.row(new Object[] {BOOL, ID, INT, ID, INT, new Object[] {NAME}, new Object[] {NAME}, new Object[] {NAME}, SOFT}, true); } catch (IOException | RuntimeException e) { continue; }
            Place p = b.places.get(id); Chapter in = by.get(str(r[3])); if (p == null || in == null) continue; p.in = in; p.icon = last(r[8]); in.places.add(p);
        }
        for (Chapter x : b.chapters) Collections.sort(x.places, (p, q) -> p.no - q.no);
        Pack a = new Pack(tables[0]); a.rows((id, r) -> { int u = id.indexOf('_'); Place p = u < 0 ? null : b.places.get(id.substring(0, u)); if (p == null) return; Find f = new Find(); f.id = id; f.creature = p.creature; f.stars = Math.max(1, num(r[2])); f.no = p.finds.size(); // (a picture the page does something with stands a field further on, a clear one in its place: 43 of them)
                    f.group = colour(last(r[18])) == null && colour(last(r[19])) != null; f.art = f.group ? last(r[19]) : colour(last(r[18])); f.ink = last(r[13]); f.size = num(r[4]); if (f.art == null && words(b, id).isEmpty()) return;   // (two rows the game does not use)
                    if (r[11] != null) for (Object k : (List<?>) r[11]) if (str(k) != null) f.kin.add(str(k)); p.finds.add(f); b.finds.put(id, f); },
                INT, INT, INT, BOOL, E8, FLOAT, INT, ID, many, INT, ID, many, many, SOFT, BOOL, E8, E8, BOOL, SOFT, SOFT, SOFT, SOFT);
        for (Place p : b.places.values()) { int n = 0; for (Find f : p.finds) if (f.group) n++; if (n == 1) for (Find f : p.finds) f.group = false; }   // (one alone needs no page of its own)
        if (b.finds.isEmpty() || b.chapters.isEmpty()) throw new IOException("the book's tables are empty"); return b;
    }

    String chapter(Chapter c) { String s = words(c.id + "_Name"); return s.isEmpty() ? "Chapter " + c.no : s; }
    String creature(String id) { String s = called.get(id); if (s != null && !s.isEmpty()) return s; s = words(id + "_Name"); return s.isEmpty() ? "?" : s; }
    String hint(Find f) { return words(f.id + "_Hint"); }
    String caption(Find f) { return words(f.id + "_descript"); }
    /** What the book's own script says beside a discovery, in letters that can be read (467 have such a note, 70 a second one); empty when there is none */
    String note(Find f, int n) { return words(f.id + "_FlavorText" + n); }
    /** The title of a creature's page of discoveries that belong together, and the note on it. (One key lacks its creature's last letter) */
    String groupTitle(Place p) { String s = words(p.creature + "_GroupAchievement1_CaptionText"); return s.isEmpty() && p.creature.length() > 1 ? words(p.creature.substring(0, p.creature.length() - 1) + "_GroupAchievement1_CaptionText") : s; }
    String groupNote(Place p) { return words(p.creature + "_GroupAchievement1_FlavorText1"); }
    /** A text without the game's marks: {@code <Tag CharacterName="PansySan_Name,,"/>} says a creature's name, {@code EmbedTextLabel} another text; colours, pictures and line breaks fall away */
    String words(String key) { return plain(text.get(key), 0); }
    private String plain(String s, int deep) {
        if (s == null || deep > 3) return ""; StringBuilder o = new StringBuilder();
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i); if (c == '\r') continue; if (c == '\n') { if (spaced && o.length() > 0 && o.charAt(o.length() - 1) != ' ') o.append(' '); continue; } if (c != '<') { o.append(c); continue; }
            int e = s.indexOf('>', i); if (e < 0) break; String t = s.substring(i + 1, e), k = value(t, "CharacterName"); i = e;
            if (k != null) { int m = k.indexOf(','); if (m >= 0) k = k.substring(0, m); String own = k.endsWith("_Name") ? called.get(k.substring(0, k.length() - 5)) : null; o.append(own != null && !own.isEmpty() ? own : plain(text.get(k), deep + 1)); }
            else if ((k = value(t, "EmbedTextLabel")) != null) o.append(plain(text.get(k), deep + 1));
        }
        return o.toString().trim();
    }
    private static String value(String t, String k) { int i = t.indexOf(k + "=\""); if (i < 0) return null; i += k.length() + 2; int e = t.indexOf('"', i); return e < 0 ? null : t.substring(i, e); }

    /** A .locres file's texts by their keys, those that are wanted */
    static Map<String, String> text(byte[] d, Predicate<String> want) throws IOException {
        ByteBuffer b = ByteBuffer.wrap(d).order(ByteOrder.LITTLE_ENDIAN); int kind = d[16]; if (kind < 1 || kind > 3) throw new IOException("a text of kind " + kind); b.position((int) b.getLong(17)); String[] s = new String[count(b, d.length)];
        for (int i = 0; i < s.length; i++) { s[i] = string(b); if (kind >= 2) b.getInt(); }
        Map<String, String> m = new HashMap<>(); b.position(kind >= 2 ? 29 : 25); int spaces = count(b, d.length);
        for (int n = 0; n < spaces; n++) { if (kind >= 2) b.getInt(); string(b); int keys = count(b, d.length); for (int i = 0; i < keys; i++) { if (kind >= 2) b.getInt(); String k = string(b); b.getInt(); int at = b.getInt(); if (at >= 0 && at < s.length && !s[at].isEmpty() && want.test(k)) m.put(k, s[at]); } }
        return m;
    }
    private static int count(ByteBuffer b, int most) throws IOException { int n = b.getInt(); if (n < 0 || n > most) throw new IOException("a count of " + n); return n; }
    private static String string(ByteBuffer b) throws IOException {
        int n = b.getInt(); if (n == 0) return ""; int l = n > 0 ? n : -n * 2; if (l < 0 || l > b.remaining()) throw new IOException("a text of " + n); byte[] q = new byte[l]; b.get(q); return n > 0 ? new String(q, 0, l - 1, StandardCharsets.ISO_8859_1) : new String(q, 0, l - 2, StandardCharsets.UTF_16LE);
    }

    // ---- the tables
    private static final String INT = "int", E8 = "e8", BOOL = "bool", FLOAT = "float", NAME = "name", STR = "str", SOFT = "soft"; private static final Object ID = new Object[][] {{NAME}}, ASSET = new Object[][] {{new Object[][] {{NAME}}, NAME}};
    interface Row { void on(String id, Object[] r); }
    private static int num(Object o) { return o instanceof Integer ? (Integer) o : 0; }
    private static String str(Object o) { while (o instanceof Object[]) o = ((Object[]) o)[0]; return o instanceof String && !"None".equals(o) ? (String) o : null; }
    private static String colour(String k) { return k != null && k.endsWith("_C") ? k : null; }
    private static String words(YoshiBook b, String id) { return b.text.isEmpty() ? "?" : b.words(id + "_descript"); }
    private static String last(Object o) { return o instanceof String ? ((String) o).substring(((String) o).lastIndexOf('/') + 1) : null; }
    static final class Pack {
        final byte[] d; final ByteBuffer b; final String[] names; final int start;
        Pack(byte[] d) throws IOException {
            this.d = d; b = ByteBuffer.wrap(d).order(ByteOrder.LITTLE_ENDIAN); if (d.length < 256) throw new IOException("no table"); start = b.getInt(4); int n = b.getInt(0x34); if (n < 1 || n > 200000 || start < 0 || start >= d.length) throw new IOException("a table without names"); names = new String[n]; int h = 0x34 + 16 + 8 * n, q = h + 2 * n;
            for (int i = 0; i < n; i++) { int l = (d[h + 2 * i] & 255) << 8 | d[h + 2 * i + 1] & 255; boolean wide = (l & 0x8000) != 0; l &= 0x7FFF; if (wide) q += q & 1; names[i] = new String(d, q, wide ? 2 * l : l, wide ? StandardCharsets.UTF_16LE : StandardCharsets.ISO_8859_1); q += wide ? 2 * l : l; }
        }
        String name() throws IOException { int i = b.getInt() & 0x3FFFFFFF, k = b.getInt(); if (i >= names.length) throw new IOException("name " + i); return k == 0 ? names[i] : names[i] + "_" + (k - 1); }
        void rows(Row each, Object... kind) throws IOException {
            b.position(start); for (int n = head().size(); n > 0; n--) b.getInt(); b.getInt(); int n = b.getInt(); if (n < 0 || n > 100000) throw new IOException("a table of " + n + " rows");
            for (int i = 0; i < n; i++) { String id = name(); each.on(id, row(kind, false)); }
        }
        /** Which fields follow: {number, zero} each */
        private List<int[]> head() throws IOException {
            List<int[]> f = new ArrayList<>(); int zeros = 0; for (;;) { int v = b.getShort() & 0xFFFF; int[] x = {v & 0x7F, v >> 7 & 1, v >> 9}; f.add(x); if (x[1] != 0) zeros += x[2]; if ((v & 0x100) != 0) break; if (f.size() > 64) throw new IOException("a row that does not begin"); }
            java.util.BitSet z = new java.util.BitSet(); if (zeros > 0) { byte[] m = new byte[zeros <= 8 ? 1 : zeros <= 16 ? 2 : (zeros + 31) / 32 * 4]; b.get(m); z = java.util.BitSet.valueOf(m); }
            List<int[]> o = new ArrayList<>(); int i = 0, k = 0; for (int[] x : f) { i += x[0]; for (int n = 0; n < x[2]; n++) { o.add(new int[] {i++, x[1] != 0 && z.get(k) ? 1 : 0}); if (x[1] != 0) k++; } } return o;
        }
        Object[] row(Object[] kind, boolean first) throws IOException {
            Object[] r = new Object[kind.length]; for (int[] x : head()) { if (x[0] >= kind.length) { if (first) return r; throw new IOException("field " + x[0] + " of " + kind.length + " at " + b.position()); } if (x[1] == 0) r[x[0]] = value(kind[x[0]]); } return r;
        }
        private Object value(Object k) throws IOException {
            if (k instanceof Object[][]) return row(((Object[][]) k)[0], false);
            if (k instanceof Object[]) { int n = b.getInt(); if (n < 0 || n > 10000) throw new IOException("a list of " + n); List<Object> l = new ArrayList<>(); for (int i = 0; i < n; i++) l.add(value(((Object[]) k)[0])); return l; }
            switch ((String) k) {
                case "int": return b.getInt(); case "float": return b.getFloat(); case "e8": case "bool": return (int) b.get(); case "name": return name(); case "str": return string(b);
                default: String p = name(); name(); string(b); return "None".equals(p) ? null : p;
            }
        }
    }
}
