// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import android.graphics.Bitmap;
import java.io.BufferedOutputStream;
import java.io.DataOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.file.Files;
import java.util.LinkedHashMap;
import java.util.Map;

/**
 * What a companion took from the player's own copy of its game to look like it (a font, small pictures), kept in this app's cache folder so the next start does not read it out again.
 * Only on this device, and gone with the app's cache; it is made again from the copy then.
 */
final class LookCache {
    private static final int HEAD = 0x4C4F4F31;   // "LOO1"
    private LookCache() { }
    static File dir(File cache, String name) { File d = new File(cache, "companion_look/" + name); d.mkdirs(); return d; }
    static void write(File f, byte[] b) throws IOException { File t = new File(f.getPath() + ".tmp"); Files.write(t.toPath(), b); if (!t.renameTo(f)) { t.delete(); throw new IOException(f + " was not written"); } }
    static void save(File f, Map<String, Bitmap> m) throws IOException {
        File t = new File(f.getPath() + ".tmp");
        try (DataOutputStream o = new DataOutputStream(new BufferedOutputStream(new FileOutputStream(t), 1 << 16))) {
            o.writeInt(HEAD); o.writeInt(m.size());
            for (Map.Entry<String, Bitmap> e : m.entrySet()) { Bitmap b = e.getValue(); int w = b.getWidth(), h = b.getHeight(); int[] p = new int[w * h]; b.getPixels(p, 0, w, 0, 0, w, h); o.writeUTF(e.getKey()); o.writeInt(w); o.writeInt(h); ByteBuffer q = ByteBuffer.allocate(p.length * 4); q.asIntBuffer().put(p); o.write(q.array()); }
        }
        if (!t.renameTo(f)) { t.delete(); throw new IOException(f + " was not written"); }
    }
    /** The pictures kept in f; null when there are none, or they are not whole */
    static Map<String, Bitmap> read(File f) {
        if (!f.isFile()) return null;
        try {
            ByteBuffer b = ByteBuffer.wrap(Files.readAllBytes(f.toPath())); if (b.getInt() != HEAD) throw new IOException("its head"); Map<String, Bitmap> m = new LinkedHashMap<>();
            for (int n = b.getInt(); n > 0; n--) { byte[] k = new byte[b.getShort() & 0xffff]; b.get(k); int w = b.getInt(), h = b.getInt(); if (w < 1 || h < 1 || w > 4096 || h > 4096) throw new IOException(w + " x " + h); int[] p = new int[w * h]; b.asIntBuffer().get(p); b.position(b.position() + p.length * 4); m.put(new String(k, "UTF-8"), Bitmap.createBitmap(p, w, h, Bitmap.Config.ARGB_8888)); }
            return m;
        } catch (IOException | RuntimeException e) { f.delete(); return null; }
    }
    /** b without the empty edge around it */
    static Bitmap trim(Bitmap b) {
        int w = b.getWidth(), h = b.getHeight(), x0 = w, y0 = h, x1 = -1, y1 = -1; int[] p = new int[w * h]; b.getPixels(p, 0, w, 0, 0, w, h);
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) if (p[y * w + x] >>> 24 > 24) { x0 = Math.min(x0, x); x1 = Math.max(x1, x); y0 = Math.min(y0, y); y1 = Math.max(y1, y); }
        return x1 < x0 ? null : Bitmap.createBitmap(b, x0, y0, x1 - x0 + 1, y1 - y0 + 1);
    }
}
