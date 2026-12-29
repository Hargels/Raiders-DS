// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.Map;

/**
 * One sheet of a table of Fire Emblem: Fortune's Weave (GameData/*.bin), and its texts (Msg/*.msbt). A table names its own columns and says what each holds, so a column is asked for by its
 * name, and one that is not there is an error and not a wrong number. No Android classes: WeaveJvmTest runs it.
 */
final class WeaveTable {
    /** A row's name, null when it has none (the row goes on with the one above) */
    final String[] id; final int rows;
    /** where: each row's place, for a sheet whose rows hang in groups */
    private final byte[] b; private final ByteBuffer x; private final int first, size; private final int[] where; private final Map<String, int[]> col = new HashMap<>();   // "name" or "name#2" -> {where in the row, kind, size}
    private static final int HEAD = 32, GROUP = 48, WORD = 1, DATA = 2, WORDS = 3, NUMBERS = 4, U8 = 5, S8 = 6, U16 = 7, S16 = 8, S32 = 9, REAL = 10, OTHER = 0;

    static Map<String, WeaveTable> of(byte[] b) throws IOException {
        ByteBuffer x = ByteBuffer.wrap(b).order(ByteOrder.LITTLE_ENDIAN); if (b.length < 64) throw new IOException("a table of " + b.length + " bytes"); int end = x.getInt(4); if (end <= 0 || end + HEAD > b.length) throw new IOException("a table's length");
        Map<String, WeaveTable> m = new LinkedHashMap<>();
        // a sheet points at what its columns are: that begins with 01 12 25 20 01 00 00 00, or 02 when its rows hang in groups, each under a name
        for (int o = 0x20; o + 16 <= end; o += 8) { long v = x.getLong(o + HEAD); if (v <= 0 || v + 40 > end || (v & 7) != 0 || x.getInt((int) v + HEAD) != 0x20251201 || x.getLong(o - 0x20 + HEAD) != 0) continue; int how = x.getInt((int) v + 4 + HEAD); if (how != 1 && how != 2) continue; WeaveTable t = new WeaveTable(b, x, o - 0x20, (int) v, end, how == 2); m.put(t.name, t); }
        return m;
    }
    final String name;
    private WeaveTable(byte[] b, ByteBuffer x, int sheet, int kinds, int end, boolean groups) throws IOException {
        this.b = b; this.x = x; String n = word(sheet + 8); name = n == null ? "" : n; int many = x.getInt(sheet + 0x10 + HEAD) >>> 16; long at = x.getLong(sheet + 0x28 + HEAD); size = x.getInt(kinds + 0x10 + HEAD); int cols = x.getInt(kinds + 0x14 + HEAD); long names = x.getLong(kinds + 0x18 + HEAD);
        if (many > 0 && (at < 0 || size < 0x18 || at + (long) many * (groups ? GROUP : size) > end) || cols < 0 || names < 0 || names + cols * 32L > end) throw new IOException("the sheet " + name); first = (int) at;
        for (int i = 0; i < cols; i++) { int o = (int) names + i * 32; String c = word(o), k = word(o + 8); int kind = kind(k); int[] v = {x.getInt(o + 28 + HEAD), kind, x.getInt(o + 24 + HEAD)}; if (v[0] < 0 || v[0] + v[2] > size) throw new IOException("the column " + c); int again = 1; String q = c; while (col.containsKey(q)) q = c + "#" + ++again; col.put(q, v); }
        if (!groups) { rows = many; where = null; id = new String[rows]; for (int r = 0; r < rows; r++) id[r] = word(first + r * size + 8); return; }
        // a group: its name at 8, how many rows at 0x12, where they are at 0x20
        int all = 0; for (int g = 0; g < many; g++) all += x.getShort(first + g * GROUP + 0x12 + HEAD) & 0xffff; rows = all; where = new int[rows]; id = new String[rows]; int r = 0;
        for (int g = 0; g < many; g++) { int o = first + g * GROUP, k = x.getShort(o + 0x12 + HEAD) & 0xffff; long p = x.getLong(o + 0x20 + HEAD); if (k > 0 && (p <= 0 || p + (long) k * size > end)) throw new IOException("a group of " + name); for (int i = 0; i < k; i++) { id[r] = i == 0 ? word(o + 8) : null; where[r++] = (int) p + i * size; } }
    }
    private static int kind(String k) {
        if (k == null) return OTHER; switch (k) { case "string": return WORD; case "data": case "ref": return DATA; case "string[]": case "data[]": return WORDS; case "u8[]": return NUMBERS; case "u8": case "b8": case "bool": return U8; case "s8": return S8; case "u16": case "b16": return U16; case "s16": return S16; case "s32": case "u32": case "int": return S32; case "f32": return REAL; default: return OTHER; }
    }
    /** The word a pointer at o leads to, null when it leads nowhere */
    private String word(int o) { long v = x.getLong(o + HEAD); if (v <= 0 || v + HEAD >= b.length) return null; int s = (int) v + HEAD, e = s; while (e < b.length && b[e] != 0) e++; return new String(b, s, e - s, StandardCharsets.UTF_8); }
    private int at(int r, String c, int[] v) { if (v == null) throw new IllegalArgumentException(name + " has no column " + c); return (where == null ? first + r * size : where[r]) + v[0]; }
    boolean has(String c) { return col.containsKey(c); }
    int num(int r, String c) {
        int[] v = col.get(c); int o = at(r, c, v) + HEAD; switch (v[1]) { case U8: return b[o] & 255; case S8: return b[o]; case U16: return x.getShort(o) & 0xffff; case S16: return x.getShort(o); case S32: return x.getInt(o); case REAL: return Math.round(x.getFloat(o)); default: throw new IllegalArgumentException(name + "." + c + " is no number"); }
    }
    /** A word, or the name of the row of another table it points at */
    String str(int r, String c) { int[] v = col.get(c); int o = at(r, c, v); if (v[1] != WORD && v[1] != DATA) throw new IllegalArgumentException(name + "." + c + " is no word"); return word(o); }
    String[] strs(int r, String c) {
        int[] v = col.get(c); int o = at(r, c, v); if (v[1] != WORDS) throw new IllegalArgumentException(name + "." + c + " is no list of words"); int n = x.getShort(o + HEAD) & 0xffff, each = x.getShort(o + 2 + HEAD) & 0xffff; long p = x.getLong(o + 8 + HEAD);
        if (n == 0 || p <= 0 || each < 8 || p + (long) n * each + HEAD > b.length) return new String[0]; String[] s = new String[n]; int k = 0; for (int i = 0; i < n; i++) { String w = word((int) p + i * each); if (w != null) s[k++] = w; } return java.util.Arrays.copyOf(s, k);
    }
    int[] nums(int r, String c) {
        int[] v = col.get(c); int o = at(r, c, v); if (v[1] != NUMBERS) throw new IllegalArgumentException(name + "." + c + " is no list of numbers"); int n = x.getShort(o + HEAD) & 0xffff; long p = x.getLong(o + 8 + HEAD); if (n == 0 || p <= 0 || p + n + HEAD > b.length) return new int[0]; int[] a = new int[n]; for (int i = 0; i < n; i++) a[i] = b[(int) p + HEAD + i] & 255; return a;
    }

