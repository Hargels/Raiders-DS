// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Typeface;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;

/**
 * What makes the companion of Yoshi and the Mysterious Book look like the book and say what it says: its letters, its paper and ornaments, its tables and its text in the player's language (YoshiBook), and the
 * drawings of a habitat's discoveries, a page of them at a time. All of it is read out of the player's own copy while the game runs (OrbitalsFiles, the packed parts through the game's own
 * decoder in a process of its own) and kept in this app's cache. None of it is in the app, which only knows the files' names
 */
final class YoshiArt {
    static volatile YoshiArt ready;
    static final String PAK = "PJ045/Content/Paks/PJ045-Sage", UI = "/Content/Assets/UI/Widgets/Textures/", TABLE = "/Content/Assets/DataTable/"; private static final int CACHE = 4;
    static final String[] FACES = {"FOT-CUCKOOSTD-B", "FOT-GOSPELSTD-EB", "FOT-UDKAKUGO_LARGEPRO-B"};   // the book's own hand, its headings, the menus'
    /** Pictures by their file's name, and how large their longer side is kept. Ornaments are drawn in one ink: only how much of them there is counts */
    static final Object[][] WANT = {{"TU_MainBase00", 1024}, {"TU_TitleLogo", 900}, {"TU_FlowerIcon00", 96}, {"TU_StarSmallIcon00", 64}, {"TU_CheckMarkIcon00", 60}, {"TU_CousePageCompleteMark00", 192}, {"TU_AchievementTypeImage00", 108}, {"TU_SecretIcon00", 64},
        {"TU_PageDecoration09", 740}, {"TU_PageDecoration12", 232}, {"TU_ZukanTalkFace_Neutral00", 320}, {"TU_ZukanTalkFace_Smile00", 320}, {"TU_ZukanTalkFace_CloseEyes00", 320}, {"TU_ZukanTalkFace_Neutral02", 320}, {"TU_LoadingPiece00", 160},
        {"TU_CompleteMarkIcon00", 64}, {"TU_Rank03Frame00", 820}, {"TU_Rank02Frame00", 700}, {"TU_PageDecoration23", 200}, {"TU_Widget_02_LUText00", 280}, {"TU_Widget_2_LUText00", 140}, {"TU_Widget_2_LUText01", 140}, {"TU_Widget_2_RTText00", 140}, {"TU_Widget_2_RUText00", 140},
        {"TU_WidgetParts_Text00", 552}, {"TU_WidgetParts_Text01", 552}, {"TU_WidgetParts_Text02", 552}, {"TU_WidgetParts_Text03", 552},
        // (2.0.871) the look of its pages: a wash under a drawing, the flourish and the star under that, a page's head and corners, paper and tape for a note, the tabs that stand out above, the script beside a large drawing
        {"TU_MissionSilhouetteBase02", 400}, {"TU_Rank01Ribbon00", 288}, {"TU_Starmark00", 96}, {"TU_PageDecoration28", 884}, {"TU_PageDecoration00", 128}, {"TU_SensorCustomize_Memo00", 640}, {"TU_SensorCustomize_Tape00", 260}, {"TU_TabBase01", 168}, {"TU_ContentsMark00", 128},
        {"TU_Widget_3_LText00", 488}, {"TU_Widget_3_RText00", 488}, {"TU_Rank03Ribbon_C00", 216}, {"TU_StaffRoll_Character_Butterfly00", 200}, {"TU_StaffRoll_Character_Yoshi00", 420}};   // (the book's own script, which nobody can read)
    volatile Map<String, Bitmap> pic = Collections.emptyMap(); final Typeface[] face = new Typeface[FACES.length]; volatile YoshiBook book; static volatile String doing = "";
    private OrbitalsFiles from; private OrbitalsArt.Decoder unpack; private File dir;

