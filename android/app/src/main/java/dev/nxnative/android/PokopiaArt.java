// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import java.io.BufferedReader;
import java.io.IOException;
import java.io.Reader;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.HashMap;
import java.util.HashSet;
import java.util.Map;
import java.util.Set;

/**
 * Pokopia's own small pictures of its items and Pokemon, cut out of the game's files while it runs (the player's own copy; no picture is in the app). companion/pokopia.tsv says where each is.
 * The asset store, the sprite tables and the order of a texture's bytes are from PokoHex as Recompia extends it (GPL-3.0; see PokopiaFiles): AssetStore, SpriteTable, GameTexture.
 */
final class PokopiaArt {
    /** A picture: width, height, its pixels as ARGB */
    static final class Pic { final int w, h; final int[] px; Pic(int w, int h, int[] px) { this.w = w; this.h = h; this.px = px; } }
    private static final class Where { final int table, texture; final String sprite; Where(int t, int x, String s) { table = t; texture = x; sprite = s; } }
    private static final class Spot { long off; int file; }
    private static final String ROOT = "motor_asset_re/KIDS_PLATFORM_OUNCE/"; private static final String[] IN = {"", "MountPoint_1/", "MountPoint_2/", "MountPoint_3/"};

    private final PokopiaFiles.Source from; private final Map<Integer, Where> item = new java.util.concurrent.ConcurrentHashMap<>(), face = new HashMap<>(); private final int[] faceOf = new int[PokopiaFiles.CHARAS]; private final Map<String, Where> piece = new java.util.LinkedHashMap<>(); private final Map<String, Integer> letters = new HashMap<>(); private byte[] last; private int lastId;   // (pieces of the menus lie many to a texture: the last one read is kept while they are cut)
    private volatile Map<Integer, Spot> spots; private final Map<Integer, String> file = new HashMap<>();
    private volatile int[] model;
    private static final int HASH_M = 0xbdef7bdf, MAX_ITEM = PokopiaFiles.ITEMS, ATLAS_TBL = 0xb4b1fe49, ATLAS_TEX = 0xa0ce9914;
    /** KTGL RDB (table0, tex0, d1_table, d1_tex) hash templates for item_NNNN_m icons */
    private static final int[][] ITEM_TPL = {
            {0xd20e5798, 0x4431f1e3, 0x2dd89a5f, 0x39caa1df},
            {0xde1a1467, 0x20826e32, 0x0603cb5f, 0x013652df},
            {0x55e9d488, 0x2fb166d3, 0x0603cb5f, 0x013652df},
    };
    private static int digitHash(int n) {
        int h = n / 1000 % 10; h = h * HASH_M + n / 100 % 10; h = h * HASH_M + n / 10 % 10; return h * HASH_M + n % 10;
    }

    /** list: "i item table texture [sprite]", "f face table texture sprite", "p face face ..." (each Pokemon's face, in order), "u name table texture sprite" a piece of the menus, "g name asset" letters */
    PokopiaArt(PokopiaFiles.Source from, Reader list) throws IOException {
        this.from = from; int at = 0; BufferedReader r = new BufferedReader(list);
        for (String l; (l = r.readLine()) != null; ) {
            if (l.isEmpty() || l.charAt(0) == '#') continue; String[] f = l.split("\t");
            if (f[0].equals("p")) { for (int i = 1; i < f.length && at < faceOf.length; i++) faceOf[at++] = Integer.parseInt(f[i]); continue; }
            if (f[0].equals("u")) { piece.put(f[1], new Where((int) Long.parseLong(f[2], 16), (int) Long.parseLong(f[3], 16), f[4])); continue; } if (f[0].equals("g")) { letters.put(f[1], (int) Long.parseLong(f[2], 16)); continue; }
            int n = Integer.parseInt(f[1]); String s = f.length > 4 ? f[4] : String.format(java.util.Locale.US, "item_%04d_m", n);
            (f[0].equals("i") ? item : face).put(n, new Where((int) Long.parseLong(f[2], 16), (int) Long.parseLong(f[3], 16), s));
        }
    }
    synchronized void alias(int[] model) { this.model = model; if (spots != null) applyAliases(); }
    private void applyAliases() {
        int[] m = model; if (m == null) return;
        Map<Integer, Where> by = new HashMap<>();
        for (int i = 1; i < m.length; i++) if (m[i] > 0 && !by.containsKey(m[i])) { Where w = item.get(i); if (w != null) by.put(m[i], w); }
        for (int i = 1; i < m.length; i++) if (m[i] > 0 && !item.containsKey(i)) { Where w = by.get(m[i]); if (w != null) item.put(i, w); }
    }
    boolean hasItem(int i) { return item.containsKey(i); }
    boolean mayHaveItem(int i) { return item.containsKey(i) || (spots == null && i > 0 && i < MAX_ITEM); }
    boolean hasFace(int c) { return c >= 0 && c < faceOf.length && face.containsKey(faceOf[c]); }
    Pic item(int i) throws IOException { open(); return cut(item.get(i), 1); }
    Pic face(int c) throws IOException { return hasFace(c) ? cut(face.get(faceOf[c]), 1) : null; }
    Set<String> pieces() { return piece.keySet(); }
    /** A piece of the menus: of its height only the upper share */
    Pic piece(String k, float share) throws IOException { Where w = piece.get(k); if (w == null) return null; open(); if (last == null || lastId != w.texture) { last = null; last = asset(w.texture); lastId = w.texture; } return cut(w, share); }
    /** The game's pictures of letters (GameFont.g1n) */
    byte[] letters(String k) throws IOException { Integer i = letters.get(k); if (i == null) throw new IOException("no letters for " + k); open(); return asset(i); }
    /** The texture kept for the pieces is let go */
    void rest() { last = null; }