    // ---------- Texts ----------
    /** The texts of a .msbt by their labels, plain: without the game's marks, a line break is a space */
    static void texts(byte[] b, Map<String, String> into) throws IOException { texts(b, into, false); }
    /** marks: where the game puts a picture or a word of its own into a text, HOLE stands */
    static final char HOLE = '\uE000';
    static void texts(byte[] b, Map<String, String> into, boolean marks) throws IOException { texts(b, into, marks ? EVERY : -1); }
    /** group: the one kind of the game's marks that leaves a HOLE, EVERY for all of them, -1 for none */
    static final int EVERY = 8;
    static void texts(byte[] b, Map<String, String> into, int group) throws IOException {
        if (b.length < 32 || !is(b, 0, "MsgStdBn")) throw new IOException("a file of texts"); ByteBuffer x = ByteBuffer.wrap(b).order(ByteOrder.LITTLE_ENDIAN); boolean wide = b[12] == 1; int n = x.getShort(14) & 0xffff, o = 32; Map<String, Integer> label = new LinkedHashMap<>(); int t = -1, tn = 0;
        for (int i = 0; i < n && o + 16 <= b.length; i++) {
            int z = x.getInt(o + 4), d = o + 16; if (z < 0 || z > b.length - d) throw new IOException("a part of a file of texts");
            if (is(b, o, "LBL1")) { int groups = x.getInt(d); for (int g = 0; g < groups; g++) { int k = x.getInt(d + 4 + g * 8), q = d + x.getInt(d + 8 + g * 8); for (; k > 0; k--) { int l = b[q] & 255; label.put(new String(b, q + 1, l, StandardCharsets.UTF_8), x.getInt(q + 1 + l)); q += l + 5; } } }
            else if (is(b, o, "TXT2")) { t = d; tn = x.getInt(d); } o = d + z + 15 & ~15;
        }
        if (t < 0) throw new IOException("no texts"); for (Map.Entry<String, Integer> e : label.entrySet()) if (e.getValue() >= 0 && e.getValue() < tn) into.put(e.getKey(), plain(b, x, t + x.getInt(t + 4 + e.getValue() * 4), wide, group));
    }
    private static boolean is(byte[] b, int o, String s) { if (o + s.length() > b.length) return false; for (int i = 0; i < s.length(); i++) if (b[o + i] != s.charAt(i)) return false; return true; }
    private static String plain(byte[] b, ByteBuffer x, int o, boolean wide, int group) {
        java.io.ByteArrayOutputStream s = new java.io.ByteArrayOutputStream(); int w = wide ? 2 : 1;
        while (o + w <= b.length) {
            int c = wide ? x.getShort(o) & 0xffff : b[o] & 255; if (c == 0) break;
            if (c == 14) { if (o + w + 6 > b.length) break; if (group >= 0 && (group == EVERY ? x.getShort(o + w) < 8 : x.getShort(o + w) == group)) { byte[] h = String.valueOf(HOLE).getBytes(wide ? StandardCharsets.UTF_16LE : StandardCharsets.UTF_8); s.write(h, 0, h.length); } o += w + 6 + (x.getShort(o + w + 4) & 0xffff); continue; } if (c == 15) { o += w + 4; continue; }
            if (c == 10 || c == 13) { s.write(32); if (wide) s.write(0); } else { s.write(b[o]); if (wide) s.write(b[o + 1]); } o += w;
        }
        return new String(s.toByteArray(), wide ? StandardCharsets.UTF_16LE : StandardCharsets.UTF_8).replaceAll("<[A-Z]+>", "").replaceAll("\\s+", " ").trim();
    }
    /** What the game compares names by: the low half of FNV-1 64 */
    static int hash(String s) { long h = 0xCBF29CE484222325L; for (byte c : s.getBytes(StandardCharsets.UTF_8)) h = h * 0x100000001B3L ^ c & 255; return (int) h; }
    /** ... and of the pairs of its supports: FNV-1 32 */
    static int pair(String s) { int h = 0x811C9DC5; for (byte c : s.getBytes(StandardCharsets.UTF_8)) h = h * 0x01000193 ^ c & 255; return h; }
}
