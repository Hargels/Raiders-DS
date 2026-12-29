// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.ColorFilter;
import android.graphics.Matrix;
import android.graphics.Paint;
import android.graphics.PixelFormat;
import android.graphics.PorterDuff;
import android.graphics.PorterDuffColorFilter;
import android.graphics.Rect;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.graphics.drawable.Drawable;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.file.Files;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.Map;

/**
 * Ocarina of Time's own letters, frames, icons and parchment for its companion, read out of the player's own copy while the game runs; none of them is in the app. All the pictures are
 * its pause menu's and its map's (UI/Layout2Archive/Common), taken in one pass through that file (Native.gamePictures) and kept in the app's cache. What cannot be read stays away, and
 * the companion draws its own in its place.
 */
final class OotArt {
    static OotArt ready;   // what this process has already; the test puts its own here

    private static final String FONT = "Font2/Scalable/", FONT_END = ".Nin_Ounce_NVN2.bfotf.zs", MENU = "UI/Layout2Archive/Common.Product.", MENU_END = ".Nin_Ounce_NVN2.bntx.zs";
    private static final String[] FONTS = {"Nin-ZeldaGlyphs-v3-Deco", "ClarimoUDPE-Regular", "ClarimoUDPE-DemiBold"};
    private static int empty;
    private static final int CACHE = 1;   // counts up when what is kept changes
    /** A picture's name in the file, and the most its width is kept at */
    private static final Object[][] WANT = {
        {"SystemBg_05", 720}, {"MenuHeader_00", 1280}, {"SystemHeader_00", 1280}, {"OcarinaBgLarge_01", 1253}, {"EnemyInfoDeco_00", 445}, {"LocationDecoLine_00", 277}, {"SystemLine_02", 240}, {"ChallengeMenuLine_00", 733},
        {"BtnThinBase_00", 489}, {"BtnThinBase_01", 489}, {"BtnThinBase_02", 489}, {"BtnThinBase_04", 489}, {"NumBaseMiniGame_00", 280}, {"NumBaseMiniGameDeco_00", 280}, {"MenuHeaderSelect_01", 360},
        {"MessageWindowCommonBase_00", 1467}, {"MessageWindowCommonDeco_00", 1467}, {"MapLocationNameBgFill_00", 363}, {"MapLocationNameBgOutline_00", 363},
        {"OcarinaMelodyBase_00", 160}, {"OcarinaMelodyBgOutline_00", 160}, {"OcarinaMelodyGlow_00", 160}, {"OcarinaButtonA_00", 93}, {"OcarinaButtonL_00", 93}, {"OcarinaButtonR_00", 93}, {"OcarinaButtonX_00", 93}, {"OcarinaButtonY_00", 93},
        {"OcarinaMelodyIcon_00", 107}, {"OcarinaMelodyIcon_01", 107}, {"OcarinaMelodyIcon_02", 107}, {"OcarinaMelodyIcon_03", 107}, {"OcarinaMelodyIcon_04", 107}, {"OcarinaMelodyIcon_05", 107}, {"OcarinaMelodyIcon_06", 107}, {"OcarinaMelodyIcon_07", 107},
        {"OcarinaMelodyIcon_08", 107}, {"OcarinaMelodyIcon_09", 107}, {"OcarinaMelodyIcon_10", 107}, {"OcarinaMelodyIcon_11", 107}, {"OcarinaMelodyIcon_12", 107},
        {"HeartW_00_ASTC4x4", 96}, {"HeartFrame_00", 96}, {"HeartBase_00", 96}, {"CollectHeartPiece_00", 200}, {"CollectHeartPiece_01", 200}, {"CollectHeartPiece_02", 200}, {"CollectHeartPiece_03", 200},
        {"Nt_RupeeIconNew_00", 109}, {"MpGaugeCenter_00", 512}, {"MpGaugeBaseFrame_00", 507}, {"HUDNaviIcon_Body_00", 93}, {"LocalMapPic_02", 240}, {"MenuArrow_00", 171}, {"MapFovy_00", 256}, {"MapIconPlayer_01", 128},
        {"MapIconCollectSkullSign_00", 128}, {"MapIconCollectSkullSignCheck_00", 128}, {"MapIconCollectHeartPiece_00", 128}, {"MapIconCollectHeartPieceCheck_00", 128}, {"MapIconTreasure_00", 128}, {"MapIconTreasure_01", 128}, {"MapIconGreatFairy_00", 128},
        {"MapIconMagicBean_00", 128}, {"MapIconGoronShop_00", 128}, {"MapIconTraining_00", 128}, {"MapIconMiniGameDampe_00", 128}, {"MapIconMiniGameDampe_01", 128}, {"MapIconMiniGameFrog_00", 128}, {"MapIconMiniGameArchery_00", 128}, {"MapIconMiniGameCocco_00", 128},
        {"MapIconMiniGameEpona_00", 128}, {"MapIconMiniGameTarget_00", 128}, {"MapIconMiniGameBowling_00", 128}, {"MapIconShopTreasure_00", 128}, {"MapIconSign_00", 128}, {"MapIconMiniGameDiving_00", 128}, {"MapIconMiniGameFishing_00", 128},
        {"MapIconGhostShop_00", 128}, {"MapIconSkullKid_00", 128}, {"MapIconRunningRace_00", 128}, {"MapIconSurfaceFair_00", 128}};
    /** The parchments a map lies on: kept as files, and only the one on screen is in memory */
    private static final String[] PAPER = {"LocalMapPaper_00", "LocalMapPaper_01", "LocalMapPaper_Gerudo_00", "LocalMapPaper_Ganon_00"};

