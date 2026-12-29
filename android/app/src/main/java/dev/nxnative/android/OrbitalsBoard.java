// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.os.SystemClock;
import android.text.Layout;
import android.text.StaticLayout;
import android.text.TextPaint;
import android.view.MotionEvent;
import android.view.View;

/**
 * The live page of Orbitals' companion: the ship's own console, as if it stood beside the two players. What each has to do and how far it is, what they carry, their air, where the other one and the ship are,
 * what was just said, and the score while a minigame is on. The words are the running game's (OrbitalsLive); boxes, signs, heads and letters are the game's where they are read (OrbitalsLook, OrbitalsArt),
 * and shapes of Alpine's own until then
 */
final class OrbitalsBoard extends View {
    private static final int NIGHT = OrbitalsLook.NIGHT, CREAM = OrbitalsLook.CREAM, SOFT = OrbitalsLook.SOFT, MAKI = OrbitalsLook.MAKI, OMURA = OrbitalsLook.OMURA, ROSE = OrbitalsLook.ROSE, SUN = OrbitalsLook.SUN, CYAN = OrbitalsLook.CYAN, RED = OrbitalsLook.RED, PANEL = OrbitalsLook.PANEL, DIM = OrbitalsLook.DIM;
    private static final String SHEET = "T_UI_Hud_Spritesheet_01", TASKS = "T_UI_HUD_Objectives";   // (the sheet is kept at half its size)
    interface Taps { void swap(int who); void comms(); }
    private final Paint p = new Paint(Paint.ANTI_ALIAS_FLAG), stroke = new Paint(Paint.ANTI_ALIAS_FLAG); private final TextPaint t = new TextPaint(Paint.ANTI_ALIAS_FLAG); private final Path path = new Path(); private final RectF box = new RectF(), maki = new RectF(), omura = new RectF(), comms = new RectF();
    private final Taps taps; private OrbitalsLive now; private OrbitalsLive.Kept kept; private int you; private float u = 1; private final float[] at = new float[6]; private boolean moved; private long goalAt; private String goals = "", place = "";

    OrbitalsBoard(Context c, Taps taps) { super(c); this.taps = taps; stroke.setStyle(Paint.Style.STROKE); stroke.setStrokeCap(Paint.Cap.ROUND); }
    /** you: whose controller the player holds now (OrbitalsLive.MAKI, OMURA; 0 when two play or it is not known); place: where the story list stands */
    void show(OrbitalsLive l, OrbitalsLive.Kept k, int you, String place) {
        String g = l.maki.goal.text + l.omura.goal.text; if (!g.equals(goals)) { goals = g; goalAt = SystemClock.uptimeMillis(); } now = l; kept = k; this.you = you; this.place = place; invalidate();
        StringBuilder s = new StringBuilder(l.chapter); for (OrbitalsLive.Who w : new OrbitalsLive.Who[] {l.maki, l.omura}) s.append(". ").append(w == l.maki ? "Maki: " : "Omura: ").append(w.goal.text); setContentDescription(s);
    }
    private static Typeface face() { return OrbitalsLook.face(); }
    private static Typeface plain() { return OrbitalsLook.plain(); }
    private static Typeface loud() { return OrbitalsLook.loud(); }

