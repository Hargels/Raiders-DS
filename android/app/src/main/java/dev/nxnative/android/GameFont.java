// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.Map;
import java.util.TreeMap;

/**
 * A game's own letters as a font Android can load, for its companion: made on the phone from the player's own copy; no letter of a game is in the app.
 * bfttf: an OpenType file under a one-word mask (Donkey Kong Bananza). g1n: pictures of letters, 64 high in 16 greys (Pokemon Pokopia), whose edges are traced into outlines.
 */
final class GameFont {
    private GameFont() { }
    /** The OpenType file in a .bfttf / .bfotf: its first word is a known one, which gives the mask of all */
    static byte[] bfttf(byte[] b) throws IOException {
        ByteBuffer x = ByteBuffer.wrap(b); if (b.length < 16) throw new IOException("a font of " + b.length + " bytes"); int mask = x.getInt(0) ^ 0x7F9A0218, n = x.getInt(4) ^ mask; if (n < 12 || n > b.length - 8) throw new IOException("a font's size " + n);
        ByteBuffer o = ByteBuffer.allocate(n + 3 & ~3); for (int i = 0; i < o.capacity(); i += 4) o.putInt(i, (i + 12 <= b.length ? x.getInt(8 + i) : 0) ^ mask);
        int k = o.getInt(0); if (k != 0x00010000 && k != 0x4F54544F) throw new IOException("a font's head " + Integer.toHexString(k)); return Arrays.copyOf(o.array(), n);
    }

