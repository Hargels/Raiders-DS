// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import java.util.HashMap;
import java.util.Map;
import java.util.Random;

/**
 * Raiders DS: the second screen of Splatoon Raiders as if someone had thrown paint at it. Every shape is worked out here from numbers (splats, drips, brush strokes, dots): no picture is in the app and
 * none of these comes from a game. Two inks at a time, the player's choice. Shapes are made once for a size and kept, as the CPU draws this screen while the game runs.
 */
final class InkLook {
    /** name, first ink, second ink, the ground */
    private static final Object[][] INKS = {{"Lemon + Grape", 0xFFEBFF38, 0xFF8748FF, 0xFF160F2B}, {"Bubblegum + Mint", 0xFFFF4FA3, 0xFF25E0B0, 0xFF1D0E24}, {"Tangerine + Ocean", 0xFFFF9326, 0xFF3D78FF, 0xFF0D1530}, {"Lagoon + Coral", 0xFF26E3EE, 0xFFFF5D62, 0xFF0B1A26}};
    static int count() { return INKS.length; }
    static String name(int i) { return (String) INKS[i][0]; }
    static int ink(int i, int which) { return (Integer) INKS[i][1 + which]; }

    /** The colour of words on an ink */
    static int on(int c) { return light(c) > .5f ? 0xFF120B22 : 0xFFFFFFFF; }
    private static float light(int c) { return ((c >> 16 & 255) * .299f + (c >> 8 & 255) * .587f + (c & 255) * .114f) / 255; }
    /** a to b, by t */
    static int mix(int a, int b, float t) { int r = 0xFF000000; for (int s = 0; s < 24; s += 8) r |= Math.round((a >> s & 255) + ((b >> s & 255) - (a >> s & 255)) * t) << s; return r; }
    /** An ink light enough to be read as words on the ground */
    static int words(int c) { return light(c) < .55f ? mix(c, 0xFFFFFFFF, .45f) : c; }

    private static final Map<String, Path> KEPT = new HashMap<>();

    /** A splat around 0,0 that reaches 1: a wobbly middle, arms that end in drops, and a few drops that came off. calm: hardly any arms, to put a picture on */
    static Path splat(int seed, boolean calm) {
        String k = "s" + seed + calm; Path p = KEPT.get(k); if (p != null) return p; p = new Path(); Random q = new Random(seed * 7919L + 13); if (calm) { double u = q.nextDouble() * 6.28, v = q.nextDouble() * 6.28; int m = 30; float[] x = new float[m], y = new float[m]; for (int i = 0; i < m; i++) { double a = i * 6.2832 / m, r = .925 + .045 * Math.sin(5 * a + u) + .03 * Math.sin(3 * a + v); x[i] = (float) (Math.cos(a) * r); y[i] = (float) (Math.sin(a) * r); } round(p, x, y); KEPT.put(k, p); return p; } int n = 9 + q.nextInt(4); float[] x = new float[n * 4], y = new float[n * 4]; double turn = q.nextDouble() * 6.28;
        for (int i = 0; i < n; i++) {
            double a = turn + i * 6.2832 / n + (q.nextDouble() - .5) * .22, w = 6.2832 / n; float in = .50f + q.nextFloat() * .08f, out = i % 2 == 0 ? .74f + q.nextFloat() * .18f : .58f + q.nextFloat() * .12f; double wide = i % 2 == 0 ? .13 : .2;
            double[] at = {a - w * .5, a - w * wide, a, a + w * wide}; float[] r = {in, (in + out) / 2, out, (in + out) / 2}; for (int j = 0; j < 4; j++) { x[i * 4 + j] = (float) Math.cos(at[j]) * r[j]; y[i * 4 + j] = (float) Math.sin(at[j]) * r[j]; }
            if (i % 2 == 0) { float d = .045f + q.nextFloat() * .05f, far = Math.min(1 - d, out + .03f); p.addCircle((float) Math.cos(a) * out * .96f, (float) Math.sin(a) * out * .96f, d * 1.25f, Path.Direction.CW); if (q.nextInt(3) > 0) p.addCircle((float) Math.cos(a + .1) * Math.min(1 - d, far + .1f), (float) Math.sin(a + .1) * Math.min(1 - d, far + .1f), d * .7f, Path.Direction.CW); }
        }
        round(p, x, y); KEPT.put(k, p); return p;
    }
    /** A smooth closed line through points (Catmull-Rom) */
    private static void round(Path p, float[] x, float[] y) {
        int n = x.length; p.moveTo(x[0], y[0]);
        for (int i = 0; i < n; i++) { int a = (i + n - 1) % n, b = (i + 1) % n, c = (i + 2) % n; p.cubicTo(x[i] + (x[b] - x[a]) / 6, y[i] + (y[b] - y[a]) / 6, x[b] - (x[c] - x[i]) / 6, y[b] - (y[c] - y[i]) / 6, x[b], y[b]); }
        p.close();
    }
    static void splat(Canvas g, Paint p, float x, float y, float r, int seed, boolean calm) { int s = g.save(); g.translate(x, y); g.scale(r, r); g.drawPath(splat(seed, calm), p); g.restoreToCount(s); }

