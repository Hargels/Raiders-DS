package dev.nxnative.android;

import android.graphics.Bitmap;
import android.os.Handler;
import android.os.Looper;
import android.view.PixelCopy;
import android.view.SurfaceView;

import java.util.function.Consumer;

/**
 * A picture of the running game, taken from its surface (PixelCopy): the panel, the touch controls and Paused lie over it and are not in it. For the game's tile on Home
 * (AutoCover, the in-game panel's Use as Home picture) and the picture of a marked moment (Marks)
 */
final class Shot {
    private Shot() {}

    /** Hands done a w x h picture on the main thread, or null when the surface has none to give */
    static void take(SurfaceView s, int w, int h, Consumer<Bitmap> done) {
        if (s == null || !s.getHolder().getSurface().isValid()) { done.accept(null); return; }
        try {
            Bitmap b = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888);
            PixelCopy.request(s, b, r -> done.accept(r == PixelCopy.SUCCESS ? b : null), new Handler(Looper.getMainLooper()));
        } catch (IllegalArgumentException | OutOfMemoryError e) {
            done.accept(null);   // the surface went away between the check and the request, or no memory for the picture
        }
    }

    /** The square in the middle */
    static Bitmap square(Bitmap b) {
        int w = b.getWidth(), h = b.getHeight(), n = Math.min(w, h);
        return w == h ? b : Bitmap.createBitmap(b, (w - n) / 2, (h - n) / 3 * (h > w ? 1 : 0), n, n);   // a tall picture (box art) keeps more of its top
    }
}
