package dev.nxnative.android;

import android.app.Activity;
import android.graphics.Bitmap;
import android.os.Handler;
import android.os.Looper;
import android.view.SurfaceView;

import java.io.File;
import java.util.function.BooleanSupplier;

/**
 * A picture for a game that has none: when neither the player nor the game's package gives one (Covers, GameMeta), a few small copies of the running game's picture in its
 * first minutes, the best of them (ShotScore) kept as the tile Home shows. Only in the run that finds no picture; the player's own cover and a package's icon always win.
 * It stays on the device, in the app's private files
 */
final class AutoCover {
    private static final int[] AT_S = {12, 20, 32, 48, 70, 100, 140, 200, 280, 400};
    private static final Handler ui = new Handler(Looper.getMainLooper());

    private final Activity a;
    private final SurfaceView s;
    private final String id;
    private final BooleanSupplier playing;
    private float best;
    private int next;
    private boolean ended;

    private AutoCover(Activity a, SurfaceView s, String id, BooleanSupplier playing) { this.a = a; this.s = s; this.id = id; this.playing = playing; }

    /** id: the game's place in Home's list (Game.orderId); playing: the game draws and is not paused. Null when the game has a picture kept already */
    static AutoCover start(Activity a, SurfaceView s, String id, File dump, BooleanSupplier playing) {
        if (!BuildConfig.NX_ALPINE || Covers.any(a, id)) return null;
        AutoCover c = new AutoCover(a, s, id, playing);
        new Thread(() -> {   // the package's icon is read off the main thread: a game that has one needs nothing from here
            if (!GameMeta.hasIcon(dump)) ui.postDelayed(c::tick, AT_S[0] * 1000L);
        }, "nx-auto-cover").start();
        return c;
    }

    void end() { ended = true; }   // the next tick does nothing

    private void tick() {
        if (ended || a.isDestroyed() || Covers.has(a, id)) return;   // the player set one meanwhile
        if (!playing.getAsBoolean()) { ui.postDelayed(this::tick, 5000); return; }
        Shot.take(s, 960, 540, b -> {
            if (ended) return;
            if (b != null) keep(b);
            if (++next < AT_S.length) ui.postDelayed(this::tick, (AT_S[next] - AT_S[next - 1]) * 1000L);
        });
    }

    private void keep(Bitmap b) {
        new Thread(() -> {
            Bitmap q = Shot.square(b), sm = Bitmap.createScaledBitmap(q, 48, 48, true);
            int[] px = new int[48 * 48];
            sm.getPixels(px, 0, 48, 0, 0, 48, 48);
            float v = ShotScore.of(px, 48, 48);
            if (v <= best * 1.06f) return;
            best = v;
            if (Covers.saveAuto(a, id, q)) Native.note("[nxlaunch] Home picture: the game's package has none, so one was taken from the running game (score " + Math.round(v) + ")");
        }, "nx-auto-cover").start();
    }
}
