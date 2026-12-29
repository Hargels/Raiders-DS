// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import android.content.Context;
import android.content.SharedPreferences;
import java.io.BufferedReader;
import java.io.File;
import java.io.FileReader;
import java.io.FileWriter;
import java.io.IOException;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

/**
 * Raiders DS: how cool Splatoon Raiders runs, one choice on the second screen, taken at once and kept. On an AYN Thor Max its notes read 93 to 95 C in raids with the settings of Alpine 2.0.896, which
 * hold the GPU at its highest clock for good and the recording thread on the fastest core. Alpine's own lines come first, so OFF is Alpine as it was.
 */
final class RaidersCool {
    static final int OFF = 0, COOL = 1, COOLEST = 2; static final String[] NAME = {"Off", "Cool", "Coolest"}, SAYS = {"As Alpine runs it: fastest, and hottest.", "40 fps at most, and the chip rests whenever it can.", "30 fps at most, and the graphics chip picks its own speed. Small dips are possible."};
    private static final String KEY = "spl_cool@" + AlpineBundle.RAIDERS;
    static int level(Context c) { return Math.max(OFF, Math.min(COOLEST, Prefs.of(c).getInt(KEY, COOL))); }
    /** The frame limit that goes with it, 0 for the game's own 60; the player's own choice in the game's settings wins (Prefs.paceCap) */
    static int cap(int level) { return level == COOLEST ? 30 : level == COOL ? 40 : 0; }

    /** The switches, all of them for every level, so one can follow another while the game runs. An empty value: the host's own */
    static List<String> lines(int level) {
        List<String> l = new ArrayList<>(); boolean on = level != OFF;
        l.add("DM_VK_AFF_TOP=" + (on ? "0" : "1"));                   // the recording thread held on the fastest core
        l.add("DM_VK_AFF_COOL=" + (on ? "1" : "0"));                  // no thread there at all
        l.add("DM_VK_ENC_SPIN=" + (on ? "20" : "200"));               // microseconds a graphics thread stays awake for the next job
        l.add("DM_VK_GPU_FLOOR_AUTO=" + (on ? "2" : "0"));            // the high GPU clock only while finished work waits for it
        l.add("DM_VK_GPU_FLOOR=" + (level == COOLEST ? "0" : "100")); // or never
        return l;
    }
    /** After Alpine's lines for the game, before the player's own, which win */
    static void start(Context c, List<String> env) { env.addAll(lines(level(c))); }
    static void set(Context c, int level) {
        SharedPreferences.Editor e = Prefs.of(c).edit().putInt(KEY, level); e.apply(); Prefs.fpsCap(c, AlpineBundle.RAIDERS, null);   // the level's own limit from now on
        int cap = Prefs.paceCap(c, AlpineBundle.RAIDERS); Native.fpsLimitSet(cap > 0 ? cap : 60); File d = c.getExternalFilesDir(null); if (d == null) return;
        try (FileWriter w = new FileWriter(new File(d, "ctl.txt"), true)) { for (String l : lines(level)) w.write("env " + l + "\n"); } catch (IOException x) { Native.note("[nxlaunch] companion: run cooler, from the next start: " + x.getMessage()); return; }
        Native.note("[nxlaunch] companion: run cooler: " + NAME[level] + ", " + (cap > 0 ? cap : 60) + " fps at most");
    }

    /** The chip's hottest CPU or GPU sensor in degrees C; -1 where the system does not let apps read them. Off the main thread. As in Elden DS */
    static final class Heat {
        private final List<File> files = new ArrayList<>(); private boolean looked; private final File root; Heat(File root) { this.root = root; }
        private static String first(File f) { try (BufferedReader r = new BufferedReader(new FileReader(f))) { String s = r.readLine(); return s == null ? "" : s.trim(); } catch (IOException | RuntimeException e) { return ""; } }
        private static int degrees(File f) { try { int v = Integer.parseInt(first(f)); if (v > 1000) v /= 1000; return v > 15 && v < 126 ? v : -1; } catch (NumberFormatException e) { return -1; } }
        int read() {
            if (!looked) { looked = true; File[] d = root.listFiles(); if (d != null) for (File z : d) { if (!z.getName().startsWith("thermal_zone")) continue; String t = first(new File(z, "type")).toLowerCase(Locale.ROOT); File v = new File(z, "temp"); if ((t.startsWith("cpu") || t.startsWith("gpu")) && !t.contains("step") && degrees(v) > 0) files.add(v); } }
            int top = -1; for (File f : files) top = Math.max(top, degrees(f)); return top;
        }
    }
}
