package dev.nxnative.android;

import android.animation.ValueAnimator;
import android.content.Context;
import android.content.res.Configuration;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.drawable.Drawable;
import android.os.SystemClock;
import android.view.Choreographer;
import android.view.View;

/**
 * The main screen's background: the icon's banana (res/drawable/ic_banana.xml) tiled in a diagonal grid, faint, drifting slowly. A tap on one pops it
 * ({@link #popAt}; the geometry is BananaGrid): it bursts into flecks and comes back 5 s later.
 * The drift wraps by whole grid periods, so it is seamless. It animates only between {@link #setRunning} true and false (the
 * activity's onResume / onPause, so never while a game runs over it) and only while the system's animations are on; otherwise
 * it is a still picture. One banana bitmap is drawn per tile: no allocation per frame. Alpine builds offer a fourth look, Ocarinas (mode 3): the same grid with
 * res/drawable/ic_ocarina.xml in place of the banana (the Alpine mountain), and a fifth, Alpine range (mode 4, Alpine's default): a sky, three ridges with snow on the
 * higher two and pines on the nearest (AlpineRange's geometry, the same on every start), clouds drifting slowly, and stars at night. The range is drawn into a bitmap
 * once per size and theme; a frame draws that, the clouds and the falling snow (AlpineRange.flake; Prefs.snowfall, on by default).
 */
public final class BananaBackgroundView extends View implements Choreographer.FrameCallback {
    private static final long POP_MS = 260, RESPAWN_MS = 5000, GROW_MS = 380;   // a popped banana bursts, stays away 5 s, then grows back
    private static final int SHARDS = 7;                                          // peel flecks flying out of a burst
    private static final long MIN_FRAME_NS = 15_000_000L;          // at most ~60 redraws a second on 90 / 120 Hz panels

    private final Paint paint = new Paint(Paint.FILTER_BITMAP_FLAG | Paint.ANTI_ALIAS_FLAG);
    private final float density;
    private final int baseAlpha;
    private Bitmap banana, ocarina;
    private boolean wanted, attached, posted;
    private long lastNs;
    private double phase;   // seconds of drift so far
    private final java.util.HashMap<Long, Long> popped = new java.util.HashMap<>();   // BananaGrid.key → uptime (ms) of its pop
    private final Paint shard = new Paint(Paint.ANTI_ALIAS_FLAG);
    private Runnable onPop;
    private Bitmap picture;   // the user's background (Prefs.background 2), else null
    private int mode;         // Prefs.background: 0 bananas, 1 plain, 2 picture, 3 ocarinas, 4 the range, 5 the map (Alpine)
    private final boolean night;
    private Bitmap range;     // mode 4: the sky, the ridges, the snow and the pines at this view's size (null: not drawn yet or the size changed)
    private final Paint cloud = new Paint(Paint.ANTI_ALIAS_FLAG), flake = new Paint(Paint.ANTI_ALIAS_FLAG), flakeEdge = new Paint(Paint.ANTI_ALIAS_FLAG);
    private boolean snow = true;
    private final Paint scrim = new Paint(), picPaint = new Paint(Paint.FILTER_BITMAP_FLAG);

    public BananaBackgroundView(Context c) {
        super(c);
        density = getResources().getDisplayMetrics().density;
        night = BuildConfig.NX_ALPINE || (getResources().getConfiguration().uiMode & Configuration.UI_MODE_NIGHT_MASK) == Configuration.UI_MODE_NIGHT_YES;   // (Alpine: always the night)
        baseAlpha = night ? 40 : 72;   // low contrast: text and buttons stay readable
        paint.setAlpha(baseAlpha);
        shard.setColor(Ui.col(getContext(), R.color.bn_banana_deep));
        setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
    }

    /** The background the user chose (Prefs.background): the bananas, nothing, or their picture under a veil that keeps the text readable */
    public void setLook(int m) {
        mode = m;
        picture = null;
        if (m == 2) {
            java.io.File f = UiLook.backgroundFile(getContext());
            if (f.isFile()) picture = android.graphics.BitmapFactory.decodeFile(f.getPath());
            if (picture == null) mode = 1;
        }
        scrim.setColor(Ui.col(getContext(), R.color.bn_bg));
        scrim.setAlpha(150);
        update();
        invalidate();
    }

    // ---- Alpine's map (mode 5, its default from build 715): a mountain's height lines on the page's color, still, and on Home the selected game's colors as a soft light ----
    private Bitmap map, glow;
    private android.graphics.Shader mapShade, mapShadeSide;
    private final Paint glowPaint = new Paint(Paint.FILTER_BITMAP_FLAG), shadePaint = new Paint();
    private Object glowOf;
    private float glowShare = 1f;

    /** The selected game's picture, spread into a soft light at the page's end (mode 5 only); null: none */
    public void setGlow(Bitmap b) {
        if (b == glowOf) return;
        glowOf = b;
        glow = b == null ? null : spread(b);
        if (b != null && mode == 5 && isLaidOut() && ValueAnimator.areAnimatorsEnabled()) {
            ValueAnimator v = ValueAnimator.ofFloat(0f, 1f);
            v.setDuration(260);
            v.addUpdateListener(x -> { glowShare = (float) x.getAnimatedValue(); invalidate(); });
            v.start();
        } else glowShare = 1f;
        invalidate();
    }

