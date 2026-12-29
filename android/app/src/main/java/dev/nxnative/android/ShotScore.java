package dev.nxnative.android;

/**
 * How well a picture of the running game would do as its tile: contrast, colour and detail, 0 for a black, white, faded or flat one (a loading screen, a fade between two
 * scenes). Plain Java on an ARGB array, so the JVM test runs it
 */
final class ShotScore {
    private ShotScore() {}

    /** 0: not usable; more is better (a typical game scene: 40 to 120) */
    static float of(int[] px, int w, int h) {
        int n = w * h;
        if (n == 0 || px.length < n) return 0;
        double sum = 0, sq = 0, rg = 0, yb = 0, rg2 = 0, yb2 = 0, edge = 0;
        int dark = 0;
        float[] y = new float[n];
        for (int i = 0; i < n; i++) {
            int r = px[i] >> 16 & 255, g = px[i] >> 8 & 255, b = px[i] & 255;
            float l = 0.299f * r + 0.587f * g + 0.114f * b;
            y[i] = l;
            sum += l; sq += l * l;
            if (l < 14) dark++;
            double a = r - g, c = 0.5 * (r + g) - b;
            rg += a; yb += c; rg2 += a * a; yb2 += c * c;
        }
        double mean = sum / n, dev = Math.sqrt(Math.max(0, sq / n - mean * mean));
        if (mean < 22 || mean > 236 || dev < 14 || dark > n * 0.62) return 0;
        for (int j = 0; j + 1 < h; j++) for (int i = 0; i + 1 < w; i++) edge += Math.abs(y[j * w + i] - y[j * w + i + 1]) + Math.abs(y[j * w + i] - y[(j + 1) * w + i]);
        edge /= n;
        double ma = rg / n, mb = yb / n, sa = Math.sqrt(Math.max(0, rg2 / n - ma * ma)), sb = Math.sqrt(Math.max(0, yb2 / n - mb * mb));
        double colour = Math.sqrt(sa * sa + sb * sb) + 0.3 * Math.sqrt(ma * ma + mb * mb);
        return (float) (0.55 * Math.min(dev, 70) + 0.65 * Math.min(colour, 90) + 0.9 * Math.min(edge, 30));
    }
}
