// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Rect;
import android.graphics.Typeface;
import android.util.LruCache;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.RandomAccessFile;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;

/**
 * What makes ELDEN RING's companion look like the game: its own letters (eu_std, eu_map), its UI sprites and Great Runes (01_common.tpf + 01_common.sblytbnd),
 * its hand-painted world map tiles (MENU_MapTile_M00/M01/M10_L2), and its item names and lore (item.msgbnd, item_dlc02.msgbnd), all read from the player's own copy
 * on the device. Nothing from the game is shipped in the app.
 */
final class EldenArt {
    static volatile EldenArt ready; private static final int CACHE = 1;
    static final String[] FACES = {"eu_std", "eu_map"};
    Typeface plain, map;
    File artDir, mapCacheDir;

    private final Map<String, EldenFiles.TpfTex> textures = new HashMap<>();
    private final Map<String, EldenFiles.Sprite> sprites = new HashMap<>();
    private final LruCache<String, Bitmap> spriteCache = new LruCache<>(220);
    private volatile Compendium compendium;

    static final class LoreItem {
        final int id; final String name, caption;
        LoreItem(int id, String name, String caption) { this.id = id; this.name = name; this.caption = caption; }
    }
    static final class Compendium {
        final List<LoreItem> goods, weapons, talismans, ashes, armour; private final Map<Character, Map<Integer, LoreItem>> by = new HashMap<>(); Map<Integer, String> places = new HashMap<>(), people = new HashMap<>();
        Map<Integer, LoreItem> all(char kind) { return by.getOrDefault(kind, new HashMap<>()); }
        Compendium(List<LoreItem> goods, List<LoreItem> weapons, List<LoreItem> talismans, List<LoreItem> ashes, List<LoreItem> armour) {
            this.goods = goods; this.weapons = weapons; this.talismans = talismans; this.ashes = ashes; this.armour = armour;
        }
        private Compendium with(char k, Map<Integer, String> names, Map<Integer, String> says) {
            Map<Integer, LoreItem> m = new HashMap<>(); for (Map.Entry<Integer, String> e : names.entrySet()) if (e.getValue() != null && !e.getValue().trim().isEmpty()) m.put(e.getKey(), new LoreItem(e.getKey(), e.getValue().trim(), says.getOrDefault(e.getKey(), "").trim()));
            by.put(k, m); return this;
        }
        LoreItem get(char kind, int id) {
            Map<Integer, LoreItem> m = by.get(kind); if (m == null) return null; LoreItem i = m.get(id);
            if (i == null && kind == 'w') { i = m.get(id / 100 * 100); if (i == null) i = m.get(id / 10000 * 10000); }
            return i;
        }
    }

    private static byte[] file(String path) throws IOException {
        byte[] one = new byte[1 << 20]; java.io.ByteArrayOutputStream o = new java.io.ByteArrayOutputStream(); long n;
        while ((n = Native.gameFile(path, o.size(), one)) > 0) { o.write(one, 0, (int) n); if (n < one.length) break; }
        if (n < 0 && o.size() == 0) throw new IOException(path + " (" + n + ")"); return o.toByteArray();
    }
    private static byte[] part(String path, long at, int size) throws IOException {
        byte[] b = new byte[size]; if (Native.gameFile(path, at, b) != size) throw new IOException(path + " at " + at); return b;
    }
    private static byte[] readAll(File f) throws IOException {
        byte[] b = new byte[(int) f.length()]; try (FileInputStream in = new FileInputStream(f)) { int o = 0, n; while (o < b.length && (n = in.read(b, o, b.length - o)) > 0) o += n; } return b;
    }