    @Override protected void onDraw(Canvas c) {
        if (now == null) return; u = getWidth() / 1200f; float w = getWidth(), h = getHeight(), pad = 8 * u, y = title(c, w); boolean low = h < 900 * u; float talk = (low ? 122 : 146) * u, crew = (low ? 190 : 206) * u, mid = h - talk - crew - pad * 2; comms.set(0, h - talk, w, h); comms(c);
        if (now.game != null) score(c, 0, y, w, mid); else { float r = Math.min(w * .37f, mid - y); goals(c, 0, y, w - r - pad, mid); radar(c, w - r, y, r, mid - y); }
        RectF one = first() ? maki : omura, two = first() ? omura : maki; one.set(0, mid + pad, w / 2 - pad / 2, h - talk - pad); two.set(w / 2 + pad / 2, mid + pad, w, h - talk - pad); card(c, maki, now.maki, true); card(c, omura, now.omura, false);
        if (isShown() && now.play) postInvalidateDelayed(moved ? 33 : 120);
    }
    /** Player 1 has the left half of the game's screen, whichever of the two that is */
    private boolean first() { return now.maki.pad != 2 || now.omura.pad == 2; }
    private float title(Canvas c, float w) {
        boolean hull = now.hull >= 0; float r = w - 6 * u, l = 230 * u, room = hull ? w - l - 110 * u : w * .96f; OrbitalsLook.arrival(c, place, r, hull ? 58 * u : 4 * u, (hull ? 38 : 74) * u, 90);
        String a = now.chapter.isEmpty() ? now.game != null ? "Game night" : "On the way" : now.chapter; say(c, a, 6 * u, 48 * u, fit(a, loud(), 50, room), CREAM, loud()); if (!now.sub.isEmpty()) { String s = now.sub.replace('\n', ' '); say(c, s, 8 * u, 82 * u, fit(s, face(), 27, w * .7f), SUN, face()); }
        if (hull) { float x = r - l - 40 * u; int k = now.hull < .3f ? RED : CREAM; if (!OrbitalsLook.sign(c, "SDFIcons_Ship", x, 32 * u, 32 * u, k, k)) say(c, "Ship", x - 20 * u, 42 * u, 24 * u, SOFT, face()); bar(c, r - l, 22 * u, l, 22 * u, now.hull, now.hull < .3f ? RED : CYAN, 10); }
        return (now.sub.isEmpty() ? 68 : 96) * u;
    }

