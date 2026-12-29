// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import android.graphics.Bitmap;
import android.graphics.Typeface;
import android.util.LruCache;
import java.io.File;
import java.io.IOException;
import java.io.RandomAccessFile;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.channels.FileChannel;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.Map;
import java.util.Set;

/**
 * What makes the companion of Fire Emblem: Fortune's Weave look like the game's own menus: its letters (traced into a font, GameFont), its signs, panels and portraits, all read out of the
 * player's own copy while the game runs and kept in this app's cache; none of it is in the app, which only knows what the game calls them.
 */
final class WeaveArt {
    /** Unpacks "<file>" or "<archive>#<file in it>" of the running game's to a file: its size, below 1 when there is none (Native.gameUnpack) */
    interface Unpack { long of(String path, String to); }
    static WeaveArt ready;   // what this process has already; the test puts its own here
    Typeface plain, strong, title; final Map<String, Bitmap> pic = new HashMap<>(); String lacks = ""; private File faces; private final LruCache<String, Bitmap> near = new LruCache<>(48);

    private static final String IN = ".arc.zst#timg/__Combined.bntx", T = "Layout/Textures/";
    /** The archive, how large at most, and the pictures wanted of it */
    private static final String[][] WANT = {
        {T + "Icon_System", "160", "IconFacility_Hotel", "IconFacility_Arena", "IconFacility_Temple", "IconFacility_Theater", "IconFacility_Thermae", "IconFacility_Perch", "IconRelianceUnit", "IconRelianceUnit01", "IconRelianceUnit02", "IconRelianceUnit03", "IconRelianceUnit04", "IconRelianceUnit05", "IconRelianceTalk", "IconStock_Honor", "IconStock_Gold", "IconStock_Turn", "IconMotivation", "IconCheck", "IconQuest_Main", "IconQuest_SideStory", "IconQuest_Sub", "IconQuest_Sub_Procurement", "IconSchedule_Birth", "IconSchedule_Event", "IconPageTab_Unit", "IconPageTab_Report", "IconPageTab_Present", "IconPageTab_Meat", "IconPageTab_Fish", "IconPageTab_Vegetable", "IconPageTab_Ore", "IconPageTab_Area", "IconFacility_QuestBoard", "IconFacility_ClassExaminer", "IconFacility_Firm", "IconFacility_Blacksmith", "IconFacility_Stable", "IconFacility_LegionShop", "IconPageTab_Hub", "IconQuest_Sub_Kindness", "IconQuest_Sub_Challenge", "IconQuest_Sub_Show", "IconIndividual_Action_Search", "IconIndividual_Action_Practice", "IconIndividual_Action_Training", "IconAbilities_EnemySilhouette", "IconAbilities_CallAnimal", "IconAbilities_MakeFarm", "IconAbilities_Blade", "IconAbilities_LegionDispatch", "IconAbilities_Recruit", "IconAbilities_Performance", "IconStock_Reinforce",
            "IconMastery_Sword", "IconMastery_Lance", "IconMastery_Axe", "IconMastery_Bow", "IconMastery_Fist", "IconMastery_Black", "IconMastery_White", "IconMastery_Special", "IconMastery_Foot", "IconMastery_Cavalry", "IconMastery_Heavy", "IconMastery_Fly", "IconMastery_Tactics", "IconFactor_Advantage_Vantage_Cavalry", "IconFactor_Advantage_Vantage_Fly", "IconFactor_Advantage_Vantage_Heavy", "IconFactor_Advantage_Vantage_Beast", "IconFactor_Advantage_Vantage_Hell", "IconFactor_Advantage_Vantage_Dragon", "IconFactor_Advantage_Efficacy_Cavalry", "IconFactor_Advantage_Efficacy_Fly", "IconFactor_Advantage_Efficacy_Heavy", "IconFactor_Advantage_Efficacy_Beast", "IconFactor_Advantage_Efficacy_Hell", "IconFactor_Advantage_Efficacy_Dragon", "IconFavor_02", "IconFavor_03", "IconGod_ApostolicCrown", "IconGod_EarthCrown", "IconGod_PlayCrown", "IconGod_ProphetCrown", "IconGod_RevolutionCrown", "IconGod_SageCrown", "IconGod_Sothis", "IconGod_SoulCrown", "IconGod_WinnerCrown"},
        {T + "Icon_Item", "64", "IconItem_贈答", "IconItem_贈答_レア1", "IconItem_贈答_レア2", "IconItem_肉", "IconItem_魚", "IconItem_野菜", "IconItem_鉱石", "IconItem_道具", "IconItem_金塊"},
        {"Layout/Common", "900", "Schedule_Clock_Bg", "Schedule_Clock_Hand", "Schedule_Clock_Time"},
        {"Layout/CommonMenu", "960", "GuideTopMenu_Bg", "SystemMenu_Bg"}};