    /** The book's text in the player's language, as the game names its languages */
    static String language(Locale l) {
        String n = l.getLanguage(), c = l.getCountry(), s = l.getScript();
        switch (n) {
            case "en": return "GB AU NZ IE ZA".contains(c) && !c.isEmpty() ? "en-GB" : "en-US"; case "fr": return "CA".equals(c) ? "fr-CA" : "fr"; case "es": return "ES".equals(c) || c.isEmpty() ? "es" : "es-419"; case "pt": return "pt-BR";
            case "zh": return "Hant".equals(s) || "TW".equals(c) || "HK".equals(c) || "MO".equals(c) ? "zh-Hant" : "zh-Hans"; case "de": case "it": case "ja": case "ko": case "nl": return n; default: return "en-US";
        }
    }
    static String key(String p) { return p.substring(p.lastIndexOf('/') + 1); }
    /** The files the companion may ask for, by their name alone */
    static String wanted(String p) {
        String k = key(p); if (p.contains("/UI/Fonts/Fontface/")) return java.util.Arrays.asList(FACES).contains(k) ? k : null; if (p.contains(TABLE)) return java.util.Arrays.asList(YoshiBook.TABLES).contains(k) ? k : null; if (!p.contains(UI)) return null;
        if (k.startsWith("TU_CMIcon_") || k.startsWith("TU_AreaTmb") || k.startsWith("TU_CP_") && (k.endsWith("_C") || k.endsWith("_L") || k.endsWith("_M"))) return k; for (Object[] w : WANT) if (w[0].equals(k)) return k; return p.contains("/CoursePageCharactorIllust/") && !k.endsWith("_S") ? k : null;
    }

    /** From the cache, or out of the game's files, some seconds once. Not on the main thread; null when nothing could be read */
    static synchronized YoshiArt load(Context c, String titleId) {
        if (ready != null) return ready; YoshiArt a = new YoshiArt(); File old = LookCache.dir(c.getCacheDir(), "yos-" + (CACHE - 1)); File[] gone = old.listFiles(); if (gone != null) for (File f : gone) f.delete(); old.delete(); File d = a.dir = LookCache.dir(c.getCacheDir(), "yos-" + CACHE), kept = new File(d, "pieces"), ext = c.getExternalFilesDir(null); String tongue = language(Locale.getDefault()); File words = new File(d, tongue + ".locres");
        a.unpack = new OrbitalsArt.Decoder(c.getApplicationContext(), titleId, new File(ext, "packs/" + titleId), new File(d, "decoder.log")); Map<String, Bitmap> m = LookCache.read(kept); long t = System.nanoTime(); int lost = 0; String why = "";
        boolean whole = m != null && words.isFile(); for (String k : YoshiBook.TABLES) whole &= new File(d, k).isFile(); for (String k : FACES) whole &= new File(d, k + ".ttf").isFile();
        if (!whole) try {
            OrbitalsFiles from = a.files(); doing = "Opening the book\u2026";
            for (String k : FACES) try { LookCache.write(new File(d, k + ".ttf"), OrbitalsFiles.letters(from.read(k))); } catch (IOException | RuntimeException e) { lost++; why = k + ": " + e.getMessage(); }
            for (String k : YoshiBook.TABLES) try { LookCache.write(new File(d, k), from.read(k)); } catch (IOException | RuntimeException e) { lost++; why = k + ": " + e.getMessage(); }
            try { LookCache.write(words, from.loose("/Localization/Game/" + tongue + "/Game.locres")); } catch (IOException | RuntimeException e) { lost++; why = tongue + ": " + e.getMessage(); }
            if (m == null) {
                m = new LinkedHashMap<>(); List<String> all = new ArrayList<>(); for (Object[] w : WANT) all.add((String) w[0]); for (String k : from.names()) if (k.startsWith("TU_CMIcon_") || k.startsWith("TU_AreaTmb")) all.add(k);
                for (String k : all) try { int most = k.startsWith("TU_AreaTmb") ? 480 : 128; for (Object[] w : WANT) if (w[0].equals(k)) most = (Integer) w[1]; m.put(k, small(OrbitalsFiles.picture(from.read(k)), most)); } catch (IOException | RuntimeException e) { lost++; why = k + ": " + e.getMessage(); if (a.unpack.n == 0) break; }
                if (m.size() > 40) LookCache.save(kept, m);
            }
        } catch (IOException | RuntimeException | InterruptedException e) { lost++; why = String.valueOf(e.getMessage()); } finally { a.unpack.close(); doing = ""; }
        a.pic = m == null ? Collections.emptyMap() : m; for (int i = 0; i < FACES.length; i++) { File f = new File(d, FACES[i] + ".ttf"); try { a.face[i] = f.isFile() ? Typeface.createFromFile(f) : null; } catch (RuntimeException e) { f.delete(); } }
        try { byte[][] q = new byte[YoshiBook.TABLES.length][]; for (int i = 0; i < q.length; i++) q[i] = Files.readAllBytes(new File(d, YoshiBook.TABLES[i]).toPath()); a.book = YoshiBook.of(q, words.isFile() ? Files.readAllBytes(words.toPath()) : null); a.book.spaced = !tongue.equals("ja") && !tongue.startsWith("zh"); } catch (IOException | RuntimeException e) { lost++; why = "the tables: " + e.getMessage(); }
        Native.note("[nxlaunch] companion: the Mysterious Book: " + a.pic.size() + " pieces, " + (a.book == null ? 0 : a.book.finds.size()) + " discoveries in " + tongue + ", letters " + (a.face[0] != null) + " " + (a.face[1] != null) + " " + (a.face[2] != null) + " in " + (System.nanoTime() - t) / 1000000 + " ms" + (lost > 0 ? ", " + lost + " not read, " + why : ""));
        return a.book == null ? null : (ready = a);
    }
    private OrbitalsFiles files() throws IOException, InterruptedException {
        if (from != null) return from; byte[] one = new byte[1]; for (int i = 0; i < 240 && Native.gameFile(PAK + ".ucas", 0, one) != 1; i++) Thread.sleep(500);   // (the host has it once the game opened it)
        return from = new OrbitalsFiles(Native::gameFile, unpack, PAK, YoshiArt::wanted);
    }
    static Bitmap small(OrbitalsFiles.Pic p, int most) { Bitmap b = Bitmap.createBitmap(p.px, p.w, p.h, Bitmap.Config.ARGB_8888); int l = Math.max(p.w, p.h); return l <= most ? b : Bitmap.createScaledBitmap(b, Math.max(1, p.w * most / l), Math.max(1, p.h * most / l), true); }