    // ---------- What to do ----------
    private void goals(Canvas c, float x, float y, float w, float b) {
        OrbitalsLive.Who m = now.maki, o = now.omura; boolean one = m.sameGoal(o) || o.goal.text.isEmpty() || m.goal.text.isEmpty();
        if (one) { boolean both = m.goal.text.isEmpty() == o.goal.text.isEmpty(); goal(c, x, y, w, b, m.goal.text.isEmpty() ? o : m, both ? 0 : m.goal.text.isEmpty() ? 2 : 1); }
        else { float n1 = 2.6f + m.steps.size(), n2 = 2.6f + o.steps.size(), h = (b - y - 8 * u) * Math.max(.34f, Math.min(.66f, n1 / (n1 + n2))); goal(c, x, y, w, y + h, m, 1); goal(c, x, y + h + 8 * u, w, b, o, 2); }
    }
    /** As the game writes it: the task in rose capitals, its steps in yellow behind a diamond. who: 0 both, 1 Maki, 2 Omura */
    private void goal(Canvas c, float x, float y, float w, float b, OrbitalsLive.Who g, int who) {
        int color = who == 1 ? MAKI : who == 2 ? OMURA : CYAN; OrbitalsLook.box(c, x, y, x + w, b, PANEL, color, u); c.save(); c.clipRect(x, y, x + w, b); float in = 28 * u, k = y + 52 * u, e = x + w - 34 * u;
        if (who != 2) { OrbitalsLook.mark(c, true, who == 0 ? e - 44 * u : e, y + 46 * u, 27 * u, MAKI); } if (who != 1) OrbitalsLook.mark(c, false, e, y + 46 * u, 27 * u, OMURA);
        String s = g.goal.text, name = who == 0 ? "Together" : who == 1 ? "Maki" : "Omura"; say(c, name, x + in, k, 25 * u, color, face());
        if (s.isEmpty()) { wrap(c, "Nothing to do right now. Have a look around.", x + in, k + 16 * u, w - 2 * in, 32 * u, SOFT, plain(), 3); c.restore(); return; }
        s = s.toUpperCase(java.util.Locale.getDefault()); long since = SystemClock.uptimeMillis() - goalAt; if (since < 1500) { p.setColor(color); p.setAlpha((int) (80 * (1 - since / 1500f))); c.drawRoundRect(x + 5 * u, y + 13 * u, x + w - 5 * u, b - 5 * u, 12 * u, 12 * u, p); p.setAlpha(255); }
        float tw = w - 2 * in - (who == 0 ? 84 : 40) * u, room = b - k - 24 * u; int n = g.steps.size(); float size = 42 * u; while (size > 26 * u && lines(s, tw, size, face()).getHeight() + n * 46 * u + (g.goal.of > 0 ? 40 * u : 0) > room) size -= 2 * u;
        k += 12 * u; k += wrap(c, s, x + in, k, tw, size, ROSE, face(), 3); if (g.goal.of > 0) { tally(c, x + in, k + 14 * u, w - 2 * in, g.goal, color); k += 40 * u; }
        float tight = n == 0 ? 1 : Math.max(.66f, Math.min(1, (b - k - 12 * u) / (n * 47 * u)));
        for (OrbitalsLive.Step q : g.steps) {
            if (k + 36 * u * tight > b) break; k += 15 * u * tight; float r = 17 * u * tight, cy = k + 15 * u * tight, cx = x + in + r; int ink = q.ticked ? SOFT : SUN;
            boolean drawn = q.ticked ? OrbitalsLook.piece(c, TASKS, 6, 353, 100, 437, cx - r, cy - r * .95f, cx + r, cy + r * .9f, CYAN, 255) : OrbitalsLook.piece(c, TASKS, 8, 8, 118, 116, cx - r, cy - r, cx + r, cy + r, SUN, 255);
            if (!drawn) { stroke.setStrokeWidth(3 * u); stroke.setColor(q.ticked ? CYAN : SUN); path.rewind(); if (q.ticked) { path.moveTo(cx - r * .5f, cy); path.lineTo(cx - r * .1f, cy + r * .45f); path.lineTo(cx + r * .6f, cy - r * .5f); } else { path.moveTo(cx, cy - r * .7f); path.lineTo(cx + r * .7f, cy); path.lineTo(cx, cy + r * .7f); path.lineTo(cx - r * .7f, cy); path.close(); } c.drawPath(path, stroke); }
            String v = q.of > 0 ? q.done + "/" + q.of : ""; float vw = v.isEmpty() ? 0 : measure(v, 34 * u, OrbitalsLook.digits()) + 14 * u; if (vw > 0) say(c, v, x + w - in - vw + 14 * u, cy + 12 * u, 34 * u, color, OrbitalsLook.digits());
            k += Math.max(32 * u * tight, wrap(c, q.text, x + in + 46 * u, k - 4 * u * tight, w - 2 * in - 46 * u - vw, 32 * u * tight, ink, plain(), 2));
        }
        c.restore();
    }
    /** A tally as marks, up to a dozen; more as a bar */
    private void tally(Canvas c, float x, float y, float w, OrbitalsLive.Step s, int color) {
        String v = s.done + "/" + s.of; Typeface d = OrbitalsLook.digits(); float vw = measure(v, 36 * u, d) + 18 * u, e = s.of > 12 ? 0 : Math.min(46 * u, (w - vw) / s.of), l = s.of > 12 ? w - vw : e * s.of;
        if (s.of > 12) bar(c, x, y, l, 18 * u, s.done / (float) s.of, color, 0); else for (int i = 0; i < s.of; i++) { p.setColor(i < s.done ? color : DIM); c.drawRoundRect(x + i * e, y, x + i * e + e - 7 * u, y + 18 * u, 5 * u, 5 * u, p); } say(c, v, x + l + 14 * u, y + 22 * u, 36 * u, color, d);
    }

