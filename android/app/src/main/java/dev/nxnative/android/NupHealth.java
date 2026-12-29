package dev.nxnative.android;

import android.content.Context;
import android.content.SharedPreferences;

import java.io.File;
import java.io.IOException;
import java.util.List;

/**
 * Whether a game's .nup is a whole copy (Nup.blank): looked at once per file (its size and time), in the background while Home shows, and at Play when it is not known yet. A cut copy
 * mounts and starts, then crashes at the first file it did not get (four of ten players' reports on 2026-12-26), so Play says to copy it again instead.
 */
final class NupHealth {
    private NupHealth() {}

    private static final String FILE = "nup_health", FINE = "fine", BAD = "blank: ";
    /** Counts up when the check under way is to end (Home left, or Play wants the disk for itself) */
    private static volatile int turn;

    private static SharedPreferences of(Context c) { return c.getSharedPreferences(FILE, Context.MODE_PRIVATE); }

    private static boolean applies(Game g) { return BuildConfig.NX_ALPINE && Nup.isNup(new File(g.gameDir)); }

    /** What is known about g's file: null not looked at (or changed since), "" fine, else which part is blank */
    static String known(Context c, Game g) {
        if (!applies(g)) return "";
        String v = of(c).getString(g.gameDir, null);
        if (v == null) return null;
        String id;
        try (Nup.Source s = Nup.source(new File(g.gameDir))) { id = s.key; } catch (IOException | RuntimeException e) { return ""; }   // (a file that does not open has its own words)
        int cut = v.lastIndexOf('\n');
        if (cut < 0 || !v.substring(0, cut).equals(id)) return null;
        String w = v.substring(cut + 1);
        return w.startsWith(BAD) ? w.substring(BAD.length()) : "";
    }

    /** Looks at g's file now (not on the main thread) and keeps the answer; as known(), null when it was stopped */
    static String check(Context c, Game g, java.util.function.BooleanSupplier stop) {
        try {
            Nup n = Nup.open(new File(g.gameDir));
            String b = n.blank(stop);
            of(c).edit().putString(g.gameDir, n.identity + "\n" + (b == null ? FINE : BAD + b)).apply();
            if (b != null) android.util.Log.w("nxnative", g.titleId + ": the game file has a blank stretch: " + b + ": " + g.gameDir);
            return b == null ? "" : b;
        } catch (IOException | RuntimeException e) {
            return stop.getAsBoolean() ? null : "";
        }
    }

    /** A run met files of zeros the look had not found (single ones, away from any stretch): kept as damaged, until the file is another one (its size or time) */
    static void found(Context c, Game g, String what) {
        if (!applies(g)) return;
        try (Nup.Source s = Nup.source(new File(g.gameDir))) { of(c).edit().putString(g.gameDir, s.key + "\n" + BAD + what).apply(); } catch (IOException | RuntimeException e) { /* gone or closed: its own words */ }
    }

    /** Home shows: the files not looked at yet, one after the other */
    static void start(Context c, List<Game> games) {
        int me = ++turn;
        Context app = c.getApplicationContext();
        List<Game> all = new java.util.ArrayList<>(games);
        Thread t = new Thread(() -> {
            for (Game g : all) {
                if (turn != me) return;
                if (known(app, g) == null) check(app, g, () -> turn != me);
            }
        }, "nx-nup-health");
        t.setPriority(Thread.MIN_PRIORITY);
        t.start();
    }

    static void stop() { turn++; }

    /** How many shaders the layer has made for a game before starting it without a library stops asking: the first places are in by then, and the player chose this way */
    static final int BUILT_ENOUGH = 1500;

    /** Whether Play asks first: a dump with no shader library to play on, whose picture the shader layer has not filled yet (a player's Mario Kart World stayed black) */
    static boolean bare(Context c, Game g) {
        File pd = new File(g.packDir);
        return BuildConfig.NX_ALPINE && Pack.isDump(new File(g.gameDir)) && Pack.libraryProblem(pd, g.titleId) != null && Pack.shadersOnDemand(pd, g.titleId, Prefs.layerEnv(c, g.titleId))
                && LayerPending.built(new File(new File(pd, "shaders"), LayerDir.NAME), BuildConfig.NX_DMSH_VK_CHAIN) < BUILT_ENOUGH;
    }
}