    /** From the cache or out of the game's files. Not on the main thread; null when there is nothing */
    static synchronized EldenArt load(Context c, String titleId) {
        if (ready != null) return ready;
        EldenArt a = new EldenArt();
        File d = LookCache.dir(c.getCacheDir(), "eld-" + CACHE), ext = c.getExternalFilesDir(null);
        a.mapCacheDir = LookCache.dir(c.getCacheDir(), "eld-map-" + CACHE);
        String why = "";
        try {
            boolean all = true; for (String k : FACES) all &= new File(d, k + ".ttf").isFile();
            if (!all) { await("font/eu_std/font.gfx"); for (String k : FACES) LookCache.write(new File(d, k + ".ttf"), EldenFiles.letters(file("font/" + k + "/font.gfx"))); }
        } catch (IOException | RuntimeException | LinkageError | InterruptedException e) { why = "; " + e.getMessage(); }
        a.plain = font(d, FACES[0]); a.map = font(d, FACES[1]);
        Native.note("[nxlaunch] companion: ELDEN RING's letters " + (a.plain != null) + " " + (a.map != null) + why);

        File tempArt = new File(ext, "temp/" + titleId + "/art");
        File cacheArt = LookCache.dir(c.getCacheDir(), "eld-art-" + CACHE);
        if (new File(tempArt, "01_common.tpf").isFile()) {
            a.artDir = tempArt;
        } else if (new File(cacheArt, "01_common.tpf").isFile()) {
            a.artDir = cacheArt;
        } else {
            File dst = tempArt.isDirectory() ? tempArt : cacheArt;
            unpack(c, titleId, dst, ext);
            if (new File(dst, "01_common.tpf").isFile()) a.artDir = dst;
        }
        if (a.artDir != null) a.indexSprites();
        return (a.plain == null && a.artDir == null) ? null : (ready = a);
    }

    private void indexSprites() {
        try {
            File tpf = new File(artDir, "01_common.tpf"), sb = new File(artDir, "01_common.sblytbnd");
            if (!tpf.isFile() || !sb.isFile()) return;
            byte[] head = new byte[(int) Math.min(tpf.length(), 16384)];
            try (RandomAccessFile raf = new RandomAccessFile(tpf, "r")) { raf.readFully(head); }
            for (EldenFiles.TpfTex t : EldenFiles.tpf(head)) textures.put(t.name, t);
            byte[] bnd = readAll(sb);
            for (EldenFiles.Entry e : EldenFiles.entries(bnd)) {
                if (!e.name.endsWith(".layout")) continue;
                for (EldenFiles.Sprite sp : EldenFiles.atlas(EldenFiles.data(bnd, e))) sprites.put(sp.name, sp);
            }
            Native.note("[nxlaunch] companion: ELDEN RING indexed " + textures.size() + " sheets, " + sprites.size() + " sprites");
        } catch (IOException | RuntimeException e) {
            Native.note("[nxlaunch] companion: ELDEN RING sprite index: " + e.getMessage());
        }
    }

    /** The items' pictures: kept from an earlier run, else asked of the running game; null while it has not opened its tables. Not on the main thread */
    synchronized EldenItems items(Context c) {
        if (items != null) return items;
        File f = new File(LookCache.dir(c.getCacheDir(), "eld-items-1"), "items.tsv");
        try {
            if (!f.isFile()) { File t = new File(f.getPath() + ".new"); int n = Native.eldItems(t.getPath()); if (n < 5 || !t.renameTo(f)) { t.delete(); return null; } }
            EldenItems i = EldenItems.of(new String(readAll(f), java.nio.charset.StandardCharsets.UTF_8)); return i.size == 0 ? null : (items = i);
        } catch (IOException | LinkageError e) { return null; }
    }
    volatile EldenItems items; volatile EldenWorld world;
    /** Where everything is, out of the running game's tables: kept like the items' pictures */
    synchronized EldenWorld world(Context c) {
        if (world != null) return world; Compendium k = compendium; EldenItems i = items; if (k == null || i == null) return null;
        File f = new File(LookCache.dir(c.getCacheDir(), "eld-world-1"), "world.bin");
        try {
            if (!f.isFile()) { File t = new File(f.getPath() + ".new"); int n = Native.eldWorld(t.getPath()); if (n < 9 || !t.renameTo(f)) { t.delete(); return null; } }
            EldenWorld w = EldenWorld.of(readAll(f), k.places, foes(c)); Native.note("[nxlaunch] companion: ELDEN RING's world: " + w.says()); return world = w;
        } catch (IOException | RuntimeException | LinkageError e) { Native.note("[nxlaunch] companion: ELDEN RING's world: " + e); return null; }
    }
    private static String foes(Context c) throws IOException { return asset(c, "companion/elden_foes.tsv"); }
    static String asset(Context c, String name) throws IOException { try (java.io.InputStream in = c.getAssets().open(name)) { java.io.ByteArrayOutputStream o = new java.io.ByteArrayOutputStream(); byte[] b = new byte[8192]; int n; while ((n = in.read(b)) > 0) o.write(b, 0, n); return o.toString("UTF-8"); } }
    boolean hasAssets() { return artDir != null && !textures.isEmpty(); }
    boolean hasSprite(String name) { return sprites.containsKey(name); }