    private static final String LOOK = "few-2";   // another number when WANT changes: what is kept under an older one goes away
    private static void drop(File d) { File[] l = d.listFiles(); if (l != null) for (File f : l) drop(f); d.delete(); }
    /** What an earlier start left in the cache; null when there is none */
    static WeaveArt kept(File cache) { File d = LookCache.dir(cache, LOOK); if (!new File(d, "done").isFile()) return null; WeaveArt a = new WeaveArt(); a.take(d); return a.pic.isEmpty() ? null : a; }
    private void take(File d) {
        faces = new File(d, "faces"); Map<String, Bitmap> m = LookCache.read(new File(d, "pieces")); if (m != null) pic.putAll(m); for (int i = 0; i < 3; i++) { File f = new File(d, "font" + i + ".ttf"); if (f.isFile()) try { Typeface t = Typeface.createFromFile(f); if (i == 0) plain = t; else if (i == 1) strong = t; else title = t; } catch (RuntimeException e) { f.delete(); } }
    }
    /** Some seconds the first time, on a thread of its own; letters: every one the companion may write. What cannot be read stays away, and the companion draws its own in its place */
    static WeaveArt load(File cache, Unpack game, String language, Set<Integer> letters, Iterable<String> people) {
        File d = LookCache.dir(cache, LOOK), tmp = new File(d, "tmp"); WeaveArt a = new WeaveArt(); String of = language.equals("ko") ? "_KRko" : language.startsWith("zh") ? language.contains("Hant") || language.contains("TW") ? "_TWzh" : "_CNzh" : ""; File lang = new File(d, "done"); String was = "";
        try { if (lang.isFile()) was = new String(Files.readAllBytes(lang.toPath()), StandardCharsets.UTF_8); } catch (IOException e) { /* made again */ }
        if (!was.equals(language)) {
            String[] f = {"Font/__System" + of, "Font/__Number", "Font/__FEFont_Large"}; for (int i = 0; i < 3; i++) try { if (game.of(f[i] + ".bffnt.zst", tmp.getPath()) <= 0) throw new IOException("not there"); LookCache.write(new File(d, "font" + i + ".ttf"), GameFont.bffnt(Files.readAllBytes(tmp.toPath()), letters, i == 2 ? 70 : 68)); } catch (IOException | RuntimeException e) { a.lacks += " " + f[i] + ": " + e.getMessage(); }
            if (!new File(d, "pieces").isFile()) { Map<String, Bitmap> m = new LinkedHashMap<>(); for (String[] w : WANT) try { if (game.of(w[0] + IN, tmp.getPath()) <= 0) throw new IOException("not there"); try (Sheet s = new Sheet(tmp)) { for (int i = 2; i < w.length; i++) { Bitmap b = s.get(w[i], Integer.parseInt(w[1])); if (b != null) m.put(w[i], b); else a.lacks += " " + w[i]; } } } catch (IOException | RuntimeException e) { a.lacks += " " + w[0] + ": " + e.getMessage(); } if (!m.isEmpty()) try { LookCache.save(new File(d, "pieces"), m); } catch (IOException e) { a.lacks += " cache: " + e.getMessage(); } }
            File q = new File(d, "faces"); if (!q.isDirectory()) { File n = new File(d, "faces.new"); n.mkdirs(); int k = 0; try { if (game.of(T + "Face" + IN, tmp.getPath()) <= 0) throw new IOException("not there"); try (Sheet s = new Sheet(tmp)) { for (String p : people) for (String v : new String[] {p, p + "３部"}) { Bitmap b = s.get("FID_" + v, 256); if (b == null) continue; try (java.io.FileOutputStream o = new java.io.FileOutputStream(new File(n, file(v)))) { b.compress(Bitmap.CompressFormat.PNG, 100, o); } b.recycle(); k++; } } } catch (IOException | RuntimeException e) { a.lacks += " portraits: " + e.getMessage(); } if (k > 40 && !n.renameTo(q)) a.lacks += " portraits: not kept"; }
            tmp.delete(); try { LookCache.write(lang, language.getBytes(StandardCharsets.UTF_8)); } catch (IOException e) { a.lacks += " cache: " + e.getMessage(); }
        }
        File old = new File(d.getParentFile(), "few-1"); if (old.isDirectory()) drop(old); a.take(d); return a;
    }
    private static String file(String who) { return Integer.toHexString(WeaveTable.hash(who)) + ".png"; }
    /** Someone's portrait, as they look in part 3 from then on; null when there is none. From the cache's files, quick enough to be asked while drawing */
    Bitmap face(String who, boolean later) {
        String k = who + later; Bitmap b = near.get(k); if (b != null || faces == null) return b; File f = new File(faces, file(later ? who + "３部" : who)); if (later && !f.isFile()) f = new File(faces, file(who)); if (!f.isFile()) return null; b = android.graphics.BitmapFactory.decodeFile(f.getPath()); if (b != null) near.put(k, b); return b;
    }