    Typeface title, text, bold;
    final Map<String, Bitmap> pic = new HashMap<>();
    private File dir; private int paperAt = -1; private Bitmap paper;

    Bitmap get(String n) { return pic.get(n); }
    boolean has(String... n) { for (String s : n) if (!pic.containsKey(s)) return false; return true; }

    /** The parchment for an area (0 outside, 1 a dungeon, 2 the Gerudo's lands, 3 Ganon's), or null. Off the main thread */
    synchronized Bitmap paper(int kind) {
        if (kind == paperAt) return paper; if (dir == null) return null;
        Bitmap b = BitmapFactory.decodeFile(new File(dir, PAPER[kind] + ".webp").getPath()); paperAt = kind; paper = b; return b;
    }
    /** Which one an area takes */
    static int paperOf(String rid, boolean dungeon, boolean adult) {
        if (rid == null) return 0;
        switch (rid) { case "valley": case "fortress": case "wasteland": case "colossus": case "spirit": return 2; case "castle": return adult ? 3 : 0; default: return dungeon ? 1 : 0; }
    }

    /** On a thread of its own: some seconds the first time, the cache's copy after that. Null while the game's files are not open yet */
    static OotArt load(Context c) {
        String menu = null; long size = 0; for (int v = 100; v <= 200 && size <= 0; v += 10) { menu = MENU + v + MENU_END; size = Native.gameFile(menu, 0, null); }   // (an update of the game may bring it under the next number)
        if (size <= 0) return null;
        OotArt a = new OotArt(); long t = System.nanoTime(); StringBuilder bad = new StringBuilder(); File d = LookCache.dir(c.getCacheDir(), "oot-" + CACHE + "-" + size), tmp = new File(d, "tmp"), kept = new File(d, "pictures"); a.dir = d;
        Typeface[] f = new Typeface[FONTS.length];
        for (int i = 0; i < f.length; i++) {
            File o = new File(d, FONTS[i] + ".otf");
            try { if (!o.isFile()) { if (Native.gameUnpack(FONT + FONTS[i] + FONT_END, tmp.getPath()) <= 0) throw new IOException("not there"); LookCache.write(o, GameFont.bfttf(Files.readAllBytes(tmp.toPath()))); } f[i] = Typeface.createFromFile(o); }
            catch (IOException | RuntimeException e) { bad.append(' ').append(FONTS[i]).append(" (").append(e.getMessage()).append(')'); o.delete(); }
        }
        a.title = f[0]; a.text = f[1]; a.bold = f[2];
        Map<String, Bitmap> m = LookCache.read(kept);
        if (m == null) {
            Object[][] all = new Object[WANT.length + PAPER.length][]; System.arraycopy(WANT, 0, all, 0, WANT.length); for (int i = 0; i < PAPER.length; i++) all[WANT.length + i] = new Object[] {PAPER[i], 1310};
            m = new LinkedHashMap<>(AstcDecoder.pictures(menu, tmp, all)); clean(m.get("NumBaseMiniGameDeco_00")); for (Map.Entry<String, Bitmap> e : m.entrySet()) if (isIcon(e.getKey())) { Bitmap b = LookCache.trim(e.getValue()); if (b != null) e.setValue(b); }
            try {
                for (String p : PAPER) { Bitmap b = m.remove(p); if (b == null) continue; File o = new File(d, p + ".webp"); try (FileOutputStream s = new FileOutputStream(o)) { b.compress(Bitmap.CompressFormat.WEBP, 90, s); } b.recycle(); }
                if (!m.isEmpty()) LookCache.save(kept, m);
            } catch (IOException | RuntimeException e) { bad.append(" the cache (").append(e.getMessage()).append(')'); }
        }
        tmp.delete(); if (m.isEmpty() && ++empty < 3) return null;   // (asked again: the file may not have been open yet)
        a.pic.putAll(m); int away = 0; for (Object[] w : WANT) if (!m.containsKey((String) w[0])) { away++; if (away <= 6) bad.append(' ').append(w[0]); }
        Native.note("[nxlaunch] companion: the game's own look: " + m.size() + " pictures, " + (a.title != null ? "its letters" : "no letters") + " in " + (System.nanoTime() - t) / 1000000 + " ms" + (bad.length() == 0 ? "" : "; without" + bad)); return a;
    }