    // ---------- Where the other one is ----------
    private void radar(Canvas c, float x, float y, float w, float h) {
        OrbitalsLook.box(c, x, y, x + w, y + h, PANEL, CYAN, u); OrbitalsLive.Who a = you == OrbitalsLive.OMURA ? now.omura : now.maki, b = a == now.maki ? now.omura : now.maki; boolean seeMaki = b == now.maki; String other = seeMaki ? "Maki" : "Omura"; int mine = seeMaki ? OMURA : MAKI, its = seeMaki ? MAKI : OMURA; long ms = SystemClock.uptimeMillis();
        float r = Math.min(w, h - 92 * u) / 2 - 18 * u, cx = x + w / 2, cy = y + 24 * u + r; if (r < 40 * u) return;
        c.save(); c.rotate(ms % 36000 / 100f, cx, cy); boolean ring = OrbitalsLook.piece(c, SHEET, 326, 3, 641, 318, cx - r, cy - r, cx + r, cy + r, CYAN, 200); c.restore(); if (ring) { float q = r * .56f; OrbitalsLook.piece(c, SHEET, 33, 32, 290, 289, cx - q, cy - q, cx + q, cy + q, 0xFF5F7BC8, 70); }
        stroke.setStrokeWidth(2 * u); stroke.setColor(DIM); if (!ring) for (int i = 1; i <= 3; i++) c.drawCircle(cx, cy, r * i / 3, stroke); c.drawLine(cx - r * .8f, cy, cx + r * .8f, cy, stroke); c.drawLine(cx, cy - r * .8f, cx, cy + r * .8f, stroke); float z = ms % 2600 / 2600f; stroke.setColor(CYAN); stroke.setAlpha((int) (90 * (1 - z))); c.drawCircle(cx, cy, r * .86f * z, stroke); stroke.setAlpha(255);
        if (!a.placed || !b.placed || !a.here || !b.here) { moved = false; OrbitalsLook.sign(c, "SDFIcon_Cross", cx, cy, r * .3f, SOFT, SOFT); say(c, "No signal", cx, y + h - 34 * u, 28 * u, SOFT, face(), Paint.Align.CENTER); return; }
        float[] to = {a.x, a.y, a.look, b.x, b.y, 0}; moved = false; for (int i = 0; i < 5; i++) { float d = to[i] - at[i]; if (i == 2) d = ((d + 540) % 360 + 360) % 360 - 180; if (Math.abs(d) > (i == 2 ? .6f : 4)) moved = true; at[i] += Math.abs(d) > 6000 ? d : d * .35f; }
        float dx = at[3] - at[0], dy = at[4] - at[1], far = (float) Math.sqrt(dx * dx + dy * dy) / 100, reach = far < 14 ? 15 : far < 38 ? 40 : far < 95 ? 100 : Math.max(100, far * 1.08f);
        if (now.ship && !(now.shipX == 0 && now.shipY == 0)) { float sx = now.shipX - at[0], sy = now.shipY - at[1], sd = (float) Math.sqrt(sx * sx + sy * sy) / 100; if (sd > 4) blip(c, cx, cy, r * .84f, sx, sy, Math.min(1, sd / reach), SUN, 0); }
        blip(c, cx, cy, r * .84f, dx, dy, Math.min(1, far / reach), its, seeMaki ? 1 : 2); p.setColor(NIGHT); path.rewind(); path.moveTo(cx, cy - 25 * u); path.lineTo(cx + 19 * u, cy + 20 * u); path.lineTo(cx, cy + 11 * u); path.lineTo(cx - 19 * u, cy + 20 * u); path.close(); c.drawPath(path, p); p.setColor(mine); path.rewind(); path.moveTo(cx, cy - 17 * u); path.lineTo(cx + 12 * u, cy + 13 * u); path.lineTo(cx, cy + 6 * u); path.lineTo(cx - 12 * u, cy + 13 * u); path.close(); c.drawPath(path, p);
        float up = (b.z - a.z) / 100; String s = other + (far < 2.5f && Math.abs(up) < 2.5f ? " is right here" : "  " + Math.round(far) + " m"), v = Math.abs(up) < 2.5f ? "" : Math.round(Math.abs(up)) + " m " + (up > 0 ? "above" : "below"); say(c, s, cx, y + h - (v.isEmpty() ? 32 : 50) * u, fit(s, face(), 31, w - 40 * u), its, face(), Paint.Align.CENTER); if (!v.isEmpty()) say(c, v, cx, y + h - 20 * u, 25 * u, SOFT, face(), Paint.Align.CENTER);
    }
    /** Unreal's ground: x ahead, y to the right at a turn of 0; ahead of the player's view is up here. kind: 0 the ship, 1 Maki, 2 Omura */
    private void blip(Canvas c, float cx, float cy, float r, float dx, float dy, float far, int color, int kind) {
        double a = Math.atan2(dy, dx) - Math.toRadians(at[2]); float x = cx + (float) Math.sin(a) * far * r, y = cy - (float) Math.cos(a) * far * r, z = SystemClock.uptimeMillis() % 1600 / 1600f; stroke.setColor(color); stroke.setAlpha((int) (150 * (1 - z))); stroke.setStrokeWidth(3 * u); c.drawCircle(x, y, (20 + 22 * z) * u, stroke); stroke.setAlpha(255);
        if (kind == 0 ? OrbitalsLook.piece(c, SHEET, 744, 110, 866, 211, x - 29 * u, y - 24 * u, x + 29 * u, y + 24 * u, color, 255) : OrbitalsLook.mark(c, kind == 1, x, y, 32 * u, color)) return; p.setColor(color);
        if (kind != 0) c.drawCircle(x, y, 13 * u, p); else { path.rewind(); path.moveTo(x, y - 14 * u); path.lineTo(x + 14 * u, y); path.lineTo(x, y + 14 * u); path.lineTo(x - 14 * u, y); path.close(); c.drawPath(path, p); }
    }

