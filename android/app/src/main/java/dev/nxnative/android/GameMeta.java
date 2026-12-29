package dev.nxnative.android;

import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.os.Handler;
import android.os.Looper;

import java.io.File;
import java.util.LinkedHashMap;
import java.util.Map;
import java.util.function.Consumer;

/**
 * The icon, version and publisher of a game, for the game cards: what a .nup carries (Nup.gameMeta), or a folder dump's control data (DumpLayout.controlDir,
 * Nacp: control.nacp and icon_&lt;Language&gt;.dat, in the phone's language); a plain NSP's comes from its control content (Nsp.control). Without one, a picture the
 * player keeps for the file (SidePicture). It's read in the background, once per file (until the file changes), and handed to
 * the card on the main thread.
 */
final class GameMeta {
    final Bitmap icon;
    final String version, publisher;

    private GameMeta(Bitmap icon, String version, String publisher) { this.icon = icon; this.version = version; this.publisher = publisher; }

    /** For example "1.8.0 · Nintendo", with whatever parts it has; null if it has neither */
    String line() {
        String s = (version != null ? version : "") + (version != null && publisher != null ? " · " : "") + (publisher != null ? publisher : "");
        return s.isEmpty() ? null : s;
    }

    private static final Map<String, GameMeta> cache = new LinkedHashMap<String, GameMeta>(16, 0.75f, true) {
        @Override protected boolean removeEldestEntry(Map.Entry<String, GameMeta> e) { return size() > 16; }
    };
    private static final Handler main = new Handler(Looper.getMainLooper());

    /** Reads the game's details and passes them to done on the main thread. Does nothing for a dump without them, or one that can't be read */
    static void load(File dump, Consumer<GameMeta> done) { loadControl(dump, null, done); }

    /**
     * As load; control names the control folder to read instead of the dump's own (another program's, such as a Switch 2 Edition's program 1), null for the
     * dump's. A folder dump is read from its control data, a .nup from its meta block
     */
    static void loadControl(File dump, File control, Consumer<GameMeta> done) {
        boolean nup = Nup.isNup(dump) || Nup.picked(dump);
        if (!nup && control == null && !dump.isDirectory()) return;
        new Thread(() -> {
            GameMeta m = withPicture(nup && control == null ? read(dump) : readFolder(control != null ? control : DumpLayout.controlDir(dump)), dump);
            if (m != null) main.post(() -> done.accept(m));
        }, "nx-game-meta").start();
    }

    /** Whether the game brings a picture (its package's icon, or one kept beside it). Reads the file: not on the main thread */
    static boolean hasIcon(File dump) {
        boolean nup = Nup.isNup(dump) || Nup.picked(dump);
        GameMeta m = withPicture(nup ? read(dump) : dump.isDirectory() ? readFolder(DumpLayout.controlDir(dump)) : null, dump);
        return m != null && m.icon != null;
    }

    /** m with a picture the player keeps for this file (SidePicture) when the package has none */
    private static GameMeta withPicture(GameMeta m, File dump) {
        if (!BuildConfig.NX_ALPINE || m != null && m.icon != null) return m;
        File f = SidePicture.find(dump);
        if (f == null) return m;
        String key = f.getPath() + ":" + f.length() + ":" + f.lastModified();
        GameMeta g;
        synchronized (cache) { g = cache.get(key); }
        if (g == null) {
            BitmapFactory.Options o = new BitmapFactory.Options();
            o.inJustDecodeBounds = true;
            BitmapFactory.decodeFile(f.getPath(), o);
            int n = 1;
            while (Math.min(o.outWidth, o.outHeight) / (n * 2) >= 512) n *= 2;
            o = new BitmapFactory.Options();
            o.inSampleSize = n;
            Bitmap b = BitmapFactory.decodeFile(f.getPath(), o);
            if (b == null) return m;
            g = new GameMeta(Shot.square(b), null, null);
            synchronized (cache) { cache.put(key, g); }
        }
        return new GameMeta(g.icon, m == null ? null : m.version, m == null ? null : m.publisher);
    }

    private static GameMeta readFolder(File control) {
        if (control == null) return null;
        File nacp = new File(control, "control.nacp");
        String key = nacp.getAbsolutePath() + ":" + nacp.length() + ":" + nacp.lastModified() + ":" + Nacp.phoneLanguage();
        synchronized (cache) { if (cache.containsKey(key)) return cache.get(key); }
        Nacp.Control c = Nacp.read(control, Nacp.phoneLanguage());
        GameMeta g = null;
        if (c != null) {
            Bitmap icon = c.icon == null ? null : BitmapFactory.decodeByteArray(c.icon, 0, c.icon.length);
            if (icon != null || c.version != null || c.publisher != null) g = new GameMeta(icon, c.version, c.publisher);
        }
        synchronized (cache) { cache.put(key, g); }
        return g;
    }

    private static GameMeta read(File dump) {
        try {
            String key;
            try (Nup.Source s = Nup.source(dump)) { key = s.key; }
            synchronized (cache) { if (cache.containsKey(key)) return cache.get(key); }
            Nup.Meta m = Nup.peek(dump).gameMeta();
            Bitmap icon = m.icon == null ? null : BitmapFactory.decodeByteArray(m.icon, 0, m.icon.length);
            GameMeta g = icon == null && m.version == null && m.publisher == null ? null : new GameMeta(icon, m.version, m.publisher);
            synchronized (cache) { cache.put(key, g); }
            return g;
        } catch (java.io.IOException | RuntimeException e) {
            return null;
        }
    }
}
