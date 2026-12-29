package dev.nxnative.android;

import java.io.BufferedReader;
import java.io.File;
import java.io.IOException;
import java.io.Reader;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/**
 * Donkey Kong Bananza's save as the companion reads it (BananzaCompanionView), and what there is to find (assets/companion/bananza.tsv). Read only: the save is the player's.
 * The format and the flags' names come from Savetone (trulyomega, MIT): a header, then {key, value} pairs of eight bytes in one table for each type, a pair {0, type} before each
 * table but the first; the value is the thing itself or where it starts in the file. No Android classes: BananzaSaveJvmTest runs it on the JVM.
 */
final class BananzaSave {
    // ---------- What there is to find ----------
    /** chip: its bit of the chip exchange, in place of a flag. kind, room, style: how it is got (BananzaHint); at: its place in its stage; late: it opens after the story; stage, door: the room it is in and that room's door in the layer */
    static final class Gem { int layer, floor, flag, hint, chip = -1; String name, kind = "", room = "", style = "", stage = ""; int[] at, door; boolean late; }
    static final class Flag { int layer, kind, flag; String name = ""; int[] at; }
    static final class Layer { String id, name; int floors = 1; final List<Integer> gems = new ArrayList<>(); }
    static final class World {
        final List<Layer> layers = new ArrayList<>(); final List<Gem> gems = new ArrayList<>(); final List<Flag> fossils = new ArrayList<>(), checkpoints = new ArrayList<>(), getaways = new ArrayList<>();
        final List<String> discs = new ArrayList<>();
        /** A layer by its name in the game's files or on its screen; -1: none of them */
        int layer(String s) {
            if (s == null || s.isEmpty()) return -1;
            for (int i = 0; i < layers.size(); i++) if (s.equalsIgnoreCase(layers.get(i).id) || s.equalsIgnoreCase(layers.get(i).name)) return i;
            int best = -1;   // "World/LakeHomeStage": the layer's id among other words
            for (int i = 0; i < layers.size(); i++) { String id = layers.get(i).id; if (s.contains(id) && (best < 0 || id.length() > layers.get(best).id.length())) best = i; }
            return best;
        }
    }
    private static int[] place(String s) { if (s.equals("-")) return null; String[] c = s.split(","); return new int[] {Integer.parseInt(c[0]), Integer.parseInt(c[1]), Integer.parseInt(c[2])}; }
    private static int hex(String s) { return (int) Long.parseLong(s, 16); }
    static World world(Reader r) throws IOException {
        World w = new World(); BufferedReader b = new BufferedReader(r);
        for (String l; (l = b.readLine()) != null; ) {
            if (l.isEmpty() || l.charAt(0) == '#') continue;
            String[] c = l.split("\t");
            switch (c[0]) {
                case "L": { Layer y = new Layer(); y.id = c[1]; y.name = c[2]; w.layers.add(y); break; }
                case "B": {
                    Gem g = new Gem(); g.layer = Integer.parseInt(c[1]); g.floor = Integer.parseInt(c[2]); g.name = c[5];
                    if (c[3].charAt(0) == 'x') g.chip = Integer.parseInt(c[3].substring(1)); else g.flag = hex(c[3]);
                    if (!c[4].equals("-")) g.hint = hex(c[4]);
                    if (c.length > 6) { String[] k = c[6].split(":"); g.kind = k[k.length > 1 ? 1 : 0]; if (k.length > 1) g.room = k[0]; if (g.kind.endsWith("+late")) { g.late = true; g.kind = g.kind.substring(0, g.kind.length() - 5); } if (k.length > 2) g.style = k[2].replace("Muscle", ""); }
                    if (c.length > 7) g.at = place(c[7]); if (c.length > 9) { g.stage = c[8]; g.door = place(c[9]); }
                    Layer y = w.layers.get(g.layer); y.gems.add(w.gems.size()); y.floors = Math.max(y.floors, g.floor); w.gems.add(g); break;
                }
                case "F": { Flag f = new Flag(); f.layer = Integer.parseInt(c[1]); f.kind = Integer.parseInt(c[2]); f.flag = hex(c[3]); w.fossils.add(f); break; }
                case "C": case "G": { Flag f = new Flag(); f.layer = Integer.parseInt(c[1]); f.flag = hex(c[2]); f.name = c[3]; if (c.length > 4) f.at = place(c[4]); (c[0].equals("C") ? w.checkpoints : w.getaways).add(f); break; }
                case "M": w.discs.add(c[1]); break;
                default: break;
            }
        }
        return w;
    }

    // ---------- The file ----------
    private static final int MAGIC = 0x01020304, HEAD = 0x28, BOOL = 0, BITS = 1, INT = 2, STR32 = 0x0f, STR64 = 0x10, STRS64 = 0x11, U64 = 0x16;
    static final int CHIP_BANANAS = 0x038946eb, COUNT = 0x2e354140, CHIPS = 0x5f7fd5b5, GOLD = 0xabdbf00c, SKILL = 0x7e888640, BALLOONS = 0x2d1eb1d2, APPLE = 0xb065d5d2, MELON = 0xe95964e2,
            FORMS = 0x59384c45, DISCS = 0x5bb31fd9, HERE = 0x4cf0172e, PLACE = 0x3c66ecf0, SLOT = 0x4f2326c1;
    private final ByteBuffer b; private final Map<Long, Integer> at = new HashMap<>();
    private static long key(int type, int hash) { return (long) type << 32 | hash & 0xffffffffL; }

