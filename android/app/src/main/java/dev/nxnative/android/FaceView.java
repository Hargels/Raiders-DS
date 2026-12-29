package dev.nxnative.android;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Rect;
import android.graphics.Typeface;
import android.net.Uri;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.SystemClock;
import android.view.MotionEvent;
import android.view.View;
import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.file.Files;
import java.util.HashMap;
import java.util.Map;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/**
 * The face to pull about (FaceModel) on the companion screen: a finger on it takes hold, up to five at once; a finger beside it turns the head. The model is the player's own zip,
 * picked in the game's settings and kept in the app's private files; the app comes with none. Its own thread, behind the game's in line, moves and draws it: 60 times
 * a second while it is pulled or swings back, 30 while a face with a rig moves by itself, not at all when it is still or out of sight.
 */
final class FaceView extends View {
    private static final int MOST = 16 << 20, MOST_OPEN = 64 << 20, DRAWN = 440;   // a zip's size, its files' together; the picture's height at most

    // ---------- The player's file ----------
    private static File file(Context c) { return new File(new File(c.getFilesDir(), "face"), "face.zip"); }
    static boolean there(Context c) { return file(c).isFile(); }
    static void remove(Context c) { file(c).delete(); }
    /** Keeps a picked zip when a face can be made of it; false: it cannot */
    static boolean install(Context c, Uri u) {
        File to = file(c), part = new File(to.getPath() + ".part");
        try (InputStream in = c.getContentResolver().openInputStream(u)) {
            if (in == null) return false;
            byte[] zip = all(in, MOST);
            if (model(zip) == null) return false;
            File dir = to.getParentFile(); if (!dir.isDirectory() && !dir.mkdirs()) return false;
            try (FileOutputStream o = new FileOutputStream(part)) { o.write(zip); }
            return part.renameTo(to);
        } catch (IOException | RuntimeException | OutOfMemoryError e) { return false; }
        finally { part.delete(); }
    }
    private static byte[] all(InputStream in, int most) throws IOException {
        ByteArrayOutputStream o = new ByteArrayOutputStream(); byte[] b = new byte[65536];
        for (int n; (n = in.read(b)) > 0; ) { if (o.size() + n > most) throw new IOException("too large"); o.write(b, 0, n); }
        return o.toByteArray();
    }
    /** Read in memory only: no name of the zip ever becomes a path */
    static FaceModel model(byte[] zip) throws IOException {
        Map<String, byte[]> files = new HashMap<>(); int left = MOST_OPEN, count = 0;
        try (ZipInputStream z = new ZipInputStream(new ByteArrayInputStream(zip))) {
            for (ZipEntry e; (e = z.getNextEntry()) != null; ) {
                if (++count > 2000) throw new IOException("too many files");
                byte[] b = all(z, left); left -= b.length;
                String n = e.getName().toLowerCase(java.util.Locale.ROOT);
                if (n.endsWith(".obj") || n.endsWith(".mtl") || n.endsWith(".dae") || n.endsWith(".png") || n.endsWith(".jpg") || n.endsWith(".bmp")) files.put(n, b);
            }
        }
        return FaceModel.load(files, (name, size) -> {
            for (Map.Entry<String, byte[]> f : files.entrySet()) {
                if (!f.getKey().equals(name) && !f.getKey().endsWith("/" + name)) continue;
                BitmapFactory.Options o = new BitmapFactory.Options(); o.inJustDecodeBounds = true;
                BitmapFactory.decodeByteArray(f.getValue(), 0, f.getValue().length, o);
                o.inJustDecodeBounds = false; o.inScaled = false; o.inPremultiplied = false; o.inSampleSize = 1; while (Math.max(o.outWidth, o.outHeight) / o.inSampleSize > 1024) o.inSampleSize *= 2;
                Bitmap b = BitmapFactory.decodeByteArray(f.getValue(), 0, f.getValue().length, o); if (b == null) return null;
                size[0] = b.getWidth(); size[1] = b.getHeight(); int[] px = new int[size[0] * size[1]]; b.getPixels(px, 0, size[0], 0, 0, size[0], size[1]); b.recycle();
                return px;
            }
            return null;
        });
    }