    /** Decode a single sprite rectangle directly from 01_common.tpf via random access */
    Bitmap sprite(String name) {
        if (name == null || artDir == null) return null;
        Bitmap cached = spriteCache.get(name);
        if (cached != null) return cached;
        EldenFiles.Sprite sp = sprites.get(name); if (sp == null) return null;
        EldenFiles.TpfTex tx = textures.get(sp.sheet); if (tx == null) return null;
        File tpf = new File(artDir, "01_common.tpf");
        try (RandomAccessFile raf = new RandomAccessFile(tpf, "r")) {
            Bitmap bm = decodeRegion(raf, tx, sp.x, sp.y, sp.w, sp.h);
            if (bm != null) spriteCache.put(name, bm);
            return bm;
        } catch (IOException | RuntimeException e) {
            return null;
        }
    }

    /**
     * The world map as the game paints it for a player who holds these map fragments (bits of `found`: EldenLands.fragments): each of the 9 x 9 tiles comes in every mix of the lands on it
     * found and not found, named by their bits. The last one made is kept as a picture; one bitmap in memory. realm: M00 the Lands Between, M01 below them, M10 the Land of Shadow
     */
    synchronized Bitmap map(String realm, int found) {
        String key = realm + "-" + Integer.toHexString(found);
        if (key.equals(mapKey) && mapNow != null) return mapNow;
        if (artDir == null || mapCacheDir == null) return null;
        File png = new File(mapCacheDir, key + ".png"); Bitmap bm = null;
        if (png.isFile() && png.length() > 1024) {
            android.graphics.BitmapFactory.Options o = new android.graphics.BitmapFactory.Options(); o.inPreferredConfig = Bitmap.Config.RGB_565;
            bm = android.graphics.BitmapFactory.decodeFile(png.getAbsolutePath(), o);
        }
        if (bm == null) bm = paint(realm, found, png);
        if (bm != null) { mapKey = key; mapNow = bm; }
        return bm;
    }
    private String mapKey = ""; private Bitmap mapNow; private Map<String, List<Integer>> variants;
    private Bitmap paint(String realm, int found, File png) {
        if (variants == null) {
            variants = new HashMap<>(); String[] names = artDir.list(); if (names == null) return null;
            for (String n : names) if (n.startsWith("MENU_MapTile_") && n.endsWith(".tpf") && n.contains("_L2_")) variants.computeIfAbsent(n.substring(13, 25), k -> new ArrayList<>()).add((int) Long.parseLong(n.substring(n.length() - 12, n.length() - 4), 16));
        }
        int grid = 9, cell = 256, done = 0; Bitmap out = Bitmap.createBitmap(grid * cell, grid * cell, Bitmap.Config.RGB_565); Canvas cv = new Canvas(out); cv.drawColor(0xFF2A241C);
        for (int tx = 0; tx < grid; tx++) for (int ty = 0; ty < grid; ty++) {
            String at = String.format(Locale.US, "%s_L2_%02d_%02d", realm, tx, ty); int best = 0;
            List<Integer> have = variants.get(at); if (have != null) for (int v : have) if ((v & ~found) == 0 && Integer.bitCount(v) > Integer.bitCount(best)) best = v;
            File f = new File(artDir, String.format(Locale.US, "MENU_MapTile_%s_%08x.tpf", at, best)); if (!f.isFile()) continue;
            try (RandomAccessFile raf = new RandomAccessFile(f, "r")) {
                byte[] h = new byte[(int) Math.min(f.length(), 512)]; raf.readFully(h); List<EldenFiles.TpfTex> l = EldenFiles.tpf(h); if (l.isEmpty()) continue;
                Bitmap t = decodeRegion(raf, l.get(0), 0, 0, l.get(0).w, l.get(0).h); if (t == null) continue;
                cv.drawBitmap(t, null, new Rect(tx * cell, (grid - 1 - ty) * cell, (tx + 1) * cell, (grid - ty) * cell), null); t.recycle(); done++;
            } catch (IOException | RuntimeException ignored) {}
        }
        if (done == 0) { out.recycle(); return null; }
        File[] old = mapCacheDir.listFiles((d, n) -> n.startsWith(realm + "-")); if (old != null) for (File o : old) o.delete();   // (the painting before this fragment)
        try (FileOutputStream fos = new FileOutputStream(png)) { out.compress(Bitmap.CompressFormat.PNG, 92, fos); } catch (IOException ignored) {}
        Native.note("[nxlaunch] companion: ELDEN RING's map " + realm + " painted (" + done + " tiles, fragments " + Integer.toHexString(found) + ")"); return out;
    }

