// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import java.io.EOFException;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.HashMap;
import java.util.Map;
import java.util.Set;

/**
 * Pictures and letters out of Orbitals' own files while it runs (the player's own copy; none of them is in the app). An Unreal Engine 5.6 container: a table (.utoc: chunks, the blocks they are cut
 * into, and a directory of names) and the data (.ucas), whose blocks are stored as they are or packed; a packed one is unpacked by the game's own decoder (Unpack). No Android in it.
 */
final class OrbitalsFiles {
    /** A packed block as raw bytes; IOException when the decoder went */
    interface Unpack { byte[] block(byte[] packed, int raw) throws IOException; }
    static final String PAK = "Orbitals/Content/Paks/Orbitals-Switch2"; private static final int NONE = -1;

    private final PokopiaFiles.Source from; private final Unpack unpack; private final Map<String, long[]> at = new HashMap<>(); private byte[] blocks; private int size;

    private final String pak;   // the container and the archive beside it, without their ending
    /** want: names of files without their folder and ending; they are looked for below a folder called UI */
    OrbitalsFiles(PokopiaFiles.Source from, Unpack unpack, Set<String> want) throws IOException { this(from, unpack, PAK, p -> { int s = p.lastIndexOf('/'); return p.contains("/UI/") && want.contains(p.substring(s + 1)) ? p.substring(s + 1) : null; }); }
    /** Another game's container (Yoshi and the Mysterious Book's, Unreal Engine 5.4). take: a file's path without its ending, from "/" on, to the name it is kept by, or null */
    OrbitalsFiles(PokopiaFiles.Source from, Unpack unpack, String pak, java.util.function.UnaryOperator<String> take) throws IOException {
        this.from = from; this.unpack = unpack; this.pak = pak; byte[] t = whole(pak + ".utoc"); ByteBuffer b = ByteBuffer.wrap(t).order(ByteOrder.LITTLE_ENDIAN);
        if (t.length < 144 || !new String(t, 0, 16, StandardCharsets.ISO_8859_1).equals("-==--==--==--==-") || t[16] < 5 || b.getInt(32) != 12 || (t[80] & 14) != 8) throw new IOException("a container of another kind");
        int n = b.getInt(24), nb = b.getInt(28), nm = b.getInt(36), lm = b.getInt(40); size = b.getInt(44); int dir = b.getInt(48), seeds = b.getInt(84), over = b.getInt(96); if (b.getInt(52) != 1 || size != 1 << 16) throw new IOException("a container in parts");
        int ranges = b.getInt(20) + 12 * n, bl = ranges + 10 * n + 4 * (seeds + over), names = bl + 12 * nb + nm * lm; if (n < 1 || nb < 1 || names < 0 || dir < 0 || names + dir > t.length) throw new IOException("its table is cut off");
        blocks = java.util.Arrays.copyOfRange(t, bl, bl + 12 * nb);
        // the directory: where it is mounted, folders {name, first inside, next beside, first file}, files {name, next, chunk}, the names
        b.position(names); text(b); int nd = b.getInt(), d0 = b.position(); b.position(d0 + 16 * nd); int nf = b.getInt(), f0 = b.position(); b.position(f0 + 12 * nf); String[] s = new String[b.getInt()]; for (int i = 0; i < s.length; i++) s[i] = text(b);
        java.util.ArrayDeque<int[]> todo = new java.util.ArrayDeque<>(); java.util.ArrayDeque<String> in0 = new java.util.ArrayDeque<>(); todo.push(new int[] {0}); in0.push("/"); int steps = 0;
        while (!todo.isEmpty()) {
            int[] q = todo.pop(); String up = in0.pop(); int o = d0 + 16 * q[0], name = b.getInt(o), in = b.getInt(o + 4), beside = b.getInt(o + 8), f = b.getInt(o + 12); if (++steps > nd) throw new IOException("its folders go round");
            String here = name == NONE ? up : up + s[name] + "/"; if (beside != NONE) { todo.push(new int[] {beside}); in0.push(up); } if (in != NONE) { todo.push(new int[] {in}); in0.push(here); }
            for (int k = 0; f != NONE && k < nf; k++, f = b.getInt(f0 + 12 * f + 4)) {
                String w = s[b.getInt(f0 + 12 * f)]; if (!w.endsWith(".uasset")) continue; w = take.apply(here + w.substring(0, w.length() - 7)); if (w == null) continue; int r = ranges + 10 * b.getInt(f0 + 12 * f + 8); at.put(w, new long[] {big(t, r), big(t, r + 5)});
            }
        }
    }
    boolean has(String name) { return at.containsKey(name); }
    Set<String> names() { return at.keySet(); }
    private byte[] whole(String p) throws IOException { long n = from.read(p, 0, null); if (n <= 0 || n > 1 << 26) throw new IOException(p + ": " + n); byte[] b = new byte[(int) n]; if (from.read(p, 0, b) != n) throw new EOFException(p); return b; }
    private static long big(byte[] b, int at) { long v = 0; for (int i = 0; i < 5; i++) v = v << 8 | b[at + i] & 255; return v; }
    private static long little(byte[] b, int at, int n) { long v = 0; for (int i = n - 1; i >= 0; i--) v = v << 8 | b[at + i] & 255; return v; }
    private static String text(ByteBuffer b) {
        int n = b.getInt(); if (n == 0) return ""; byte[] c = new byte[n < 0 ? -2 * n : n]; b.get(c); return n < 0 ? new String(c, 0, c.length - 2, StandardCharsets.UTF_16LE) : new String(c, 0, n - 1, StandardCharsets.UTF_8);
    }
    /** A file's bytes */
    byte[] read(String name) throws IOException {
        long[] w = at.get(name); if (w == null) throw new IOException("no " + name); if (w[1] < 1 || w[1] > 1 << 25) throw new IOException(name + ": " + w[1]); byte[] out = new byte[(int) w[1]]; int done = 0;
        for (long k = w[0] / size; done < out.length; k++) {
            int e = (int) k * 12; if (e < 0 || e + 12 > blocks.length) throw new EOFException(name); int in = (int) little(blocks, e + 5, 3), raw = (int) little(blocks, e + 8, 3); byte[] c = new byte[in];
            if (from.read(pak + ".ucas", little(blocks, e, 5), c) != in) throw new EOFException(name); if (blocks[e + 11] != 0) c = unpack.block(c, raw); if (c.length < raw) throw new EOFException(name);
            int skip = done == 0 ? (int) (w[0] % size) : 0, n = Math.min(raw - skip, out.length - done); if (n <= 0) throw new EOFException(name); System.arraycopy(c, skip, out, done, n); done += n;
        }
        return out;
    }

