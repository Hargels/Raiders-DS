// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Typeface;
import android.util.LruCache;
import java.io.File;
import java.io.IOException;
import java.nio.file.Files;
import java.util.HashSet;
import java.util.Set;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * What makes the companion of Splatoon Raiders look like the game: its letters and its pictures of places, Salmonids, relics and gadgets, read out of the player's own copy while the game
 * runs and kept in this app's cache; none of it is in the app, which only knows what the game calls them. A picture is read when a screen first shows it.
 */
final class RaidersArt {
    interface Pictures { Bitmap get(String path, int wide); }
    /** The pieces the game's own menus are made of: the file, then each piece and how wide at most. The plain ones are white, to be coloured */
    private static final Object[][] WANT = {
        {"TabDungeonList_00", "TabCmn_00", 420, "WorldMapIcon_00", 160, "ExplorationBot_10", 160}, {"CmnHeader_00", "CmnHeaderTab_00", 900, "PrintTexture", 256}, {"CampShip_CollectionEnemyMenu_00", "CampShipBG_02", 1240}, {"CollectionEnemyIcon_00", "CmnBtnBase_00", 300},
        {"CampShip_CollectionEnemy_00", "EnemyWindow_00", 200, "EnemyWindow_01", 200, "EnemyWindow_02", 200, "EnemyWindow_03", 200}, {"BtnWdmDungeonList_00", "WdmListBase_00", 1100, "WdmListBase_01", 408, "WdmListBase_02", 204, "Check_00", 128}, {"IconDanger_00", "IconDanger_00", 160},
        {"IconRelicPower_00", "AffixRelicBase_CommonRelic_00", 160, "AffixRelicBase_AgilityRelic_00", 160, "AffixRelicBase_StrengthRelic_00", 160, "AffixRelicBase_TechniqueRelic_00", 160, "AffixRelicBase_LastRelic_00", 160},
        {"WdmMapPointStage_00", "MenuBase_00", 1000, "PicBase_01", 1000, "Screw_00", 80, "NetTape_01", 362, "StickerPattern_10", 300, "PatternCollage_01", 400}, {"WdmDungeonList_00", "WindowCorner_00", 150, "WindowCorner_01", 150, "WindowCorner_02", 150, "WindowCorner_03", 150},
        {"WdmIconScrap_00", "Scrap_00", 160}, {"WdmIconCompass_00", "Compass_00", 160, "Compass_01", 160}, {"CollectionGaugeList_00", "IconComplete_00", 160}, {"WdmIconReward_00", "Coin_00", 160, "WorldMapIcon_17", 160}, {"BtnCampShipMenuCollection_00", "CampBtn_18", 160, "CampBtn_06", 160}};
    /** The pieces by name; empty until they are read. A screen draws plain shapes for what is missing */
    volatile java.util.Map<String, Bitmap> piece = java.util.Collections.emptyMap();
    /** Some seconds the first time, the cache's copy after that. Off the main thread */
    void pieces(File cache) {
        File d = LookCache.dir(cache, "raiders-1"), kept = new File(d, "pieces-2"), tmp = new File(d, "tmp-pieces"); long t = System.nanoTime(); java.util.Map<String, Bitmap> m = LookCache.read(kept); int all = 0;
        if (m == null) { m = new java.util.LinkedHashMap<>(); for (Object[] w : WANT) { Object[][] q = new Object[w.length / 2][]; for (int i = 0; i < q.length; i++) q[i] = new Object[] {w[1 + 2 * i], w[2 + 2 * i]}; all += q.length; m.putAll(AstcDecoder.pictures("Layout/" + w[0] + ".Nin_Ounce_NVN2.blarc.zs", tmp, q)); } tmp.delete(); if (m.size() == all) try { LookCache.save(kept, m); } catch (IOException | RuntimeException e) { Native.note("[nxlaunch] companion: the look's cache: " + e.getMessage()); } Native.note("[nxlaunch] companion: the game's own look: " + m.size() + " of " + all + " pieces in " + (System.nanoTime() - t) / 1000000 + " ms"); }
        piece = m;
    }
    private static final String FONTS = "Font/Font.Nin_Ounce_NVN2.bfarc.zs#scft/"; private static final String[] FACE = {"NinDev-Treasure_00", "SpMain"};
    /** The game's own large letters (Latin only) and its text; null until they are read, or when they can't be */
    volatile Typeface big, body; private final Pictures from; private final Runnable came; private final LruCache<String, Bitmap> near = new LruCache<String, Bitmap>(32 << 20) { @Override protected int sizeOf(String k, Bitmap b) { return b.getByteCount(); } };
    private final Set<String> asked = new HashSet<>(), without = new HashSet<>(); private final ExecutorService load = Executors.newSingleThreadExecutor(q -> { Thread t = new Thread(q, "raiders-art"); t.setDaemon(true); t.setPriority(Thread.MIN_PRIORITY); return t; });