    // ---------- The two of them ----------
    private void card(Canvas c, RectF r, OrbitalsLive.Who w, boolean isMaki) {
        int id = isMaki ? OrbitalsLive.MAKI : OrbitalsLive.OMURA, color = isMaki ? MAKI : OMURA; boolean mine = you == id, bad = w.air >= 0 && w.air < .25f || w.health >= 0 && w.health < .35f; OrbitalsLook.box(c, r.left, r.top, r.right, r.bottom, mine ? isMaki ? 0xF0263572 : 0xF05A2B36 : PANEL, color, u); float s = 164 * u; long ms = SystemClock.uptimeMillis();
        boolean head = OrbitalsLook.head(c, isMaki ? "Maki" : "Omura", OrbitalsLook.frame(isMaki, bad ? OrbitalsLook.BAD : OrbitalsLook.CALM, ms), r.left + 14 * u, r.top + 26 * u, s, false); float x = r.left + (head ? s + 28 * u : 26 * u), e = r.right - 26 * u, y = r.top + 62 * u, room = e - x;
        String says = you == 0 ? "" : mine ? "You" : "Tap to swap"; float sw = says.isEmpty() ? 0 : measure(says, 24 * u, face()); say(c, isMaki ? "Maki" : "Omura", x, y, fit(isMaki ? "Maki" : "Omura", loud(), 44, room - sw - 14 * u), color, loud()); if (sw > 0) say(c, says, e, y - 4 * u, 24 * u, mine ? CREAM : SOFT, face(), Paint.Align.RIGHT);
        float k = 30 * u, ty = y + 46 * u; boolean free = w.tool.isEmpty(); float tx = x; if (!free && OrbitalsLook.sign(c, OrbitalsLook.toolSign(w.tool), x + k - 4 * u, ty, k, CREAM, CREAM)) tx += 2 * k + 6 * u; String tool = free ? "Hands free" : w.tool; say(c, tool, tx, ty + 10 * u, fit(tool, face(), 29, e - tx), free ? SOFT : CREAM, face());
        float by = r.bottom - 38 * u; boolean air = w.air >= 0, hp = w.health >= 0 && w.health < .995f; if (!air && !hp) return; float each = air && hp ? (room - 18 * u) / 2 : room, bx = x; if (air) { gauge(c, bx, by, each, "Air", w.air, w.air < .25f ? RED : CYAN); bx += each + 18 * u; } if (hp) gauge(c, bx, by, each, "Life", w.health, w.health < .35f ? RED : SUN);
    }
    private void gauge(Canvas c, float x, float y, float w, String s, float v, int color) { float n = measure(s, 23 * u, face()) + 10 * u; say(c, s, x, y + 16 * u, 23 * u, SOFT, face()); bar(c, x + n, y, w - n, 18 * u, v, color, 0); }
    private void bar(Canvas c, float x, float y, float w, float h, float v, int color, int marks) { p.setColor(DIM); c.drawRoundRect(x, y, x + w, y + h, h * .3f, h * .3f, p); if (v > 0) { p.setColor(color); c.drawRoundRect(x, y, x + Math.max(h * .5f, w * Math.min(1, v)), y + h, h * .3f, h * .3f, p); } p.setColor(NIGHT); for (int i = 1; i < marks; i++) c.drawRect(x + w * i / marks - 1.5f * u, y, x + w * i / marks + 1.5f * u, y + h, p); }

