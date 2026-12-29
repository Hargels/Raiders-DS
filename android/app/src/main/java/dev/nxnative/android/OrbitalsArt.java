// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Typeface;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.Arrays;
import java.util.Collections;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.Map;
import java.util.Set;

/**
 * What makes Orbitals' companion look like the game: its letters and the pieces of its menus and its screens, read out of the player's own copy while the game runs (OrbitalsFiles, the packed parts through
 * the game's own decoder in a process of its own, OodleService) and kept in this app's cache; none of it is in the app, which only knows the files' names. A screen draws its own shapes for what is missing.
 */
final class OrbitalsArt {
    static OrbitalsArt ready;   // what this process has already
    private static final int CACHE = 2;   // counts up when what is kept changes
    static final String FACE = "Orbitals-Regular", DIGITS = "Orbitals-Digital-Regular", LOUD = "DelaGothicOne-Regular", PLAIN = "Orbitals-Light";
    /** A picture's file, and how large its longer side is kept */
    static final Object[][] WANT = {
        {"T_UI_SDFIcon_Maki", 256}, {"T_UI_SDFIcon_Omura", 256}, {"T_UI_SDFIcon_Maki_02", 256}, {"T_UI_SDFIcon_Omura_02", 256}, {"T_PlayerIcon_Maki", 128}, {"T_PlayerIcon_Omura", 128}, {"T_PlayerIcon_Arrow", 128},
        {"T_UI_SDFIcon_BeamCannon", 256}, {"T_UI_SDFIcon_LiquidLauncher", 256}, {"T_UI_SDFIcon_ScparHook", 256}, {"T_UI_SDFIcon_SpiritJug", 256}, {"T_UI_SDFIcon_Tools", 256}, {"T_UI_SDFIcon_ShipOutline", 256}, {"T_UI_SDFIcons_Ship", 512},
        {"T_UI_SDFIcon_Warning", 256}, {"T_UI_SDFIcon_Target", 256}, {"T_UI_SDFIcon_Crown", 256}, {"T_UI_SDFIcon_Crown_02", 256}, {"T_UI_SDFIcon_Timer", 256}, {"T_UI_SDFIcon_Shuffle", 256}, {"T_UI_SDFIcon_Cross", 256}, {"T_UI_SDFIcon_Bridge", 256}, {"T_UI_SDFIcon_Repeat", 256},
        {"T_UI_SDFIcon_NS2Joycon", 256}, {"T_UI_SDFIcon_NS2ProController", 256}, {"T_UI_SDFIcon_GenericController", 256}, {"T_UI_SDF_Star_Bullet", 256}, {"T_UI_Star", 256},
        {"T_UI_SDFIcon_MiniGame_CapyCatch", 256}, {"T_UI_SDFIcon_MiniGame_JumpRope_01", 256}, {"T_UI_SDFIcon_MiniGame_LaserTag", 256}, {"T_UI_SDFIcon_MiniGame_DroneDefence", 256}, {"T_UI_SDFIcon_MiniGame_ButtonPuzzle", 256}, {"T_UI_SDFIcon_MiniGame_SpaceBattle_01", 256}, {"T_UI_SDFIcon_MiniGame_Whack-a-mole_01", 256}, {"T_UI_SDFIcon_MiniGame_Console", 256},
        {"T_UI_Minigame_LaserTag", 512}, {"T_UI_Minigame_CapyCatch", 512}, {"T_UI_Minigame_Rhythm", 512}, {"T_UI_Minigame_SpaceBattle", 512}, {"T_UI_Minigame_Mole", 512}, {"T_UI_Minigame_Button", 512}, {"T_UI_Minigame_LaserTower", 512},
        {"T_UI_Minigames_PortraitIcons_Maki_Fb", 1024}, {"T_UI_Minigames_PortraitIcons_Omura_Fb", 1024}, {"T_UI_Minigames_PortraitIcons_Kinakoko_Fb", 512}, {"T_UI_Minigames_PortraitIcons_Capytan_Fb", 512}, {"T_UI_Minigames_PortraitIcons_Jaga_Fb", 512}, {"T_UI_Minigames_PortraitIcons_MrsPonPon_Fb", 512}, {"T_UI_Minigames_PortraitIcons_Hiroto_Fb", 512}, {"T_UI_Minigames_PortraitIcons_Togen_Fb", 512},
        {"T_UI_HUD_Objectives", 1024}, {"T_UI_HUD_ObjectiveMarker_Flipbooks", 1024}, {"T_UI_Hud_Spritesheet_01", 2048}, {"T_UI_HUD_ShipAbilities", 1024}, {"T_UI_HUD_EmoteWheel", 1024}, {"T_UI_DialogueBox_Side", 1024}, {"T_UI_DialogueBox_Side_Maki", 1024}, {"T_UI_Arrivals_All", 2048}, {"T_UI_BackPack_Titles_JP", 1024},
        {"T_UI_CharacterSelect_Maki_Base", 1024}, {"T_UI_CharacterSelect_Omura_Base", 1024}, {"T_UI_OrbitalsLogo", 1024}, {"T_UI_MenuBackground_Layer00", 1280}, {"T_UI_Skybox_Blur", 1024}, {"T_UI_Pause_Utility01", 1024}, {"T_UI_Pause_Utility02", 1024}, {"T_UI_ChapterSelect_PlayersShip", 1024},
        {"T_UI_ShipSkin_Icon01_StormLotus", 256}, {"T_UI_ShipSkin_Icon02_TriSystem", 256}, {"T_UI_Noise", 512}, {"T_UI_Settings_Kinakoko_Game_FB", 1024}, {"T_UI_ParkingSlot_BG_FB", 1024}, {"T_NPCFace_Happy", 256},
    };
    volatile Typeface face, digits, loud, plain; volatile Map<String, Bitmap> pic = Collections.emptyMap();

