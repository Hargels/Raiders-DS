// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import java.io.File;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.HashMap;
import java.util.HashSet;
import java.util.Map;
import java.util.Set;

/**
 * Live state read directly from the player's ELDEN RING Tarnished Edition save files
 * (ER_____0000_userdata0000..0009 + ER_____0000_userdata0010). Pure Java, no Android imports.
 */
final class EldenState {
    int slot = -1;
    long mtime;
    String name = "";
    int level = 1;
    long runes, totalRunes;
    int secondsPlayed;
    int hp, maxHp, fp, maxFp, sp, maxSp;
    int vig, mnd, end, str, dex, intel, fai, arc;
    int scaduBlessing, reveredBlessing;

    // Location & map beacon
    int area, block, region, index;
    float x, y, z;
    boolean hasCoords;
    String realm = "M00", landId = "limgrave", placeLabel = "Limgrave";
    float mapU = 0.45f, mapV = 0.72f;

    // Flasks & key upgrade counts
    int crimsonCharges, ceruleanCharges, flaskPlus;
    int goldenSeedsHeld, sacredTearsHeld, scaduFragsHeld, reveredAshesHeld;
    int memoryStones, talismanPouches;

    // Smithing stone counts held (normal [1..8, Ancient], somber [1..9, Ancient])
    final int[] smithing = new int[9];
    final int[] somber = new int[10];

    // Auto-detected progress
    final Set<String> whetblades = new HashSet<>();
    final Set<String> bellBearings = new HashSet<>();
    final Set<String> greatRunesHeld = new HashSet<>();
    final Set<String> greatRunesRestored = new HashSet<>();
    final Set<String> autoBosses = new HashSet<>();

    // What is worn and held, as the game's own equipment page has it: left and right hand (three each, by turns: l1 r1 l2 r2 l3 r3), arrows and bolts, head, chest, arms, legs, talismans; -1 nothing
    final int[] hands = {-1, -1, -1, -1, -1, -1}, shots = {-1, -1, -1, -1}, armour = {-1, -1, -1, -1}, talismans = {-1, -1, -1, -1};
    /** Goods by number held; weapons with the step they are strengthened to (id + step), each once; armour */
    final Map<Integer, Integer> goods = new HashMap<>();
    final Set<Integer> weapons = new HashSet<>(), ownedArmour = new HashSet<>();
    /** Whether mapU / mapV are where the player stands. Not in a cave, a catacomb or the Roundtable, whose own numbers say nothing about the world outside */
    boolean onMap;
    /** The save itself with where its event bits begin (EldenFlags), 0 when they could not be reached; the grace last rested at, deaths, and where runes were lost (map numbers as area, block, region) */
    byte[] save; int flagsAt, lastGrace, deaths, lostRunes; int[] lostMap; float lostX, lostZ;
    boolean flag(int event) { return flagsAt > 0 && EldenFlags.on(save, flagsAt, event); }
    /** Set by the companion: brought to the world outside by the game's table, and where the lost runes are on the map */
    boolean placed; EldenWorld.Spot lost;
    /** Things put into the chest at a grace count as owned */
    final Set<Integer> chestGoods = new HashSet<>();

    // Owned item IDs for the Lore Compendium
    final Set<Integer> ownedGoods = new HashSet<>();
    final Set<Integer> ownedWeapons = new HashSet<>();
    final Set<Integer> ownedTalismans = new HashSet<>();
    final Set<Integer> ownedAshes = new HashSet<>();

    private static final int GAITEM_COUNT = 5120;
    private static final int NORMAL_INV_CAP = 2688;
    private static final int KEY_INV_CAP = 384;

    private static final Map<Integer, String> WHET_IDS = new HashMap<>();
    private static final Map<Integer, String> BELL_IDS = new HashMap<>();
    private static final Map<Integer, String> RUNE_DORMANT = new HashMap<>();
    private static final Map<Integer, String> RUNE_RESTORED = new HashMap<>();
    private static final Map<Integer, String> REM_BOSS = new HashMap<>();

