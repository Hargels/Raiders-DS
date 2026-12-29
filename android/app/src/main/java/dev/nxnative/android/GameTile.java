package dev.nxnative.android;

import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Shader;
import android.graphics.Typeface;

import java.util.ArrayList;
import java.util.List;

/**
 * The tile of a game that has no picture of its own yet (Covers: no cover of the player's, no icon in its package, none taken from the running game): the game's name over
 * a small range and contour lines, in one of a few colours the name decides, so a shelf never shows a bare letter. Our own drawing; nothing of the game is in it but its name
 */
final class GameTile {
    private GameTile() {}

    private static final int PX = 512;
    // top, bottom, range: bottle green, slate, dusk, pine teal, bark, berry
    private static final int[][] LOOKS = {{0xFF2F7A5E, 0xFF0B2E22, 0xFF08231A}, {0xFF46688C, 0xFF14243A, 0xFF0E1A2B}, {0xFF9A6A5B, 0xFF33202A, 0xFF241620}, {0xFF2C7C86, 0xFF0C2D35, 0xFF082127},
            {0xFF8B7748, 0xFF2E2717, 0xFF201B10}, {0xFF7A5486, 0xFF291B36, 0xFF1D1327}};

    /** The name's two parts: what stands before the last ": " (a series, small; null without one) and the title itself */
    static String[] parts(String name) {
        String n = name == null ? "" : name.trim().replace('\uA789', ':');   // (a file name's stand-in for the colon)
        int i = n.lastIndexOf(": ");
        return i > 0 && i + 2 < n.length() ? new String[] {n.substring(0, i).trim(), n.substring(i + 2).trim()} : new String[] {null, n.isEmpty() ? "?" : n};
    }

    static Bitmap draw(String name) {
        String[] p = parts(name);
        int[] c = LOOKS[Math.floorMod(p[1].hashCode() * 31 + p[1].length(), LOOKS.length)];
        Bitmap b = Bitmap.createBitmap(PX, PX, Bitmap.Config.ARGB_8888);
        Canvas g = new Canvas(b);
        Paint q = new Paint(Paint.ANTI_ALIAS_FLAG);
        q.setShader(new LinearGradient(0, 0, PX * 0.25f, PX, c[0], c[1], Shader.TileMode.CLAMP));
        g.drawRect(0, 0, PX, PX, q);
        q.setShader(null);
        q.setStyle(Paint.Style.STROKE);
        q.setStrokeWidth(2.5f);
        q.setColor(0x1FFFFFFF);
        float seed = Math.floorMod(p[1].hashCode(), 97) / 97f * 6.28f;
        for (int k = 0; k < 7; k++) {   // contour lines
            Path l = new Path();
            for (int x = -8; x <= PX + 8; x += 16) {
                float y = 40 + k * 58 + 26 * (float) Math.sin(x / 92f + seed + k * 0.55f) + 12 * (float) Math.sin(x / 41f + seed * 2 + k);
                if (x < 0) l.moveTo(x, y); else l.lineTo(x, y);
            }
            g.drawPath(l, q);
        }
        q.setStyle(Paint.Style.FILL);
        range(g, q, c[2] & 0x00FFFFFF | 0x99000000, PX * 0.80f, 74, seed);
        range(g, q, c[2], PX * 0.89f, 46, seed + 2);
        q.setColor(Color.WHITE);
        q.setTypeface(Typeface.create(Typeface.SANS_SERIF, 800, false));
        float size = 92;
        List<String> lines;
        do { q.setTextSize(size); lines = wrap(p[1], q, PX - 84); size -= 4; } while (size > 44 && (lines.size() > 3 || widest(lines, q) > PX - 84));
        float lh = q.getTextSize() * 1.08f, y = PX * 0.44f - lh * (lines.size() - 1) / 2f + q.getTextSize() * 0.35f;
        if (p[0] != null) {
            Paint s = new Paint(Paint.ANTI_ALIAS_FLAG);
            s.setTypeface(Typeface.create(Typeface.SANS_SERIF, 600, false));
            s.setColor(0xCCFFFFFF);
            s.setTextSize(34);
            while (s.getTextSize() > 22 && s.measureText(p[0]) > PX - 84) s.setTextSize(s.getTextSize() - 1);
            y += 20;
            g.drawText(p[0], 42, y - q.getTextSize() - 6, s);
        }
        for (String l : lines) { g.drawText(l, 42, y, q); y += lh; }
        return b;
    }

    private static void range(Canvas g, Paint q, int color, float base, float high, float seed) {
        Path m = new Path();
        m.moveTo(0, PX);
        for (int k = 0; k <= 8; k++) m.lineTo(PX * k / 8f, base - ((k & 1) == 0 ? 0 : high * (0.6f + 0.4f * (float) Math.sin(seed + k * 1.7f))));
        m.lineTo(PX, PX);
        m.close();
        q.setColor(color);
        g.drawPath(m, q);
    }

    private static float widest(List<String> l, Paint q) { float w = 0; for (String s : l) w = Math.max(w, q.measureText(s)); return w; }

    private static List<String> wrap(String s, Paint q, float w) {
        List<String> out = new ArrayList<>();
        StringBuilder line = new StringBuilder();
        for (String word : s.split("\\s+")) {
            if (line.length() > 0 && q.measureText(line + " " + word) > w) { out.add(line.toString()); line.setLength(0); }
            if (line.length() > 0) line.append(' ');
            line.append(word);
        }
        out.add(line.toString());
        return out;
    }
}
