package dev.nxnative.android;

/**
 * The geometry of Alpine's "Alpine range" background (BananaBackgroundView mode 4): ridgelines made by midpoint displacement from a fixed seed, so the same range is
 * drawn on every start and every screen size (only stretched), and the spots where pines stand on the nearest ridge. Pure math, no Android types (AlpineRangeJvmTest).
 */
final class AlpineRange {
    private AlpineRange() {}

    /** The ridges, far to near: the seed, the baseline and the height of the peaks (both as a share of the screen's height, from the top), and the snow line
     *  (the share of a ridge's peak height above which it is white; 1 = no snow) */
    static final int[] SEEDS = {7, 23, 41};
    static final float[] BASE = {0.54f, 0.66f, 0.80f}, AMP = {0.20f, 0.13f, 0.07f}, SNOW = {0.5f, 0.8f, 1f};
    static final int POINTS = 65, ANCHOR = 8;   // 2^6 + 1 points across each ridge; a random height every 8 of them, the rest by halving

    /** A small fixed random sequence (an LCG): the same numbers for the same seed on every phone */
    static final class Rand {
        private long s;
        Rand(long seed) { s = seed * 6364136223846793005L + 1442695040888963407L; }
        /** In [-1, 1) */
        float next() { s = s * 6364136223846793005L + 1442695040888963407L; return ((s >>> 40) & 0xFFFFFF) / (float) (1 << 23) - 1f; }
    }

    /**
     * One ridge's heights at POINTS evenly spaced spots from the left edge to the right, as a share of the screen's height from the top. Midpoint displacement:
     * each halving of the spacing adds a random offset of half the size of the one before (rough 0.5), then the line is scaled so its highest peak is base - amp
     */
    static float[] ridge(int i) {
        float[] h = new float[POINTS];
        Rand r = new Rand(SEEDS[i]);
        for (int a = 0; a < POINTS; a += ANCHOR) h[a] = r.next();   // a few peaks and saddles across, then finer and finer detail between them
        float d = 0.55f;
        for (int step = ANCHOR; step > 1; step /= 2, d *= 0.58f)
            for (int a = 0; a + step < POINTS; a += step) h[a + step / 2] = (h[a] + h[a + step]) / 2f + r.next() * d;
        float lo = Float.MAX_VALUE, hi = -Float.MAX_VALUE;
        for (float v : h) { lo = Math.min(lo, v); hi = Math.max(hi, v); }
        float span = hi - lo < 1e-6f ? 1f : hi - lo;
        for (int k = 0; k < POINTS; k++) h[k] = BASE[i] - AMP[i] * (h[k] - lo) / span;   // the highest point: base - amp; the lowest: base
        return h;
    }

    /** The height of a ridge at x (a share of the width, 0..1), between its points */
    static float at(float[] h, float x) {
        float f = Math.max(0f, Math.min(1f, x)) * (h.length - 1);
        int k = Math.min(h.length - 2, (int) f);
        float t = f - k;
        return h[k] * (1f - t) + h[k + 1] * t;
    }

    /** The y (a share of the height) under which a ridge is white: its snow line */
    static float snowLine(int i) { return BASE[i] - AMP[i] * SNOW[i]; }

    /** The lower edge of the snow under point k of ridge i: a cap that follows the ridge, deepest on the highest peaks and ending at the snow line, with a small
     *  zigzag; the ridge's own height where it is below the snow line (no snow) */
    static float snowBottom(int i, float[] h, int k) {
        float line = snowLine(i);
        if (h[k] >= line) return h[k];
        return Math.min(line, h[k] + 0.55f * (line - h[k]) + ((k & 1) == 0 ? 0.08f : -0.05f) * AMP[i] * (line - h[k]) / (AMP[i] * SNOW[i]));
    }

    /** Where pines stand on the nearest ridge: n spots across (shares of the width), spaced unevenly; each with a size factor in [0.6, 1.2] */
    static float[][] pines(int n) {
        float[][] p = new float[n][2];
        Rand r = new Rand(97);
        for (int k = 0; k < n; k++) {
            p[k][0] = (k + 0.5f + r.next() * 0.35f) / n;
            p[k][1] = 0.9f + r.next() * 0.3f;
        }
        return p;
    }

    /** Fixed stars for the night sky: n spots (x, y as shares, y in the upper half) and a brightness in [0.3, 1] */
    static float[][] stars(int n) {
        float[][] s = new float[n][3];
        Rand r = new Rand(131);
        for (int k = 0; k < n; k++) {
            s[k][0] = (r.next() + 1f) / 2f;
            s[k][1] = (r.next() + 1f) / 4f;
            s[k][2] = 0.65f + r.next() * 0.35f;
        }
        return s;
    }

    /**
     * The aurora (Alpine night): curtain j's edge at x (a share of the width) after t seconds, as a share of the height from the top. lower: its lower edge, a
     * slow wave around 0.44 (curtain 0) or 0.50 (curtain 1), behind the ridges' peaks; else its upper edge, a taller and slower swell above it. One full sway takes about a minute
     */
    static float aurora(int j, float x, double t, boolean lower) {
        double base = j == 0 ? 0.44 : 0.50, ph = j * 2.1;
        double y = base + 0.035 * Math.sin(2 * Math.PI * (x * (1.3 + 0.4 * j) + t / (55 + 20 * j)) + ph) + 0.012 * Math.sin(2 * Math.PI * (x * 3.7 - t / 23) + ph);
        if (lower) return (float) y;
        double ht = 0.17 + 0.05 * Math.sin(2 * Math.PI * (x * 0.9 + t / 70) + 1 + ph);
        return (float) (y - ht);
    }

    // ---- Snow: the range's snowfall and the snow on Alpine's main buttons ----

    /** How many flakes fall on a w x h px screen at this density: about one per 5000 dp², 40 to 140 */
    static int flakeCount(int w, int h, float density) {
        float dp2 = w / density * (h / density);
        return Math.max(40, Math.min(140, Math.round(dp2 / 5000f)));
    }

    /**
     * Flake k at t seconds: {x, y, size, alpha}; x and y as shares of the screen (x in [0, 1), y in [-0.04, 1.04): a flake enters above the top and leaves below
     * the bottom, then starts again at the top), size in [0, 1] (bigger flakes are nearer: they fall faster and sway more), alpha in [0.55, 1]. Each flake falls
     * straight through in 10 to 25 s, swaying a little, with a light wind to the right. The same for the same k and t on every phone.
     */
    static float[] flake(int k, double t) {
        Rand r = new Rand(1009L + k * 7919L);
        float x0 = (r.next() + 1f) / 2f, y0 = (r.next() + 1f) / 2f, size = (r.next() + 1f) / 2f, ph = (r.next() + 1f) * (float) Math.PI;
        double speed = 0.042 + 0.058 * size, sway = 0.006 + 0.012 * size, hz = 0.12 + 0.16 * (1f - size);
        double y = (y0 + speed * t) % 1.08;
        double x = x0 + 0.005 * t + sway * Math.sin(2 * Math.PI * hz * t + ph);
        x -= Math.floor(x);
        return new float[] {(float) x, (float) (y - 0.04), size, 0.55f + 0.45f * size};
    }
}
