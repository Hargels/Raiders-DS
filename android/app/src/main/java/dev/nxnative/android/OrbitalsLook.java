// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.ColorFilter;
import android.graphics.LinearGradient;
import android.graphics.Matrix;
import android.graphics.Paint;
import android.graphics.PixelFormat;
import android.graphics.PorterDuff;
import android.graphics.PorterDuffColorFilter;
import android.graphics.Rect;
import android.graphics.RectF;
import android.graphics.Shader;
import android.graphics.Typeface;
import android.graphics.drawable.Drawable;
import java.util.HashMap;
import java.util.Locale;
import java.util.Map;

/**
 * How Orbitals' companion draws: the game's letters, hand-drawn boxes, signs and heads where OrbitalsArt has them, and plain shapes of Alpine's own until then (and for good where a copy of the game has
 * none). Colours are those of the game's screen: Maki blue, Omura coral, a task's name rose, its steps yellow. Main thread only
 */
final class OrbitalsLook {
    static final int NIGHT = 0xFF0B0E26, CREAM = 0xFFFFF6E4, SOFT = 0xFFB9BFDD, MAKI = 0xFF9DB1FF, OMURA = 0xFFFF9A76, ROSE = 0xFFFFA99A, SUN = 0xFFFFC65C, CYAN = 0xFF4BE3E4, RED = 0xFFFF5D55, PANEL = 0xE0111638, DIM = 0x30B9C4FF;
    private static final Paint P = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG); private static final Rect S = new Rect(); private static final RectF D = new RectF(); private static final Map<String, Bitmap> SIGNS = new HashMap<>(); private static final Map<Integer, ColorFilter> TINT = new HashMap<>();
    private OrbitalsLook() {}

    static boolean own() { return OrbitalsArt.ready != null; }
    static Typeface face() { OrbitalsArt a = OrbitalsArt.ready; return a != null && a.face != null ? a.face : StarFoxCompanionView.NUM; }
    /** For whole sentences: capitals and small letters */
    static Typeface plain() { OrbitalsArt a = OrbitalsArt.ready; return a != null && a.plain != null ? a.plain : StarFoxCompanionView.BODY; }
    static Typeface loud() { OrbitalsArt a = OrbitalsArt.ready; return a != null && a.loud != null ? a.loud : StarFoxCompanionView.CAPS; }
    static Typeface digits() { OrbitalsArt a = OrbitalsArt.ready; return a != null && a.digits != null ? a.digits : StarFoxCompanionView.CAPS; }
    /** The game's letters are a good deal wider than Alpine's */
    static float size(Typeface t) { OrbitalsArt a = OrbitalsArt.ready; return a == null ? 1 : t == a.face ? .84f : t == a.loud ? .8f : t == a.plain ? .92f : 1; }
    static Bitmap pic(String k) { OrbitalsArt a = OrbitalsArt.ready; return a == null ? null : a.pic.get(k); }

    /** A piece of a picture (its corners in the picture as it is kept), white parts in the tint, black ones as they are; false without the picture */
    static boolean piece(Canvas c, String k, int l, int t, int r, int b, float dl, float dt, float dr, float db, int tint, int alpha) {
        Bitmap m = pic(k); if (m == null) return false; S.set(l, t, r, b); D.set(dl, dt, dr, db); P.setColorFilter(tint == 0 ? null : TINT.computeIfAbsent(tint, x -> new PorterDuffColorFilter(x, PorterDuff.Mode.MULTIPLY))); P.setAlpha(alpha); c.drawBitmap(m, S, D, P); P.setAlpha(255); P.setColorFilter(null); return true;
    }
    static boolean whole(Canvas c, Bitmap m, float x, float y, float w, float h, int alpha) { if (m == null) return false; float k = Math.min(w / m.getWidth(), h / m.getHeight()), iw = m.getWidth() * k, ih = m.getHeight() * k; D.set(x + (w - iw) / 2, y + (h - ih) / 2, x + (w + iw) / 2, y + (h + ih) / 2); P.setAlpha(alpha); c.drawBitmap(m, null, D, P); P.setAlpha(255); return true; }

    /** A sign kept as distances from its edge, up to three parts in the three channels, as a picture in one to three colours with a dark line along every edge */
    static Bitmap sign(String name, int main, int second, int third) {
        String k = name + main + "," + second + "," + third; Bitmap b = SIGNS.get(k); if (b != null) return b; Bitmap m = pic("T_UI_" + name); if (m == null) return null; int w = m.getWidth(), h = m.getHeight(); int[] p = new int[w * h]; m.getPixels(p, 0, w, 0, 0, w, h);
        boolean parts = false; for (int i = 0; i < p.length && !parts; i += 7) parts = Math.abs((p[i] & 255) - (p[i] >> 8 & 255)) > 60;
        for (int i = 0; i < p.length; i++) { int r = p[i] >> 16 & 255, g = p[i] >> 8 & 255, l = p[i] & 255, top = Math.max(r, Math.max(g, l)), color = top < 208 ? NIGHT : !parts || l == top ? main : g == top ? second : third, a = Math.max(0, Math.min(255, (top - 116) * 255 / 24)); p[i] = a * (color >>> 24) / 255 << 24 | color & 0xFFFFFF; }
        b = Bitmap.createBitmap(p, w, h, Bitmap.Config.ARGB_8888); SIGNS.put(k, b); return b;
    }
    static boolean sign(Canvas c, String name, float x, float y, float r, int color, int second) { return whole(c, sign(name, color, second, CREAM), x - r, y - r, 2 * r, 2 * r, 255); }

    /** One of the heads: 256 px frames, two across */
    static boolean head(Canvas c, String who, int frame, float x, float y, float s, boolean turned) {
        String k = "T_UI_Minigames_PortraitIcons_" + who + "_Fb"; Bitmap m = pic(k); if (m == null) return false; int e = m.getWidth() / 2; if ((frame / 2 + 1) * e > m.getHeight()) frame = 0; if (turned) { c.save(); c.scale(-1, 1, x + s / 2, 0); } piece(c, k, frame % 2 * e, frame / 2 * e, frame % 2 * e + e, frame / 2 * e + e, x, y, x + s, y + s, 0, 255); if (turned) c.restore(); return true;
    }
    static final int CALM = 0, GLAD = 1, BAD = 2;
    /** The frame a head shows now: it blinks now and then */
    static int frame(boolean maki, int mood, long ms) { int half = (int) (ms / 260 % 2); if (mood == GLAD) return maki ? 4 : 4 + half; if (mood == BAD) return maki ? 5 + half : 6 + half; long z = (ms + (maki ? 0 : 1700)) % 4600; return z < 130 ? 2 : z < 260 ? 3 : (int) (ms / 500 % 2); }

    /** A player's mark (the flame, the horns) in a colour with its dark edge */
    static boolean mark(Canvas c, boolean maki, float x, float y, float r, int color) { String k = maki ? "T_PlayerIcon_Maki" : "T_PlayerIcon_Omura"; Bitmap m = pic(k); return m != null && piece(c, k, 0, 0, m.getWidth(), m.getHeight(), x - r, y - r, x + r, y + r, color, 255); }

    private static final String BOX = "T_UI_DialogueBox_Side";
    /** A box: its dark ground and the game's hand-drawn edge (one picture stretched between its corners) */
    static void box(Canvas c, float l, float t, float r, float b, int fill, int edge, float u) {
        Bitmap m = pic(BOX); P.setColor(fill); float k = 12 * u;
        if (m == null) { D.set(l, t, r, b); c.drawRoundRect(D, k, k, P); if (edge != 0) { P.setStyle(Paint.Style.STROKE); P.setStrokeWidth(2.5f * u); P.setColor(edge); c.drawRoundRect(D, k, k, P); P.setStyle(Paint.Style.FILL); } P.setColor(0xFF000000); return; }
        float e = .62f * u; if (edge == 0) { nine(c, m, 63, 287, 214, 484, 24, 24, 24, 24, l, t, r, b, e, fill); return; }
        D.set(l + 4 * u, t + 12 * u, r - 4 * u, b - 4 * u); c.drawRoundRect(D, k, k, P); P.setColor(0xFF000000); nine(c, m, 290, 276, 492, 486, 30, 40, 104, 30, l, t, r, b, e, edge);
    }
    private static void nine(Canvas c, Bitmap m, int sl, int st, int sr, int sb, int cl, int ct, int cr, int cb, float l, float t, float r, float b, float e, int color) {
        float f = Math.min(e, Math.min((r - l) / (cl + cr + 8), (b - t) / (ct + cb + 8))); int[] sx = {sl, sl + cl, sr - cr, sr}, sy = {st, st + ct, sb - cb, sb}; float[] x = {l, l + cl * f, r - cr * f, r}, y = {t, t + ct * f, b - cb * f, b};
        P.setColorFilter(TINT.computeIfAbsent(~color, q -> new PorterDuffColorFilter(color, PorterDuff.Mode.SRC_IN))); boolean aa = P.isAntiAlias(); P.setAntiAlias(false); P.setColor(0xFF000000);
        for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) { S.set(sx[i], sy[j], sx[i + 1], sy[j + 1]); D.set(Math.round(x[i]), Math.round(y[j]), Math.round(x[i + 1]), Math.round(y[j + 1])); c.drawBitmap(m, S, D, P); } P.setAntiAlias(aa); P.setColorFilter(null);
    }
    /** The same as a view's background */
    static final class Box extends Drawable {
        private final int fill, edge; private final float u; Box(int fill, int edge, float u) { this.fill = fill; this.edge = edge; this.u = u; }
        @Override public void draw(Canvas c) { Rect b = getBounds(); box(c, b.left, b.top, b.right, b.bottom, fill, edge, u); }
        @Override public void setAlpha(int a) { } @Override public void setColorFilter(ColorFilter f) { } @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }
    }
    /** A picture in a view, one of the signs or heads: drawn by whoever makes it */
    interface Draws { void on(Canvas c, float w, float h); }
    static final class Pic extends Drawable {
        private final Draws d; Pic(Draws d) { this.d = d; }
        @Override public void draw(Canvas c) { Rect b = getBounds(); c.save(); c.translate(b.left, b.top); d.on(c, b.width(), b.height()); c.restore(); }
        @Override public void setAlpha(int a) { } @Override public void setColorFilter(ColorFilter f) { } @Override public int getOpacity() { return PixelFormat.TRANSLUCENT; }
    }

    /** The game's star field, darker so words stand out; Alpine's own dusk without it */
    static final class Sky extends Drawable {
        private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG); private final Matrix at = new Matrix();
        @Override public void draw(Canvas c) {
            Rect b = getBounds(); float w = b.width(), h = b.height(); Bitmap m = pic("T_UI_MenuBackground_Layer00");
            if (m != null) { float k = Math.max(w / m.getWidth(), h / m.getHeight()); at.setScale(k, k); at.postTranslate((w - m.getWidth() * k) * .72f, (h - m.getHeight() * k) / 2); c.drawBitmap(m, at, p); c.drawColor(0x700B0E26); return; }
            p.setShader(new LinearGradient(0, 0, 0, h, NIGHT, 0xFF1D2A5C, Shader.TileMode.CLAMP)); c.drawRect(b, p); p.setShader(null); java.util.Random r = new java.util.Random(7); for (int i = 0; i < 90; i++) { p.setColor(0xFFFFFFFF); p.setAlpha(40 + r.nextInt(110)); c.drawCircle(r.nextFloat() * w, r.nextFloat() * h, w * (.0008f + r.nextFloat() * .0012f), p); }
        }
        @Override public void setAlpha(int a) { } @Override public void setColorFilter(ColorFilter f) { } @Override public int getOpacity() { return PixelFormat.OPAQUE; }
    }

    /** The large Japanese name the game shows on arriving somewhere, for the places of the story list whose name says the same; its rows in the picture */
    private static final Map<String, int[]> ARRIVAL = Map.of("asteroids", new int[] {55, 12, 1385, 273}, "pump", new int[] {6, 891, 1450, 1101}, "gardens", new int[] {68, 1139, 1393, 1403}, "graveyard", new int[] {68, 1429, 1386, 1692});
    static boolean arrival(Canvas c, String place, float right, float top, float h, int alpha) { int[] a = ARRIVAL.get(place); if (a == null) return false; float w = h * (a[2] - a[0]) / (a[3] - a[1]); return piece(c, "T_UI_Arrivals_All", a[0], a[1], a[2], a[3], right - w, top, right, top + h, 0, alpha); }

    /** The sign and the picture of a minigame of OrbitalsStory.GAME */
    private static final String[] GAME_SIGN = {"SDFIcon_MiniGame_Whack-a-mole_01", "SDFIcon_MiniGame_CapyCatch", "SDFIcon_MiniGame_LaserTag", "SDFIcon_MiniGame_JumpRope_01", "SDFIcon_MiniGame_Console", "SDFIcon_MiniGame_ButtonPuzzle", "SDFIcon_MiniGame_DroneDefence", "SDFIcon_MiniGame_SpaceBattle_01"};
    private static final String[] GAME_PIC = {"Mole", "CapyCatch", "LaserTag", "LaserTower", "", "Button", "Rhythm", "SpaceBattle"};
    static String gameSign(int g) { return g == 6 ? "SDF_Star_Bullet" : g >= 0 && g < GAME_SIGN.length ? GAME_SIGN[g] : "SDFIcon_MiniGame_Console"; }
    static Bitmap gamePic(int g) { return g < 0 || g >= GAME_PIC.length ? null : pic("T_UI_Minigame_" + GAME_PIC[g]); }

    /** The tool's own sign, "" for hands free */
    static String toolSign(String tool) { return tool.startsWith("Beam") ? "SDFIcon_BeamCannon" : tool.startsWith("Liquid") ? "SDFIcon_LiquidLauncher" : tool.startsWith("Scrap") ? "SDFIcon_ScparHook" : tool.startsWith("Spirit") ? "SDFIcon_SpiritJug" : "SDFIcon_Tools"; }

    /** Someone on the ship whose head the game has, by the name of the box they speak from; "" for anyone else */
    private static final String[][] CREW = {{"Kinakoko", "Kinakoko"}, {"Capytan", "Capytan"}, {"Jaga", "Jaga"}, {"MrsPonPon", "Mrs. PonPon"}, {"Hiroto", "Hiroto"}, {"Togen", "Togen"}};
    static String[] crew(String by) { String k = by.toLowerCase(Locale.ROOT); for (String[] w : CREW) if (k.contains(w[0].toLowerCase(Locale.ROOT))) return w; return null; }
}