    /**
     * A file of the archive beside the container (.pak, version 11, not encrypted), where files that are no packages stand: letters, for one. Its last 221 bytes say where the index is; that one says where
     * the directory of names is ({folder, {file, its entry}}) and holds the entries, packed into bit fields
     */
    byte[] loose(String path) throws IOException {
        String f = pak + ".pak"; long all = from.read(f, 0, null); if (all < 221) throw new IOException(f + ": " + all); ByteBuffer e = piece(f, all - 221, 221); if (e.getInt(17) != 0x5A6F12E1 || e.getInt(21) != 11 || e.get(16) != 0) throw new IOException("an archive of another kind");
        ByteBuffer b = piece(f, e.getLong(25), e.getLong(33)); text(b); b.getInt(); b.getLong(); if (b.getInt() != 0) b.position(b.position() + 36); if (b.getInt() == 0) throw new IOException("an archive without names"); long names = b.getLong(), nl = b.getLong(); b.position(b.position() + 20); b.getInt(); int entries = b.position(), it = -1;
        ByteBuffer d = piece(f, names, nl); for (int i = d.getInt(); i > 0 && it < 0; i--) { String dir = text(d); for (int k = d.getInt(); k > 0; k--) { String w = dir + text(d); int o = d.getInt(); if (w.endsWith(path)) { it = o; break; } } } if (it < 0) throw new IOException("no " + path);
        b.position(entries + it); int v = b.getInt(), blk = (v & 63) << 11; if ((v & 63) == 63) blk = b.getInt(); int nb = v >>> 6 & 0xffff, how = v >>> 23 & 63; if ((v >>> 22 & 1) != 0) throw new IOException(path + " is encrypted");
        long off = v < 0 ? b.getInt() & 0xffffffffL : b.getLong(), raw = (v >>> 30 & 1) != 0 ? b.getInt() & 0xffffffffL : b.getLong(), in = how == 0 ? raw : (v >>> 29 & 1) != 0 ? b.getInt() & 0xffffffffL : b.getLong(); if (raw < 1 || raw > 1 << 25 || in > 1 << 25) throw new IOException(path + ": " + raw);
        if (how == 0) return piece(f, off + 53, raw).array(); byte[] out = new byte[(int) raw]; long at = off + 57 + 16L * nb; int done = 0;
        for (int i = 0; i < nb; i++) { int n = nb == 1 ? (int) in : b.getInt(), want = nb == 1 ? (int) raw : (int) Math.min(raw - done, blk); byte[] c = unpack.block(piece(f, at, n).array(), want); if (c.length < want) throw new EOFException(path); System.arraycopy(c, 0, out, done, want); done += want; at += n; } if (done != raw) throw new EOFException(path); return out;
    }
    private ByteBuffer piece(String f, long off, long n) throws IOException { if (n < 1 || n > 1 << 26) throw new IOException(f + ": " + n); byte[] c = new byte[(int) n]; long k = from.read(f, off, c); if (k != n) throw new EOFException(f + ": " + k); return ByteBuffer.wrap(c).order(ByteOrder.LITTLE_ENDIAN); }