    /** The pictures of a BNTX in a file: only the wanted one is decoded */
    static final class Sheet implements AutoCloseable {
        private final RandomAccessFile f; private final ByteBuffer d; private final Map<String, Integer> at = new HashMap<>();
        Sheet(File p) throws IOException {
            f = new RandomAccessFile(p, "r"); d = f.getChannel().map(FileChannel.MapMode.READ_ONLY, 0, f.length()).order(ByteOrder.LITTLE_ENDIAN); if (d.capacity() < 64 || d.getInt(0) != 0x58544E42) { f.close(); throw new IOException("no pictures"); } int n = d.getInt(0x24), list = (int) d.getLong(0x28);
            for (int i = 0; i < n; i++) { int o = (int) d.getLong(list + 8 * i), s = (int) d.getLong(o + 0x60), l = d.getShort(s) & 0xffff; byte[] b = new byte[l]; for (int k = 0; k < l; k++) b[k] = d.get(s + 2 + k); String m = new String(b, StandardCharsets.UTF_8); int e = 0; while (e < m.length() && m.charAt(e) != '^' && m.charAt(e) != '+') e++; at.put(m.substring(0, e), o); }
        }
        @Override public void close() throws IOException { f.close(); }
        Bitmap get(String name, int most) {
            Integer o = at.get(name); if (o == null) return null; int[] z = new int[2]; int[] p = pixels(d, o, z); if (p == null) return null; Bitmap b = Bitmap.createBitmap(p, z[0], z[1], Bitmap.Config.ARGB_8888); int l = Math.max(z[0], z[1]); if (l <= most) return b; Bitmap s = Bitmap.createScaledBitmap(b, Math.max(1, z[0] * most / l), Math.max(1, z[1] * most / l), true); if (s != b) b.recycle(); return s;
        }
    }
    /** The texture described at o, decoded; null for a format the game's menus don't use. No Android in it */
    static int[] pixels(ByteBuffer d, int o, int[] z) {
        int f = d.getInt(o + 0x1c) >> 8 & 255, W = d.getInt(o + 0x24), H = d.getInt(o + 0x28), high = 1 << Math.min(5, d.getInt(o + 0x34)), way = d.getInt(o + 0x58), data = (int) d.getLong((int) d.getLong(o + 0x70)), size = f == 0x0b ? 4 : f == 0x1a || f == 0x1d ? 8 : f == 0x1c || f == 0x1e || f == 0x20 ? 16 : 0, px = f == 0x0b ? 1 : 4;
        if (size == 0 || W < 1 || H < 1 || W > 4096 || H > 4096) return null; z[0] = W; z[1] = H; int[] out = new int[W * H], b = new int[16]; byte[] q = new byte[16], r = new byte[8]; int across = (W + px - 1) / px * size, gobs = (across + 63) / 64, down = (H + px - 1) / px;
        for (int by = 0; by < down; by++) for (int bx = 0; bx * px < W; bx++) {
            int row = by / 8, x = bx * size, p = data + (row / high * gobs * high + row % high + x / 64 * high) * 512 + (x & 15 | (by & 1) << 4 | (by >> 1 & 1) << 5 | (x >> 4 & 1) << 6 | (by >> 2 & 1) << 7 | (x >> 5 & 1) << 8); if (p < 0 || p + size > d.capacity()) return null; for (int i = 0; i < size; i++) q[i] = d.get(p + i);
            if (px == 1) { out[by * W + bx] = (q[3] & 255) << 24 | (q[0] & 255) << 16 | (q[1] & 255) << 8 | q[2] & 255; continue; }
            if (f == 0x20) PokopiaArt.bc7(q, b); else if (f == 0x1a) PokopiaArt.bc1(q, 0, b, false); else if (f == 0x1c) { PokopiaArt.bc1(q, 8, b, true); PokopiaArt.alpha(q, b); }
            else { java.util.Arrays.fill(b, 0); PokopiaArt.alpha(q, b); int[] g = new int[16]; if (f == 0x1e) { System.arraycopy(q, 8, r, 0, 8); PokopiaArt.alpha(r, g); } for (int i = 0; i < 16; i++) b[i] = 0xFF000000 | b[i] >>> 24 << 16 | g[i] >>> 24 << 8; }
            for (int k = 0; k < 16; k++) { int u = bx * 4 + (k & 3), y = by * 4 + (k >> 2); if (u < W && y < H) out[y * W + u] = b[k]; }
        }
        if (way != 0x05040302) for (int i = 0; i < out.length; i++) { int v = out[i], a = 0; for (int c = 0; c < 4; c++) { int s = way >> 8 * c & 255, e = s == 1 ? 255 : s < 2 ? 0 : v >> new int[] {16, 8, 0, 24}[Math.min(3, s - 2)] & 255; a |= e << new int[] {16, 8, 0, 24}[c]; } out[i] = a; }
        return out;
    }
}
