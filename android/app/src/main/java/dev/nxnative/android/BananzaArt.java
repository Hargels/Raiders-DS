// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Typeface;
import java.io.File;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.Map;

/**
 * Donkey Kong Bananza's own letters and icons for its companion, read out of the player's own copy while the game runs; none of them is in the app. The font is the one its menus and
 * HUD use; the icons are its picture font's (PictColor), in which each icon is a letter; the layers' slabs and the forms' signs are its map's.
 */
final class BananzaArt {
    static final char BANANA = 'p', MISSING = 'q', GOLD = '@', CHIP = 'v', BALLOON = ' ', APPLE = '\u00BD', MELON = '\u00BC', DISC = '\u00A5', FOSSIL = 'P', RARE = 'i', RAREST = 'l', CHECKPOINT = 'G', GETAWAY = 'M', DOOR = 'K', KONG = '0', MAP = 'I', NOTICE = 'r', SHOP = 'N';
    private static final char[] WANT = {BANANA, MISSING, GOLD, CHIP, BALLOON, APPLE, MELON, DISC, FOSSIL, RARE, RAREST, CHECKPOINT, GETAWAY, DOOR, KONG, MAP, NOTICE, SHOP};
    private static final String FONTS = "Font/Font.Nin_Ounce_NVN2.bfarc.zs", LAY = "Layout/", IN = ".Nin_Ounce_NVN2.blarc.zs#timg/__Combined.bntx#";
    /** Its map's and its menus' pictures: what the companion calls them, the file, the picture in it */
    private static final String[][] PIC = {{"slab", "MapIndicator_L", "MapIndicator_00"}, {"skill", "DialogConfirm", "SkillPioint"}, {"form0", "MapIcon_L", "StyleIcon_00"}, {"form1", "MapIcon_L", "StyleIcon_01"}, {"form2", "MapIcon_L", "StyleIcon_02"}, {"form3", "MapIcon_L", "StyleIcon_04"}, {"form4", "MapIcon_L", "StyleIcon_03"}};
    static BananzaArt ready;   // what this process has already; the test puts its own here

    Typeface font; final Map<String, Bitmap> pic = new HashMap<>();
    Bitmap icon(char c) { return pic.get("i" + c); }

    /** On a thread of its own: some seconds the first time, the cache's copy after that. What cannot be read stays away, and the companion draws its own in its place */
    static BananzaArt load(Context c) {
        BananzaArt a = new BananzaArt(); long t = System.nanoTime(); String bad = ""; long size = Native.gameFile(FONTS, 0, null); if (size <= 0) return null;   // (the game's files are not open yet)
        File d = LookCache.dir(c.getCacheDir(), "dkb-" + size), f = new File(d, "font.otf"), i = new File(d, "icons"), tmp = new File(d, "tmp");
        try { if (!f.isFile()) { if (Native.gameUnpack(FONTS + "#scft/tt1154c_.bfttf", tmp.getPath()) <= 0) throw new IOException("not there"); LookCache.write(f, GameFont.bfttf(Files.readAllBytes(tmp.toPath()))); } a.font = Typeface.createFromFile(f); } catch (IOException | RuntimeException e) { bad += " font: " + e.getMessage(); f.delete(); }
        try { Map<String, Bitmap> m = LookCache.read(i); if (m == null) { if (Native.gameUnpack(FONTS + "#font/PictColor.bffnt", tmp.getPath()) <= 0) throw new IOException("not there"); m = icons(Files.readAllBytes(tmp.toPath())); LookCache.save(i, m); } a.pic.putAll(m); } catch (IOException | RuntimeException e) { bad += " icons: " + e.getMessage(); }
        tmp.delete(); for (String[] p : PIC) { Bitmap b = AstcDecoder.cut(c, LAY + p[1] + IN + p[2]); if (b != null && (b = LookCache.trim(b)) != null) a.pic.put(p[0], b); else bad += " " + p[2]; }
        Native.note("[nxlaunch] companion: the game's own look: " + (a.font == null ? "no font" : "its font") + ", " + a.pic.size() + " pictures in " + (System.nanoTime() - t) / 1000000 + " ms" + (bad.isEmpty() ? "" : "; without" + bad)); return a;
    }