    static {
        WHET_IDS.put(8970, "wb.iron");
        WHET_IDS.put(8971, "wb.redhot");
        WHET_IDS.put(8972, "wb.sanct");
        WHET_IDS.put(8973, "wb.glint");
        WHET_IDS.put(8974, "wb.black");

        BELL_IDS.put(8951, "bb.smith1");
        BELL_IDS.put(8952, "bb.smith2");
        BELL_IDS.put(8953, "bb.smith3");
        BELL_IDS.put(8954, "bb.smith4");
        BELL_IDS.put(8955, "bb.somber1");
        BELL_IDS.put(8956, "bb.somber2");
        BELL_IDS.put(8957, "bb.somber3");
        BELL_IDS.put(8958, "bb.somber4");
        BELL_IDS.put(8959, "bb.somber5");
        BELL_IDS.put(8960, "bb.glove1");
        BELL_IDS.put(8961, "bb.glove2");
        BELL_IDS.put(8962, "bb.glove3");
        BELL_IDS.put(8963, "bb.ghost1");
        BELL_IDS.put(8964, "bb.ghost2");
        BELL_IDS.put(8965, "bb.ghost3");

        RUNE_DORMANT.put(8148, "stormveil.godrick");
        RUNE_DORMANT.put(8149, "caelid.radahn");
        RUNE_DORMANT.put(8150, "leyndell.morgott");
        RUNE_DORMANT.put(8151, "volcano.rykard");
        RUNE_DORMANT.put(8152, "mohgwyn.mohg");
        RUNE_DORMANT.put(8153, "haligtree.malenia");
        RUNE_DORMANT.put(10080, "academy.rennala");

        RUNE_RESTORED.put(191, "stormveil.godrick");
        RUNE_RESTORED.put(192, "caelid.radahn");
        RUNE_RESTORED.put(193, "leyndell.morgott");
        RUNE_RESTORED.put(194, "volcano.rykard");
        RUNE_RESTORED.put(195, "mohgwyn.mohg");
        RUNE_RESTORED.put(196, "haligtree.malenia");
        RUNE_RESTORED.put(10080, "academy.rennala");

        REM_BOSS.put(2950, "stormveil.godrick");
        REM_BOSS.put(2951, "caelid.radahn");
        REM_BOSS.put(2952, "leyndell.morgott");
        REM_BOSS.put(2953, "volcano.rykard");
        REM_BOSS.put(2954, "haligtree.malenia");
        REM_BOSS.put(2955, "mohgwyn.mohg");
        REM_BOSS.put(2956, "farum.maliketh");
        REM_BOSS.put(2957, "ashen.hoarah");
        REM_BOSS.put(2958, "farum.placidusax");
        REM_BOSS.put(2959, "academy.rennala");
        REM_BOSS.put(2960, "deeproot.fortissax");
        REM_BOSS.put(2961, "mountaintops.firegiant");
        REM_BOSS.put(2962, "siofra.regal");
        REM_BOSS.put(2964, "ainsel.astel");
        REM_BOSS.put(2002900, "scadu.gaius");
        REM_BOSS.put(2002901, "scadu.messmer");
        REM_BOSS.put(2002902, "scadu.scadutree");
        REM_BOSS.put(2002903, "gravesite.rellana");
        REM_BOSS.put(2002904, "rauh.romina");
        REM_BOSS.put(2002905, "gravesite.dancinglion");
        REM_BOSS.put(2002907, "enirilim.consort");
        REM_BOSS.put(2002908, "abyss.midra");
        REM_BOSS.put(2002909, "fingers.metyr");
        REM_BOSS.put(2002910, "cerulean.putrescent");
    }