    /** came: run on the loading thread after a picture is there */
    RaidersArt(Pictures from, Runnable came) { this.from = from; this.came = came; }
    static RaidersArt of(Context c, Runnable came) { Context a = c.getApplicationContext(); return new RaidersArt((p, w) -> AstcDecoder.sheet(a, p, w), came); }

    /** The game's letters; false when its files are not open yet. Off the main thread */
    boolean letters(File cache) {
        File d = LookCache.dir(cache, "raiders-1"), tmp = new File(d, "tmp"); int n = 0;
        for (int i = 0; i < FACE.length; i++) {
            File o = new File(d, FACE[i] + ".otf");
            try { if (!o.isFile()) { if (Native.gameUnpack(FONTS + FACE[i] + ".bfotf", tmp.getPath()) <= 0) throw new IOException("not there"); LookCache.write(o, GameFont.bfttf(Files.readAllBytes(tmp.toPath()))); } Typeface t = Typeface.createFromFile(o); if (i == 0) big = t; else body = t; n++; }
            catch (IOException | RuntimeException e) { o.delete(); Native.note("[nxlaunch] companion: the letters " + FACE[i] + ": " + e.getMessage()); }
        }
        tmp.delete(); return n > 0;
    }
    static String place(String id) { return "UI/Tex/Dungeon/" + id + "_crop.bntx.zs"; }
    static String foe(String id) { return "UI/Tex/Enemy/" + id + ".bntx.zs"; }
    /** As its research page shows it: large, and its tile */
    static String sheet(String id) { return "UI/Tex/EnemyCollectionL/" + page(id) + "_Collection.bntx.zs"; }
    static String tile(String id) { return "UI/Tex/EnemyCollectionS/" + page(id) + "_Collection.bntx.zs"; }
    private static String page(String id) { return id.equals("SakeLast1") ? "SakeLast" : id.equals("SakeBossSecret") ? "SakeSecret" : id; }
    static String drop(String id) { return "UI/Tex/EnemyMaterial/" + id + ".bntx.zs"; }
    static String relic(String id) { return "UI/Tex/Relic/" + id + ".bntx.zs"; }
    static String gadget(String id) { return "UI/Tex/Gadget/" + id + ".bntx.zs"; }
    static String weapon(String id) { return "UI/Tex/Weapon/" + id + ".bntx.zs"; }
    static String reward(RaidersWords.Reward r) { switch (r.what) { case "relic": return relic(r.key); case "gadget": return gadget(r.key); case "weapon": return weapon(r.key); case "material": return drop(r.key); default: return null; } }

    /** The picture when it is there; null otherwise, and it is on its way unless the game has none. On the main thread */
    Bitmap pic(String path, int wide) {
        if (path == null) return null; Bitmap b = near.get(path); if (b != null) return b; synchronized (asked) { if (without.contains(path) || !asked.add(path)) return null; }
        load.execute(() -> { Bitmap p = null; try { p = from.get(path, wide); } catch (Throwable e) { Native.note("[nxlaunch] companion: " + path + ": " + e); } if (p != null) near.put(path, p); synchronized (asked) { asked.remove(path); if (p == null) without.add(path); } if (p != null) came.run(); }); return null;
    }
    void close() { load.shutdownNow(); }
}