    /** The game's own decoder over two pipes: {packed length, raw length, bytes} to it, {raw length, bytes} back */
    static final class Decoder implements OrbitalsFiles.Unpack, AutoCloseable {
        private final Context c; private final File pack, log; private final String id; private OodleService.Host host; private FileOutputStream ask; private FileInputStream answer; int n;
        Decoder(Context c, String id, File pack, File log) { this.c = c; this.id = id; this.pack = pack; this.log = log; }
        @Override public byte[] block(byte[] p, int raw) throws IOException {
            if (host == null) { host = OodleService.Host.start(c, id, pack, log); ask = new FileOutputStream(host.ask()); answer = new FileInputStream(host.answer()); }
            ask.write(ByteBuffer.allocate(16 + p.length).order(ByteOrder.LITTLE_ENDIAN).putLong(p.length).putLong(raw).put(p).array()); long got = ByteBuffer.wrap(all(8)).order(ByteOrder.LITTLE_ENDIAN).getLong(); if (got != raw) throw new IOException("the decoder refused a block (" + got + ")"); n++; return all(raw);
        }
        private byte[] all(int n) throws IOException { byte[] b = new byte[n]; for (int at = 0; at < n; ) { int k = answer.read(b, at, n - at); if (k <= 0) throw new IOException("the decoder stopped"); at += k; } return b; }
        @Override public void close() { if (host != null) host.close(); host = null; }
    }

    /** From the cache, or out of the game's files, some seconds once. Not on the main thread; null when nothing could be read. A folder `art` in the game's temp folder gets every picture and font as it is (for whoever works on the companion) */
    static synchronized OrbitalsArt load(Context c, String titleId) {
        if (ready != null) return ready; OrbitalsArt a = new OrbitalsArt(); File d = LookCache.dir(c.getCacheDir(), "orb-" + CACHE), kept = new File(d, "pieces"), ext = c.getExternalFilesDir(null), show = new File(ext, "temp/" + titleId + "/art"); boolean dump = show.isDirectory() && show.list().length == 0;
        Map<String, Bitmap> m = dump ? null : LookCache.read(kept); String[] f = {FACE, DIGITS, LOUD}; long t = System.nanoTime(); int lost = 0; String why = "";
        if (m == null || !new File(d, FACE + ".ttf").isFile()) {
            Set<String> want = new HashSet<>(Arrays.asList(f)); for (Object[] w : WANT) want.add((String) w[0]); m = new LinkedHashMap<>();
            try (Decoder q = new Decoder(c.getApplicationContext(), titleId, new File(ext, "packs/" + titleId), new File(d, "decoder.log"))) {
                // the data is one compressed file in a .nup: the host has it only once the game opened it, some seconds into a start (-2 until then)
                byte[] one = new byte[1]; for (int i = 0; i < 240 && Native.gameFile(OrbitalsFiles.PAK + ".ucas", 0, one) != 1; i++) Thread.sleep(500);
                OrbitalsFiles from = new OrbitalsFiles(Native::gameFile, q, want);
                for (String k : f) try { byte[] b = OrbitalsFiles.letters(from.read(k)); LookCache.write(new File(d, k + ".ttf"), b); if (dump) LookCache.write(new File(show, k + ".ttf"), b); } catch (IOException | RuntimeException e) { lost++; why = k + ": " + e.getMessage(); }
                try { byte[] b = OrbitalsFiles.letters(from.loose("/UI/Fonts/" + PLAIN + ".ufont")); LookCache.write(new File(d, PLAIN + ".ttf"), b); if (dump) LookCache.write(new File(show, PLAIN + ".ttf"), b); } catch (IOException | RuntimeException e) { lost++; why = PLAIN + ": " + e.getMessage(); }   // (what tasks are written in)
                for (Object[] w : WANT) try {
                    String k = (String) w[0]; int most = (Integer) w[1]; OrbitalsFiles.Pic p = OrbitalsFiles.picture(from.read(k)); Bitmap b = Bitmap.createBitmap(p.px, p.w, p.h, Bitmap.Config.ARGB_8888);
                    if (dump) try (FileOutputStream o = new FileOutputStream(new File(show, k + ".png"))) { b.compress(Bitmap.CompressFormat.PNG, 100, o); }
                    int l = Math.max(p.w, p.h); m.put(k, l <= most ? b : Bitmap.createScaledBitmap(b, Math.max(1, p.w * most / l), Math.max(1, p.h * most / l), true));
                } catch (IOException | RuntimeException e) { lost++; why = w[0] + ": " + e.getMessage(); if (q.n == 0) break; }
                if (!m.isEmpty() && lost < 20) LookCache.save(kept, m);
            } catch (IOException | RuntimeException | InterruptedException e) { why = String.valueOf(e.getMessage()); }
        }
        a.pic = m; a.face = font(d, FACE); a.digits = font(d, DIGITS); a.loud = font(d, LOUD); a.plain = font(d, PLAIN);
        Native.note("[nxlaunch] companion: Orbitals' own look: " + m.size() + " pieces, letters " + (a.face != null) + " " + (a.digits != null) + " " + (a.loud != null) + " " + (a.plain != null) + " in " + (System.nanoTime() - t) / 1000000 + " ms" + (lost > 0 || !why.isEmpty() ? "; " + lost + " missing, last " + why : ""));
        if (m.isEmpty() && a.face == null) return null; return ready = a;
    }
    private static Typeface font(File d, String k) { File f = new File(d, k + ".ttf"); try { return f.isFile() ? Typeface.createFromFile(f) : null; } catch (RuntimeException e) { f.delete(); return null; } }
}