    Compendium compendiumNow() { return compendium; }   // (null until it has been read: the pages ask on the main thread)
    /** Official item names and lore descriptions from item.msgbnd + item_dlc02.msgbnd */
    Compendium compendium() {
        if (compendium != null) return compendium;
        if (artDir == null) return null;
        synchronized (this) {
            if (compendium != null) return compendium;
            Map<Integer, String> gN = new LinkedHashMap<>(), gC = new HashMap<>();
            Map<Integer, String> wN = new LinkedHashMap<>(), wC = new HashMap<>();
            Map<Integer, String> aN = new LinkedHashMap<>(), aC = new HashMap<>();
            Map<Integer, String> mN = new LinkedHashMap<>(), mC = new HashMap<>();
            Map<Integer, String> pN = new LinkedHashMap<>(), pC = new HashMap<>(); Map<Integer, String> where = new HashMap<>(), who = new HashMap<>();
            for (String fn : new String[] {"item.msgbnd", "item_dlc02.msgbnd"}) {
                File f = new File(artDir, fn); if (!f.isFile()) continue;
                try {
                    byte[] bnd = readAll(f);
                    for (EldenFiles.Entry e : EldenFiles.entries(bnd)) {
                        String nm = e.name.substring(e.name.lastIndexOf('/') + 1);
                        if (nm.equals("GoodsName.fmg") || nm.equals("GoodsName_dlc01.fmg") || nm.equals("GoodsName_dlc02.fmg")) gN.putAll(EldenFiles.texts(EldenFiles.data(bnd, e)));
                        else if (nm.equals("GoodsCaption.fmg") || nm.equals("GoodsCaption_dlc01.fmg") || nm.equals("GoodsCaption_dlc02.fmg")) gC.putAll(EldenFiles.texts(EldenFiles.data(bnd, e)));
                        else if (nm.equals("WeaponName.fmg") || nm.equals("WeaponName_dlc01.fmg") || nm.equals("WeaponName_dlc02.fmg")) wN.putAll(EldenFiles.texts(EldenFiles.data(bnd, e)));
                        else if (nm.equals("WeaponCaption.fmg") || nm.equals("WeaponCaption_dlc01.fmg") || nm.equals("WeaponCaption_dlc02.fmg")) wC.putAll(EldenFiles.texts(EldenFiles.data(bnd, e)));
                        else if (nm.equals("AccessoryName.fmg") || nm.equals("AccessoryName_dlc01.fmg") || nm.equals("AccessoryName_dlc02.fmg")) aN.putAll(EldenFiles.texts(EldenFiles.data(bnd, e)));
                        else if (nm.equals("AccessoryCaption.fmg") || nm.equals("AccessoryCaption_dlc01.fmg") || nm.equals("AccessoryCaption_dlc02.fmg")) aC.putAll(EldenFiles.texts(EldenFiles.data(bnd, e)));
                        else if (nm.equals("ProtectorName.fmg") || nm.equals("ProtectorName_dlc01.fmg") || nm.equals("ProtectorName_dlc02.fmg")) pN.putAll(EldenFiles.texts(EldenFiles.data(bnd, e)));
                        else if (nm.equals("ProtectorCaption.fmg") || nm.equals("ProtectorCaption_dlc01.fmg") || nm.equals("ProtectorCaption_dlc02.fmg")) pC.putAll(EldenFiles.texts(EldenFiles.data(bnd, e)));
                        else if (nm.startsWith("PlaceName")) where.putAll(EldenFiles.texts(EldenFiles.data(bnd, e)));
                        else if (nm.startsWith("NpcName")) who.putAll(EldenFiles.texts(EldenFiles.data(bnd, e)));
                        else if (nm.equals("GemName.fmg") || nm.equals("GemName_dlc01.fmg") || nm.equals("GemName_dlc02.fmg")) mN.putAll(EldenFiles.texts(EldenFiles.data(bnd, e)));
                        else if (nm.equals("GemCaption.fmg") || nm.equals("GemCaption_dlc01.fmg") || nm.equals("GemCaption_dlc02.fmg")) mC.putAll(EldenFiles.texts(EldenFiles.data(bnd, e)));
                    }
                } catch (IOException | RuntimeException ignored) {}
            }
            compendium = new Compendium(buildList(gN, gC), buildList(wN, wC), buildList(aN, aC), buildList(mN, mC), buildList(pN, pC)).with('g', gN, gC).with('w', wN, wC).with('t', aN, aC).with('a', mN, mC).with('p', pN, pC);
            compendium.places = where; compendium.people = who; return compendium;
        }
    }
    private static List<LoreItem> buildList(Map<Integer, String> names, Map<Integer, String> caps) {
        Map<String, LoreItem> uniq = new LinkedHashMap<>();
        for (Map.Entry<Integer, String> e : names.entrySet()) {
            String n = e.getValue() == null ? "" : e.getValue().trim();
            if (n.isEmpty() || n.startsWith("[") || n.contains("ERROR") || n.equals("%null%")) continue;
            String cap = caps.get(e.getKey()); if (cap == null) cap = "";
            if (!uniq.containsKey(n) || (uniq.get(n).caption.isEmpty() && !cap.isEmpty())) uniq.put(n, new LoreItem(e.getKey(), n, cap.trim()));
        }
        List<LoreItem> out = new ArrayList<>(uniq.values());
        Collections.sort(out, (a, b) -> a.name.compareToIgnoreCase(b.name));
        return out;
    }