    /** The plate's line without the grain inside it (which smears when the plate is stretched), at its full strength */
    static void clean(Bitmap b) {
        if (b == null) return; int w = b.getWidth(), h = b.getHeight(); int[] p = new int[w * h]; b.getPixels(p, 0, w, 0, 0, w, h);
        for (int i = 0; i < p.length; i++) p[i] = Math.max(0, Math.min(255, ((p[i] >>> 24) - 52) * 7 / 2)) << 24 | 0xFFFFFF; b.setPixels(p, 0, w, 0, 0, w, h);
    }

    /** Kept without the empty edge around it */
    static boolean isIcon(String n) { return n.startsWith("MapIcon") || n.startsWith("OcarinaMelodyIcon") || n.startsWith("OcarinaButton") || n.startsWith("Heart") || n.startsWith("CollectHeart") || n.startsWith("Nt_") || n.startsWith("HUD") || n.startsWith("LocalMapPic") || n.startsWith("MenuArrow"); }

    // ---------- What is drawn with them ----------

    private static final Rect S = new Rect(); private static final RectF D = new RectF();   // (all drawing is on the main thread)
    static ColorFilter tint(int color) { return new PorterDuffColorFilter(color | 0xFF000000, PorterDuff.Mode.MULTIPLY); }

    /** A frame stretched to any size: the corners keep their shape. src: the frame's own edges in its picture; cut: how far its corners reach in; per: device pixels a picture's pixel (0: from the height) */
    static final class Frame extends Drawable {
        private final Bitmap[] b; private final int[] color; private final ColorFilter[] f; private final Rect src, cut; private final float per; private final Paint p = new Paint(Paint.FILTER_BITMAP_FLAG); private int pad;
        Frame(Rect src, Rect cut, float per, Object... layers) {   // layers: a picture, its colour, ...
            this.src = src; this.cut = cut; this.per = per; int n = layers.length / 2; b = new Bitmap[n]; color = new int[n]; f = new ColorFilter[n];
            for (int i = 0; i < n; i++) { b[i] = (Bitmap) layers[2 * i]; color[i] = (Integer) layers[2 * i + 1]; f[i] = tint(color[i]); }
        }
        @Override public void draw(Canvas c) {
            Rect r = getBounds(); float k = per > 0 ? per : (float) r.height() / src.height(); k = Math.min(k, Math.min(r.width() / (float) (cut.left + cut.right), per > 0 ? r.height() / (float) (cut.top + cut.bottom) : k));
            float[] x = {r.left, r.left + cut.left * k, r.right - cut.right * k, r.right}, y = {r.top, r.top + cut.top * k, r.bottom - cut.bottom * k, r.bottom}; int[] u = {src.left, src.left + cut.left, src.right - cut.right, src.right}, v = {src.top, src.top + cut.top, src.bottom - cut.bottom, src.bottom};
            for (int i = 0; i < b.length; i++) {
                if (b[i] == null) continue; p.setColorFilter(f[i]); p.setAlpha(color[i] >>> 24);
                for (int q = 0; q < 3; q++) for (int s = 0; s < 3; s++) { if (x[s + 1] - x[s] < 0.5f || y[q + 1] - y[q] < 0.5f) continue; S.set(u[s], v[q], u[s + 1], v[q + 1]); D.set(x[s], y[q], x[s + 1], y[q + 1]); c.drawBitmap(b[i], S, D, p); }
            }
        }
        @Override public void setAlpha(int a) { }
        @Override public void setColorFilter(ColorFilter x) { }
        @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }
    }

    /** A picture as a background: its part src filling the bounds (cover: keeping its shape and cut at the sides), in colour; flip: upside down */
    static final class Fill extends Drawable {
        private final Bitmap b; private final Rect src; private final boolean cover, flip; private final Paint p = new Paint(Paint.FILTER_BITMAP_FLAG);
        Fill(Bitmap b, Rect src, int color, boolean cover, boolean flip) { this.b = b; this.src = src; this.cover = cover; this.flip = flip; if (color != -1) p.setColorFilter(tint(color)); p.setAlpha(color >>> 24); }
        @Override public void draw(Canvas c) {
            Rect r = getBounds(); S.set(src);
            if (cover) { float k = Math.max(r.width() / (float) src.width(), r.height() / (float) src.height()); int w = Math.round(r.width() / k), h = Math.round(r.height() / k); S.set(src.centerX() - w / 2, src.top, src.centerX() - w / 2 + w, src.top + h); }
            D.set(r); if (flip) { c.save(); c.scale(1, -1, 0, r.exactCenterY()); } c.drawBitmap(b, S, D, p); if (flip) c.restore();
        }
        @Override public void setAlpha(int a) { }
        @Override public void setColorFilter(ColorFilter x) { }
        @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }
    }

    /** b in the middle of a square around (x, y); r: half of its longer side; turned by deg */
    static void put(Canvas c, Bitmap b, float x, float y, float r, float deg, Paint p) {
        float k = 2 * r / Math.max(b.getWidth(), b.getHeight()); M.reset(); M.postTranslate(-b.getWidth() / 2f, -b.getHeight() / 2f); M.postScale(k, k); if (deg != 0) M.postRotate(deg); M.postTranslate(x, y); c.drawBitmap(b, M, p);
    }
    private static final Matrix M = new Matrix();

    /** The game's own icon for a kind of thing on its map: S a Skulltula, H a heart piece, F a fairy's fountain, T a chest, U what icon says (its map's numbers) */
    static String icon(char kind, int icon, boolean done) {
        switch (kind) {
            case 'S': return done ? "MapIconCollectSkullSignCheck_00" : "MapIconCollectSkullSign_00";
            case 'H': return done ? "MapIconCollectHeartPieceCheck_00" : "MapIconCollectHeartPiece_00";
            case 'F': return "MapIconGreatFairy_00";
            case 'T': return done ? "MapIconTreasure_01" : "MapIconTreasure_00";
            case 'U': switch (icon) {
                case 3: return "MapIconTraining_00"; case 5: return "MapIconMiniGameDampe_01"; case 6: return "MapIconMiniGameFrog_00"; case 7: return "MapIconMiniGameArchery_00"; case 8: return "MapIconMiniGameCocco_00"; case 9: return "MapIconMiniGameEpona_00";
                case 20: case 21: return "MapIconMiniGameTarget_00"; case 22: return "MapIconMiniGameBowling_00"; case 23: return "MapIconShopTreasure_00"; case 24: return "MapIconSign_00"; case 26: return "MapIconMiniGameDampe_00"; case 27: return "MapIconMiniGameDiving_00";
                case 28: return "MapIconMiniGameFishing_00"; case 30: return "MapIconGhostShop_00"; case 31: return "MapIconSkullKid_00"; case 32: return "MapIconRunningRace_00"; case 33: return "MapIconSurfaceFair_00"; case 34: return "MapIconMagicBean_00"; default: return "MapIconTreasure_00"; }
            default: return "MapIconTreasure_00";
        }
    }
    /** A song's sign, by the game's own order of them; -1 for a name it is not known for */
    static int song(String name) {
        String[] n = {"Zelda's Lullaby", "Epona's Song", "Saria's Song", "Sun's Song", "Song of Time", "Song of Storms", "Scarecrow's Song", "Minuet of Forest", "Bolero of Fire", "Serenade of Water", "Requiem of Spirit", "Nocturne of Shadow", "Prelude of Light"};
        for (int i = 0; i < n.length; i++) if (n[i].equals(name)) return i; return -1;
    }
    /** The colour a song's sign has: green, red, blue, orange, purple, yellow for the six that carry the player away */
    static int songColor(int i) { return i == 7 ? 0xFF7CC957 : i == 8 ? 0xFFE8743C : i == 9 ? 0xFF6FA8E8 : i == 10 ? 0xFFE8A046 : i == 11 ? 0xFFB08AD8 : i == 12 ? 0xFFE8D24E : 0xFFF0D9A0; }
}