    /** A file of the game's save, null when it is not one (or cut short: the game writes it anew at the next autosave) */
    static BananzaSave read(byte[] d) {
        try { return new BananzaSave(d); } catch (RuntimeException e) { return null; }
    }
    private BananzaSave(byte[] d) {
        b = ByteBuffer.wrap(d).order(ByteOrder.LITTLE_ENDIAN);
        int end = b.getInt(8), type = 0;
        if (b.getInt(0) != MAGIC || end < HEAD || end > d.length || (end - HEAD) % 8 != 0) throw new IllegalArgumentException("not a save");
        for (int o = HEAD; o < end; o += 8) {
            int h = b.getInt(o), v = b.getInt(o + 4);
            if (h != 0) { at.put(key(type, h), v); continue; }
            if (v <= type || v > 0xff) throw new IllegalArgumentException("tables out of order");
            type = v;
        }
    }
    boolean has(int type, int hash) { return at.containsKey(key(type, hash)); }
    boolean on(int hash) { Integer v = at.get(key(BOOL, hash)); return v != null && v != 0; }
    /** -1: not in the file */
    int number(int hash) { Integer v = at.get(key(INT, hash)); return v == null ? -1 : v; }
    long big(int hash) { Integer o = at.get(key(U64, hash)); return o == null || o < 0 || o + 8 > b.limit() ? -1 : b.getLong(o); }
    boolean bit(int hash, int i) { Integer o = at.get(key(BITS, hash)); if (o == null || i < 0 || o < 0 || o + 8 + 4 * (i >> 5) > b.limit() || i >= b.getInt(o)) return false; return (b.getInt(o + 4 + 4 * (i >> 5)) >>> (i & 31) & 1) != 0; }
    /** The i-th text of a list; "" when there is none */
    String text(int hash, int i) {
        Integer o = at.get(key(STR32, hash)); int size = 32; if (o == null) { o = at.get(key(STRS64, hash)); size = 64; }
        if (o == null) { o = at.get(key(STR64, hash)); return o == null ? "" : cut(o, 64); }
        return o < 0 || o + 4 > b.limit() || i < 0 || i >= b.getInt(o) ? "" : cut(o + 4 + size * i, size);
    }
    private String cut(int o, int size) {
        if (o < 0 || o + size > b.limit()) return "";
        int n = 0; while (n < size && b.get(o + n) != 0) n++;
        return new String(b.array(), o, n, StandardCharsets.UTF_8);
    }
    /** Whether this is a file's progress, and not the file select's */
    boolean progress() { return has(INT, COUNT) && at.size() > 1000; }
    boolean select() { return at.containsKey(key(STR32, HERE)) || at.containsKey(key(STRS64, HERE)); }
    boolean got(Gem g) { return g.chip >= 0 ? bit(CHIP_BANANAS, g.chip) : on(g.flag); }

    // ---------- The folder ----------
    /** The file being played, and the file select's: the last written progress, and the layer it is on by the file select (-1: it does not say) */
    static final class Found { BananzaSave now; int layer = -1; String file = "", says = ""; long time; }
    static Found find(File dir, World w) {
        List<File> all = new ArrayList<>(); walk(dir, all, 0);
        Found f = new Found(); BananzaSave select = null; File best = null; long when = Long.MIN_VALUE;
        for (File x : all) {
            byte[] d; long t = x.lastModified();
            try { if (x.length() < HEAD || x.length() > 8 << 20) continue; d = Files.readAllBytes(x.toPath()); } catch (IOException e) { continue; }
            BananzaSave s = read(d); if (s == null) continue;
            if (s.select()) select = s;
            else if (s.progress() && t > when) { when = t; best = x; f.now = s; }
        }
        if (best == null) return f;
        f.time = when; f.file = dir.toPath().relativize(best.toPath()).toString();
        if (select != null) {
            int n = slot(f.file); if (n < 0) n = Math.max(0, select.number(SLOT));
            f.says = "slot " + n + " '" + select.text(HERE, n) + "' '" + select.text(PLACE, n) + "'";
            f.layer = w.layer(select.text(HERE, n)); if (f.layer < 0) f.layer = w.layer(select.text(PLACE, n));
        }
        return f;
    }
    /** The last number in the folders of a file's path: which of the game's files it is; -1: none */
    static int slot(String path) {
        int e = path.lastIndexOf('/'); while (e > 0 && !Character.isDigit(path.charAt(e - 1))) e--;
        if (e <= 0) return -1;
        int s = e; while (s > 0 && Character.isDigit(path.charAt(s - 1))) s--;
        try { return Integer.parseInt(path.substring(s, e)); } catch (NumberFormatException x) { return -1; }
    }
    private static void walk(File d, List<File> out, int deep) {
        File[] l = d.listFiles(); if (l == null || deep > 4) return;
        for (File x : l) if (x.isDirectory()) walk(x, out, deep + 1); else if (x.getName().endsWith(".sav") && out.size() < 64) out.add(x);
    }
    /** A stamp of the folder that changes with every autosave, without reading the files */
    static long stamp(File dir) { List<File> l = new ArrayList<>(); walk(dir, l, 0); long h = l.size(); for (File x : l) h = h * 31 + x.lastModified() * 7 + x.length(); return h; }
}