    private static int i32(byte[] b, int at) { return b[at] & 255 | (b[at + 1] & 255) << 8 | (b[at + 2] & 255) << 16 | b[at + 3] << 24; }
    private static int u16(byte[] b, int at) { return b[at] & 255 | (b[at + 1] & 255) << 8; }
    private static boolean is(byte[] b, int at, String s) { for (int i = 0; i < s.length(); i++) if (b[at + i] != s.charAt(i)) return false; return true; }
    private byte[] whole(String path) throws IOException { long n = from.read(path, 0, null); if (n <= 0 || n > 1 << 25) throw new IOException(path + ": " + n); byte[] b = new byte[(int) n]; if (from.read(path, 0, b) != n) throw new IOException(path + " was cut short"); return b; }

    /** Where the wanted pictures and their tables are in the store */
    private synchronized void open() throws IOException {
        if (spots != null) return;
        byte[] x = whole(ROOT + "root.rdx"), t = whole(ROOT + "root.rdb"); if (t.length < 32 || !is(t, 0, "_DRK0000")) throw new IOException("the asset table");
        for (int i = 0; i + 8 <= x.length; i += 8) file.put(u16(x, i), String.format(java.util.Locale.US, "0x%08x.fdata", i32(x, i + 4)));
        Set<Integer> want = new HashSet<>(); for (java.util.Collection<Where> m : java.util.Arrays.asList(item.values(), face.values(), piece.values())) for (Where w : m) { want.add(w.table); want.add(w.texture); } want.addAll(letters.values());
        want.add(ATLAS_TBL); want.add(ATLAS_TEX);
        for (int k = 1; k < MAX_ITEM; k++) if (!item.containsKey(k)) { int d = digitHash(k); for (int[] tpl : ITEM_TPL) { want.add(tpl[0] + d * tpl[2]); want.add(tpl[1] + d * tpl[3]); } }
        Map<Integer, Spot> found = new HashMap<>(); int n = i32(t, 16), at = i32(t, 8);
        for (int i = 0; i < n; i++) {
            if (at < 0 || at + 0x30 > t.length || !is(t, at, "IDRK0000")) throw new IOException("the asset table at " + i);
            int size = i32(t, at + 8), loc = i32(t, at + 16), id = i32(t, at + 0x24); if (size < 0x30 || loc < 12 || size > t.length - at) throw new IOException("the asset table at " + i);
            if (want.contains(id)) { Spot s = new Spot(); int l = at + size - loc; s.off = i32(t, l + 2) & 0xffffffffL; s.file = u16(t, l + 10); found.put(id, s); }
            at += size + 3 & ~3;
        }
        for (int k = 1; k < MAX_ITEM; k++) if (!item.containsKey(k)) {
            int d = digitHash(k);
            for (int[] tpl : ITEM_TPL) {
                int th = tpl[0] + d * tpl[2], xh = tpl[1] + d * tpl[3];
                if (found.containsKey(th) && found.containsKey(xh)) { item.put(k, new Where(th, xh, String.format(java.util.Locale.US, "item_%04d_m", k))); break; }
            }
        }
        spots = found;
        if (found.containsKey(ATLAS_TBL) && found.containsKey(ATLAS_TEX)) {
            try {
                byte[] st = asset(ATLAS_TBL); int sn = st.length < 4 ? -1 : i32(st, 0);
                if (sn > 0 && 4L + sn * 104L == st.length) for (int i = 0; i < sn; i++) {
                    int r = 4 + i * 104, e = 0; while (e < 64 && st[r + e] != 0) e++;
                    if (e == 9 && is(st, r, "item_")) {
                        int k = 0; boolean ok = true;
                        for (int j = 5; j < 9; j++) { int c = st[r + j] - '0'; if (c < 0 || c > 9) { ok = false; break; } k = k * 10 + c; }
                        if (ok && k > 0 && !item.containsKey(k)) item.put(k, new Where(ATLAS_TBL, ATLAS_TEX, new String(st, r, e, StandardCharsets.US_ASCII)));
                    }
                }
            } catch (IOException ignored) {}
        }
        applyAliases();
    }
    private byte[] asset(int id) throws IOException {
        Spot s = spots.get(id); String f = s == null ? null : file.get(s.file); if (f == null) throw new IOException("no asset " + Integer.toHexString(id));
        byte[] h = new byte[32]; String path = null; for (String d : IN) if (from.read(ROOT + d + f, s.off, h) == 32) { path = ROOT + d + f; break; }
        if (path == null || !is(h, 0, "IDRK0000")) throw new IOException("asset " + Integer.toHexString(id) + " in " + f);
        ByteBuffer b = ByteBuffer.wrap(h).order(ByteOrder.LITTLE_ENDIAN); long size = b.getLong(8), stored = b.getLong(16), raw = b.getLong(24); if (stored <= 0 || stored > size || stored > 1 << 26 || raw <= 0 || raw > 1 << 26) throw new IOException("asset " + Integer.toHexString(id));
        byte[] p = new byte[(int) stored]; if (from.read(path, s.off + size - stored, p) != stored) throw new IOException("asset " + Integer.toHexString(id) + " was cut short");
        return stored == raw ? p : chunks(p, (int) raw);
    }
    /** Pieces of 16 KB: a length, eight bytes, then zlib or the bytes themselves */
    static byte[] chunks(byte[] p, int raw) throws IOException {
        byte[] out = new byte[raw]; int done = 0, at = 0;
        while (done < raw && at + 10 <= p.length) {
            int n = u16(p, at), s = at + 10, want = Math.min(0x4000, raw - done); if (n == 0 || s + n > p.length) break;
            if (n > 2 && (p[s] & 15) == 8 && ((p[s] & 255) << 8 | p[s + 1] & 255) % 31 == 0) PokopiaFiles.inflate(p, s, n, out, done, want); else System.arraycopy(p, s, out, done, Math.min(n, want));
            done += want; at = s + n;
        }
        if (done != raw) throw new IOException("an asset's pieces"); return out;
    }
    private Pic cut(Where w, float share) throws IOException {
        if (w == null) return null; open(); byte[] t = asset(w.table); int n = t.length < 4 ? -1 : i32(t, 0); if (n < 0 || 4L + n * 104L != t.length) throw new IOException("a sprite table");
        for (int i = 0; i < n; i++) {
            int r = 4 + i * 104, e = 0; while (e < 64 && t[r + e] != 0) e++; if (!w.sprite.equals(new String(t, r, e, StandardCharsets.US_ASCII))) continue;
            float u0 = 9, v0 = 9, u1 = -9, v1 = -9; for (int k = 0; k < 4; k++) { float u = Float.intBitsToFloat(i32(t, r + 68 + k * 8)), v = Float.intBitsToFloat(i32(t, r + 72 + k * 8)); u0 = Math.min(u0, u); u1 = Math.max(u1, u); v0 = Math.min(v0, v); v1 = Math.max(v1, v); }
            return texture(last != null && lastId == w.texture ? last : asset(w.texture), i32(t, r + 64), u0, v0, u1, v0 + (v1 - v0) * share);
        }
        throw new IOException("no sprite " + w.sprite);
    }