    /** Pick the newest active save slot file in savesDir without reading its bytes yet. */
    static File activeSlotFile(File savesDir) {
        if (savesDir == null || !savesDir.isDirectory()) return null;
        File best = null;
        long bestMtime = -1;
        // Prefer active slots from userdata0010 when available, otherwise newest non-zero slot.
        byte[] meta = null;
        File f10 = new File(savesDir, "ER_____0000_userdata0010");
        if (f10.isFile() && f10.length() >= 0x1960) {
            try { meta = Files.readAllBytes(f10.toPath()); } catch (IOException ignored) {}
        }
        for (int i = 0; i < 10; i++) {
            File f = new File(savesDir, String.format("ER_____0000_userdata000%d", i));
            if (!f.isFile() || f.length() < 0x40000) continue;
            if (meta != null && meta.length > 0x1954 + i && meta[0x1954 + i] == 0) continue;
            long mt = f.lastModified();
            if (mt > bestMtime) { bestMtime = mt; best = f; }
        }
        return best;
    }

    /** Read the active save slot from savesDir, or null if no character save exists yet. */
    static EldenState read(File savesDir) {
        File slotFile = activeSlotFile(savesDir);
        if (slotFile == null) return null;
        int slotIdx = slotFile.getName().charAt(slotFile.getName().length() - 1) - '0';
        try {
            byte[] slotBytes = Files.readAllBytes(slotFile.toPath());
            byte[] metaBytes = null;
            File f10 = new File(savesDir, "ER_____0000_userdata0010");
            if (f10.isFile() && f10.length() >= 0x1A00) {
                try { metaBytes = Files.readAllBytes(f10.toPath()); } catch (IOException ignored) {}
            }
            EldenState s = parse(slotBytes, metaBytes, slotIdx);
            if (s != null) s.mtime = slotFile.lastModified();
            return s;
        } catch (IOException ignored) {
            return null;
        }
    }