    // ---------- On the screen ----------
    private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final Rect to = new Rect();
    private final int[] ids = new int[FaceModel.FINGERS]; private final float[] fx = new float[FaceModel.FINGERS], fy = new float[FaceModel.FINGERS];   // each finger's pointer (-1: none) and place
    private HandlerThread thread; private Handler work;   // the thread that owns the model
    private FaceModel face; private boolean failed;   // the thread's
    private final boolean[] turning = new boolean[FaceModel.FINGERS]; private final float[] wx = new float[FaceModel.FINGERS], wy = new float[FaceModel.FINGERS];   // the thread's: a finger beside the face
    private long last; private boolean moving; private volatile boolean seen = true;
    private final Object swap = new Object(); private Bitmap front, rear; private boolean hold;
    private float k = 1;   // the picture's pixels to a pixel of the view
    private final Runnable frame = this::frame;

    FaceView(Context c, boolean hold) { super(c); this.hold = hold; java.util.Arrays.fill(ids, -1); setContentDescription("The face: pull it"); }

    void hold(boolean h) { hold = h; Handler w = work; if (w != null) w.post(() -> { if (face != null) face.hold = h; }); }
    void reset() { Handler w = work; if (w != null) w.post(() -> { if (face != null) { face.reset(); wake(); } }); }