    /** A stroke of a wide brush, w by h: slanted, its ends torn, a drop or two behind it */
    static Path stroke(float w, float h) {
        String k = "b" + (int) w + "/" + (int) h; Path p = KEPT.get(k); if (p != null) return p; if (KEPT.size() > 160) KEPT.clear(); p = new Path(); Random q = new Random((long) (w * 31 + h)); float s = h * .22f, end = w - h * .95f; int n = 5;
        p.moveTo(s, h * .07f); p.quadTo(w * .5f, -h * .03f, end, h * .04f);
        for (int i = 0; i < n; i++) { float a = h * (.04f + .92f * i / n), b = h * (.04f + .92f * (i + 1) / n), out = h * (.18f + q.nextFloat() * .5f); p.cubicTo(end + out, a, end + out, b, end - h * .06f * i, b); }
        p.quadTo(w * .5f, h * 1.04f, h * .06f, h * .95f); for (int i = 0; i < 3; i++) { float a = h * (.95f - .29f * i), b = a - h * .29f; p.cubicTo(-h * .05f + s * i / 3, a, h * .02f + s * i / 3, b, s * (i + 1) / 3 + h * .02f, b); } p.close();
        p.addCircle(w - h * .16f, h * .3f, h * .1f, Path.Direction.CW); p.addCircle(w - h * .3f, h * .8f, h * .065f, Path.Direction.CW); KEPT.put(k, p); return p;
    }
    /** Ink from the top edge down to h, running off below it: at most run further */
    static Path drips(float w, float h, float run) {
        String k = "d" + (int) w + "/" + (int) h; Path p = KEPT.get(k); if (p != null) return p; p = new Path(); Random q = new Random(41); p.moveTo(0, 0); p.lineTo(w, 0); p.lineTo(w, h); float x = w;
        while (x > 0) {   // from the right: a flat piece with round shoulders, then a drop hanging
            float flat = run * (1.3f + q.nextFloat() * 3), wide = run * (.55f + q.nextFloat() * .5f), len = run * (.35f + q.nextFloat() * .62f), a = Math.max(0, x - flat), b = Math.max(0, a - wide); p.lineTo(a, h); if (a == 0) break;
            float m = (a + b) / 2, half = (a - b) * .3f; p.cubicTo(m + half, h, m + half, h + len * .4f, m + half, h + len - half); p.cubicTo(m + half, h + len + half * .35f, m - half, h + len + half * .35f, m - half, h + len - half); p.cubicTo(m - half, h + len * .4f, m - half, h, b, h); x = b;
        }
        p.lineTo(0, h); p.close(); KEPT.put(k, p); return p;
    }
    /** A slab for buttons: fat corners that are not all alike */
    static Path slab(RectF r, float c) {
        Path p = new Path(); float a = Math.min(c, Math.min(r.width(), r.height()) / 2), b = a * .62f, t = Math.min(r.height() * .07f, c * .25f); p.moveTo(r.left + a, r.top + t); p.quadTo(r.centerX(), r.top, r.right - b, r.top); p.quadTo(r.right, r.top, r.right, r.top + b);
        p.lineTo(r.right - t, r.bottom - a); p.quadTo(r.right - t, r.bottom, r.right - t - a, r.bottom); p.quadTo(r.centerX(), r.bottom - t, r.left + b, r.bottom - t * .5f); p.quadTo(r.left + t * .6f, r.bottom - t * .5f, r.left + t * .6f, r.bottom - b); p.lineTo(r.left, r.top + t + a); p.quadTo(r.left, r.top + t, r.left + a, r.top + t); p.close(); return p;
    }

    /** A puddle w by h with room for a few words: round ends, an uneven rim */
    static Path puddle(float w, float h, int seed) {
        String k = "p" + seed + "/" + (int) w + "/" + (int) h; Path p = KEPT.get(k); if (p != null) return p; p = new Path(); Random q = new Random(seed * 977L); double u = q.nextDouble() * 6.28, v = q.nextDouble() * 6.28; int m = 40; float[] x = new float[m], y = new float[m]; float in = h * .055f;
        for (int i = 0; i < m; i++) { double a = i * 6.2832 / m, c = Math.cos(a), s = Math.sin(a), e = in * (1 + .55 * Math.sin(6 * a + u) + .4 * Math.sin(9 * a + v)); x[i] = (float) (w / 2 + Math.signum(c) * Math.pow(Math.abs(c), .62) * (w / 2 - e)); y[i] = (float) (h / 2 + Math.signum(s) * Math.pow(Math.abs(s), .62) * (h / 2 - e)); }
        round(p, x, y); KEPT.put(k, p); return p;
    }

    /** What lies behind everything: the ground, old splats of both inks sunk into it, and rows of dots. One picture, made again only for another size or other inks */
    static Bitmap ground(int w, int h, int inks, float d) {
        Bitmap b = Bitmap.createBitmap(w, h, Bitmap.Config.RGB_565); Canvas g = new Canvas(b); Paint p = new Paint(Paint.ANTI_ALIAS_FLAG); int base = ink(inks, 2), one = ink(inks, 0), two = ink(inks, 1); g.drawColor(base); float u = Math.min(w, h);
        p.setColor(mix(base, two, .30f)); splat(g, p, w * .93f, h * .34f, u * .46f, 3, false); p.setColor(mix(base, one, .13f)); splat(g, p, w * .05f, h * .80f, u * .50f, 8, false); p.setColor(mix(base, two, .20f)); splat(g, p, w * .62f, h * 1.02f, u * .34f, 5, false);
        p.setColor(mix(base, 0xFFFFFFFF, .07f)); float s = 9 * d; int row = 0; for (float y = h * .16f; y < h; y += s, row++) { float k = 1 - Math.abs(y / h - .55f) * 2.1f; if (k <= .05f) continue; for (float x = w * .30f + (row % 2) * s / 2; x < w * .74f; x += s) g.drawCircle(x, y, 1.7f * d * k * (1 - Math.abs(x / w - .52f) * 3.2f < 0 ? 0 : 1 - Math.abs(x / w - .52f) * 3.2f), p); }
        return b;
    }
}