    /** Parse a single ER_____0000_userdata000X slot buffer (plus optional userdata0010 profile summary). */
    static EldenState parse(byte[] d, byte[] meta, int slotIdx) {
        if (d == null || d.length < 0x40000) return null;
        ByteBuffer b = ByteBuffer.wrap(d).order(ByteOrder.LITTLE_ENDIAN);
        int ver = b.getInt(0);
        if (ver < 80 || ver > 1000) return null;

        EldenState s = new EldenState();
        s.slot = slotIdx;
        s.index = d[4] & 0xFF;
        s.region = d[5] & 0xFF;
        s.block = d[6] & 0xFF;
        s.area = d[7] & 0xFF;

        // 1. Walk GaitemMap (5120 entries starting at 0x20)
        int off = 0x20;
        Map<Integer, Integer> gaitems = new HashMap<>(512);
        for (int i = 0; i < GAITEM_COUNT; i++) {
            if (off + 8 > d.length) return null;
            int handle = b.getInt(off);
            int itemId = b.getInt(off + 4);
            off += 8;
            if (handle != 0) {
                int kind = (handle >>> 28) & 0xF;
                if (kind == 8) off += 13;
                else if (kind == 9) off += 8;
                gaitems.put(handle, itemId);
            }
        }
        int pgd = off;
        if (pgd + 0x3B0 > d.length) return null;

        // 2. PlayerGameData (starts at pgd)
        s.hp = b.getInt(pgd + 0x0C);
        s.maxHp = b.getInt(pgd + 0x10);
        s.fp = b.getInt(pgd + 0x14);
        s.maxFp = b.getInt(pgd + 0x18);
        s.sp = b.getInt(pgd + 0x24);
        s.maxSp = b.getInt(pgd + 0x28);

        s.vig = b.getInt(pgd + 0x34);
        s.mnd = b.getInt(pgd + 0x38);
        s.end = b.getInt(pgd + 0x3C);
        s.str = b.getInt(pgd + 0x40);
        s.dex = b.getInt(pgd + 0x44);
        s.intel = b.getInt(pgd + 0x48);
        s.fai = b.getInt(pgd + 0x4C);
        s.arc = b.getInt(pgd + 0x50);

        s.level = Math.max(1, Math.min(EldenLands.MOST, b.getInt(pgd + 0x60)));
        s.runes = b.getInt(pgd + 0x64) & 0xFFFFFFFFL;
        s.totalRunes = b.getInt(pgd + 0x68) & 0xFFFFFFFFL;
        s.name = readUtf16(d, pgd + 0x94, 32);

        // Scadutree / Revered Spirit Ash blessing levels (ER 1.12+)
        int scaduB = d[pgd + 0xFC] & 0xFF;
        int revB = d[pgd + 0xFD] & 0xFF;
        if (scaduB <= 20) s.scaduBlessing = scaduB;
        if (revB <= 10) s.reveredBlessing = revB;

        // Play time from userdata0010 ProfileSummary[slot]
        if (meta != null && slotIdx >= 0 && slotIdx < 10) {
            int ps = 0x195E + slotIdx * 0x24C;
            if (ps + 0x34 <= meta.length) {
                ByteBuffer mb = ByteBuffer.wrap(meta).order(ByteOrder.LITTLE_ENDIAN);
                int sec = mb.getInt(ps + 0x26);
                if (sec >= 0 && sec < 100_000_000) s.secondsPlayed = sec;
                if (s.name.isEmpty()) s.name = readUtf16(meta, ps, 32);
            }
        }

        // What is worn: 22 numbers, before the same again as handles and the inventory (EquippedItemsItemIds)
        int eq = pgd + 0x2F4;
        for (int i = 0; i < 6; i++) s.hands[i] = worn(b.getInt(eq + 4 * i), BARE);
        for (int i = 0; i < 4; i++) { s.shots[i] = worn(b.getInt(eq + 24 + 4 * i), -1); s.armour[i] = worn(b.getInt(eq + 48 + 4 * i), -1); s.talismans[i] = worn(b.getInt(eq + 68 + 4 * i), -1); }
        // 3. EquipInventoryData: Normal (2688 * 12) + Key (384 * 12)
        int normOff = pgd + 0x3A8;
        parseInventory(b, normOff, NORMAL_INV_CAP, gaitems, s);
        int keyOff = normOff + NORMAL_INV_CAP * 12 + 4;
        if (keyOff + KEY_INV_CAP * 12 <= d.length) {
            parseInventory(b, keyOff, KEY_INV_CAP, gaitems, s);
        }

        // 3b. On to the event bits: every piece between has a known size or says its own
        try { s.walk(d, b, pgd + 0x3A4 + 0x9010, gaitems); } catch (IndexOutOfBoundsException e) { s.flagsAt = 0; }

        // 4. Locate PlayerCoordinates after "CHR " / "MOEG" / "FOEG" / RendMan blocks
        int chrPos = findMagic(d, (byte) 'C', (byte) 'H', (byte) 'R', (byte) ' ', 0x180000);
        if (chrPos >= 4) {
            int p = chrPos - 4;
            boolean ok = true;
            for (int step = 0; step < 4; step++) {
                if (p + 4 > d.length) { ok = false; break; }
                int sz = b.getInt(p);
                if (sz < 0 || sz > 0x100000 || p + 4 + sz > d.length) { ok = false; break; }
                p += 4 + sz;
            }
            if (ok && p + 16 <= d.length) {
                float cx = b.getFloat(p), cy = b.getFloat(p + 4), cz = b.getFloat(p + 8);
                int mi = d[p + 12] & 0xFF, mr = d[p + 13] & 0xFF, mb = d[p + 14] & 0xFF, ma = d[p + 15] & 0xFF;
                if (Float.isFinite(cx) && Float.isFinite(cy) && Float.isFinite(cz) && ma > 0 && ma < 100) {
                    s.x = cx; s.y = cy; s.z = cz;
                    s.index = mi; s.region = mr; s.block = mb; s.area = ma;
                    s.hasCoords = true;
                }
            }
        }

        resolveLocation(s);
        return s;
    }