    // ---------- What was said, and the score ----------
    private void comms(Canvas c) {
        OrbitalsLive.Kept.Said s = kept == null ? null : kept.said.peekFirst(); boolean on = s != null && !now.said.isEmpty(); int color = s == null ? SOFT : s.color(); OrbitalsLook.box(c, comms.left, comms.top, comms.right, comms.bottom, PANEL, on ? color : 0xFF5F7BC8, u); float x = 24 * u, m = comms.centerY() + 3 * u; long ms = SystemClock.uptimeMillis();
        if (s == null) { OrbitalsLook.piece(c, "T_UI_DialogueBox_Side", 284, 842, 483, 924, x, m - 20 * u, x + 100 * u, m + 21 * u, SOFT, 120); say(c, "Comms are quiet", x + 124 * u, m + 10 * u, 29 * u, SOFT, plain()); return; }
        float z = 116 * u; boolean head = s.head() != null && OrbitalsLook.head(c, s.head(), s.who == OrbitalsLive.MAKI || s.who == OrbitalsLive.OMURA ? OrbitalsLook.frame(s.who == OrbitalsLive.MAKI, OrbitalsLook.CALM, ms) : on ? (int) (ms / 400 % 2) : 0, x - 6 * u, m - z / 2, z, false); x += head ? 126 * u : 6 * u;
        float w = comms.right - x - 26 * u, size = 32 * u; StaticLayout l = lines(s.line, w, size, plain()); while (l.getLineCount() > 2 && size > 23 * u) l = lines(s.line, w, size -= 2 * u, plain()); String who = s.name(); float top = m - (Math.min(l.getHeight(), 78 * u) + 30 * u) / 2;
        say(c, who, x, top + 20 * u, 25 * u, color, face()); if (on) { float q = x + measure(who, 25 * u, face()) + 14 * u; int f = (int) (ms / 260 % 4); String k = "T_UI_DialogueBox_Side"; int[][] v = {{345, 661, 421, 692}, {57, 879, 197, 924}, {284, 842, 483, 924}}; if (f < 3) { int[] g = v[f]; OrbitalsLook.piece(c, k, g[0], g[1], g[2], g[3], q + (26 - (g[2] - g[0]) * .13f) * u, top + (22 - (g[3] - g[1]) * .26f) * u, q + (26 + (g[2] - g[0]) * .13f) * u, top + 22 * u, color, 255); } }
        wrap(c, s.line, x, top + 30 * u, w, size, on ? CREAM : SOFT, plain(), 2);
    }
    private void score(Canvas c, float x, float y, float w, float b) {
        OrbitalsLive.Game g = now.game; int id = OrbitalsStory.game(g.title + " " + g.id); Bitmap back = OrbitalsLook.gamePic(id); OrbitalsLook.box(c, x, y, x + w, b, PANEL, SUN, u);
        if (back != null) { float l = x + 7 * u, t0 = y + 14 * u, r = x + w - 7 * u, e = b - 7 * u, k = Math.max((r - l) / back.getWidth(), (e - t0) / back.getHeight()); c.save(); path.rewind(); path.addRoundRect(l, t0, r, e, 9 * u, 9 * u, Path.Direction.CW); c.clipPath(path); box.set((l + r - back.getWidth() * k) / 2, (t0 + e - back.getHeight() * k) / 2, (l + r + back.getWidth() * k) / 2, (t0 + e + back.getHeight() * k) / 2); p.setColor(0xFFFFFFFF); p.setFilterBitmap(true); c.drawBitmap(back, null, box, p); c.drawColor(0xA00B0E26); c.restore(); }
        float m = x + w / 2; String s = g.title.isEmpty() ? id >= 0 ? OrbitalsStory.GAME[id] : "Minigame" : g.title; say(c, s, m, y + 68 * u, fit(s, loud(), 48, w * .8f), SUN, loud(), Paint.Align.CENTER); float mid = (y + b) / 2 + 74 * u, d = g.maki - g.omura;
        side(c, x + w * (first() ? .25f : .75f), mid, true, g.maki, g.makiLives, d); side(c, x + w * (first() ? .75f : .25f), mid, false, g.omura, g.omuraLives, -d); String v = d == 0 ? "Even" : (d > 0 ? "Maki" : "Omura") + " leads"; say(c, v, m, mid - 16 * u, 32 * u, CREAM, face(), Paint.Align.CENTER);
    }
    private void side(Canvas c, float x, float y, boolean isMaki, float n, int lives, float lead) {
        int color = isMaki ? MAKI : OMURA; float s = 170 * u, px = x - s - 4 * u, py = y - s * .82f; boolean head = OrbitalsLook.head(c, isMaki ? "Maki" : "Omura", OrbitalsLook.frame(isMaki, lead > 0 ? OrbitalsLook.GLAD : OrbitalsLook.CALM, SystemClock.uptimeMillis()), px, py, s, false); if (lead > 0) OrbitalsLook.sign(c, "SDFIcon_Crown_02", px + s * .56f, py - 26 * u, 44 * u, SUN, SUN); if (!head) say(c, isMaki ? "Maki" : "Omura", x, y - 150 * u, 32 * u, color, face(), Paint.Align.CENTER);
        say(c, String.valueOf(Math.round(n)), head ? x + 14 * u : x, y + 42 * u, 170 * u, color, OrbitalsLook.digits(), head ? Paint.Align.LEFT : Paint.Align.CENTER); p.setColor(color); for (int i = 0; i < Math.min(lives, 8); i++) c.drawCircle(x + (i - (Math.min(lives, 8) - 1) / 2f) * 30 * u, y + 82 * u, 10 * u, p);
    }