    // ---------- A texture ----------
    /** The part u0..u1, v0..v1 of one page of a G1T: only the blocks it touches are decoded */
    static Pic texture(byte[] g, int page, float u0, float v0, float u1, float v1) throws IOException {
        if (g.length < 32 || !is(g, 0, "GT1G")) throw new IOException("a texture"); int table = i32(g, 12), n = i32(g, 16); if (page < 0 || page >= n || n > 256 || table < 0 || table + n * 4 > g.length) throw new IOException("a texture's page " + page);
        int h = table + i32(g, table + page * 4); if (h < 0 || h + 12 > g.length) throw new IOException("a texture's page " + page);
        int f = g[h + 1] & 255, W = 1 << (g[h + 2] & 15), H = 1 << ((g[h + 2] & 255) >> 4), data = h + 8 + i32(g, h + 8), px = f == 0x0A ? 1 : 4, size = f == 0x0A ? 4 : f == 0x60 ? 8 : f == 0x62 || f == 0x66 ? 16 : 0;
        if (size == 0) throw new IOException("a texture of format " + Integer.toHexString(f));
        int x0 = clamp(Math.round(u0 * W), W), y0 = clamp(Math.round(v0 * H), H), x1 = clamp(Math.round(u1 * W), W), y1 = clamp(Math.round(v1 * H), H), w = x1 - x0, hh = y1 - y0; if (w <= 0 || hh <= 0 || w > 1024 || hh > 1024) throw new IOException("a sprite of " + w + " x " + hh);
        int across = Math.max(1, W / px) * size, high = Math.max(1, H / px), gobs = (across + 63) / 64, tall = 1; while (tall < 16 && tall * 8 < high) tall *= 2;
        int[] out = new int[w * hh], b = new int[16]; byte[] q = new byte[16];
        for (int by = y0 / px; by * px < y1; by++) for (int bx = x0 / px; bx * px < x1; bx++) {
            // a block's bytes: 64 wide, 8 high to a piece, pieces stacked `tall` high, then across. In a piece, low to high: x0-3, y0, y1, x4, y2, x5
            for (int i = 0; i < size; i++) { int x = bx * size + i, row = by / 8, in = x & 15 | (by & 1) << 4 | (by >> 1 & 1) << 5 | (x >> 4 & 1) << 6 | (by >> 2 & 1) << 7 | (x >> 5 & 1) << 8, at = data + (row / tall * gobs * tall + row % tall + x / 64 * tall) * 512 + in; q[i] = at >= 0 && at < g.length ? g[at] : 0; }
            if (px == 1) { out[(by - y0) * w + bx - x0] = (q[3] & 255) << 24 | (q[0] & 255) << 16 | (q[1] & 255) << 8 | q[2] & 255; continue; }
            if (f == 0x66) bc7(q, b); else if (f == 0x62) { bc1(q, 8, b, true); alpha(q, b); } else bc1(q, 0, b, false);
            for (int k = 0; k < 16; k++) { int x = bx * 4 + (k & 3) - x0, y = by * 4 + (k >> 2) - y0; if (x >= 0 && y >= 0 && x < w && y < hh) out[y * w + x] = b[k]; }
        }
        return new Pic(w, hh, out);
    }
    private static int clamp(int v, int max) { return Math.max(0, Math.min(max, v)); }
    static void bc1(byte[] q, int at, int[] out, boolean four) {
        int a = u16(q, at), b = u16(q, at + 2), bits = i32(q, at + 4); int[] c = new int[4], r = new int[4], g = new int[4], l = new int[4];
        for (int i = 0; i < 2; i++) { int v = i == 0 ? a : b; r[i] = v >> 11 << 3 | v >> 13; g[i] = (v >> 5 & 63) << 2 | v >> 9 & 3; l[i] = (v & 31) << 3 | v >> 2 & 7; }
        boolean all = four || a > b; for (int i = 2; i < 4; i++) { int x = all ? 4 - i : 1, y = all ? i - 1 : 1, d = all ? 3 : 2; r[i] = (r[0] * x + r[1] * y) / d; g[i] = (g[0] * x + g[1] * y) / d; l[i] = (l[0] * x + l[1] * y) / d; }
        for (int i = 0; i < 4; i++) c[i] = 0xFF000000 | r[i] << 16 | g[i] << 8 | l[i]; if (!all) c[3] = 0;
        for (int i = 0; i < 16; i++) out[i] = c[bits >>> 2 * i & 3];
    }
    static void alpha(byte[] q, int[] out) {
        int a = q[0] & 255, b = q[1] & 255; long bits = 0; for (int i = 0; i < 6; i++) bits |= (q[2 + i] & 255L) << 8 * i;
        for (int i = 0; i < 16; i++) { int k = (int) (bits >> 3 * i & 7), v = k == 0 ? a : k == 1 ? b : a > b ? ((8 - k) * a + (k - 1) * b) / 7 : k == 6 ? 0 : k == 7 ? 255 : ((6 - k) * a + (k - 1) * b) / 5; out[i] = out[i] & 0xFFFFFF | v << 24; }
    }