    private void walk(byte[] d, ByteBuffer b, int o, Map<Integer, Integer> gaitems) {
        o += 0x74 + 0x8C + 0x18; int n = b.getInt(o); if (n < 0 || n > 4096) return; o += 4 + 8 * n + 0x9C + 0xC + 0x12F;   // spells, items at hand, gestures, shots, what is worn, tears, the face
        for (int part = 0, at = o + 4; part < 2; at += 0x780 * 12 + 4, part++) for (int i = 0; i < (part == 0 ? 0x780 : 0x80); i++) {   // the chest
            int h = b.getInt(at + 12 * i), q = b.getInt(at + 12 * i + 4), kind = h >>> 28; if (h == 0 || q <= 0) continue; Integer id = gaitems.get(h);
            if (kind == 0xB) chestGoods.add(h & 0x0FFFFFFF); else if (kind == 0xA) ownedTalismans.add(h & 0x0FFFFFFF); else if (id != null && kind == 8 && id != BARE) ownedWeapons.add(id / 100 * 100); else if (id != null && kind == 9) ownedArmour.add(id & 0x0FFFFFFF); else if (id != null && kind == 0xC) ownedAshes.add(id & 0x0FFFFFFF);
        }
        o += 0x6010 + 0x100; n = b.getInt(o); if (n < 0 || n > 4096) return; o += 4 + 4 * n + 0x28;   // gestures known, regions, the horse
        boolean lost = false; int at = -1;   // the lost runes: there or not, the menu's own piece after them says which (its size is always the same)
        for (int has = 1; has >= 0 && at < 0; has--) { int q = o + 1 + has * 0x44 + 8; if (b.getShort(q) == 0 && b.getInt(q + 4) == 0x1000) { at = q; lost = has == 1; } }
        if (at < 0) return;
        if (lost && b.getInt(o + 1 + 0x34) > 0) { lostRunes = b.getInt(o + 1 + 0x34); lostX = b.getFloat(o + 1); lostZ = b.getFloat(o + 9); int m = o + 1 + 0x38; lostMap = new int[] {d[m + 3] & 255, d[m + 2] & 255, d[m + 1] & 255}; }
        at += 8 + 0x1000 + 0x34 + 0x1B588; if (b.getShort(at) != 174) return; at += 8 + b.getInt(at + 4) + 3; deaths = b.getInt(at); lastGrace = b.getInt(at + 13); at += 0x1A;
        if (at + EldenFlags.BYTES < d.length && d[at + EldenFlags.BYTES] == 0) { save = d; flagsAt = at; }
    }
    private static final int BARE = 110000;   // (the hand itself is a weapon to the game)
    private static int worn(int id, int none) { int v = id & 0x0FFFFFFF; return id == -1 || id == 0 || v == none || v == 0x0FFFFFFF ? -1 : v; }

    private static void parseInventory(ByteBuffer b, int start, int cap, Map<Integer, Integer> gaitems, EldenState s) {
        int lim = b.limit();
        for (int i = 0; i < cap; i++) {
            int o = start + i * 12;
            if (o + 12 > lim) break;
            int h = b.getInt(o);
            int qty = b.getInt(o + 4);
            if (h == 0 || qty <= 0) continue;
            int kind = (h >>> 28) & 0xF;
            if (kind == 0xB) {
                int id = h & 0x0FFFFFFF;
                s.ownedGoods.add(id); s.goods.merge(id, qty, Integer::sum);
                recordGood(id, qty, s);
            } else if (kind == 0x8) {
                Integer wid = gaitems.get(h);
                if (wid != null && wid > 0 && wid != BARE) { s.ownedWeapons.add((wid / 100) * 100); s.weapons.add(wid); }
            } else if (kind == 0x9) {
                Integer pid = gaitems.get(h); if (pid != null) s.ownedArmour.add(pid & 0x0FFFFFFF);
            } else if (kind == 0xA) {
                s.ownedTalismans.add(h & 0x0FFFFFFF);
            } else if (kind == 0xC) {
                Integer aid = gaitems.get(h);
                if (aid != null) s.ownedAshes.add(aid & 0x0FFFFFFF);
            }
        }
    }