    /** Decode a rectangular region (x0, y0, rw, rh) of a Tegra block-linear BC1/BC3/BC7 TPF texture */
    private static Bitmap decodeRegion(RandomAccessFile raf, EldenFiles.TpfTex t, int x0, int y0, int rw, int rh) throws IOException {
        int bpp = (t.dxgi == 71 || t.dxgi == 72) ? 8 : (t.dxgi == 77 || t.dxgi == 78 || t.dxgi == 98 || t.dxgi == 99) ? 16 : 0;
        if (bpp == 0 || t.w <= 0 || t.h <= 0 || rw <= 0 || rh <= 0) return null;
        int x1 = Math.min(t.w, x0 + rw), y1 = Math.min(t.h, y0 + rh);
        int w = x1 - x0, h = y1 - y0; if (w <= 0 || h <= 0) return null;
        int bw = Math.max(1, (t.w + 3) / 4), bh = Math.max(1, (t.h + 3) / 4);
        int across = bw * bpp, gobs = (across + 63) / 64;
        int tall = t.bh > 0 && t.bh <= 5 ? (1 << t.bh) : 1;
        while (tall > 1 && (tall >> 1) * 8 >= bh) tall >>= 1;

        int bx0 = x0 / 4, bx1 = (x1 + 3) / 4, by0 = y0 / 4, by1 = (y1 + 3) / 4;
        int[] out = new int[w * h], blk = new int[16];
        byte[] q = new byte[16];
        // Cache GOBs touched by this region so we do minimal syscalls
        Map<Integer, byte[]> gobCache = new HashMap<>();
        for (int by = by0; by < by1; by++) {
            int row = by / 8, rowHi = row / tall, rowLo = row % tall;
            int gobYBits = ((by & 1) << 4) | ((by >> 1 & 1) << 5) | ((by >> 2 & 1) << 7);
            for (int bx = bx0; bx < bx1; bx++) {
                int xByte = bx * bpp;
                int gobX = xByte / 64;
                int gobIdx = rowHi * gobs * tall + gobX * tall + rowLo;
                byte[] gob = gobCache.get(gobIdx);
                if (gob == null) {
                    gob = new byte[512];
                    long pos = t.off + (long) gobIdx * 512L;
                    if (pos >= 0 && pos < t.off + t.size) {
                        raf.seek(pos);
                        int rd = (int) Math.min(512, t.off + t.size - pos);
                        raf.readFully(gob, 0, rd);
                    }
                    gobCache.put(gobIdx, gob);
                }
                int xInGob = xByte & 63;
                int inOff = (xInGob & 15) | gobYBits | ((xInGob >> 4 & 1) << 6) | ((xInGob >> 5 & 1) << 8);
                System.arraycopy(gob, inOff, q, 0, bpp);
                if (t.dxgi == 98 || t.dxgi == 99) PokopiaArt.bc7(q, blk);
                else if (t.dxgi == 77 || t.dxgi == 78) { PokopiaArt.bc1(q, 8, blk, true); PokopiaArt.alpha(q, blk); }
                else PokopiaArt.bc1(q, 0, blk, false);
                for (int k = 0; k < 16; k++) {
                    int px = bx * 4 + (k & 3) - x0, py = by * 4 + (k >> 2) - y0;
                    if (px >= 0 && py >= 0 && px < w && py < h) out[py * w + px] = blk[k];
                }
            }
        }
        return Bitmap.createBitmap(out, w, h, Bitmap.Config.ARGB_8888);
    }