    // ---- the drawings
    /** A discovery's drawing: whole, and its lines alone (both null when its files could not be read) */
    static final class Art { final Bitmap whole, ink; Art(Bitmap whole, Bitmap ink) { this.whole = whole; this.ink = ink; } }
    static int keep = 24; private static final int SIDE = 440, INK = 0x43230E;
    final Map<String, Art> drawn = Collections.synchronizedMap(new LinkedHashMap<String, Art>(32, .75f, true) { @Override protected boolean removeEldestEntry(Map.Entry<String, Art> e) { return size() > keep; } });
    private final Set<String> lost = Collections.synchronizedSet(new HashSet<>()); private int made; private long took;
    /** f's drawing if it is in memory */
    Art art(YoshiBook.Find f) { return f.art == null ? null : drawn.get(f.art); }
    boolean waits(YoshiBook.Find f) { return f.art != null && !drawn.containsKey(f.art) && !lost.contains(f.art); }
    private File file(YoshiBook.Find f, String end) { return new File(dir, "cp/" + f.art + end + ".webp"); }
    boolean made(YoshiBook.Find f) { return f.art == null || lost.contains(f.art) || file(f, "").isFile(); }
    /** Brings these drawings into memory, from the cache or out of the game's files. Not on the main thread; rest() when nothing more is wanted for now */
    synchronized boolean draw(List<YoshiBook.Find> l) {   // → whether any came
        boolean any = false;
        for (YoshiBook.Find f : l) {
            if (!waits(f)) continue; File w = file(f, ""), i = file(f, "-ink"); Bitmap a = w.isFile() ? BitmapFactory.decodeFile(w.getPath()) : null, b = i.isFile() ? BitmapFactory.decodeFile(i.getPath()) : null;
            if (a != null) { drawn.put(f.art, new Art(a, b == null ? null : b.extractAlpha())); any = true; continue; } long t = System.nanoTime();
            try {
                OrbitalsFiles q = files(); OrbitalsFiles.Pic c = OrbitalsFiles.picture(q.read(f.art)), k = null; try { if (f.ink != null) k = OrbitalsFiles.picture(q.read(f.ink)); } catch (IOException | RuntimeException e) { k = null; } String of = f.art.substring(0, f.art.length() - 1) + "M"; if (q.has(of)) try { dress(c, OrbitalsFiles.picture(q.read(of))); } catch (IOException | RuntimeException e) { /* he stays white */ }
                Bitmap[] o = compose(c, k); w.getParentFile().mkdirs(); save(i, o[1]); save(w, o[0]); drawn.put(f.art, new Art(o[0], o[1] == null ? null : o[1].extractAlpha())); any = true; made++; took += System.nanoTime() - t;
            } catch (IOException | RuntimeException e) { any = true; lost.add(f.art); Native.note("[nxlaunch] companion: the drawing " + f.art + " is not read: " + e.getMessage()); if (unpack.n == 0) { lost.clear(); return false; } } catch (InterruptedException e) { return any; }
        }
        return any;
    }
    synchronized void rest(String of) { unpack.close(); if (made > 0) Native.note("[nxlaunch] companion: " + made + " drawings made for " + of + " in " + took / 1000000 + " ms"); made = 0; took = 0; }
    private static void save(File f, Bitmap b) throws IOException {
        if (b == null) return; File t = new File(f.getPath() + ".tmp"); try (FileOutputStream o = new FileOutputStream(t)) { b.compress(Bitmap.CompressFormat.WEBP_LOSSY, 92, o); } if (!t.renameTo(f)) { t.delete(); throw new IOException(f + " was not written"); }
    }
    /** A Yoshi is drawn white, for the game to give him the player's colour: here green, his shoes orange, as the book has him at first. m: his body in red, his shoes in green */
    static void dress(OrbitalsFiles.Pic c, OrbitalsFiles.Pic m) {
        if (m.w != c.w || m.h != c.h) return; for (int i = 0; i < c.px.length; i++) { int q = m.px[i], b = q >> 16 & 255, s = q >> 8 & 255, p = c.px[i]; if ((q & 255) > 250 || b + s < 8) continue; float t = Math.min(1, (b + s) / 255f), k = b / (float) (b + s); float[] dye = {k * 98 + (1 - k) * 236, k * 194 + (1 - k) * 122, k * 58 + (1 - k) * 44}; int o = p & 0xFF000000; for (int j = 0; j < 3; j++) { int at = 16 - 8 * j, v = p >> at & 255; o |= Math.round(v + (Math.min(255, v / 214f * dye[j]) - v) * t) << at; } c.px[i] = o; }
    }
    /** The book's drawing: the small picture's colours, spread, under the large one's lines (its red; green is where the wash lies, blue how light it is). {whole, lines}, or the small picture and null */
    static Bitmap[] compose(OrbitalsFiles.Pic c, OrbitalsFiles.Pic k) {
        if (k == null || k.w != k.h || k.w < SIDE) return new Bitmap[] {Bitmap.createBitmap(c.px, c.w, c.h, Bitmap.Config.ARGB_8888), null};
        int[] a = new int[SIDE * SIDE], b = new int[SIDE * SIDE]; float up = c.w / (float) SIDE; int n = k.w / SIDE;
        for (int y = 0; y < SIDE; y++) for (int x = 0; x < SIDE; x++) {
            int ink = 0; for (int v = 0; v < n; v++) for (int u = 0; u < n; u++) ink += k.px[(y * n + v) * k.w + x * n + u] >> 16 & 255; ink /= n * n;
            float fx = Math.max(0, (x + .5f) * up - .5f), fy = Math.max(0, (y + .5f) * up - .5f); int x0 = Math.min(c.w - 1, (int) fx), y0 = Math.min(c.h - 1, (int) fy), x1 = Math.min(c.w - 1, x0 + 1), y1 = Math.min(c.h - 1, y0 + 1); fx -= x0; fy -= y0;
            int[] p = {c.px[y0 * c.w + x0], c.px[y0 * c.w + x1], c.px[y1 * c.w + x0], c.px[y1 * c.w + x1]}; float[] m = {(1 - fx) * (1 - fy), fx * (1 - fy), (1 - fx) * fy, fx * fy}; float A = 0, R = 0, G = 0, B = 0;
            for (int i = 0; i < 4; i++) { float q = (p[i] >>> 24) * m[i]; A += q; R += (p[i] >> 16 & 255) * q; G += (p[i] >> 8 & 255) * q; B += (p[i] & 255) * q; } if (A > 0) { R /= A; G /= A; B /= A; }
            float s = ink / 255f, al = Math.max(A, ink); R += ((INK >> 16) - R) * s; G += ((INK >> 8 & 255) - G) * s; B += ((INK & 255) - B) * s;
            a[y * SIDE + x] = Math.round(al) << 24 | Math.round(R) << 16 | Math.round(G) << 8 | Math.round(B); b[y * SIDE + x] = ink << 24;
        }
        return new Bitmap[] {Bitmap.createBitmap(a, SIDE, SIDE, Bitmap.Config.ARGB_8888), Bitmap.createBitmap(b, SIDE, SIDE, Bitmap.Config.ARGB_8888)};
    }
}