    private static void recordGood(int id, int qty, EldenState s) {
        if (id == 10010) s.goldenSeedsHeld += qty;
        else if (id == 10020) s.sacredTearsHeld += qty;
        else if (id == 2010000) s.scaduFragsHeld += qty;
        else if (id == 2010100) s.reveredAshesHeld += qty;
        else if (id == 10030) s.memoryStones += qty;
        else if (id == 10040) s.talismanPouches += qty;
        else if (id >= 1000 && id <= 1025) {
            s.crimsonCharges += qty;
            s.flaskPlus = Math.max(s.flaskPlus, (id - 1000) / 2);
        } else if (id >= 1050 && id <= 1075) {
            s.ceruleanCharges += qty;
            s.flaskPlus = Math.max(s.flaskPlus, (id - 1050) / 2);
        } else if (id >= 10100 && id <= 10107) s.smithing[id - 10100] += qty;
        else if (id == 10140) s.smithing[8] += qty;
        else if (id >= 10160 && id <= 10167) s.somber[id - 10160] += qty;
        else if (id == 10200) s.somber[8] += qty;
        else if (id == 10168) s.somber[9] += qty;

        String wb = WHET_IDS.get(id);
        if (wb != null) s.whetblades.add(wb);
        String bb = BELL_IDS.get(id);
        if (bb != null) s.bellBearings.add(bb);
        String rd = RUNE_DORMANT.get(id);
        if (rd != null) { s.greatRunesHeld.add(rd); s.autoBosses.add(rd); }
        String rr = RUNE_RESTORED.get(id);
        if (rr != null) { s.greatRunesHeld.add(rr); s.greatRunesRestored.add(rr); s.autoBosses.add(rr); }
        String rb = REM_BOSS.get(id);
        if (rb != null) s.autoBosses.add(rb);
    }