    private static void await(String path) throws InterruptedException {
        byte[] one = new byte[1]; for (int i = 0; i < 240 && Native.gameFile(path, 0, one) != 1; i++) Thread.sleep(500);
    }
    private static Typeface font(File d, String k) {
        File f = new File(d, k + ".ttf"); try { return f.isFile() ? Typeface.createFromFile(f) : null; } catch (RuntimeException e) { f.delete(); return null; }
    }

    private static void unpack(Context c, String id, File to, File ext) {
        int n = 0; String why = ""; long t = System.nanoTime();
        try (OrbitalsArt.Decoder q = new OrbitalsArt.Decoder(c.getApplicationContext(), id, new File(ext, "packs/" + id), new File(to, "decoder.log"))) {
            String[] whole = {"msg/engus/item.msgbnd.dcx", "msg/engus/item_dlc02.msgbnd.dcx", "msg/engus/menu.msgbnd.dcx", "msg/engus/menu_dlc02.msgbnd.dcx",
                    "menu/71_maptile.mtmskbnd.dcx", "menu/low/01_common.sblytbnd.dcx", "menu/low/06_platform.tpf.dcx", "menu/low/01_common.tpf.dcx"};
            await(whole[0]);
            for (String p : whole) try { LookCache.write(new File(to, p.substring(p.lastIndexOf('/') + 1).replace(".dcx", "")), EldenFiles.open(file(p), q::block)); n++; } catch (IOException e) { why = "; " + p + ": " + e.getMessage(); if (q.n == 0) throw e; }
            for (EldenFiles.Entry e : EldenFiles.entries(file("menu/71_maptile.tpfbhd")))
                if (e.name.contains("_L2_") && e.name.endsWith("_00000000.tpf.dcx")) {
                    LookCache.write(new File(to, e.name.substring(e.name.lastIndexOf('/') + 1).replace(".dcx", "")), EldenFiles.open(part("menu/71_maptile.tpfbdt", e.at, e.size), q::block)); n++;
                }
        } catch (IOException | RuntimeException | LinkageError | InterruptedException e) { why = "; " + e.getMessage(); }
        Native.note("[nxlaunch] companion: " + n + " of ELDEN RING's files unpacked in " + (System.nanoTime() - t) / 1000000 + " ms" + why);
    }
}