    /** A picture: {width, height}, and its pixels as ARGB */
    static final class Pic { final int w, h; final int[] px; Pic(int w, int h, int[] px) { this.w = w; this.h = h; this.px = px; } }
    /** The texture in a package, whose one level lies whole in it: its bytes end 24 before the package's end, where its measures are said again. Block-linear, 16 pieces high */
    static Pic picture(byte[] d) throws IOException {
        int e = d.length - 24, f = -1, p = 0; if (e < 64) throw new IOException("no picture"); ByteBuffer b = ByteBuffer.wrap(d).order(ByteOrder.LITTLE_ENDIAN); if (b.getInt(d.length - 4) == 0x9E2A83C1) e -= 4;   // (the Mysterious Book's packages close with the engine's tag)
        int W = b.getInt(e), H = b.getInt(e + 4); if (W < 1 || H < 1 || W > 4096 || H > 4096 || b.getInt(e + 8) != 1) throw new IOException("a picture of " + W + " x " + H);
        String[] kind = {"PF_B8G8R8A8", "PF_BC7", "PF_DXT1", "PF_DXT5", "PF_G8", "PF_BC4"}; int[] of = {4, 16, 8, 16, 1, 8};
        // the measures and the format's name stand together
        find: for (int i = 64; i < Math.min(d.length - 64, 4096); i++) if (b.getInt(i) == W && b.getInt(i + 4) == H) for (int k = 0; k < kind.length; k++) { int l = kind[k].length(); if (b.getInt(i + 12) == l + 1 && new String(d, i + 16, l, StandardCharsets.ISO_8859_1).equals(kind[k])) { f = k; p = i + 17 + l; break find; } }
        if (f < 0) throw new IOException("a picture of another format");
        boolean plain = f == 0 || f == 4; int px = plain ? 1 : 4, n = of[f], across = (W + px - 1) / px * n, down = (H + px - 1) / px, gobs = (across + 63) / 64, rows = down + down / 2, tall = rows >= 128 ? 16 : rows >= 64 ? 8 : rows >= 32 ? 4 : rows >= 16 ? 2 : 1;   // (the console's own rule)
        long bytes = (long) gobs * tall * 512 * ((down + tall * 8 - 1) / (tall * 8)), at = e - bytes; if (at < p) throw new IOException("a picture in pieces: " + W + " x " + H + " " + kind[f]);
        int[] out = new int[W * H], c = new int[16]; byte[] q = new byte[16];
        for (int by = 0; by < down; by++) for (int bx = 0; bx * n < across; bx++) {
            int x = bx * n, row = by / 8, o = (int) at + (row / tall * gobs * tall + row % tall + x / 64 * tall) * 512 + (x & 15 | (by & 1) << 4 | (by >> 1 & 1) << 5 | (x >> 4 & 1) << 6 | (by >> 2 & 1) << 7 | (x >> 5 & 1) << 8);
            if (f == 0) { out[by * W + bx] = b.getInt(o); continue; } if (f == 4) { out[by * W + bx] = 0xFF000000 | (d[o] & 255) * 0x10101; continue; }
            System.arraycopy(d, o, q, 0, n); if (f == 1) PokopiaArt.bc7(q, c); else if (f == 2) PokopiaArt.bc1(q, 0, c, false); else if (f == 3) { PokopiaArt.bc1(q, 8, c, true); PokopiaArt.alpha(q, c); } else { PokopiaArt.alpha(q, c); for (int i = 0; i < 16; i++) c[i] = 0xFF000000 | (c[i] >>> 24) * 0x10101; }
            for (int k = 0; k < 16; k++) { int u = bx * 4 + (k & 3), y = by * 4 + (k >> 2); if (u < W && y < H) out[y * W + u] = c[k]; }
        }
        return new Pic(W, H, out);
    }
    /** The letters in a package: a TrueType or OpenType file whole in it, found by its table of tables */
    static byte[] letters(byte[] d) throws IOException {
        ByteBuffer b = ByteBuffer.wrap(d); // (big-endian, as such files are)
        for (int i = 0; i + 12 < d.length; i++) {
            int m = b.getInt(i), n = b.getShort(i + 4) & 0xffff; if (m != 0x00010000 && m != 0x4F54544F || n < 6 || n > 40 || i + 12 + 16 * n > d.length) continue; long end = 0; boolean ok = true, head = false;
            for (int k = 0; k < n && ok; k++) { int r = i + 12 + 16 * k; long o = b.getInt(r + 8) & 0xffffffffL, l = b.getInt(r + 12) & 0xffffffffL; for (int j = 0; j < 4; j++) ok &= d[r + j] >= 32 && d[r + j] < 127; ok &= i + o + l <= d.length && o >= 12 + 16 * n; end = Math.max(end, o + l); head |= b.getInt(r) == 0x68656164; }
            if (ok && head) return java.util.Arrays.copyOfRange(d, i, (int) Math.min(d.length, i + (end + 3 & ~3)));
        }
        throw new IOException("no letters");
    }
}