    /** Map Elden Ring's (area, block, region, x, z) into our stitched map realm, region ID, label, and normalized (u, v). */
    private static void resolveLocation(EldenState s) {
        // The painting: 256 of the world's lengths a square of the grid; its left edge at 27.5 squares, its upper one at 64.5, 45 of them across the nine tiles, the same in both worlds
        if (s.area == 60 || s.area == 61) {
            boolean over = s.area == 60; s.realm = over ? "M00" : "M10"; s.onMap = true;
            s.mapU = EldenLands.across(s.block + (s.hasCoords ? s.x / 256f + 0.5f : 0.5f)); s.mapV = EldenLands.down(s.region + (s.hasCoords ? s.z / 256f + 0.5f : 0.5f));
            s.landId = nearestPin(s.realm, s.mapU, s.mapV, over ? "limgrave" : "gravesite");
            EldenLands.Land l = EldenLands.LANDS.get(s.landId); s.placeLabel = l != null ? l.name : over ? "The Lands Between" : "The Land of Shadow"; return;
        }
        // Legacy dungeons & underground areas
        String land = "limgrave", label = null;
        switch (s.area) {
            case 10:
                if (s.block == 0) { land = "stormveil"; label = "Stormveil Castle"; }
                else { land = "limgrave"; label = "Chapel of Anticipation"; }
                break;
            case 11:
                if (s.block == 5) { land = "ashen"; label = "Leyndell, Ashen Capital"; }
                else if (s.block == 10) { land = "leyndell"; label = "Roundtable Hold"; }
                else { land = "leyndell"; label = "Leyndell, Royal Capital"; }
                break;
            case 12:
                if (s.block == 1 || s.block == 4) { land = "ainsel"; label = s.block == 4 ? "Lake of Rot" : "Ainsel River"; }
                else if (s.block == 3) { land = "deeproot"; label = "Deeproot Depths"; }
                else if (s.block == 5) { land = "mohgwyn"; label = "Mohgwyn Palace"; }
                else { land = "siofra"; label = "Siofra River"; }
                break;
            case 13: land = "farum"; label = "Crumbling Farum Azula"; break;
            case 14: land = "academy"; label = "Academy of Raya Lucaria"; break;
            case 15: land = "haligtree"; label = "Miquella's Haligtree"; break;
            case 16: land = "volcano"; label = "Volcano Manor"; break;
            case 18: land = "limgrave"; label = "Stranded Graveyard"; break;
            case 19: land = "ashen"; label = "Elden Throne"; break;
            case 20:
                if (s.block == 1) { land = "enirilim"; label = "Enir-Ilim"; }
                else { land = "gravesite"; label = "Belurat, Tower Settlement"; }
                break;
            case 21: land = "scadu"; label = "Shadow Keep"; break;
            case 22: land = "cerulean"; label = "Stone Coffin Fissure"; break;
            case 25: land = "fingers"; label = "Finger Ruins"; break;
            case 28: land = "abyss"; label = "Midra's Manse"; break;
            default:
                s.landId = ""; s.placeLabel = s.area >= 30 && s.area < 60 ? "Below the ground" : "The Lands Between"; return;   // (a cave, a catacomb, a tunnel: which land it is under is not in the save)
        }
        s.onMap = !(s.area == 11 && s.block == 10);
        s.landId = land;
        EldenLands.Pin pin = EldenLands.PINS.get(land);
        if (pin != null) { s.realm = pin.realm; s.mapU = pin.x; s.mapV = pin.y; }
        if (s.area == 18) { s.mapU = EldenLands.across(42.4f); s.mapV = EldenLands.down(36.3f); }
        if (s.area == 10 && s.block != 0) { s.mapU = EldenLands.across(40.7f); s.mapV = EldenLands.down(35.2f); }
        EldenLands.Land l = EldenLands.LANDS.get(land);
        s.placeLabel = label != null ? label : (l != null ? l.name : "The Lands Between");
    }

    private static String nearestPin(String realm, float u, float v, String fallback) {
        String best = fallback;
        float bestD = Float.MAX_VALUE;
        for (EldenLands.Pin p : EldenLands.PINS.values()) {
            if (!realm.equals(p.realm)) continue;
            float dx = p.x - u, dy = p.y - v;
            float d2 = dx * dx + dy * dy;
            if (d2 < bestD) { bestD = d2; best = p.landId; }
        }
        return best;
    }

    private static int findMagic(byte[] d, byte a, byte b, byte c, byte e, int from) {
        for (int i = Math.max(0, from); i <= d.length - 4; i++) {
            if (d[i] == a && d[i + 1] == b && d[i + 2] == c && d[i + 3] == e) return i;
        }
        return -1;
    }

    private static String readUtf16(byte[] d, int off, int maxBytes) {
        int end = off;
        int lim = Math.min(d.length - 1, off + maxBytes);
        while (end < lim && (d[end] != 0 || d[end + 1] != 0)) end += 2;
        if (end <= off) return "";
        return new String(d, off, end - off, StandardCharsets.UTF_16LE).trim();
    }

    private static float clamp(float v, float lo, float hi) { return Math.max(lo, Math.min(hi, v)); }

    /** Format play time as "Xh Ym" or "Ym Zs". */
    String playTime() {
        int t = Math.max(0, secondsPlayed);
        if (t >= 3600) return (t / 3600) + "h " + ((t / 60) % 60) + "m";
        if (t >= 60) return (t / 60) + "m " + (t % 60) + "s";
        return t + "s";
    }
}