    @Override protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        thread = new HandlerThread("face", android.os.Process.THREAD_PRIORITY_BACKGROUND + android.os.Process.THREAD_PRIORITY_MORE_FAVORABLE); thread.start(); work = new Handler(thread.getLooper());
        Context c = getContext().getApplicationContext();
        work.post(() -> {
            try { face = model(Files.readAllBytes(file(c).toPath())); } catch (IOException | RuntimeException | OutOfMemoryError e) { face = null; }
            failed = face == null; if (face != null) face.hold = hold;
            postInvalidate();
        });
        if (getWidth() > 0) size(getWidth(), getHeight());
    }
    @Override protected void onDetachedFromWindow() { if (thread != null) { work.removeCallbacksAndMessages(null); thread.quitSafely(); } work = null; thread = null; super.onDetachedFromWindow(); }
    @Override protected void onSizeChanged(int w, int h, int ow, int oh) { size(w, h); }
    private void size(int w, int h) {
        if (work == null || w <= 0 || h <= 0) return;
        k = Math.min(1, DRAWN / (float) h); int pw = Math.max(1, Math.round(w * k)), ph = Math.max(1, Math.round(h * k));
        work.post(() -> {
            if (face == null) return;
            face.resize(pw, ph);
            synchronized (swap) { front = Bitmap.createBitmap(pw, ph, Bitmap.Config.ARGB_8888); rear = Bitmap.createBitmap(pw, ph, Bitmap.Config.ARGB_8888); }
            wake();
        });
    }
    private void wake() { if (!moving && work != null) { moving = true; last = SystemClock.uptimeMillis(); frame(); } }
    private void frame() {
        Handler w = work; if (face == null || face.width == 0 || w == null || !seen) { moving = false; return; }
        long t = SystemClock.uptimeMillis(); float dt = Math.max(.008f, Math.min(.066f, (t - last) / 1000f)); last = t;
        moving = face.step(dt);
        face.draw();
        Bitmap b; synchronized (swap) { b = rear; }
        b.setPixels(face.pixels, 0, face.width, 0, 0, face.width, face.height);
        synchronized (swap) { rear = front; front = b; }
        postInvalidate();
        if (moving) w.postDelayed(frame, Math.max(1, (face.busy() ? 16 : 33) - (SystemClock.uptimeMillis() - t)));
    }

    @Override public boolean onTouchEvent(MotionEvent e) {
        int a = e.getActionMasked(), i = e.getActionIndex(); Handler w = work; if (w == null) return true;
        if (a == MotionEvent.ACTION_DOWN || a == MotionEvent.ACTION_POINTER_DOWN) {
            for (int f = 0; f < ids.length; f++) if (ids[f] < 0) {
                final int g = f; final float x = e.getX(i) * k, y = e.getY(i) * k; ids[f] = e.getPointerId(i); fx[f] = e.getX(i); fy[f] = e.getY(i);
                w.post(() -> { if (face == null) return; turning[g] = !face.grab(g, x, y); if (turning[g]) face.look(true, x, y); wx[g] = x; wy[g] = y; wake(); });
                break;
            }
            if (getParent() != null) getParent().requestDisallowInterceptTouchEvent(true);
        } else if (a == MotionEvent.ACTION_MOVE) {
            for (int f = 0; f < ids.length; f++) {
                int q = ids[f] < 0 ? -1 : e.findPointerIndex(ids[f]); if (q < 0) continue;
                final int g = f; final float x = e.getX(q) * k, y = e.getY(q) * k; fx[f] = e.getX(q); fy[f] = e.getY(q);
                w.post(() -> {
                    if (face == null || face.width == 0) return;
                    if (turning[g]) {
                        face.look(true, x, y);
                        face.yaw += (x - wx[g]) * 3f / face.width; face.pitch = Math.max(-.9f, Math.min(.9f, face.pitch + (y - wy[g]) * 2.4f / face.height)); wx[g] = x; wy[g] = y;
                        if (!moving) wake();
                    } else { face.drag(g, x, y); wake(); }
                });
            }
        } else if (a == MotionEvent.ACTION_UP || a == MotionEvent.ACTION_POINTER_UP || a == MotionEvent.ACTION_CANCEL) {
            int id = e.getPointerId(i);
            for (int f = 0; f < ids.length; f++) if (ids[f] >= 0 && (ids[f] == id || a != MotionEvent.ACTION_POINTER_UP)) { final int g = f; ids[f] = -1; w.post(() -> { if (turning[g] && face != null) face.look(false, 0, 0); turning[g] = false; if (face != null) { face.release(g); wake(); } }); }
            if (a == MotionEvent.ACTION_UP) performClick();
        }
        invalidate();
        return true;
    }
    @Override public void onVisibilityAggregated(boolean v) { super.onVisibilityAggregated(v); seen = v; Handler w = work; if (v && w != null) w.post(this::wake); }
    @Override public boolean performClick() { return super.performClick(); }

    @Override protected void onDraw(Canvas g) {
        float d = getResources().getDisplayMetrics().density;
        p.setStyle(Paint.Style.FILL); p.setTypeface(Typeface.create("sans-serif-condensed", Typeface.BOLD_ITALIC)); p.setTextSize(24 * d); p.setTextAlign(Paint.Align.CENTER);   // the wall behind: a word, tiled
        g.save(); g.clipRect(0, 0, getWidth(), getHeight());
        for (int y = 0; y * 46 * d < getHeight() + 46 * d; y++) for (int x = 0; (x - 1) * 104 * d < getWidth(); x++) { p.setColor((x + y) % 2 == 0 ? 0x384C9BFF : 0x26FF5A5F); g.drawText("VENOM", (x + (y % 2) * .5f) * 104 * d, (y + .7f) * 46 * d, p); }
        g.restore();
        p.setColor(0xFFFFFFFF); to.set(0, 0, getWidth(), getHeight());
        synchronized (swap) { if (front != null) g.drawBitmap(front, null, to, p); }
        if (failed) { p.setColor(0xFFF2F7FF); p.setTextSize(16 * d); g.drawText("This model could not be read. Pick it again in the game's settings.", getWidth() / 2f, getHeight() / 2f, p); }
        p.setStyle(Paint.Style.STROKE); p.setStrokeWidth(2 * d); p.setColor(0xCCFFFFFF);
        for (int f = 0; f < ids.length; f++) if (ids[f] >= 0) { g.drawCircle(fx[f], fy[f], 20 * d, p); g.drawCircle(fx[f], fy[f], 3 * d, p); }
    }
}
