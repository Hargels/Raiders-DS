// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/**
 * How ELDEN RING's own files are read for its companion, out of the player's copy: its letters (Scaleform's font files, outlines in quadratic curves, made a TrueType font), its archives (DCX around BND4, the
 * packed ones through the game's own decoder) and its texts (FMG). No Android in here, no word or picture of the game either (EldenFilesJvmTest makes its own)
 */
final class EldenFiles {
    /** The game's own decoder: a packed stream, its length unpacked */
    interface Unpack { byte[] block(byte[] packed, int raw) throws IOException; }
    private static ByteBuffer le(byte[] b) { return ByteBuffer.wrap(b).order(ByteOrder.LITTLE_ENDIAN); }

    /** A DCX container's contents */
    static byte[] open(byte[] d, Unpack u) throws IOException {
        if (d.length < 0x4c || d[0] != 'D' || d[1] != 'C' || d[2] != 'X') return d;
        ByteBuffer b = ByteBuffer.wrap(d); int raw = b.getInt(0x1c), packed = b.getInt(0x20); String how = new String(d, 0x28, 4, StandardCharsets.ISO_8859_1);
        if (raw < 0 || packed < 0 || 0x4c + (long) packed > d.length) throw new IOException("a DCX of " + raw + " bytes in " + d.length);
        byte[] in = java.util.Arrays.copyOfRange(d, 0x4c, 0x4c + packed);
        if (how.equals("KRAK")) return u.block(in, raw);
        if (!how.equals("DFLT")) throw new IOException("a DCX packed as " + how);
        java.util.zip.Inflater z = new java.util.zip.Inflater(); z.setInput(in); byte[] o = new byte[raw];
        try { int n = 0, k; while (n < raw && (k = z.inflate(o, n, raw - n)) > 0) n += k; if (n != raw) throw new IOException("a DCX that ends early"); } catch (java.util.zip.DataFormatException e) { throw new IOException("a damaged DCX"); } finally { z.end(); }
        return o;
    }

    /** One entry of a BND4 archive, or of a BHF4 list (whose data lies in a file beside it) */
    static final class Entry { String name; long at; int size; }
    static List<Entry> entries(byte[] d) throws IOException {
        ByteBuffer b = le(d); if (d.length < 0x40 || d[0] != 'B' || d[3] != '4') throw new IOException("not an archive"); boolean list = d[1] == 'H';
        int n = b.getInt(0x0c), size = (int) b.getLong(0x20), f = d[0x31] & 255; if (d[0x0a] != 0) f = Integer.reverse(f) >>> 24; List<Entry> l = new ArrayList<>();
        if (n < 0 || size < 0x18 || size > 0x40 || 0x40 + (long) n * size > d.length) throw new IOException("an archive of " + n + " entries of " + size);
        for (int i = 0; i < n; i++) {
            int p = 0x40 + i * size; Entry e = new Entry(); e.size = (int) b.getLong(p + 8); p += 16; if ((f & 0x20) != 0) p += 8;
            if ((f & 0x10) != 0) { e.at = b.getLong(p); p += 8; } else { e.at = b.getInt(p) & 0xffffffffL; p += 4; } if ((f & 2) != 0) p += 4;
            int s = (f & 0x0c) != 0 ? b.getInt(p) : 0, t = s; if (s > 0) while (t + 1 < d.length && (d[t] != 0 || d[0x30] != 0 && d[t + 1] != 0)) t += d[0x30] != 0 ? 2 : 1;
            e.name = s <= 0 ? String.valueOf(i) : new String(d, s, t - s, d[0x30] != 0 ? StandardCharsets.UTF_16LE : StandardCharsets.ISO_8859_1).replace('\\', '/'); if (e.size < 0 || !list && e.at + e.size > d.length) throw new IOException("an entry past the archive's end"); l.add(e);
        }
        return l;
    }
    static byte[] data(byte[] d, Entry e) { return java.util.Arrays.copyOfRange(d, (int) e.at, (int) e.at + e.size); }

    /** The texts of an FMG by their number: version 2, runs of numbers {first text, first number, last number, 0}, then where each text lies (0: none) */
    static Map<Integer, String> texts(byte[] d) throws IOException {
        ByteBuffer b = le(d); if (d.length < 0x28 || d[2] != 2) throw new IOException("texts of another form"); int runs = b.getInt(0x0c), n = b.getInt(0x10); long at = b.getLong(0x18); Map<Integer, String> m = new LinkedHashMap<>();
        if (runs < 0 || n < 0 || 0x28 + runs * 16L > d.length || at < 0 || at + n * 8L > d.length) throw new IOException("a damaged text file");
        for (int i = 0; i < runs; i++) {
            int p = 0x28 + i * 16, first = b.getInt(p), lo = b.getInt(p + 4), hi = b.getInt(p + 8);
            for (int k = 0; k <= hi - lo && first + k < n; k++) { long s = b.getLong((int) at + (first + k) * 8); if (s <= 0 || s >= d.length) continue; int e = (int) s; while (e + 1 < d.length && (d[e] != 0 || d[e + 1] != 0)) e += 2; m.put(lo + k, new String(d, (int) s, e - (int) s, StandardCharsets.UTF_16LE)); }
        }
        return m;
    }

    /** One texture entry in a Switch 2 TPF archive (40-byte entries at +0x10) */
    static final class TpfTex {
        final String name; final long off; final int size, w, h, bh, dxgi;
        TpfTex(String name, long off, int size, int w, int h, int bh, int dxgi) { this.name = name; this.off = off; this.size = size; this.w = w; this.h = h; this.bh = bh; this.dxgi = dxgi; }
    }
    static List<TpfTex> tpf(byte[] d) throws IOException {
        if (d.length < 0x10 || d[0] != 'T' || d[1] != 'P' || d[2] != 'F' || d[3] != 0) throw new IOException("not a TPF");
        ByteBuffer b = le(d); int cnt = b.getInt(8), enc = d[0x0e] & 255; List<TpfTex> out = new ArrayList<>();
        if (cnt < 0 || 0x10 + (long) cnt * 40 > d.length) throw new IOException("bad TPF count " + cnt);
        for (int i = 0; i < cnt; i++) {
            int p = 0x10 + i * 40;
            long off = b.getInt(p) & 0xffffffffL; int sz = b.getInt(p + 4), w = b.getShort(p + 12) & 0xffff, h = b.getShort(p + 14) & 0xffff;
            int bh = b.getInt(p + 20), noff = b.getInt(p + 28), dxgi = b.getInt(p + 36);
            String nm = "";
            if (noff > 0 && noff < d.length) {
                int e = noff, step = enc == 1 ? 2 : 1;
                while (e + step <= d.length && (d[e] != 0 || (step == 2 && d[e + 1] != 0))) e += step;
                nm = new String(d, noff, e - noff, enc == 1 ? StandardCharsets.UTF_16LE : StandardCharsets.ISO_8859_1);
            }
            out.add(new TpfTex(nm, off, sz, w, h, bh, dxgi));
        }
        return out;
    }

    /** One sprite rectangle inside a Scaleform TextureAtlas XML (.layout) */
    static final class Sprite {
        final String sheet, name; final int x, y, w, h;
        Sprite(String sheet, String name, int x, int y, int w, int h) { this.sheet = sheet; this.name = name; this.x = x; this.y = y; this.w = w; this.h = h; }
    }
    static List<Sprite> atlas(byte[] xml) {
        String s = new String(xml, StandardCharsets.UTF_8); List<Sprite> out = new ArrayList<>();
        String sheet = attr(s, 0, "imagePath"); if (sheet.endsWith(".png")) sheet = sheet.substring(0, sheet.length() - 4);
        int at = 0;
        while ((at = s.indexOf("<SubTexture", at)) >= 0) {
            int end = s.indexOf('>', at); if (end < 0) break;
            String tag = s.substring(at, end + 1);
            String nm = attr(tag, 0, "name");
            int x = num(attr(tag, 0, "x")), y = num(attr(tag, 0, "y")), w = num(attr(tag, 0, "width")), h = num(attr(tag, 0, "height"));
            if (!nm.isEmpty() && w > 0 && h > 0) out.add(new Sprite(sheet, nm, x, y, w, h));
            at = end + 1;
        }
        return out;
    }
    private static String attr(String s, int from, String k) {
        int i = s.indexOf(k + "=\"", from); if (i < 0) return "";
        int a = i + k.length() + 2, e = s.indexOf('"', a); return e < 0 ? "" : s.substring(a, e);
    }
    private static int num(String s) { try { return Integer.parseInt(s); } catch (NumberFormatException e) { return 0; } }

    // ---- letters
    private static final class Bits {
        final byte[] d; int at, bit; Bits(byte[] d, int at) { this.d = d; this.at = at; }
        int u(int n) { int v = 0; while (n-- > 0) { v = v << 1 | d[at] >> 7 - bit & 1; if (++bit == 8) { bit = 0; at++; } } return v; }
        int s(int n) { return n == 0 ? 0 : u(n) << 32 - n >> 32 - n; }
    }
    private static final class Out {
        final ByteArrayOutputStream o = new ByteArrayOutputStream(); Out b(int v) { o.write(v); return this; } Out h(int v) { return b(v >> 8).b(v); } Out i(long v) { return h((int) (v >> 16)).h((int) v); }
        int size() { return o.size(); } byte[] done() { return o.toByteArray(); }
    }
    /** The one font of a Scaleform font file as TrueType. Both draw with quadratic curves, so a letter keeps its shape; 20480 units an em become 2048 */
    static byte[] letters(byte[] d) throws IOException {
        if (d.length < 20 || d[1] != 'F' || d[2] != 'X' || d[0] != 'G') throw new IOException("not a font file"); int n = d[8] >> 3 & 31, p = 8 + (5 + 4 * n + 7) / 8 + 4; ByteBuffer b = le(d);
        while (p + 2 <= d.length) {
            int h = b.getShort(p) & 0xffff, t = h >> 6, l = h & 63; p += 2; if (l == 63) { l = b.getInt(p); p += 4; } if (l < 0 || p + (long) l > d.length || t == 0) break;
            if (t == 75) try { return font(java.util.Arrays.copyOfRange(d, p, p + l)); } catch (IndexOutOfBoundsException e) { throw new IOException("a damaged font"); } p += l;
        }
        throw new IOException("no letters in it");
    }
    private static byte[] font(byte[] d) throws IOException {
        ByteBuffer b = le(d); int flags = d[2] & 255, p = 5 + (d[4] & 255), n = b.getShort(p) & 0xffff; p += 2; boolean wide = (flags & 8) != 0; int table = p; if ((flags & 0x80) == 0 || (flags & 4) == 0) throw new IOException("a font without its measures");
        int codes = table + (wide ? b.getInt(table + 4 * n) : b.getShort(table + 2 * n) & 0xffff), up = b.getShort(codes + 2 * n), down = b.getShort(codes + 2 * n + 2), wides = codes + 2 * n + 6;
        // the letters in the order of their codes, a blank first for what is missing
        Integer[] by = new Integer[n]; for (int i = 0; i < n; i++) by[i] = i; java.util.Arrays.sort(by, (x, y) -> (b.getShort(codes + 2 * x) & 0xffff) - (b.getShort(codes + 2 * y) & 0xffff));
        Out glyf = new Out(), loca = new Out(), hmtx = new Out(); int most = 0, runs = 0, broad = 0, x0 = 9999, y0 = 9999, x1 = -9999, y1 = -9999; loca.i(0).i(0); hmtx.h(1024).h(0);
        for (int k = 0; k < n; k++) {
            int g = by[k], at = table + (wide ? b.getInt(table + 4 * g) : b.getShort(table + 2 * g) & 0xffff), adv = Math.max(0, r(b.getShort(wides + 2 * g))); List<List<int[]>> c = outline(new Bits(d, at)); int pts = 0, gx0 = 32767, gy0 = 32767, gx1 = -32768, gy1 = -32768;
            for (List<int[]> o : c) { pts += o.size(); for (int[] q : o) { gx0 = Math.min(gx0, q[0]); gx1 = Math.max(gx1, q[0]); gy0 = Math.min(gy0, q[1]); gy1 = Math.max(gy1, q[1]); } }
            if (pts > 0) {
                glyf.h(c.size()).h(gx0).h(gy0).h(gx1).h(gy1); int e = -1; for (List<int[]> o : c) glyf.h(e += o.size()); glyf.h(0); for (List<int[]> o : c) for (int[] q : o) glyf.b(q[2]);
                for (int a = 0; a < 2; a++) { int was = 0; for (List<int[]> o : c) for (int[] q : o) { glyf.h(q[a] - was); was = q[a]; } } while (glyf.size() % 4 != 0) glyf.b(0);
                most = Math.max(most, pts); runs = Math.max(runs, c.size()); x0 = Math.min(x0, gx0); y0 = Math.min(y0, gy0); x1 = Math.max(x1, gx1); y1 = Math.max(y1, gy1);
            }
            loca.i(glyf.size()); hmtx.h(adv).h(pts > 0 ? gx0 : 0); broad = Math.max(broad, adv);
        }
        // codes to letters: one run for each stretch of neighbours
        List<int[]> seg = new ArrayList<>(); int last = -2; for (int k = 0; k < n; k++) { int c = b.getShort(codes + 2 * by[k]) & 0xffff; if (c == last || c == 0xffff) continue; if (seg.isEmpty() || c != last + 1 || seg.get(seg.size() - 1)[2] + (c - seg.get(seg.size() - 1)[0]) != k + 1) seg.add(new int[] {c, c, k + 1}); else seg.get(seg.size() - 1)[1] = c; last = c; }
        seg.add(new int[] {0xffff, 0xffff, 0}); int s = seg.size(), two = Integer.highestOneBit(s); Out cmap = new Out().h(0).h(1).h(3).h(1).i(12).h(4).h(16 + 8 * s).h(0).h(2 * s).h(2 * two).h(Integer.numberOfTrailingZeros(two)).h(2 * (s - two));
        for (int[] q : seg) cmap.h(q[1]); cmap.h(0); for (int[] q : seg) cmap.h(q[0]); for (int[] q : seg) cmap.h(q[2] == 0 ? 1 : q[2] - q[0]); for (int[] q : seg) cmap.h(0);
        int asc = r(up) * 4 / 5, desc = r(down) * 7 / 10;   // (the font leaves room for the tallest accents, which spreads the lines)
        byte[] name = "Elden".getBytes(StandardCharsets.UTF_16BE); Out names = new Out().h(0).h(4).h(6 + 48); for (int id : new int[] {1, 2, 4, 6}) names.h(3).h(1).h(0x409).h(id).h(name.length).h(0); for (byte v : name) names.b(v);
        Map<String, byte[]> t = new java.util.TreeMap<>(); t.put("cmap", cmap.done()); t.put("glyf", glyf.done()); t.put("loca", loca.done()); t.put("hmtx", hmtx.done()); t.put("name", names.done()); t.put("post", new Out().i(0x30000).i(0).h(-150).h(80).i(0).i(0).i(0).i(0).i(0).done());
        t.put("head", new Out().i(0x10000).i(0x10000).i(0).i(0x5F0F3CF5L).h(3).h(2048).i(0).i(0).i(0).i(0).h(x0).h(y0).h(x1).h(y1).h(0).h(8).h(2).h(1).h(0).done());
        t.put("hhea", new Out().i(0x10000).h(asc).h(-desc).h(0).h(broad).h(0).h(0).h(x1).h(1).h(0).h(0).h(0).h(0).h(0).h(0).h(0).h(n + 1).done()); t.put("maxp", new Out().i(0x10000).h(n + 1).h(most).h(runs).h(0).h(0).h(1).h(0).h(0).h(0).h(0).h(0).h(0).h(0).h(0).done());
        Out os = new Out().h(4).h(broad / 2).h(400).h(5).h(0); for (int i = 0; i < 10; i++) os.h(i % 4 == 1 ? 1024 : 100); os.h(0); for (int i = 0; i < 10; i++) os.b(0); os.i(0x7).i(0).i(0).i(0).i(0x416C706EL).h(0x40).h(32).h(0xfffd).h(asc).h(-desc).h(0).h(asc).h(desc).i(1).i(0).h(asc / 2).h(asc * 3 / 4).h(0).h(32).h(1); t.put("OS/2", os.done());
        Out f = new Out(); int at = 12 + 16 * t.size(), k2 = Integer.highestOneBit(t.size()); f.i(0x10000).h(t.size()).h(16 * k2).h(Integer.numberOfTrailingZeros(k2)).h(16 * (t.size() - k2)); Out body = new Out();
        for (Map.Entry<String, byte[]> e : t.entrySet()) { byte[] v = e.getValue(); long sum = 0; for (int i = 0; i < v.length; i++) sum += (v[i] & 255L) << 24 - 8 * (i & 3); for (int i = 0; i < 4; i++) f.b(e.getKey().charAt(i)); f.i(sum & 0xffffffffL).i(at + body.size()).i(v.length); for (byte q : v) body.b(q); while (body.size() % 4 != 0) body.b(0); }
        for (byte q : body.done()) f.b(q); return f.done();
    }
    private static int r(int v) { return Math.round(v / 10f); }
    /** A letter's outlines: points {x, y, 1 on the line or 0 beside it}, y up. A curve's end next to the same point again is not said twice */
    private static List<List<int[]>> outline(Bits b) {
        List<List<int[]>> all = new ArrayList<>(); List<int[]> c = new ArrayList<>(); int fill = b.u(4), line = b.u(4), x = 0, y = 0;
        while (true) {
            if (b.u(1) == 0) {
                int f = b.u(5); if (f == 0) break; if ((f & 1) != 0) { shut(all, c); c = new ArrayList<>(); int k = b.u(5); x = b.s(k); y = b.s(k); c.add(new int[] {r(x), r(-y), 1}); }
                if ((f & 2) != 0) b.u(fill); if ((f & 4) != 0) b.u(fill); if ((f & 8) != 0) b.u(line); if ((f & 16) != 0) break;   // (new styles: not in a letter)
            } else if (b.u(1) == 1) { int k = b.u(4) + 2; if (b.u(1) == 1) { x += b.s(k); y += b.s(k); } else if (b.u(1) == 1) y += b.s(k); else x += b.s(k); c.add(new int[] {r(x), r(-y), 1}); }
            else { int k = b.u(4) + 2; x += b.s(k); y += b.s(k); c.add(new int[] {r(x), r(-y), 0}); x += b.s(k); y += b.s(k); c.add(new int[] {r(x), r(-y), 1}); }
        }
        shut(all, c); return all;
    }
    private static void shut(List<List<int[]>> all, List<int[]> c) { if (c.size() > 1) { int[] a = c.get(0), z = c.get(c.size() - 1); if (z[2] == 1 && a[0] == z[0] && a[1] == z[1]) c.remove(c.size() - 1); } if (c.size() > 2) all.add(c); }
}
