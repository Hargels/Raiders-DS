// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import android.graphics.Bitmap;
import android.graphics.Typeface;
import java.io.File;
import java.io.IOException;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.Map;

/**
 * What makes Pokopia's companion look like Pokopia's own menus: the game's letters (traced into a font, GameFont), the signs of its menus' tabs and the watercolour behind them, all
 * read out of the player's own copy while the game runs (PokopiaArt) and kept in this app's cache; none of it is in the app.
 */
final class PokopiaLook {
    static PokopiaLook ready;   // what this process has already
    Typeface bold, plain; final Map<String, Bitmap> pic = new HashMap<>(); int language = -1;

    /** The look as an earlier start left it in the cache, whichever version of the game it was; null when there is none */
    static PokopiaLook kept(File cache) {
        File[] d = new File(cache, "companion_look").listFiles((f, n) -> n.startsWith("pkp-")); if (d == null || d.length == 0) return null; java.util.Arrays.sort(d, (a, b) -> Long.compare(b.lastModified(), a.lastModified())); PokopiaLook l = new PokopiaLook(); Map<String, Bitmap> m = LookCache.read(new File(d[0], "pieces")); if (m == null) return null; l.pic.putAll(m);
        for (String of : new String[] {"latin", "ja"}) { File b = new File(d[0], of + "-bold.ttf"), p = new File(d[0], of + ".ttf"); if (l.bold == null && b.isFile() && p.isFile()) try { l.bold = Typeface.createFromFile(b); l.plain = Typeface.createFromFile(p); } catch (RuntimeException e) { l.bold = l.plain = null; } } return l.bold == null ? null : l;   // (its language stays unknown: load looks again)
    }
    static PokopiaLook load(File cache, PokopiaArt art, int language, long version) {
        PokopiaLook l = new PokopiaLook(); l.language = language; long t = System.nanoTime(); String bad = "", of = language == 0 ? "ja" : "latin"; File d = LookCache.dir(cache, "pkp-" + version), b = new File(d, of + "-bold.ttf"), p = new File(d, of + ".ttf"), u = new File(d, "pieces");
        try {
            if (!b.isFile() || !p.isFile()) { byte[] g = art.letters(of); LookCache.write(b, GameFont.g1n(g, language == 0 ? 1 : 0, 1)); LookCache.write(p, GameFont.g1n(g, 1, 0)); }
            l.bold = Typeface.createFromFile(b); l.plain = Typeface.createFromFile(p);
        } catch (IOException | RuntimeException e) { bad += " letters: " + e.getMessage(); l.bold = l.plain = null; b.delete(); p.delete(); }
        Map<String, Bitmap> m = LookCache.read(u);
        if (m == null) {
            m = new LinkedHashMap<>(); int lost = 0;
            for (String k : art.pieces()) try { PokopiaArt.Pic q = art.piece(k, k.equals("cover") ? .16f : 1); if (q != null) { Bitmap o = Bitmap.createBitmap(q.px, q.w, q.h, Bitmap.Config.ARGB_8888); m.put(k, q.w == 512 ? Bitmap.createScaledBitmap(o, 256, 256, true) : o); } } catch (IOException | RuntimeException e) { if (lost++ == 0) bad += " " + k + ": " + e.getMessage(); }
            art.rest(); if (lost > 0) bad += " (" + lost + " pieces)"; if (!m.isEmpty()) try { LookCache.save(u, m); } catch (IOException e) { bad += " cache: " + e.getMessage(); }
        }
        l.pic.putAll(m); Native.note("[nxlaunch] companion: the game's own look: " + (l.bold == null ? "no letters" : "its letters") + ", " + l.pic.size() + " pieces in " + (System.nanoTime() - t) / 1000000 + " ms" + (bad.isEmpty() ? "" : "; without" + bad)); return l;
    }
}