    // BC7 (the Khronos data format specification's tables): partitions as two bits a pixel, the first pixel in the low bits
    private static final int[] TWO = {0xCCCC, 0x8888, 0xEEEE, 0xECC8, 0xC880, 0xFEEC, 0xFEC8, 0xEC80, 0xC800, 0xFFEC, 0xFE80, 0xE800, 0xFFE8, 0xFF00, 0xFFF0, 0xF000, 0xF710, 0x008E, 0x7100, 0x08CE, 0x008C, 0x7310, 0x3100, 0x8CCE, 0x088C, 0x3110, 0x6666, 0x366C, 0x17E8, 0x0FF0, 0x718E, 0x399C,
            0xAAAA, 0xF0F0, 0x5A5A, 0x33CC, 0x3C3C, 0x55AA, 0x9696, 0xA55A, 0x73CE, 0x13C8, 0x324C, 0x3BDC, 0x6996, 0xC33C, 0x9966, 0x0660, 0x0272, 0x04E4, 0x4E40, 0x2720, 0xC936, 0x936C, 0x39C6, 0x639C, 0x9336, 0x9CC6, 0x817E, 0xE718, 0xCCF0, 0x0FCC, 0x7744, 0xEE22};
    private static final int[] THREE = {0xAA685050, 0x6A5A5040, 0x5A5A4200, 0x5450A0A8, 0xA5A50000, 0xA0A05050, 0x5555A0A0, 0x5A5A5050, 0xAA550000, 0xAA555500, 0xAAAA5500, 0x90909090, 0x94949494, 0xA4A4A4A4, 0xA9A59450, 0x2A0A4250, 0xA5945040, 0x0A425054, 0xA5A5A500, 0x55A0A0A0, 0xA8A85454, 0x6A6A4040, 0xA4A45000, 0x1A1A0500,
            0x0050A4A4, 0xAAA59090, 0x14696914, 0x69691400, 0xA08585A0, 0xAA821414, 0x50A4A450, 0x6A5A0200, 0xA9A58000, 0x5090A0A8, 0xA8A09050, 0x24242424, 0x00AA5500, 0x24924924, 0x24499224, 0x50A50A50, 0x500AA550, 0xAAAA4444, 0x66660000, 0xA5A0A5A0, 0x50A050A0, 0x69286928, 0x44AAAA44, 0x66666600, 0xAA444444, 0x54A854A8,
            0x95809580, 0x96969600, 0xA85454A8, 0x80959580, 0xAA141414, 0x96960000, 0xAAAA1414, 0xA05050A0, 0xA0A5A5A0, 0x96000000, 0x40804080, 0xA9A8A9A8, 0xAAAAAA44, 0x2A4A5254};
    private static final int[] AT2 = {15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 2, 8, 2, 2, 8, 8, 15, 2, 8, 2, 2, 8, 8, 2, 2, 15, 15, 6, 8, 2, 8, 15, 15, 2, 8, 2, 2, 2, 15, 15, 6, 6, 2, 6, 8, 15, 15, 2, 2, 15, 15, 15, 15, 15, 2, 2, 15};
    private static final int[] AT3A = {3, 3, 15, 15, 8, 3, 15, 15, 8, 8, 6, 6, 6, 5, 3, 3, 3, 3, 8, 15, 3, 3, 6, 10, 5, 8, 8, 6, 8, 5, 15, 15, 8, 15, 3, 5, 6, 10, 8, 15, 15, 3, 15, 5, 15, 15, 15, 15, 3, 15, 5, 5, 5, 8, 5, 10, 5, 10, 8, 13, 15, 12, 3, 3};
    private static final int[] AT3B = {15, 8, 8, 3, 15, 15, 3, 8, 15, 15, 15, 15, 15, 15, 15, 8, 15, 8, 15, 3, 15, 8, 15, 8, 3, 15, 6, 10, 15, 15, 10, 8, 15, 3, 15, 10, 10, 8, 9, 10, 6, 15, 8, 15, 3, 6, 6, 8, 15, 3, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 3, 15, 15, 8};
    private static final int[][] WEIGHT = {null, null, {0, 21, 43, 64}, {0, 9, 18, 27, 37, 46, 55, 64}, {0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64}};
    /** For each mode: subsets, partition bits, rotation bits, index selection bits, colour bits, alpha bits, a p bit for each end, one for each subset, index bits, second index bits */
    private static final int[][] MODE = {{3, 4, 0, 0, 4, 0, 1, 0, 3, 0}, {2, 6, 0, 0, 6, 0, 0, 1, 3, 0}, {3, 6, 0, 0, 5, 0, 0, 0, 2, 0}, {2, 6, 0, 0, 7, 0, 1, 0, 2, 0}, {1, 0, 2, 1, 5, 6, 0, 0, 2, 3}, {1, 0, 2, 0, 7, 8, 0, 0, 2, 2}, {1, 0, 0, 0, 7, 7, 1, 0, 4, 0}, {2, 6, 0, 0, 5, 5, 1, 0, 2, 0}};
    private static final class Bits { final long lo, hi; int at; Bits(byte[] q) { long a = 0, b = 0; for (int i = 7; i >= 0; i--) { a = a << 8 | q[i] & 255; b = b << 8 | q[8 + i] & 255; } lo = a; hi = b; } int take(int n) { if (n == 0) return 0; long v = at >= 64 ? hi >>> at - 64 : at == 0 ? lo : lo >>> at | hi << 64 - at; at += n; return (int) (v & (1L << n) - 1); } }
    static void bc7(byte[] q, int[] out) {
        int m = 0; while (m < 8 && (q[0] >> m & 1) == 0) m++; if (m == 8) { java.util.Arrays.fill(out, 0); return; }
        int[] M = MODE[m]; Bits b = new Bits(q); b.at = m + 1; int sets = M[0], part = b.take(M[1]), turn = b.take(M[2]), swap = b.take(M[3]); int[][] e = new int[sets * 2][4];
        for (int c = 0; c < 3; c++) for (int i = 0; i < sets * 2; i++) e[i][c] = b.take(M[4]);
        for (int i = 0; i < sets * 2; i++) e[i][3] = M[5] > 0 ? b.take(M[5]) : 255;
        int cb = M[4], ab = M[5];
        if (M[6] + M[7] > 0) { for (int i = 0; i < sets * 2; i += M[7] > 0 ? 2 : 1) { int p = b.take(1); for (int j = i; j < i + (M[7] > 0 ? 2 : 1); j++) for (int c = 0; c < (ab > 0 ? 4 : 3); c++) e[j][c] = e[j][c] << 1 | p; } cb++; if (ab > 0) ab++; }
        for (int[] v : e) for (int c = 0; c < 4; c++) { int n = c < 3 ? cb : ab; if (n > 0) { v[c] <<= 8 - n; v[c] |= v[c] >> n; } }
        int[] set = new int[16], first = new int[16], second = new int[16]; for (int i = 0; i < 16; i++) set[i] = sets == 2 ? TWO[part] >> i & 1 : sets == 3 ? THREE[part] >>> 2 * i & 3 : 0;
        for (int i = 0; i < 16; i++) { boolean fix = i == 0 || sets == 2 && i == AT2[part] || sets == 3 && (i == AT3A[part] || i == AT3B[part]); first[i] = b.take(M[8] - (fix ? 1 : 0)); }
        if (M[9] > 0) for (int i = 0; i < 16; i++) second[i] = b.take(M[9] - (i == 0 ? 1 : 0));
        int[] wc = WEIGHT[M[8]], wa = M[9] > 0 ? WEIGHT[M[9]] : wc;
        for (int i = 0; i < 16; i++) {
            int[] a = e[set[i] * 2], z = e[set[i] * 2 + 1], v = new int[4]; int c = wc[first[i]], l = M[9] > 0 ? wa[second[i]] : c; if (swap == 1) { int t = c; c = l; l = t; }
            for (int k = 0; k < 4; k++) { int w = k < 3 ? c : l; v[k] = (64 - w) * a[k] + w * z[k] + 32 >> 6; }
            if (turn > 0) { int t = v[3]; v[3] = v[turn - 1]; v[turn - 1] = t; }
            out[i] = v[3] << 24 | v[0] << 16 | v[1] << 8 | v[2];
        }
    }
}