    /** A picture as 48 x 27 points of soft color: shrunk to 8 x 8, grown again and smoothed, so stretched over the page no edge of it is left */
    private static Bitmap spread(Bitmap b) {
        int w = 48, h = 27;
        Bitmap s = Bitmap.createScaledBitmap(Bitmap.createScaledBitmap(b.getConfig() == Bitmap.Config.HARDWARE ? b.copy(Bitmap.Config.ARGB_8888, false) : b, 8, 8, true), w, h, true);
        int[] p = new int[w * h], q = new int[w * h];
        s.getPixels(p, 0, w, 0, 0, w, h);
        for (int pass = 0; pass < 4; pass++) {
            for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
                int r = 0, g = 0, bl = 0, n = 0;
                for (int dy = -2; dy <= 2; dy++) for (int dx = -2; dx <= 2; dx++) {
                    int c = p[Math.max(0, Math.min(h - 1, y + dy)) * w + Math.max(0, Math.min(w - 1, x + dx))];
                    r += c >> 16 & 255; g += c >> 8 & 255; bl += c & 255; n++;
                }
                q[y * w + x] = 0xFF000000 | r / n << 16 | g / n << 8 | bl / n;
            }
            int[] t = p; p = q; q = t;
        }
        return Bitmap.createBitmap(p, w, h, Bitmap.Config.ARGB_8888);
    }

    /** The height of the made-up mountain at a point of the page (shares of its height): a peak with a shoulder and a second one, roughened by a few waves */
    private static float height(float x, float y) {
        float a = (x - 1.32f) / 0.62f, b = (y - 0.36f) / 0.46f, c = (x - 0.42f) / 0.50f, d = (y - 0.86f) / 0.42f, e = (x - 0.72f) / 0.40f, f = (y - 0.12f) / 0.30f;
        return (float) (1.0 * Math.exp(-(a * a + b * b)) + 0.62 * Math.exp(-(c * c + d * d)) + 0.34 * Math.exp(-(e * e + f * f))
                + 0.045 * Math.sin(7.3 * x + 3.1 * y) + 0.035 * Math.sin(5.1 * y - 9.7 * x + 1.3) + 0.02 * Math.sin(17 * x + 13 * y));
    }

    /** The height lines, drawn once per size (marching squares over an 6 dp grid); every fifth line is a little stronger, as on a map */
    private Bitmap map(int w, int h) {
        if (map != null && map.getWidth() == w && map.getHeight() == h) return map;
        Bitmap b = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888);
        Canvas c = new Canvas(b);
        int bg = Ui.col(getContext(), R.color.bn_bg);
        c.drawColor(bg);
        Paint wash = new Paint();   // cold light from above
        wash.setShader(new android.graphics.LinearGradient(0, 0, 0, h * 0.62f, Season.alpinist ? 0x1AF3E3B0 : 0x1FCFEFE4, Season.alpinist ? 0x00F3E3B0 : 0x00CFEFE4, android.graphics.Shader.TileMode.CLAMP));
        c.drawRect(0, 0, w, h, wash);
        float cell = 6 * density;
        int nx = (int) Math.ceil(w / cell) + 1, ny = (int) Math.ceil(h / cell) + 1;
        float[] z = new float[nx * ny];
        for (int j = 0; j < ny; j++) for (int i = 0; i < nx; i++) z[j * nx + i] = height(i * cell / h, j * cell / h);
        Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        p.setStyle(Paint.Style.STROKE);
        p.setStrokeCap(Paint.Cap.ROUND);
        float[] at = new float[8];
        for (int k = 1; k < 26; k++) {
            float lv = k * 0.045f;
            boolean strong = k % 5 == 0;
            p.setColor(Season.alpinist ? strong ? 0x30E3C679 : 0x18E3C679 : strong ? 0x24D6F0E6 : 0x12D6F0E6);
            p.setStrokeWidth(density * (strong ? 1.3f : 1f));
            android.graphics.Path path = new android.graphics.Path();
            for (int j = 0; j < ny - 1; j++) for (int i = 0; i < nx - 1; i++) {
                float a = z[j * nx + i], d = z[j * nx + i + 1], e = z[(j + 1) * nx + i + 1], f = z[(j + 1) * nx + i];
                int n = 0;
                if (a < lv != d < lv) { at[n++] = i + (lv - a) / (d - a); at[n++] = j; }
                if (d < lv != e < lv) { at[n++] = i + 1; at[n++] = j + (lv - d) / (e - d); }
                if (e < lv != f < lv) { at[n++] = i + (lv - f) / (e - f); at[n++] = j + 1; }
                if (f < lv != a < lv) { at[n++] = i; at[n++] = j + (lv - a) / (f - a); }
                for (int m = 0; m + 3 < n; m += 4) { path.moveTo(at[m] * cell, at[m + 1] * cell); path.lineTo(at[m + 2] * cell, at[m + 3] * cell); }
            }
            c.drawPath(path, p);
        }
        winter(c, w, h);
        map = b;
        return b;
    }

    /** The page's foot: two rows of snowed-in pines and the snow they stand in, all of it close to the page's own green so nothing in front of it is harder to read */
    private void winter(Canvas c, int w, int h) {
        Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        for (int row = 0; row < 2; row++) {
            float size = (row == 0 ? 46 : 74) * density, foot = h - (row == 0 ? 17 : 5) * density, x = -size * 0.2f;
            int tree = Season.alpinist ? row == 0 ? 0xFF16351D : 0xFF1C4325 : row == 0 ? 0xFF0F3C2D : 0xFF134936, frost = row == 0 ? 0x2EE6F4EE : 0x54E6F4EE;
            for (int k = 0; x < w + size; k++) {
                double n = Math.sin(k * 12.9898 + row * 78.233) * 43758.5453; float v = (float) (n - Math.floor(n));   // (the same trees on every start)
                float ht = size * (0.62f + 0.42f * v), half = ht * 0.29f, y = foot + 3 * density * (v - 0.5f);
                for (int t = 0; t < 4; t++) {   // branches, each tier with snow along its top
                    float top = y - ht + ht * 0.21f * t, low = top + ht * (0.30f + 0.035f * t), wide = half * (0.42f + 0.195f * t);
                    android.graphics.Path b = new android.graphics.Path(); b.moveTo(x, top); b.quadTo(x + wide * 0.35f, low - ht * 0.09f, x + wide, low); b.quadTo(x, low - ht * 0.045f, x - wide, low); b.quadTo(x - wide * 0.35f, low - ht * 0.09f, x, top); b.close();
                    p.setColor(tree); c.drawPath(b, p);
                    android.graphics.Path s = new android.graphics.Path(); s.moveTo(x, top); s.quadTo(x - wide * 0.35f, low - ht * 0.09f, x - wide, low); s.quadTo(x - wide * 0.30f, low - ht * 0.075f, x + wide * 0.10f, top + ht * 0.10f); s.close();
                    p.setColor(frost); c.drawPath(s, p);
                }
                x += size * (0.44f + 0.62f * (float) Math.abs(Math.sin(k * 4.1 + row * 2)));
            }
            android.graphics.Path snow = new android.graphics.Path(); snow.moveTo(0, h);
            for (int i = 0; i <= 40; i++) { float u = i / 40f; snow.lineTo(u * w, foot - density * (3 + 3.5f * (float) Math.sin(u * 9 + row * 2.4) + 2 * (float) Math.sin(u * 23 + row))); }
            snow.lineTo(w, h); snow.close();
            p.setShader(new android.graphics.LinearGradient(0, foot - 7 * density, 0, h, Season.alpinist ? row == 0 ? 0xFF4C6B42 : 0xFFE4DCBE : row == 0 ? 0xFF3A7A66 : 0xFFB9DDD0, Season.alpinist ? row == 0 ? 0xFF2C4A2B : 0xFFA9A77E : row == 0 ? 0xFF1F5745 : 0xFF6FA793, android.graphics.Shader.TileMode.CLAMP));
            c.drawPath(snow, p); p.setShader(null);
        }
    }

    // ---- The Alpinist look (Season.alpinist): a compass ring lying on the map around the selected game's cover, as a hiker's ring lies around a watch. It turns with the shelf and with a
    // page's scrolling; the mark over it stands still ----
    private Bitmap ring;
    private int ringR;
    private float heading;
    private ValueAnimator turning;
    private final Paint ringPaint = new Paint(Paint.FILTER_BITMAP_FLAG | Paint.ANTI_ALIAS_FLAG);

    void turnTo(float deg) {
        if (turning != null) turning.cancel();
        if (!isAttachedToWindow() || !ValueAnimator.areAnimatorsEnabled()) { heading = deg; invalidate(); return; }
        turning = ValueAnimator.ofFloat(heading, deg);
        turning.setDuration(520);
        turning.setInterpolator(new android.view.animation.OvershootInterpolator(1.1f));   // (it settles as a needle does)
        turning.addUpdateListener(v -> { heading = (float) v.getAnimatedValue(); invalidate(); });
        turning.start();
    }
    void turnBy(float deg) { if (turning != null) turning.cancel(); heading += deg; invalidate(); }

    /** The ring, drawn once per size: two thin edges, a mark every 6 degrees and a longer one every 30, the four winds in letters and their halves as dots */
    private Bitmap ring(int r) {
        if (ring != null && ringR == r) return ring;
        ringR = r;
        ring = Bitmap.createBitmap(2 * r, 2 * r, Bitmap.Config.ARGB_8888);
        Canvas c = new Canvas(ring);
        Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        c.translate(r, r);
        float out = r - 2 * density, in = out - 25 * density;
        p.setStyle(Paint.Style.STROKE);
        p.setStrokeWidth(out - in);
        p.setColor(0x33071509);
        c.drawCircle(0, 0, (out + in) / 2, p);
        p.setColor(0xFFFFFFFF);   // (a shader takes the paint's alpha)
        p.setShader(new android.graphics.SweepGradient(0, 0, new int[] {0xFFE9CC86, 0xFFA98138, 0xFFF3DFA6, 0xFFB08A40, 0xFFE9CC86}, null));   // gold, with the light going round it
        p.setStrokeWidth(1.6f * density);
        c.drawCircle(0, 0, out, p);
        p.setStrokeWidth(density);
        c.drawCircle(0, 0, in, p);
        p.setShader(null);
        p.setTypeface(android.graphics.Typeface.create("sans-serif", android.graphics.Typeface.BOLD));
        p.setTextAlign(Paint.Align.CENTER);
        p.setTextSize(15 * density);
        String[] winds = {"N", "E", "S", "W"};
        for (int k = 0; k < 60; k++) {
            c.save();
            c.rotate(k * 6);
            p.setColor(k == 0 ? 0xFFF3DFA6 : 0xFFD9B45F);
            if (k % 15 == 0) { p.setStyle(Paint.Style.FILL); c.drawText(winds[k / 15], 0, -(out + in) / 2 - (p.ascent() + p.descent()) / 2, p); }
            else if (k % 5 == 0 && k % 15 != 0) { p.setStyle(Paint.Style.STROKE); p.setStrokeWidth(2 * density); c.drawLine(0, -out + 4 * density, 0, -in - 6 * density, p); }
            else if (k % 15 != 1 && k % 15 != 14) { p.setStyle(Paint.Style.STROKE); p.setStrokeWidth(density); c.drawLine(0, -out + 4 * density, 0, -out + 10 * density, p); }
            c.restore();
        }
        return ring;
    }

    private void drawCompass(Canvas canvas, int w, int h) {
        boolean rtl = getResources().getConfiguration().getLayoutDirection() == LAYOUT_DIRECTION_RTL;
        int r = Math.round(w < h ? w * 0.42f : h * 0.375f);   // around Home's cover: its corners stay inside the ring, the ring under the bar and over the shelf
        float cx = w < h ? w / 2f : w - 126 * density, cy = h * (w < h ? 0.26f : 0.443f);
        if (rtl) cx = w - cx;
        ringPaint.setAlpha(quiet ? 64 : 175);   // (behind words it stays low)
        canvas.save();
        canvas.rotate(heading, cx, cy);
        canvas.drawBitmap(ring(r), cx - r, cy - r, ringPaint);
        canvas.restore();
        android.graphics.Path m = new android.graphics.Path();   // the mark it is read against
        float d = density, top = cy - r;
        m.moveTo(cx, top + 5 * d); m.lineTo(cx - 5 * d, top - 5 * d); m.lineTo(cx + 5 * d, top - 5 * d); m.close();
        lamp.setStyle(Paint.Style.FILL);
        lamp.setColor(quiet ? 0x66F8F1DE : 0xCCF8F1DE);
        canvas.drawPath(m, lamp);
    }

    // ---- Christmas (Season): lights on the page's trees, a star on the tallest of them, and a string of lights along the top; each lamp glows a little in its own time ----
    private static final int[] LAMPS = {0xFFFF5A5F, 0xFFFFC94D, 0xFF6FE08C, 0xFF6EC6FF, 0xFFFF9A4D};
    private float[] lamps;   // x, y, radius, color, phase for each
    private float[] star;    // x, y, radius
    private final Paint lamp = new Paint(Paint.ANTI_ALIAS_FLAG);

    private void lampsFor(int w, int h) {
        java.util.ArrayList<float[]> l = new java.util.ArrayList<>();
        float best = 0;
        star = null;
        float size = 74 * density, foot = h - 5 * density, x = -size * 0.2f;   // the nearer row of winter()
        for (int k = 0; x < w + size; k++) {
            double n = Math.sin(k * 12.9898 + 78.233) * 43758.5453; float v = (float) (n - Math.floor(n));
            float ht = size * (0.62f + 0.42f * v), half = ht * 0.29f, y = foot + 3 * density * (v - 0.5f);
            for (int t = 0; t < 4; t++) {
                float top = y - ht + ht * 0.21f * t, low = top + ht * (0.30f + 0.035f * t), wide = half * (0.42f + 0.195f * t);
                int m = 2 + t / 2;
                for (int i = 0; i < m; i++) {
                    float u = m == 1 ? 0.5f : (i + 0.5f) / m;
                    l.add(new float[] {x - wide * 0.78f + 2 * wide * 0.78f * u, low - ht * (0.03f + 0.05f * (float) Math.sin(u * Math.PI)), 1.25f * density, (k * 3 + t * 2 + i) % LAMPS.length, (k * 1.7f + t * 2.3f + i * 0.9f) % 6.28f});
                }
            }
            if (ht > best && x > w * 0.06f && x < w * 0.94f) { best = ht; star = new float[] {x, y - ht - 2 * density, 5.2f * density}; }
            x += size * (0.44f + 0.62f * (float) Math.abs(Math.sin(k * 4.1 + 2)));
        }
        float span = 132 * density;   // the string along the top hangs in even bows
        int bows = Math.max(1, Math.round(w / span));
        span = w / (float) bows;
        for (int b = 0; b < bows; b++) for (int i = 0; i < 6; i++) {
            float u = (i + 0.5f) / 6;
            l.add(new float[] {(b + u) * span, wire(u) + 3.2f * density, 2.3f * density, (b * 6 + i) % LAMPS.length, (b * 2.1f + i * 1.3f) % 6.28f});
        }
        lamps = new float[l.size() * 5];
        for (int k = 0; k < l.size(); k++) System.arraycopy(l.get(k), 0, lamps, k * 5, 5);
        bow = span;
    }
    private float bow;
    /** The wire's height at u (0..1) along one bow */
    private float wire(float u) { return density * (1.5f + 7 * 4 * u * (1 - u)); }

    private void drawLamps(Canvas c, int w, int h) {
        if (lamps == null || lampsW != w || lampsH != h) { lampsFor(w, h); lampsW = w; lampsH = h; }
        lamp.setStyle(Paint.Style.STROKE);
        lamp.setStrokeWidth(1.1f * density);
        lamp.setColor(0xFF1D5A44);
        android.graphics.Path wire = new android.graphics.Path();
        wire.moveTo(0, wire(0));
        for (float x = 0; x < w - 1; x += bow) wire.quadTo(x + bow / 2, 2 * wire(0.5f) - wire(0), x + bow, wire(0));
        c.drawPath(wire, lamp);
        lamp.setStyle(Paint.Style.FILL);
        for (int k = 0; k < lamps.length; k += 5) {
            float glow = 0.72f + 0.28f * (float) Math.sin(phase * 1.6 + lamps[k + 4]);
            if (quiet && lamps[k + 1] > h / 2f) glow *= 0.32f;
            int col = LAMPS[(int) lamps[k + 3]];
            lamp.setColor(col & 0x00FFFFFF | Math.round(46 * glow) << 24);
            c.drawCircle(lamps[k], lamps[k + 1], lamps[k + 2] * 2.9f, lamp);
            lamp.setColor(col & 0x00FFFFFF | Math.round(255 * Math.min(1f, glow * 1.1f)) << 24);
            c.drawCircle(lamps[k], lamps[k + 1], lamps[k + 2], lamp);
        }
        if (star != null && !quiet) {
            android.graphics.Path s = new android.graphics.Path();
            for (int i = 0; i < 10; i++) {
                double a = -Math.PI / 2 + i * Math.PI / 5;
                float r = (i & 1) == 0 ? star[2] : star[2] * 0.45f, px = star[0] + r * (float) Math.cos(a), py = star[1] + r * (float) Math.sin(a);
                if (i == 0) s.moveTo(px, py); else s.lineTo(px, py);
            }
            s.close();
            lamp.setColor(0x33FFD968);
            c.drawCircle(star[0], star[1], star[2] * 2.2f, lamp);
            lamp.setColor(0xFFFFD968);
            c.drawPath(s, lamp);
        }
    }
    private int lampsW, lampsH;
    private boolean quiet;
    /** A page with words over the trees (every one but Home): their lights are low and there is no star */
    public void setQuiet(boolean on) { if (quiet != on) { quiet = on; invalidate(); } }

    private void drawMap(Canvas canvas, int w, int h) {
        canvas.drawBitmap(map(w, h), 0, 0, null);
        if (Season.alpinist) drawCompass(canvas, w, h);
        if (glow == null) return;
        canvas.save();
        if (getResources().getConfiguration().getLayoutDirection() == LAYOUT_DIRECTION_RTL) canvas.scale(-1f, 1f, w / 2f, 0);   // the cover is at the left then
        int bg = Ui.col(getContext(), R.color.bn_bg), clear = bg & 0x00FFFFFF;
        if (mapShade == null) {
            mapShade = new android.graphics.LinearGradient(0, h * 0.35f, 0, h * 0.86f, clear, bg, android.graphics.Shader.TileMode.CLAMP);
            mapShadeSide = new android.graphics.LinearGradient(w * 0.28f, 0, w * 0.85f, 0, bg, clear, android.graphics.Shader.TileMode.CLAMP);
        }
        glowPaint.setAlpha(Math.round(115 * glowShare));
        android.graphics.RectF r = new android.graphics.RectF(w * 0.28f, 0, w, h * 0.86f);
        int save = canvas.saveLayer(r, null);   // the light alone fades into the page: the lines stay as they are
        canvas.drawBitmap(glow, null, r, glowPaint);
        shadePaint.setXfermode(new android.graphics.PorterDuffXfermode(android.graphics.PorterDuff.Mode.DST_OUT));
        shadePaint.setShader(mapShade);
        canvas.drawRect(r, shadePaint);
        shadePaint.setShader(mapShadeSide);
        canvas.drawRect(r, shadePaint);
        canvas.restoreToCount(save);
        canvas.restore();
    }

    /** Snow falling over the range (mode 4) and over the map (mode 5) */
    public void setSnow(boolean on) { snow = on; update(); invalidate(); }

    /** Animates while true and the system's animations are on (Settings: remove animations / animator duration scale 0 = still). */
    public void setRunning(boolean on) {
        wanted = on;
        update();
    }

    private boolean tiles() { return mode == 0 || mode == 3; }

    private boolean running() { return (tiles() || mode == 4 || mode == 5 && snow) && wanted && attached && ValueAnimator.areAnimatorsEnabled(); }

    @Override protected void onSizeChanged(int w, int h, int ow, int oh) {
        super.onSizeChanged(w, h, ow, oh);
        if (range != null) { range.recycle(); range = null; }
        if (sky != null) { sky.recycle(); sky = null; }
        auroraShader = null;
        if (map != null) { map.recycle(); map = null; }
        mapShade = mapShadeSide = null;
    }

    // ---- Alpine night (build 526): the range under a clear night sky ----
    // The still parts are two bitmaps made once per size: the sky (its gradient, a glow along the horizon, the stars and the moon with its halo) and the range on a
    // clear ground (three ridges lit from above, moonlit snow on the higher two, a band of mist between them, the pines). Between them each frame draws the aurora,
    // two soft curtains whose lower edges wave slowly (AlpineRange.aurora), and the few stars that twinkle; over them the drifting mist and the snowfall
    private Bitmap sky;
    private android.graphics.Shader auroraShader;
    private final Paint aurora = new Paint(Paint.ANTI_ALIAS_FLAG), twinkle = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final android.graphics.Path auroraPath = new android.graphics.Path();
    private static final int STARS = 170, TWINKLE_EVERY = 6;   // every 6th star twinkles (drawn each frame, not in the bitmap)
    private static final float[][] STAR = AlpineRange.stars(STARS);

    private Bitmap nightSky(int w, int h) {
        if (sky != null && sky.getWidth() == w && sky.getHeight() == h) return sky;
        Bitmap b = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888);
        Canvas c = new Canvas(b);
        Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        p.setShader(new android.graphics.LinearGradient(0, 0, 0, h * 0.82f, new int[]{0xFF02100B, 0xFF062A1F, 0xFF0D4535, 0xFF1B6650}, new float[]{0f, 0.42f, 0.78f, 1f},
                android.graphics.Shader.TileMode.CLAMP));
        c.drawRect(0, 0, w, h, p);
        p.setShader(new android.graphics.RadialGradient(w * 0.5f, h * 0.74f, Math.max(w, h) * 0.62f, new int[]{0x3A3FC7A8, 0x123FA0C7, 0x00000000}, new float[]{0f, 0.5f, 1f},
                android.graphics.Shader.TileMode.CLAMP));   // the glow along the horizon: the aurora's light low in the sky
        c.drawRect(0, 0, w, h, p);
        p.setShader(null);
        float[][] st = STAR;
        for (int k = 0; k < st.length; k++) {
            if (k % TWINKLE_EVERY == 0) continue;
            float r = density * (0.45f + 0.75f * st[k][2] * st[k][2]);
            p.setColor(k % 11 == 0 ? 0xFFDDE8FF : 0xFFFFFFFF);
            p.setAlpha(Math.round(70 + 150 * st[k][2] * st[k][2]));
            c.drawCircle(st[k][0] * w, st[k][1] * 1.35f * h, r, p);
        }
        float mx = w * 0.87f, my = h * 0.27f, mr = 17 * density;   // the moon, its halo and two faint seas
        p.setShader(new android.graphics.RadialGradient(mx, my, mr * 5.5f, new int[]{0x40D6E6FF, 0x14A9C7F0, 0x00000000}, new float[]{0f, 0.35f, 1f},
                android.graphics.Shader.TileMode.CLAMP));
        c.drawCircle(mx, my, mr * 5.5f, p);
        p.setShader(new android.graphics.RadialGradient(mx - mr * 0.35f, my - mr * 0.35f, mr * 1.4f, 0xFFFBF8EC, 0xFFDCD8C8, android.graphics.Shader.TileMode.CLAMP));
        c.drawCircle(mx, my, mr, p);
        p.setShader(null);
        p.setColor(0x1A5A6070);
        c.drawCircle(mx + mr * 0.30f, my - mr * 0.15f, mr * 0.32f, p);
        c.drawCircle(mx - mr * 0.25f, my + mr * 0.35f, mr * 0.22f, p);
        sky = b;
        return b;
    }

    private Bitmap nightRange(int w, int h) {
        if (range != null && range.getWidth() == w && range.getHeight() == h) return range;
        Bitmap b = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888);
        Canvas c = new Canvas(b);
        Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        int[][] fill = {{0xFF3B7A66, 0xFF1D4A3B}, {0xFF20503F, 0xFF0D2C22}, {0xFF0E3024, 0xFF051912}};   // each ridge lighter at its crest (moonlight), far to near
        int[] snowCol = {0xE0E6F0FA, 0xC8D2E2F2, 0};
        Paint rim = new Paint(Paint.ANTI_ALIAS_FLAG);
        rim.setStyle(Paint.Style.STROKE);
        rim.setStrokeWidth(1.2f * density);
        rim.setStrokeJoin(Paint.Join.ROUND);
        for (int i = 0; i < 3; i++) {
            float[] r = AlpineRange.ridge(i);
            float top = 1f;
            for (float v : r) top = Math.min(top, v);
            android.graphics.Path path = new android.graphics.Path(), crest = new android.graphics.Path();
            path.moveTo(0, h);
            for (int k = 0; k < r.length; k++) {
                float x = w * k / (float) (r.length - 1), y = r[k] * h;
                path.lineTo(x, y);
                if (k == 0) crest.moveTo(x, y); else crest.lineTo(x, y);
            }
            path.lineTo(w, h);
            path.close();
            p.setShader(new android.graphics.LinearGradient(0, top * h, 0, h, fill[i][0], fill[i][1], android.graphics.Shader.TileMode.CLAMP));
            c.drawPath(path, p);
            p.setShader(null);
            if (AlpineRange.SNOW[i] < 1f) {
                android.graphics.Path cap = new android.graphics.Path();
                cap.moveTo(0, r[0] * h);
                for (int k = 1; k < r.length; k++) cap.lineTo(w * k / (float) (r.length - 1), r[k] * h);
                for (int k = r.length - 1; k >= 0; k--) cap.lineTo(w * k / (float) (r.length - 1), AlpineRange.snowBottom(i, r, k) * h);
                cap.close();
                p.setColor(snowCol[i]);
                c.drawPath(cap, p);
            }
            rim.setColor(i == 0 ? 0x66CFE4FF : i == 1 ? 0x44CFE4FF : 0x22CFE4FF);   // moonlight along the crest
            c.drawPath(crest, rim);
            if (i < 2) {   // mist lying in the valley in front of this ridge
                float base = AlpineRange.BASE[i] * h;
                p.setShader(new android.graphics.LinearGradient(0, base - 40 * density, 0, base + 30 * density, new int[]{0x00A8C8E0, 0x26A8C8E0, 0x00A8C8E0},
                        new float[]{0f, 0.6f, 1f}, android.graphics.Shader.TileMode.CLAMP));
                c.drawRect(0, base - 40 * density, w, base + 30 * density, p);
                p.setShader(null);
            }
            if (i == 2) {
                p.setColor(0xFF03130D);
                for (float[] pine : AlpineRange.pines(Math.max(6, w / Math.round(26 * density)))) {
                    float x = pine[0] * w, y = AlpineRange.at(r, pine[0]) * h + 2 * density, ht = 30 * density * pine[1], half = ht * 0.30f;
                    android.graphics.Path t = new android.graphics.Path();   // three tiers of branches
                    t.moveTo(x, y - ht); t.lineTo(x + half * 0.6f, y - ht * 0.62f); t.lineTo(x - half * 0.6f, y - ht * 0.62f); t.close();
                    t.moveTo(x, y - ht * 0.78f); t.lineTo(x + half * 0.82f, y - ht * 0.32f); t.lineTo(x - half * 0.82f, y - ht * 0.32f); t.close();
                    t.moveTo(x, y - ht * 0.52f); t.lineTo(x + half, y); t.lineTo(x - half, y); t.close();
                    c.drawPath(t, p);
                }
            }
        }
        range = b;
        return b;
    }

    /** The aurora: two curtains, mint below fading to blue and then to nothing above, their lower edges waving slowly; faded out at both sides */
    private void drawAurora(Canvas canvas, int w, int h) {
        if (auroraShader == null) {
            int mint = 0x007FE0BE, blue = Ui.col(getContext(), R.color.al_aurora) & 0x00FFFFFF;
            android.graphics.Shader v = new android.graphics.LinearGradient(0, h * 0.18f, 0, h * 0.53f, new int[]{blue, 0x30000000 | blue, 0x70000000 | mint, 0x18000000 | mint},
                    new float[]{0f, 0.45f, 0.86f, 1f}, android.graphics.Shader.TileMode.CLAMP);
            android.graphics.Shader across = new android.graphics.LinearGradient(0, 0, w, 0, new int[]{0x00FFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0x00FFFFFF},
                    new float[]{0f, 0.25f, 0.7f, 1f}, android.graphics.Shader.TileMode.CLAMP);
            auroraShader = new android.graphics.ComposeShader(v, across, android.graphics.PorterDuff.Mode.DST_IN);
        }
        aurora.setShader(auroraShader);
        int n = 48;
        for (int j = 0; j < 2; j++) {
            auroraPath.rewind();
            for (int k = 0; k <= n; k++) {
                float x = w * k / (float) n, y = AlpineRange.aurora(j, k / (float) n, phase, true) * h;
                if (k == 0) auroraPath.moveTo(x, y); else auroraPath.lineTo(x, y);
            }
            for (int k = n; k >= 0; k--) auroraPath.lineTo(w * k / (float) n, AlpineRange.aurora(j, k / (float) n, phase, false) * h);
            auroraPath.close();
            aurora.setAlpha(j == 0 ? 255 : 150);
            canvas.drawPath(auroraPath, aurora);
        }
    }

    /** The stars the sky bitmap leaves out: each brightens and dims on its own slow beat */
    private void drawTwinkle(Canvas canvas, int w, int h) {
        float[][] st = STAR;
        twinkle.setColor(0xFFFFFFFF);
        for (int k = 0; k < st.length; k += TWINKLE_EVERY) {
            double beat = 0.5 + 0.5 * Math.sin(phase * (0.6 + 0.9 * st[k][2]) + k * 1.7);
            twinkle.setAlpha((int) Math.round(60 + 190 * beat * st[k][2]));
            canvas.drawCircle(st[k][0] * w, st[k][1] * 1.35f * h, density * (0.7f + 0.9f * st[k][2]), twinkle);
        }
    }

    /** Mode 4's still part, drawn once per size: the sky's gradient, the stars (night), the three ridges far to near with their snow, the pines on the nearest */
    private Bitmap range(int w, int h) {
        if (range != null && range.getWidth() == w && range.getHeight() == h) return range;
        Bitmap b = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888);
        Canvas c = new Canvas(b);
        Paint p = new Paint(Paint.ANTI_ALIAS_FLAG);
        int skyTop = night ? 0xFF09121A : 0xFFDCE9F2, skyLow = night ? 0xFF17293A : 0xFFF3F7FA;
        p.setShader(new android.graphics.LinearGradient(0, 0, 0, h * 0.8f, skyTop, skyLow, android.graphics.Shader.TileMode.CLAMP));
        c.drawRect(0, 0, w, h, p);
        p.setShader(null);
        if (night) {
            for (float[] st : AlpineRange.stars(70)) {
                p.setColor(0xFFFFFFFF);
                p.setAlpha(Math.round(150 * st[2]));
                c.drawCircle(st[0] * w, st[1] * h, density * (0.6f + 0.6f * st[2]), p);
            }
        }
        int[] fill = night ? new int[] {0xFF203546, 0xFF182B39, 0xFF11212A} : new int[] {0xFFBACCD9, 0xFF94ADBD, 0xFF6C8C7C};
        int snow = night ? 0x55D8E6F0 : 0xE6FFFFFF;
        for (int i = 0; i < 3; i++) {
            float[] r = AlpineRange.ridge(i);
            android.graphics.Path path = new android.graphics.Path();
            path.moveTo(0, h);
            for (int k = 0; k < r.length; k++) path.lineTo(w * k / (float) (r.length - 1), r[k] * h);
            path.lineTo(w, h);
            path.close();
            p.setColor(fill[i]);
            c.drawPath(path, p);
            if (AlpineRange.SNOW[i] < 1f) {   // the snow: caps along the ridge above its snow line (AlpineRange.snowBottom)
                android.graphics.Path cap = new android.graphics.Path();
                cap.moveTo(0, r[0] * h);
                for (int k = 1; k < r.length; k++) cap.lineTo(w * k / (float) (r.length - 1), r[k] * h);
                for (int k = r.length - 1; k >= 0; k--) cap.lineTo(w * k / (float) (r.length - 1), AlpineRange.snowBottom(i, r, k) * h);
                cap.close();
                p.setColor(snow);
                c.drawPath(cap, p);
            }
            if (i == 2) {   // pines standing on the nearest ridge
                float[] near = r;
                p.setColor(night ? 0xFF0B1813 : 0xFF46685A);
                for (float[] pine : AlpineRange.pines(Math.max(6, w / Math.round(28 * density)))) {
                    float x = pine[0] * w, y = AlpineRange.at(near, pine[0]) * h + 2 * density, ht = 26 * density * pine[1], half = ht * 0.32f;
                    android.graphics.Path t = new android.graphics.Path();   // two tiers of branches
                    t.moveTo(x, y - ht); t.lineTo(x + half * 0.8f, y - ht * 0.42f); t.lineTo(x - half * 0.8f, y - ht * 0.42f); t.close();
                    t.moveTo(x, y - ht * 0.68f); t.lineTo(x + half, y); t.lineTo(x - half, y); t.close();
                    c.drawPath(t, p);
                }
            }
        }
        range = b;
        return b;
    }

    /** Mode 4's moving part: three soft clouds drifting right, wrapping past the edges */
    private void drawClouds(Canvas canvas, int w, int h) {
        cloud.setColor(night ? (BuildConfig.NX_ALPINE ? 0x0EB8C8D6 : 0x16B8C8D6) : 0x73FFFFFF);   // (Alpine night: thin wisps of mist)
        float[][] cl = {{0.10f, 0.10f, 1.0f}, {0.55f, 0.17f, 0.75f}, {0.85f, 0.07f, 0.6f}};   // start x, y (shares) and size
        float span = w + 260 * density;
        for (float[] k : cl) {
            float cw = 150 * density * k[2], ch = 34 * density * k[2];
            float x = (float) ((k[0] * span + phase * 6 * density * (0.6 + k[2] * 0.4)) % span) - 130 * density, y = k[1] * h;
            canvas.drawOval(x, y, x + cw, y + ch, cloud);   // a flat base and two puffs (they overlap: soft, uneven white)
            canvas.drawOval(x + cw * 0.15f, y - ch * 0.40f, x + cw * 0.55f, y + ch * 0.6f, cloud);
            canvas.drawOval(x + cw * 0.42f, y - ch * 0.65f, x + cw * 0.80f, y + ch * 0.5f, cloud);
        }
    }

    /** Mode 4's snowfall: each flake a soft dot, bigger and brighter when nearer; by day with a faint blue-grey edge so it shows on the pale sky */
    private void drawSnow(Canvas canvas, int w, int h) {
        int n = AlpineRange.flakeCount(w, h, density);
        flake.setColor(0xFFFFFFFF);
        flakeEdge.setColor(0xFF6F8EA3);
        for (int k = 0; k < n; k++) {
            float[] f = AlpineRange.flake(k, phase);
            float x = f[0] * w, y = f[1] * h, r = density * (0.9f + 1.6f * f[2]);
            if (!night) { flakeEdge.setAlpha(Math.round(70 * f[3])); canvas.drawCircle(x, y, r + density * 0.6f, flakeEdge); }
            flake.setAlpha(Math.round((mode == 5 ? 105 : night ? 200 : 240) * f[3]));   // (over the map: faint, behind the words)
            canvas.drawCircle(x, y, r, flake);
        }
    }

    private void update() {
        boolean running = running();
        if (running && !posted) {
            lastNs = 0;
            posted = true;
            Choreographer.getInstance().postFrameCallback(this);
        } else if (!running && posted) {
            posted = false;
            Choreographer.getInstance().removeFrameCallback(this);
        }
    }

    @Override public void doFrame(long nowNs) {
        posted = false;
        if (!running()) return;
        if (lastNs == 0) lastNs = nowNs;
        long dt = nowNs - lastNs;
        if (dt >= (mode >= 4 ? (snow ? 33_000_000L : 50_000_000L) : MIN_FRAME_NS)) {   // the range: 30 redraws a second with snow falling, 20 for the clouds alone
            phase += Math.min(dt, 100_000_000L) / 1e9;   // a long stall does not jump
            lastNs = nowNs;
            invalidate();
        }
        posted = true;
        Choreographer.getInstance().postFrameCallback(this);
    }

    @Override protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        attached = true;
        update();
    }

    @Override protected void onDetachedFromWindow() {
        attached = false;
        update();
        super.onDetachedFromWindow();
    }

    private Bitmap banana() {
        if (mode == 3) { if (ocarina == null) ocarina = tile(R.drawable.ic_ocarina); return ocarina; }
        if (banana == null) banana = tile(R.drawable.ic_banana);
        return banana;
    }

    private Bitmap tile(int res) {
        int px = Math.max(1, Math.round(BananaGrid.TILE_DP * density));
        Drawable d = getContext().getDrawable(res);
        Bitmap b = Bitmap.createBitmap(px, px, Bitmap.Config.ARGB_8888);
        d.setBounds(0, 0, px, px);
        d.draw(new Canvas(b));
        return b;
    }

    /** Called once for each banana popped (the launcher counts it and gives a light tick) */
    public void setOnPop(Runnable r) { onPop = r; }

    /**
     * A tap at (x, y) in this view's coordinates: pops the banana under it, if there is one that is not already popped or growing back.
     * It bursts (see {@link #onDraw}), stays away for 5 s, then grows back; the pop is pinned to its grid cell, so it drifts with the grid.
     * @return true when a banana was popped
     */
    public boolean popAt(float x, float y) {
        long k = BananaGrid.hit(x, y, getWidth(), getHeight(), phase * BananaGrid.SPEED_X_DP * density, phase * BananaGrid.SPEED_Y_DP * density, density);
        if (!tiles() || k == BananaGrid.NONE) return false;
        long now = SystemClock.uptimeMillis();
        Long at = popped.get(k);
        if (at != null && now - at < RESPAWN_MS + GROW_MS) return false;
        popped.put(k, now);
        invalidate();
        if (!running()) postInvalidateDelayed(RESPAWN_MS + GROW_MS);   // a still picture: the banana comes back without an animation
        if (onPop != null) onPop.run();
        return true;
    }

    /** A banana's look at this time since its pop: scale and alpha factor, and how far its flecks have flown (0 = none) */
    private void drawBanana(Canvas canvas, Bitmap b, float half, Long at, long now, boolean odd) {
        float scale = 1f, alpha = 1f, burst = -1f;
        if (at != null) {
            long age = now - at;
            boolean anim = ValueAnimator.areAnimatorsEnabled();
            if (age < POP_MS && anim) {   // burst: swells out of its shape while fading, flecks fly out
                float t = age / (float) POP_MS, e = 1f - (1f - t) * (1f - t);
                scale = 1f + 0.45f * e;
                alpha = 1f - t;
                burst = e;
            } else if (age < RESPAWN_MS || !anim && age < RESPAWN_MS + GROW_MS) {
                return;   // gone
            } else {      // back: grows from nothing, a little past full size, then settles
                float t = Math.min(1f, (age - RESPAWN_MS) / (float) GROW_MS);
                float o = t - 1f;
                scale = Math.max(0f, 1f + 2.2f * o * o * o + 1.2f * o * o);   // overshoot ease-out
                alpha = Math.min(1f, t * 2f);
            }
        }
        if (burst >= 0) {
            float reach = BananaGrid.HIT_DP * density * 1.3f * burst, r = 3.2f * density * (1f - burst * 0.6f);
            shard.setAlpha((int) (Math.min(255, baseAlpha * 3) * (1f - burst)));
            for (int s = 0; s < SHARDS; s++) {
                double a = s * 2 * Math.PI / SHARDS + 0.4;
                canvas.drawCircle((float) Math.cos(a) * reach, (float) Math.sin(a) * reach, r, shard);
            }
        }
        paint.setAlpha(Math.round(baseAlpha * alpha));
        canvas.save();
        canvas.rotate(odd ? 28f : -8f);
        canvas.scale(scale, scale);
        canvas.drawBitmap(b, -half, -half, paint);
        canvas.restore();
        paint.setAlpha(baseAlpha);
    }

    @Override protected void onDraw(Canvas canvas) {
        int w = getWidth(), h = getHeight();
        if (w == 0 || h == 0) return;
        if (mode == 2 && picture != null) {   // centre-crop, then the veil
            float k = Math.max(w / (float) picture.getWidth(), h / (float) picture.getHeight());
            canvas.save();
            canvas.translate((w - picture.getWidth() * k) / 2f, (h - picture.getHeight() * k) / 2f);
            canvas.scale(k, k);
            canvas.drawBitmap(picture, 0, 0, picPaint);
            canvas.restore();
            canvas.drawRect(0, 0, w, h, scrim);
            return;
        }
        if (mode == 5) { drawMap(canvas, w, h); if (Season.on) drawLamps(canvas, w, h); if (snow) drawSnow(canvas, w, h); return; }
        if (mode == 4 && night && BuildConfig.NX_ALPINE) {   // Alpine night
            canvas.drawBitmap(nightSky(w, h), 0, 0, null);
            drawTwinkle(canvas, w, h);
            drawAurora(canvas, w, h);
            canvas.drawBitmap(nightRange(w, h), 0, 0, null);
            drawClouds(canvas, w, h);
            if (snow) drawSnow(canvas, w, h);
            return;
        }
        if (mode == 4) {
            canvas.drawBitmap(range(w, h), 0, 0, null);
            drawClouds(canvas, w, h);
            if (snow) drawSnow(canvas, w, h);
            return;
        }
        if (!tiles()) return;
        Bitmap b = banana();
        float step = BananaGrid.STEP_DP * density, row = BananaGrid.ROW_DP * density, half = b.getWidth() / 2f;
        // Rows alternate a half step sideways and a mirrored tilt, so the pattern repeats every step across and every two rows down.
        // Each banana has an absolute row and column (BananaGrid), which do not change as the drift wraps: that is how a pop stays on its banana.
        double wx = phase * BananaGrid.SPEED_X_DP * density, wy = phase * BananaGrid.SPEED_Y_DP * density;
        int shiftC = (int) Math.floor(wx / step), shiftR = (int) Math.floor(wy / (2 * row));
        float cx = w / 2f, cy = h / 2f, reach = (float) Math.hypot(w, h) / 2f + step;
        int cols = (int) Math.ceil(reach / step) + 1, rows = 2 * ((int) Math.ceil(reach / row / 2) + 1);
        long now = SystemClock.uptimeMillis();
        if (!popped.isEmpty()) popped.values().removeIf(at -> now - at >= RESPAWN_MS + GROW_MS);   // grown back: forgotten
        canvas.save();
        canvas.rotate(BananaGrid.GRID_DEG, cx, cy);
        for (int r = -rows; r <= rows; r++) {
            int rowId = r - 2 * shiftR - 1;
            for (int c = -cols; c <= cols; c++) {
                int colId = c - shiftC - 1;
                canvas.save();
                canvas.translate(cx + (float) BananaGrid.centreX(rowId, colId, step, wx), cy + (float) BananaGrid.centreY(rowId, row, wy));
                drawBanana(canvas, b, half, popped.isEmpty() ? null : popped.get(BananaGrid.key(rowId, colId)), now, BananaGrid.odd(rowId));
                canvas.restore();
            }
        }
        canvas.restore();
    }
}