    // ---------- Pieces ----------
    private float measure(String s, float size, Typeface f) { t.setTypeface(f); t.setTextSize(size * OrbitalsLook.size(f)); return t.measureText(s); }
    private void say(Canvas c, String s, float x, float y, float size, int color, Typeface f) { say(c, s, x, y, size, color, f, Paint.Align.LEFT); }
    private void say(Canvas c, String s, float x, float y, float size, int color, Typeface f, Paint.Align a) { t.setTypeface(f); t.setTextSize(size * OrbitalsLook.size(f)); t.setColor(color); t.setTextAlign(a); c.drawText(s, x, y, t); t.setTextAlign(Paint.Align.LEFT); }
    private float fit(String s, Typeface f, float size, float w) { float n = measure(s, size * u, f); return n > w ? size * u * w / n : size * u; }
    private StaticLayout lines(String s, float w, float size, Typeface f) { t.setTypeface(f); t.setTextSize(size * OrbitalsLook.size(f)); return StaticLayout.Builder.obtain(s, 0, s.length(), t, Math.max(1, (int) w)).setIncludePad(false).setLineSpacing(0, f == face() && OrbitalsLook.own() ? 1.16f : 1.04f).setAlignment(Layout.Alignment.ALIGN_NORMAL).build(); }
    private float wrap(Canvas c, String s, float x, float y, float w, float size, int color, Typeface f, int most) { t.setTypeface(f); t.setTextSize(size * OrbitalsLook.size(f)); t.setColor(color); StaticLayout l = StaticLayout.Builder.obtain(s, 0, s.length(), t, Math.max(1, (int) w)).setIncludePad(false).setLineSpacing(0, f == face() && OrbitalsLook.own() ? 1.16f : 1.04f).setMaxLines(most).setEllipsize(android.text.TextUtils.TruncateAt.END).build(); c.save(); c.translate(x, y); l.draw(c); c.restore(); return l.getHeight(); }

    @Override public boolean onTouchEvent(MotionEvent e) {
        if (now == null) return false; if (e.getActionMasked() == MotionEvent.ACTION_UP) { float x = e.getX(), y = e.getY(); if (comms.contains(x, y)) taps.comms(); else if (maki.contains(x, y)) taps.swap(OrbitalsLive.MAKI); else if (omura.contains(x, y)) taps.swap(OrbitalsLive.OMURA); performClick(); } return true;
    }
    @Override public boolean performClick() { return super.performClick(); }
}