    /** The wanted letters of a picture font (.bffnt: sheets of cells in a BNTX, 32 bits a pixel, upside down) */
    static Map<String, Bitmap> icons(byte[] b) throws IOException {
        ByteBuffer x = ByteBuffer.wrap(b).order(ByteOrder.LITTLE_ENDIAN); if (b.length < 64 || !is(b, 0, "FFNT")) throw new IOException("a font of " + b.length + " bytes");
        int at = x.getShort(6) & 0xffff, n = x.getShort(16) & 0xffff, tg = -1; Map<Integer, Integer> map = new HashMap<>();
        for (int s = 0; s < n && at + 8 <= b.length; s++) {
            if (is(b, at, "TGLP")) tg = at; else if (is(b, at, "CMAP")) {
                int a = x.getInt(at + 8), e = x.getInt(at + 12), how = x.getShort(at + 16) & 0xffff, q = at + 24;
                if (how == 0) { int f = x.getShort(q) & 0xffff; for (int c = a; c <= e && c - a < 65536; c++) map.put(c, f + c - a); } else if (how == 1) { for (int c = a; c <= e; c++) { int g = x.getShort(q + 2 * (c - a)) & 0xffff; if (g != 0xffff) map.put(c, g); } } else { int k = x.getShort(q) & 0xffff; for (int j = 0; j < k; j++) map.put(x.getInt(q + 4 + 8 * j), x.getShort(q + 8 + 8 * j) & 0xffff); }
            }
            int z = x.getInt(at + 4); if (z < 8) throw new IOException("a font's part of " + z + " bytes"); at += z;
        }
        if (tg < 0) throw new IOException("a font without sheets"); int cw = (b[tg + 8] & 255) + 1, ch = (b[tg + 9] & 255) + 1, per = x.getShort(tg + 20) & 0xffff, rows = x.getShort(tg + 22) & 0xffff, W = x.getShort(tg + 24) & 0xffff, H = x.getShort(tg + 26) & 0xffff, d = x.getInt(tg + 28);
        if (d < 0 || d + 0x30 > b.length || !is(b, d, "BNTX") || per == 0 || rows == 0) throw new IOException("a font's sheets"); int r = d + (int) x.getLong(d + (int) x.getLong(d + 0x28)); if (!is(b, r, "BRTI") || x.getInt(r + 0x1c) >> 8 != 0x0b || x.getInt(r + 0x24) != W || x.getInt(r + 0x28) != H) throw new IOException("a font's sheets of format " + Integer.toHexString(x.getInt(r + 0x1c)));
        int layers = Math.max(1, x.getInt(r + 0x30)), tall = 1 << x.getInt(r + 0x34), each = x.getInt(r + 0x50) / layers, data = d + (int) x.getLong(d + (int) x.getLong(r + 0x70)), gobs = (W * 4 + 63) / 64; final int[] kx = {0, 64, 256, 320}, ky = {0, 16, 32, 48, 128, 144, 160, 176};
        Map<String, Bitmap> o = new LinkedHashMap<>();
        for (char c : WANT) {
            Integer g = map.get((int) c); if (g == null || g / (per * rows) >= layers) continue; int cell = g % (per * rows), sheet = data + g / (per * rows) * each, x0 = cell % per * cw, y0 = cell / per * ch; int[] p = new int[cw * ch];
            for (int y = 0; y < ch; y++) for (int u = 0; u < cw; u++) { int sy = H - 1 - y0 - y, sx = (x0 + u) * 4; if (sy < 0 || sx >= W * 4) continue; int q = sheet + (sy / 8 / tall * gobs * tall + sx / 64 * tall + sy / 8 % tall) * 512 + ky[sy & 7] + kx[sx >> 4 & 3] + (sx & 15); if (q + 4 > b.length) throw new IOException("a font's sheets are cut short"); p[y * cw + u] = (b[q + 3] & 255) << 24 | (b[q] & 255) << 16 | (b[q + 1] & 255) << 8 | b[q + 2] & 255; }
            Bitmap m = LookCache.trim(Bitmap.createBitmap(p, cw, ch, Bitmap.Config.ARGB_8888)); if (m != null) o.put("i" + c, m);
        }
        if (o.isEmpty()) throw new IOException("none of its icons"); return o;
    }
    private static boolean is(byte[] b, int at, String s) { byte[] k = s.getBytes(StandardCharsets.US_ASCII); if (at < 0 || at + k.length > b.length) return false; for (int i = 0; i < k.length; i++) if (b[at + i] != k[i]) return false; return true; }
}