    // ---------- Pictures of letters ----------
    private static final int EM = 900, UNIT = 16, BASE = 62, REST = 7;   // the em in units; units a pixel; the row under a capital; what a letter's cell has more on its right than on its left
    private static final class Glyph { byte[] data = {}; int points, loops, wide, left; }
    /** The letters of G1N b: those of table first, and the ones it lacks from table other */
    static byte[] g1n(byte[] b, int first, int other) throws IOException {
        ByteBuffer x = ByteBuffer.wrap(b).order(ByteOrder.LITTLE_ENDIAN); if (b.length < 64 || x.getInt(0) != 0x47314E5F) throw new IOException("letters of " + b.length + " bytes");
        int atlas = x.getInt(20), tables = x.getInt(28); if (tables < 1 || tables > 16 || atlas <= 0 || atlas > b.length) throw new IOException("letters in " + tables + " tables");
        Map<Integer, int[]> all = new TreeMap<>();   // a letter: its cell's width, height, how far over the line it starts, where its picture is
        for (int t : new int[] {first, other}) {
            if (t >= tables) continue; int o = x.getInt(32 + 4 * t); if (o < 0 || o + 131072 > b.length) throw new IOException("letters' table " + t);
            for (int c = 33; c < 65536; c++) { int g = x.getShort(o + 2 * c) & 0xffff; if (g == 0 || c == 0xa0 || c == 0x2026 || all.containsKey(c)) continue;   // (its ellipsis hangs at half height)
                int e = o + 131072 + 12 * g; if (e + 12 > b.length) continue; int w = b[e] & 255, h = b[e + 1] & 255, p = atlas + x.getInt(e + 8); if (w == 0 || h != 64 || p < 0 || p + (w + 1) / 2 * h > b.length) continue; all.put(c, new int[] {w, h, b[e + 3] & 255, p}); }
        }
        if (all.size() < 60) throw new IOException("only " + all.size() + " letters"); int[] a = all.get((int) 'H'); int line = a == null ? 74 : a[2];
        List<Glyph> g = new ArrayList<>(); Glyph none = new Glyph(); none.wide = 18 * UNIT; g.add(none); Glyph space = new Glyph(); space.wide = 17 * UNIT; g.add(space); Map<Integer, Integer> map = new TreeMap<>(); map.put(32, 1); map.put(0xa0, 1);
        for (Map.Entry<Integer, int[]> k : all.entrySet()) { map.put(k.getKey(), g.size()); g.add(trace(b, k.getValue(), line)); if (g.size() == 65000) break; }
        return file(g, map);
    }
    /** The edge of a letter where the grey is half: between the pixels' middles, inside on the right */
    private static Glyph trace(byte[] b, int[] k, int line) {
        int w = k[0], h = k[1], row = (w + 1) / 2, W = w + 2, H = h + 2; float[] v = new float[W * H]; for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) { int q = b[k[3] + y * row + x / 2] & 255; v[(y + 1) * W + x + 1] = (x & 1) == 0 ? q >> 4 : q & 15; }
        return edge(v, W, H, 7.5f, UNIT, 0, BASE - line + k[2], Math.max(4, w - REST) * UNIT);
    }
    /** v: the greys of a letter with an empty pixel all around; unit: a pixel in the font's units; left, base: where the letter begins and the row of its line; wide: how far to the next, in units */
    private static Glyph edge(float[] v, int W, int H, float half, float unit, float left, float base, int wide) {
        int[] to = new int[2 * W * H]; Arrays.fill(to, -1);   // the edge right of a sample: 2 i, the one under it: 2 i + 1; to: where the outline goes on
        for (int y = 0; y + 1 < H; y++) for (int x = 0; x + 1 < W; x++) {
            int i = y * W + x, T = 2 * i, L = 2 * i + 1, R = 2 * (i + 1) + 1, B = 2 * (i + W); float tl = v[i], tr = v[i + 1], bl = v[i + W], br = v[i + W + 1];
            switch ((tl > half ? 8 : 0) | (tr > half ? 4 : 0) | (br > half ? 2 : 0) | (bl > half ? 1 : 0)) {
                case 8: to[T] = L; break; case 4: to[R] = T; break; case 2: to[B] = R; break; case 1: to[L] = B; break; case 12: to[R] = L; break; case 6: to[B] = T; break; case 3: to[L] = R; break; case 9: to[T] = B; break;
                case 14: to[B] = L; break; case 13: to[R] = B; break; case 11: to[T] = R; break; case 7: to[L] = T; break;
                case 10: if (tl + tr + bl + br > 4 * half) { to[T] = R; to[B] = L; } else { to[T] = L; to[B] = R; } break; case 5: if (tl + tr + bl + br > 4 * half) { to[L] = T; to[R] = B; } else { to[R] = T; to[L] = B; } break; default:
            }
        }
        Glyph g = new Glyph(); g.wide = wide; List<int[]> loops = new ArrayList<>();
        for (int s = 0; s < to.length; s++) {
            if (to[s] < 0) continue; List<float[]> p = new ArrayList<>(); int e = s;
            while (e >= 0 && to[e] >= 0) { int i = e / 2, x = i % W, y = i / W, j = (e & 1) == 0 ? i + 1 : i + W; float f = (half - v[i]) / (v[j] - v[i]); p.add(new float[] {x - .5f + ((e & 1) == 0 ? f : 0), y - .5f + ((e & 1) == 1 ? f : 0)}); int n = to[e]; to[e] = -1; e = n; }
            List<float[]> q = thin(p); if (q.size() < 3) continue; float area = 0; for (int i = 0; i < q.size(); i++) { float[] m = q.get(i), n = q.get((i + 1) % q.size()); area += m[0] * n[1] - n[0] * m[1]; } if (Math.abs(area) < 1) continue;
            int[] o = new int[q.size() * 2]; for (int i = 0; i < q.size(); i++) { o[2 * i] = Math.round((left + q.get(i)[0]) * unit); o[2 * i + 1] = Math.round((base - q.get(i)[1]) * unit); } loops.add(o);
        }
        if (loops.isEmpty()) return g; int x0 = 32767, y0 = 32767, x1 = -32768, y1 = -32768; for (int[] o : loops) for (int i = 0; i < o.length; i += 2) { x0 = Math.min(x0, o[i]); x1 = Math.max(x1, o[i]); y0 = Math.min(y0, o[i + 1]); y1 = Math.max(y1, o[i + 1]); g.points++; }
        g.loops = loops.size(); g.left = x0; ByteBuffer o = ByteBuffer.allocate(12 + 2 * g.loops + g.points * 5 + 4); o.putShort((short) g.loops).putShort((short) x0).putShort((short) y0).putShort((short) x1).putShort((short) y1); int n = -1; for (int[] l : loops) o.putShort((short) (n += l.length / 2)); o.putShort((short) 0);
        for (int i = 0; i < g.points; i++) o.put((byte) 1); for (int c = 0; c < 2; c++) { int was = 0; for (int[] l : loops) for (int i = c; i < l.length; i += 2) { o.putShort((short) (l[i] - was)); was = l[i]; } } while ((o.position() & 3) != 0) o.put((byte) 0);
        g.data = Arrays.copyOf(o.array(), o.position()); return g;
    }
    /** A closed line without the points that lie on it anyway */
    private static List<float[]> thin(List<float[]> p) {
        int n = p.size(); if (n < 8) return p; boolean[] keep = new boolean[n]; int far = 0; float d = -1; for (int i = 0; i < n; i++) { float a = p.get(i)[0] - p.get(0)[0], b = p.get(i)[1] - p.get(0)[1]; if (a * a + b * b > d) { d = a * a + b * b; far = i; } }
        keep[0] = keep[far] = true; List<int[]> s = new ArrayList<>(); s.add(new int[] {0, far}); s.add(new int[] {far, n});
        while (!s.isEmpty()) { int[] r = s.remove(s.size() - 1); float[] a = p.get(r[0]), b = p.get(r[1] % n); float x = b[0] - a[0], y = b[1] - a[1], l = (float) Math.sqrt(x * x + y * y), m = .07f; int at = -1; for (int i = r[0] + 1; i < r[1]; i++) { float[] c = p.get(i); float u = l < 1e-4f ? (float) Math.hypot(c[0] - a[0], c[1] - a[1]) : Math.abs((c[0] - a[0]) * y - (c[1] - a[1]) * x) / l; if (u > m) { m = u; at = i; } } if (at > 0) { keep[at] = true; s.add(new int[] {r[0], at}); s.add(new int[] {at, r[1]}); } }
        List<float[]> o = new ArrayList<>(); for (int i = 0; i < n; i++) if (keep[i]) o.add(p.get(i)); return o;
    }
    /**
     * The letters of a .bffnt whose sheets are pictures of one channel (BC4, upside down): those of want it has (Fire Emblem: Fortune's Weave). tall: what a capital's height is of the em, in
     * hundredths, so letters are as large as the app's own at the same size
     */
    static byte[] bffnt(byte[] b, java.util.Set<Integer> want, int tall) throws IOException {
        ByteBuffer x = ByteBuffer.wrap(b).order(ByteOrder.LITTLE_ENDIAN); if (b.length < 64 || x.getInt(0) != 0x544E4646) throw new IOException("a font of " + b.length + " bytes"); int at = x.getShort(6) & 0xffff, n = x.getShort(16) & 0xffff, tg = -1; Map<Integer, Integer> map = new TreeMap<>(); List<int[]> widths = new ArrayList<>(); byte[] rest = {0, 0, 0};
        for (int s = 0; s < n && at + 8 <= b.length; s++) {
            int k = x.getInt(at), z = x.getInt(at + 4); if (z < 8 || z > b.length - at) throw new IOException("a font's part of " + z + " bytes");
            if (k == 0x504C4754) tg = at; else if (k == 0x464E4946) rest = new byte[] {b[at + 14], b[at + 15], b[at + 16]}; else if (k == 0x48445743) widths.add(new int[] {x.getShort(at + 8) & 0xffff, x.getShort(at + 10) & 0xffff, at + 16});
            else if (k == 0x50414D43) { int a = x.getInt(at + 8), e = x.getInt(at + 12), how = x.getShort(at + 16) & 0xffff, q = at + 24; if (how == 0) { int f = x.getShort(q) & 0xffff; for (int c = a; c <= e && c - a < 65536; c++) if (want.contains(c)) map.put(c, f + c - a); } else if (how == 1) { for (int c = a; c <= e; c++) { int g = x.getShort(q + 2 * (c - a)) & 0xffff; if (g != 0xffff && want.contains(c)) map.put(c, g); } } else { int m = x.getShort(q) & 0xffff; for (int j = 0; j < m; j++) { int c = x.getInt(q + 4 + 8 * j), g = x.getShort(q + 8 + 8 * j) & 0xffff; if (g != 0xffff && want.contains(c)) map.put(c, g); } } } at += z;
        }
        if (tg < 0 || map.size() < 20) throw new IOException("a font with " + map.size() + " of the letters"); int cw = (b[tg + 8] & 255) + 1, ch = (b[tg + 9] & 255) + 1, base = x.getShort(tg + 16) & 0xffff, per = x.getShort(tg + 20) & 0xffff, rows = x.getShort(tg + 22) & 0xffff, W = x.getShort(tg + 24) & 0xffff, H = x.getShort(tg + 26) & 0xffff, d = x.getInt(tg + 28);
        if (per == 0 || rows == 0 || d < 0 || d + 0x30 > b.length || x.getInt(d) != 0x58544E42) throw new IOException("a font's sheets"); int r = d + (int) x.getLong(d + (int) x.getLong(d + 0x28)); if (x.getInt(r) != 0x49545242 || x.getInt(r + 0x1c) >> 8 != 0x1d || x.getInt(r + 0x24) != W || x.getInt(r + 0x28) != H) throw new IOException("a font's sheets");
        int layers = Math.max(1, x.getInt(r + 0x30)), high = 1 << x.getInt(r + 0x34), each = x.getInt(r + 0x50) / layers, data = d + (int) x.getLong(d + (int) x.getLong(r + 0x70)); Map<Integer, float[]> sheet = new java.util.HashMap<>(); float cap = 0;
        List<Glyph> g = new ArrayList<>(); Glyph none = new Glyph(); g.add(none); Glyph space = new Glyph(); g.add(space); Map<Integer, Integer> to = new TreeMap<>(); Map<Integer, Integer> made = new java.util.HashMap<>(); Integer H1 = map.get((int) 'H'); float unit = EM / 64f;
        for (int pass = 0; pass < 2; pass++) for (Map.Entry<Integer, Integer> e : map.entrySet()) {
            int c = e.getKey(), i = e.getValue(); if (pass == 0 && (H1 == null || c != 'H') || c < 33 && c != 32 || i / (per * rows) >= layers) continue; int cell = i % (per * rows), page = i / (per * rows), x0 = cell % per * cw, y0 = cell / per * ch, wide = rest[2] & 255, lead = rest[0], across = rest[1] & 255; for (int[] w : widths) if (i >= w[0] && i <= w[1]) { int o = w[2] + 3 * (i - w[0]); lead = b[o]; across = b[o + 1] & 255; wide = b[o + 2] & 255; }
            if (c == 32) { space.wide = Math.round(wide * unit); to.put(32, 1); to.put(0xa0, 1); continue; } if (made.containsKey(i)) { to.put(c, made.get(i)); continue; } float[] p = sheet.get(page); if (p == null) { p = one(b, data + page * each, W, H, high); sheet.put(page, p); }
            int w = Math.min(cw, across + 1), S = w + 2, T = ch + 2; float[] v = new float[S * T]; int top = ch, low = -1; for (int y = 0; y < ch; y++) for (int u = 0; u < w; u++) { int sy = H - 1 - y0 - y; if (sy < 0 || x0 + u >= W) continue; float q = p[sy * W + x0 + u]; v[(y + 1) * S + u + 1] = q; if (q > 127) { top = Math.min(top, y); low = Math.max(low, y); } }
            if (pass == 0) { cap = low - top + 1; if (cap > 4) unit = tall * EM / 100f / cap; continue; } made.put(i, g.size()); to.put(c, g.size()); g.add(edge(v, S, T, 127.5f, unit, lead, base, Math.round(wide * unit)));
        }
        none.wide = Math.round(cw * unit / 2); if (space.wide == 0) { space.wide = Math.round(cw * unit / 4); to.put(32, 1); to.put(0xa0, 1); } return file(g, to);
    }
    /** A sheet of BC4 blocks, laid out as the console's graphics chip does */
    private static float[] one(byte[] b, int at, int W, int H, int high) {
        float[] o = new float[W * H]; int across = W / 4 * 8, gobs = (across + 63) / 64; byte[] q = new byte[8];
        for (int by = 0; by < H / 4; by++) for (int bx = 0; bx < W / 4; bx++) {
            int row = by / 8, x = bx * 8, p = at + (row / high * gobs * high + row % high + x / 64 * high) * 512 + (x & 15 | (by & 1) << 4 | (by >> 1 & 1) << 5 | (x >> 4 & 1) << 6 | (by >> 2 & 1) << 7 | (x >> 5 & 1) << 8); if (p < 0 || p + 8 > b.length) continue; System.arraycopy(b, p, q, 0, 8);
            int l = q[0] & 255, m = q[1] & 255; long bits = 0; for (int i = 0; i < 6; i++) bits |= (q[2 + i] & 255L) << 8 * i; if (l == 0 && m == 0 && bits == 0) continue;
            for (int i = 0; i < 16; i++) { int k = (int) (bits >> 3 * i & 7); o[(by * 4 + i / 4) * W + bx * 4 + i % 4] = k == 0 ? l : k == 1 ? m : l > m ? ((8 - k) * l + (k - 1) * m) / 7f : k == 6 ? 0 : k == 7 ? 255 : ((6 - k) * l + (k - 1) * m) / 5f; }
        }
        return o;
    }
    private static byte[] file(List<Glyph> g, Map<Integer, Integer> map) throws IOException {
        int n = g.size(), points = 0, loops = 0, wide = 0; ByteArrayOutputStream glyf = new ByteArrayOutputStream(); ByteBuffer loca = ByteBuffer.allocate(4 * n + 4), hmtx = ByteBuffer.allocate(4 * n);
        for (Glyph q : g) { loca.putInt(glyf.size()); glyf.write(q.data); hmtx.putShort((short) q.wide).putShort((short) q.left); points = Math.max(points, q.points); loops = Math.max(loops, q.loops); wide = Math.max(wide, q.wide); } loca.putInt(glyf.size());
        ByteBuffer head = ByteBuffer.allocate(54).putInt(0x00010000).putInt(0x00010000).putInt(0).putInt(0x5F0F3CF5).putShort((short) 11).putShort((short) EM).putLong(0).putLong(0).putShort((short) -64).putShort((short) -288).putShort((short) 1200).putShort((short) 912).putShort((short) 0).putShort((short) 8).putShort((short) 2).putShort((short) 1).putShort((short) 0);
        int up = 880, low = -240; ByteBuffer hhea = ByteBuffer.allocate(36).putInt(0x00010000).putShort((short) up).putShort((short) low).putShort((short) 0).putShort((short) wide); hhea.putShort(34, (short) n); hhea.putShort(18, (short) 1);
        ByteBuffer maxp = ByteBuffer.allocate(32).putInt(0x00010000).putShort((short) n).putShort((short) points).putShort((short) loops); maxp.putShort(14, (short) 2);
        ByteBuffer os2 = ByteBuffer.allocate(96); os2.putShort(0, (short) 4); os2.putShort(2, (short) (EM / 2)); os2.putShort(4, (short) 500); os2.putShort(6, (short) 5); os2.putShort(62, (short) 0x40); os2.putShort(64, (short) 32); os2.putShort(66, (short) 0xFFFF); os2.putShort(68, (short) up); os2.putShort(70, (short) low); os2.putShort(74, (short) up); os2.putShort(76, (short) -low); os2.putShort(86, (short) 416); os2.putShort(88, (short) 640); os2.putShort(92, (short) 32);
        // cmap: runs of letters whose glyphs follow one another
        List<int[]> run = new ArrayList<>(); for (Map.Entry<Integer, Integer> k : map.entrySet()) { int c = k.getKey(), q = k.getValue(); if (c == 0xffff) continue; int[] l = run.isEmpty() ? null : run.get(run.size() - 1); if (l != null && l[1] == c - 1 && q - c == l[2]) l[1] = c; else run.add(new int[] {c, c, q - c}); } run.add(new int[] {0xffff, 0xffff, 1});
        int s = run.size(), p2 = Integer.highestOneBit(s); if (16 + 8 * s > 65535) throw new IOException("letters in " + s + " runs"); ByteBuffer cmap = ByteBuffer.allocate(12 + 16 + 8 * s).putShort((short) 0).putShort((short) 1).putShort((short) 3).putShort((short) 1).putInt(12).putShort((short) 4).putShort((short) (16 + 8 * s)).putShort((short) 0).putShort((short) (2 * s)).putShort((short) (2 * p2)).putShort((short) Integer.numberOfTrailingZeros(p2)).putShort((short) (2 * (s - p2)));
        for (int[] r : run) cmap.putShort((short) r[1]); cmap.putShort((short) 0); for (int[] r : run) cmap.putShort((short) r[0]); for (int[] r : run) cmap.putShort((short) r[2]); for (int[] r : run) cmap.putShort((short) 0);
        byte[] nm = "Companion".getBytes("UTF-16BE"); ByteBuffer name = ByteBuffer.allocate(6 + 12 * 4 + nm.length).putShort((short) 0).putShort((short) 4).putShort((short) 54); for (int i : new int[] {1, 2, 4, 6}) name.putShort((short) 3).putShort((short) 1).putShort((short) 0x409).putShort((short) i).putShort((short) nm.length).putShort((short) 0); name.put(nm);
        ByteBuffer post = ByteBuffer.allocate(32).putInt(0x00030000);
        String[] tag = {"OS/2", "cmap", "glyf", "head", "hhea", "hmtx", "loca", "maxp", "name", "post"}; byte[][] t = {os2.array(), cmap.array(), glyf.toByteArray(), head.array(), hhea.array(), hmtx.array(), loca.array(), maxp.array(), name.array(), post.array()};
        int at = 12 + 16 * tag.length, size = at; for (byte[] q : t) size += q.length + 3 & ~3; ByteBuffer o = ByteBuffer.allocate(size).putInt(0x00010000).putShort((short) tag.length).putShort((short) 128).putShort((short) 3).putShort((short) (tag.length * 16 - 128)); int hd = 0;
        for (int i = 0; i < tag.length; i++) { byte[] q = Arrays.copyOf(t[i], t[i].length + 3 & ~3); o.position(12 + 16 * i); o.put(tag[i].getBytes("US-ASCII")).putInt(sum(q)).putInt(at).putInt(t[i].length); if (i == 3) hd = at; o.position(at); o.put(q); at += q.length; }
        o.putInt(hd + 8, 0xB1B0AFBA - sum(o.array())); return o.array();
    }
    private static int sum(byte[] b) { ByteBuffer x = ByteBuffer.wrap(b); int s = 0; for (int i = 0; i + 4 <= b.length; i += 4) s += x.getInt(i); return s; }
}
