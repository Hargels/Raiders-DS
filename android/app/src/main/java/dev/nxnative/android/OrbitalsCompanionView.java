// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import android.content.Context;
import android.content.SharedPreferences;
import android.graphics.Bitmap;
import android.graphics.Typeface;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.RippleDrawable;
import android.view.Gravity;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import java.util.List;

/**
 * Orbitals' companion for the second screen. Its first page is the ship's console: what each of the two has to do, carries and breathes, where the other one is and what was said, read from the running game
 * (OrbitalsLive, OrbitalsBoard). The game needs two players, so the screen can be a controller for the second one (ScreenPad), or it shares one controller between both (SoloPads) for a player alone. Beside
 * it stand the story, which follows the game, what was said so far, and who won what of the ship's minigames. No word or picture of the game is in here: the words shown are the running game's
 */
final class OrbitalsCompanionView extends LinearLayout {
    private static final int NIGHT = OrbitalsLook.NIGHT, CARD = OrbitalsLook.PANEL, EDGE = 0xFF5F7BC8, CREAM = OrbitalsLook.CREAM, SOFT = OrbitalsLook.SOFT, MAKI = OrbitalsLook.MAKI, OMURA = OrbitalsLook.OMURA, SUN = OrbitalsLook.SUN, CYAN = OrbitalsLook.CYAN, FACE = 0xFF1D2A5C, ON = 0xF0263572;
    private static final int NOW = 0, PAD = 1, STORY = 2, SAID = 3, GAMES = 4, OPTIONS = 5; private static final String[] TAB = {"Now", "Players", "Story", "Comms", "Games", "Options"};

    private static final float TABS = 14f;
    private final String titleId; private final SharedPreferences prefs; private final TextView[] tabs = new TextView[TAB.length]; private final TextView fps; private final LinearLayout body; private final ScreenPad pad; private final SoloPads solo; private TextView padSays;
    private int tab, scene; private boolean ahead; private String here; private OrbitalsStory.Tally tally; private final float[] rate = new float[8]; private String heard = "";
    private final Runnable tick = new Runnable() { @Override public void run() { live(); postDelayed(this, 500); } };
    // the running game, read on a thread of its own four times a second while the companion shows
    private final java.nio.ByteBuffer buf = java.nio.ByteBuffer.allocateDirect(1 << 17); private final OrbitalsLive.Kept kept = new OrbitalsLive.Kept(); private OrbitalsBoard board; private OrbitalsLive now; private volatile boolean reads; private static final java.util.concurrent.ExecutorService LOAD = java.util.concurrent.Executors.newSingleThreadExecutor(r -> { Thread t = new Thread(r, "orb-live"); t.setPriority(Thread.NORM_PRIORITY - 1); t.setDaemon(true); return t; });
    private final Runnable ask = this::ask;
    // the one who waits walks along when asked to (OrbitalsPartner): both places some 15 times a second while one controller is shared by turns
    private final OrbitalsPartner partner = new OrbitalsPartner(); private final OrbitalsPartner.Body[] body2 = {new OrbitalsPartner.Body(), new OrbitalsPartner.Body()}; private final java.nio.ByteBuffer places = java.nio.ByteBuffer.allocateDirect(24 * 8).order(java.nio.ByteOrder.nativeOrder()), targetsIn = java.nio.ByteBuffer.allocateDirect((5 + 7 * 60) * 8).order(java.nio.ByteOrder.nativeOrder()), spots = java.nio.ByteBuffer.allocateDirect(12 * 8).order(java.nio.ByteOrder.nativeOrder());
    private final Runnable along = this::along; private final OrbitalsPartner.Spots about = new OrbitalsPartner.Spots(); private boolean wasSecond, pushing, knows; private long askedKeys; private final java.util.TreeSet<Integer> held = new java.util.TreeSet<>(); private int copied; private LinearLayout orders; private TextView ordersSay; private int saidState = -1;

    private static final int[] SWITCHES = {SoloPads.R1, SoloPads.L3, SoloPads.R3, SoloPads.MINUS, 0}; private static final String[] SWITCH_NAME = {"R", "L3", "R3", "\u2212", "This screen only"};

    OrbitalsCompanionView(Context c, String titleId) { this(c, titleId, ScreenPad.GAME, GameActivity.SOLO); }
    OrbitalsCompanionView(Context c, String titleId, ScreenPad.Host host, SoloPads solo) {
        super(c); StarFoxCompanionView.fonts(c); this.titleId = titleId; prefs = Prefs.of(c); tab = Math.max(NOW, Math.min(GAMES, prefs.getInt(key("tab"), NOW))); here = prefs.getString(key("here"), "home"); scene = prefs.getInt(key("scene"), 0);
        ahead = prefs.getBoolean(key("ahead"), false); tally = OrbitalsStory.Tally.of(prefs.getString(key("wins"), "")); setOrientation(VERTICAL); setBackground(new OrbitalsLook.Sky());
        pad = new ScreenPad(c, host, FACE, EDGE, SUN, CREAM); pad.type(OrbitalsLook.face()); pad.ticks = prefs.getBoolean(key("ticks"), true);
        this.solo = solo; { int old = prefs.getInt(key("switch"), 0); if (old > 0 && !prefs.contains(key("swap"))) prefs.edit().putInt(key("swap"), Math.min(4, old + 1)).apply(); } solo.button(SWITCHES[Math.max(0, Math.min(4, prefs.getInt(key("swap"), 0)))]); solo.keep(prefs.getBoolean(key("keep"), true)); solo.cuts(prefs.getString(key("cuts"), "")); solo.playing(now != null && now.play);
        LinearLayout bar = row(); bar.setPadding(dp(8), dp(6), dp(8), dp(2));
        for (int i = 0; i < TAB.length; i++) { final int t = i; tabs[i] = text(TAB[i], TABS, CREAM, OrbitalsLook.face()); tabs[i].setGravity(Gravity.CENTER); tabs[i].setOnClickListener(v -> open(t)); LayoutParams p = new LayoutParams(0, dp(48), 1); if (i > 0) p.leftMargin = dp(5); bar.addView(tabs[i], p); }
        fps = text("", 14, SOFT, OrbitalsLook.face()); fps.setGravity(Gravity.CENTER); bar.addView(fps, new LayoutParams(dp(44), LayoutParams.WRAP_CONTENT)); addView(bar, new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT));
        body = column(); body.setPadding(dp(10), dp(4), dp(10), dp(8)); addView(body, new LayoutParams(LayoutParams.MATCH_PARENT, 0, 1)); show();
    }
    private String key(String k) { return "orb_" + k + "@" + titleId; }
    void open(int t) { if (t != tab) pad.release(); tab = t; if (t != OPTIONS) prefs.edit().putInt(key("tab"), t).apply(); show(); }

    @Override protected void onAttachedToWindow() { super.onAttachedToWindow(); Thread a = new Thread(() -> { boolean had = OrbitalsLook.own(); if (OrbitalsArt.load(getContext(), titleId) != null && !had) post(this::dress); }, "orb-art"); a.setPriority(Thread.MIN_PRIORITY); a.start(); removeCallbacks(tick); post(tick); reads = true; removeCallbacks(ask); post(ask); removeCallbacks(along); post(along); if (partner.ways.all.isEmpty()) waysLoad(); removeCallbacks(waysKeep); postDelayed(waysKeep, 30000); solo.onChange(() -> post(this::turned)); solo.onOrder(this::told); partner.order(OrbitalsPartner.FOLLOW); int m = prefs.getInt(key("solo"), SoloPads.OFF); if (m != SoloPads.OFF) alone(m); }
    @Override protected void onDetachedFromWindow() { removeCallbacks(waysKeep); waysSave(); removeCallbacks(tick); reads = false; removeCallbacks(ask); removeCallbacks(along); rest(); solo.onChange(null); solo.onOrder(null); solo.onNext(null); catching = 0; unmark(); solo.mode(SoloPads.OFF); pad.plug(false); super.onDetachedFromWindow(); }
    /** The game's own look arrived */
    private void dress() { for (TextView t : tabs) { t.setTypeface(OrbitalsLook.face()); t.setTextSize(TABS * OrbitalsLook.size(OrbitalsLook.face())); } fps.setTypeface(OrbitalsLook.face()); pad.type(OrbitalsLook.face()); setBackground(new OrbitalsLook.Sky()); show(); }
    private void live() {
        boolean ok = Native.fps(rate); fps.setText(ok ? Math.round(rate[3] == 1 ? rate[1] : rate[0]) + "\nfps" : ""); follow(Native.gameArea());
        if (tab == PAD && padSays != null) says();
    }
    private void ask() {
        if (!reads) return; if (partner.replaying() && asked < 12) { asked++; postDelayed(ask, 120); return; } asked = 0;   // (not in the middle of a jump: the same thread reads where they are)
        LOAD.execute(() -> {
            OrbitalsLive l = null; int n = 0; try { buf.clear(); n = Native.orbRead(buf); if (n > 0) { byte[] b = new byte[n]; buf.get(b); l = OrbitalsLive.of(new String(b, java.nio.charset.StandardCharsets.UTF_8)); if (l != null && l.play) Native.orbAims(taskIn, 10 + help()); } } catch (org.json.JSONException | RuntimeException | UnsatisfiedLinkError e) { if (!told) { told = true; Native.note("[nxlaunch] companion: what the game says: " + e); } }
            OrbitalsLive k = l; boolean other = n < 0; post(() -> { if (other) solo.playing(true); if (k != null) take(k); if (reads && !other) postDelayed(ask, k != null && k.play ? 250 : 1500); });
        });
    }
    private boolean told; private int asked;
    /** How strong the game's own help with aiming is: 0 as the game has it, 1 strong, 2 strongest (orb_companion.c orb_strong) */
    private int help() { return Math.max(0, Math.min(2, prefs.getInt(key("aimhelp"), 1))); }
    private void along() {
        if (!reads) return; if (solo.mode() != SoloPads.SWITCH || now == null || !now.play) { postDelayed(along, 600); return; }
        boolean omura = now.omura.pad == (solo.second() ? 2 : 1); double pin = partner.pin(); long t = android.os.SystemClock.uptimeMillis(); boolean keys = !knows && t - askedKeys > 4000, asks = wantAims == 0 || t - askedAims >= 90 || wantAims < 0 && !targets.isEmpty(); if (keys) askedKeys = t; if (asks) askedAims = t; if (wantAims < 0) { targets.clear(); asks = false; } final boolean asks2 = asks;
        LOAD.execute(() -> {
            double[] v = new double[24], w = new double[12], q = new double[5 + 7 * 60], job = new double[20], cam = new double[20]; boolean ok, use; int seats, many = 0; String table = "";
            try { ok = Native.orbPlaces(places) == 24; seats = Native.orbSeats(); use = Native.orbSpots(spots, pin, omura) == 11; if (asks2) many = Native.orbAims(targetsIn, wantAims); if (Native.orbAims(taskIn, omura ? 3 : 4) == 20) for (int i = 0; i < 20; i++) job[i] = taskIn.getDouble(i * 8); for (int c = 0; c < 2; c++) if (Native.orbAims(taskIn, 5 + c) == 10) for (int i = 0; i < 10; i++) cam[c * 10 + i] = taskIn.getDouble(i * 8); if (keys) { buf.clear(); int n = Native.orbKeys(buf); if (n > 0) { byte[] b = new byte[n]; buf.get(b); table = new String(b, java.nio.charset.StandardCharsets.UTF_8); } } } catch (UnsatisfiedLinkError e) { return; }
            if (ok) for (int i = 0; i < 24; i++) v[i] = places.getDouble(i * 8); if (use) for (int i = 0; i < 12; i++) w[i] = spots.getDouble(i * 8); for (int i = 0; i < many; i++) q[i] = targetsIn.getDouble(i * 8); String k = table; final int got = many;
            post(() -> { if (!k.isEmpty()) { partner.buttons(k); knows = true; Native.note("[nxlaunch] companion: the partner's buttons: jump " + SoloPads.name(partner.key(0)) + ", use " + SoloPads.name(partner.key(1)) + ", cancel " + SoloPads.name(partner.key(2)) + ", sprint " + SoloPads.name(partner.key(3))); } if (!reads) return; told2(q, asks2 ? got : -1); tasks(job); for (int c = 0; c < 2; c++) { OrbitalsPartner.Body b = body2[c]; b.cam = cam[c * 10 + 5] != 0; b.cx = cam[c * 10]; b.cy = cam[c * 10 + 1]; b.cz = cam[c * 10 + 2]; b.sees(b.cam ? cam[c * 10 + 5] : 75); cams[c] = b.cam ? java.util.Arrays.copyOfRange(cam, c * 10, c * 10 + 10) : null; if (b.cam && cam[c * 10 + 8] == 0) { cams[c][6] = b.pad == 2 ? .5 : 0; cams[c][8] = .5; cams[c][9] = 1; } } if (seats != 0 || !ok) unmark(); if (!seated(seats)) walk(ok, v, w); else { aim(v); gun(ok, v, q); } postDelayed(along, partner.busy() || partner.aims() || inSeats != 0 ? 12 : 40); });
        });
    }
    private int inSeats, seatsSeen; private long seatsSince, aimed; private int aims;
    /** Both in the ship's seats: one controller for both at once, when that is wanted. A change counts once it held for a moment. True while it is on */
    private boolean seated(int s) {
        long t = android.os.SystemClock.uptimeMillis(); if (s != seatsSeen) { seatsSeen = s; seatsSince = t; }
        if (s != inSeats && t - seatsSince > 400) { inSeats = s; rest(); partner.forget(); seats(); }
        return inSeats != 0;   // (by turns too: who waits in a seat does nothing)
    }
    /** The seats given out, or taken back, as they are taken and as the player wants it */
    private void seats() {
        int fly = -1; if (inSeats != 0 && now != null && prefs.getInt(key("inship"), 0) < 2) { int p = (inSeats == 1 ? now.maki : now.omura).pad, g = (inSeats == 1 ? now.omura : now.maki).pad; if (p >= 1 && p <= 2 && g == 3 - p) fly = p - 1; }
        boolean cpu = prefs.getInt(key("inship"), 0) == 0; gunner.rest(); if (fly >= 0) { rest(); if (cpu) { solo.seats(-1); if ((solo.second() ? 1 : 0) != fly) solo.change(); } else solo.seats(fly); } else solo.seats(-1); wantAims = inSeats != 0 ? 0 : -1;
        Native.note("[nxlaunch] companion: the ship's seats: " + (inSeats == 0 ? "not both taken" : (inSeats == 1 ? "Maki" : "Omura") + " flies") + (fly >= 0 ? (cpu ? ", the other one shoots" : ", one controller for both") + ", player " + (fly + 1) + " flies" : inSeats != 0 ? ", by turns" : "")); if (orders != null) orders();
    }
    // what is known of the ship's inside, kept over starts (places only, nothing of the game's)
    private int waysSaved; private java.io.File waysFile() { return new java.io.File(getContext().getFilesDir(), "orb_ways_" + titleId + ".txt"); }
    private void waysLoad() { java.io.File f = waysFile(); LOAD.execute(() -> { try { String t = f.length() > 0 && f.length() < 8 << 20 ? new String(java.nio.file.Files.readAllBytes(f.toPath()), java.nio.charset.StandardCharsets.UTF_8) : ""; post(() -> { partner.ways.load(t); waysSaved = partner.ways.all.size(); }); } catch (java.io.IOException e) { Native.note("[nxlaunch] companion: the ship's ways: " + e); } }); }
    private void waysSave() { int n = partner.ways.all.size(); if (n == waysSaved) return; waysSaved = n; String t = partner.ways.save(); if (t.isEmpty()) return; java.io.File f = waysFile(); LOAD.execute(() -> { try { java.io.File k = new java.io.File(f.getPath() + ".new"); java.nio.file.Files.write(k.toPath(), t.getBytes(java.nio.charset.StandardCharsets.UTF_8)); if (!k.renameTo(f)) throw new java.io.IOException("not renamed"); } catch (java.io.IOException e) { Native.note("[nxlaunch] companion: the ship's ways: " + e); } }); }
    private final Runnable waysKeep = new Runnable() { @Override public void run() { waysSave(); levelSave(); postDelayed(this, 30000); } };
    // ---------- Aiming: the ship's gun while the player flies, and beside the player on foot ----------
    private final OrbitalsGunner gunner = new OrbitalsGunner(); private final java.util.List<OrbitalsGunner.Target> targets = new java.util.ArrayList<>(); private volatile int wantAims = -1; private int gunSaid; private long shootsSince, shotLast;
    private void told2(double[] q, int many) { if (many < 0) return; targets.clear(); partner.things.clear(); for (int i = 0; i < (int) q[0] && i < 60; i++) { OrbitalsGunner.Target t = new OrbitalsGunner.Target(); int o = 5 + 7 * i; t.id = q[o]; t.x = q[o + 1]; t.y = q[o + 2]; t.z = q[o + 3]; t.reach = q[o + 4]; t.held = (int) (q[o + 5] % 128); t.own = Math.floor(q[o + 5] / 128); int w = (int) (q[o + 6] / 1000); t.tool = w % 10; t.kind = w / 10; (t.kind == OrbitalsGunner.USED ? partner.things : targets).add(t); } }
    private final java.nio.ByteBuffer taskIn = java.nio.ByteBuffer.allocateDirect(20 * 8).order(java.nio.ByteOrder.nativeOrder()); private int mindSaid;
    /** What the waiting one could be doing, from the objectives the game has for them (orb_task) */
    private static int kind(OrbitalsLive.Who w) { return w == null ? 0 : w.tool.equals("Scrap hook") ? OrbitalsPartner.HOOK : w.tool.equals("Beam cannon") ? OrbitalsPartner.BEAM : w.tool.equals("Liquid launcher") ? OrbitalsPartner.LIQUID : 0; }
    // what is known of a level outside the ship, kept over starts: where both walked and flew (places only, nothing of the game's)
    private String level = "", levelSaid = ""; private int levelSize, levelGone; private java.io.File levelFile(String l, boolean sky) { return new java.io.File(getContext().getFilesDir(), "orb_" + (sky ? "sky_" : "level_") + titleId + "_" + l + ".txt"); }
    private static void write(java.io.File f, String t) throws java.io.IOException { java.io.File k = new java.io.File(f.getPath() + ".new"); java.nio.file.Files.write(k.toPath(), t.getBytes(java.nio.charset.StandardCharsets.UTF_8)); if (!k.renameTo(f)) throw new java.io.IOException("not renamed"); }
    private static String read(java.io.File f) throws java.io.IOException { return f.length() > 0 && f.length() < 8 << 20 ? new String(java.nio.file.Files.readAllBytes(f.toPath()), java.nio.charset.StandardCharsets.UTF_8) : ""; }
    private void level() {
        String l = now == null ? "" : now.spot.replaceAll("[^A-Za-z0-9]+", "_"); int cut = now == null ? -1 : now.spot.indexOf(" - "); if (cut > 0) l = now.spot.substring(0, cut).replaceAll("[^A-Za-z0-9]+", "_"); if (l.isEmpty() || l.equals("None")) return; if (l.equals(level) && levelGone == partner.ways.cleared) return; if (!l.equals(level)) levelSave(); boolean fresh = !l.equals(level); level = l; levelGone = partner.ways.cleared; final String at = l;
        LOAD.execute(() -> { try { String g = read(levelFile(at, false)), k = read(levelFile(at, true)); post(() -> { if (!at.equals(level)) return; if (!g.isEmpty()) partner.ways.add(g); if (fresh) partner.sky.load(k); levelGone = partner.ways.cleared; levelSize = partner.ways.all.size() + partner.sky.size(); Native.note("[nxlaunch] companion: " + at + ": " + partner.ways.all.size() + " places on foot, " + partner.sky.all.size() + " in space, " + partner.sky.hits.size() + " the robot was reached from"); }); } catch (java.io.IOException e) { Native.note("[nxlaunch] companion: the level's ways: " + e); } });
    }
    private void levelSave() { int n = partner.ways.all.size() + partner.sky.size(); if (level.isEmpty() || n == levelSize) return; levelSize = n; String g = partner.ways.save(false), k = partner.sky.save(), at = level; LOAD.execute(() -> { try { if (!g.isEmpty()) write(levelFile(at, false), g); write(levelFile(at, true), k); } catch (java.io.IOException e) { Native.note("[nxlaunch] companion: the level's ways: " + e); } }); }
    private long askedAims; private double holdX, holdY; private boolean handOn, holds; private long holdsSince, beatAt, lastWalk, gap; private int beats, chargeSaid;
    private void tasks(double[] j) { OrbitalsPartner.Task t = partner.task; t.rx = j[1]; t.ry = j[2]; t.rz = j[3]; t.robot = j[4]; t.state = (int) j[5]; t.left = j[16]; t.most = j[17]; handOn = j[18] != 0; t.marked = j[6] != 0; t.mx = j[7]; t.my = j[8]; t.mz = j[9]; t.own = j[10] != 0; t.thing = j[11]; t.tool = j[12]; partner.charge = j[19] - 1; }
    private static boolean picks(OrbitalsLive.Who w) { for (OrbitalsLive.Step s : w.steps) if (!s.ticked && s.text.toLowerCase(java.util.Locale.ROOT).startsWith("pick up")) return true; return false; }
    private void press(java.util.Set<Integer> want) { for (int k : new java.util.ArrayList<>(held)) if (!want.contains(k)) { solo.drive(k, false); held.remove(k); } for (int k : want) if (held.add(k)) solo.drive(k, true); }
    /** The gunner's camera and triggers while the player has the pilot */
    private void gun(boolean ok, double[] v, double[] q) {
        if (!ok || inSeats == 0 || now == null || prefs.getInt(key("inship"), 0) != 0) return; int g = inSeats == 1 ? 1 : 0, pad = (int) v[g * 12 + 10]; if (pad != (solo.second() ? 1 : 2)) { rest(); return; }   // (the player took the gun)
        OrbitalsGunner.Act a = gunner.tick(q[1], q[2], q[3] + 100, v[g * 12 + 9], v[g * 12 + 11], q[4], targets, 40000, android.os.SystemClock.uptimeMillis()); java.util.TreeSet<Integer> want = new java.util.TreeSet<>(); if (a.fire) want.add(SoloPads.R2); if (a.second) want.add(SoloPads.L2); press(want); pushing = true; solo.drive(0, 0, a.lx, a.ly);
        if (gunner.changes() != gunSaid && marks < 200) { gunSaid = gunner.changes(); marks++; for (OrbitalsGunner.Target t : targets) if (t.id == gunner.at()) Native.note(String.format(java.util.Locale.ROOT, "[nxlaunch] companion: the gunner takes a target at %.0f %.0f %.0f, %.0f away; looks %.0f %.0f; %d about", t.x, t.y, t.z, Math.hypot(t.x - q[1], t.y - q[2]), v[g * 12 + 9], v[g * 12 + 11], targets.size())); }
    }
    private void aim(double[] v) { long t = android.os.SystemClock.uptimeMillis(); if (t - aimed < 4000 || aims >= 60) return; aimed = t; aims++; Native.note(String.format(java.util.Locale.ROOT, "[nxlaunch] companion: in the seats: Maki looks %.0f %.0f, Omura looks %.0f %.0f", v[9], v[11], v[21], v[23])); }
    /** One reading of both and of what is about: the waiting one's sticks and buttons */
    private void walk(boolean ok, double[] v, double[] w) {
        for (int i = 0; i < 2; i++) { OrbitalsPartner.Body b = body2[i]; int o = i * 12; b.here = ok && v[o] != 0; b.held = v[o + 1] != 0; b.unknown = v[o + 1] == 2; b.x = v[o + 2]; b.y = v[o + 3]; b.z = v[o + 4]; b.vx = v[o + 5]; b.vy = v[o + 6]; b.vz = v[o + 7]; b.mode = (int) v[o + 8]; b.look = v[o + 9]; b.pad = (int) v[o + 10]; b.pitch = v[o + 11]; }
        OrbitalsPartner.Spots s = about; s.at = w[0]; s.using = w[2] != 0; s.other = w[3]; s.here = w[4] != 0; s.x = w[5]; s.y = w[6]; s.z = w[7]; s.state = (int) w[8]; s.reach = w[9] != 0; s.mine = w[10] != 0; s.fetch = w[11] != 0;
        boolean two = solo.second(); int mine = two ? 2 : 1; OrbitalsPartner.Body lead = body2[0].pad == mine ? body2[0] : body2[1], me = lead == body2[0] ? body2[1] : body2[0];
        if (two != wasSecond) { wasSecond = two; rest(); partner.clear(); partner.forget(); holds = !solo.kept().isEmpty() && partner.order() == OrbitalsPartner.FOLLOW; holdsSince = android.os.SystemClock.uptimeMillis(); holdX = Double.NaN; if (solo.kept().contains("ZR")) { partner.takeOver(holdsSince); taking = true; } else taking = false; if (marks < 200) { marks++; Native.note("[nxlaunch] companion: the player is " + (two ? "2" : "1") + " now, order " + partner.order() + (solo.kept().isEmpty() ? "" : ", the other one was left holding " + solo.kept())); } return; }   // (what is about is the other one's with the next reading)
        if (partner.dropped) { partner.dropped = false; if (holds) { solo.drop(); holds = false; Native.note("[nxlaunch] companion: what they were left at is done"); } }
        if (holds) {   // left with a hand on something they stay at it until it lets go; a button that holds nothing is let go (before 2.0.841 either one told them to stay for good, and nothing said so)
            long kept = android.os.SystemClock.uptimeMillis() - holdsSince; String what = solo.kept(); boolean fires = what.contains("ZR"); if (Double.isNaN(holdX)) { holdX = lead.x; holdY = lead.y; }
            // a tool left on a target goes on: the player changed over to do the other half. Until the player goes off, or it was long enough
            if (what.isEmpty()) holds = false; else if (kept > 600 && !handOn && partner.post == 0 && !(fires && kept < 12000 && Math.hypot(lead.x - holdX, lead.y - holdY) < 700)) { solo.drop(); holds = false; }
        } partner.holding = holds;
        if (lead.pad != mine || me.pad != 3 - mine || solo.both()) { rest(); partner.forget(); say(); return; }
        OrbitalsLive.Who mine2 = now == null ? null : me == body2[1] ? now.omura : now.maki, yours = now == null ? null : me == body2[1] ? now.maki : now.omura; partner.empty = mine2 != null && mine2.tool.isEmpty(); partner.tool = kind(mine2); partner.yours = kind(yours); partner.targets.clear(); partner.targets.addAll(targets); partner.shoots = solo.holds(SoloPads.R2); partner.aimsToo = solo.holds(SoloPads.L2); float[] stick = solo.stick(); partner.sx = stick[0]; partner.sy = stick[1]; solo.carry(me.floats()); partner.points = solo.asks() && partner.order() != OrbitalsPartner.USE; partner.snap = help() == 0 ? 12 : help() == 1 ? 18 : 24; wantAims = partner.tagging(android.os.SystemClock.uptimeMillis()) || partner.tool != 0 && (partner.order() == OrbitalsPartner.FOLLOW || partner.cued(android.os.SystemClock.uptimeMillis())) ? me == body2[1] ? 2 : 1 : -1; level(); partner.picks = mine2 != null && picks(mine2); partner.armed = yours != null && !yours.tool.isEmpty(); if (taking) { int k = partner.took(lead, me, android.os.SystemClock.uptimeMillis()); if (k != 0) { taking = false; if (k == 1) { solo.drop(); partner.holding = holds = false; } else if (k == 3) partner.holding = holds = true; if (k != 2) Native.note("[nxlaunch] companion: whoever is left " + (k == 1 ? "goes on with the robot" : "stays and keeps " + solo.kept() + " on it")); } } int was = partner.state(); OrbitalsPartner.Act a = partner.tick(lead, me, s, android.os.SystemClock.uptimeMillis(), solo.pressed(), solo.pressedAgo(), solo.said());
        java.util.TreeSet<Integer> want = new java.util.TreeSet<>(a.keys); for (int i = 0; i < a.hold.length; i++) if (a.hold[i] && partner.key(i) >= 0) want.add(partner.key(i));
        press(want); beat(lead, me); tagged(lead); marks(lead, me, lead == body2[0] ? cams[0] : cams[1]);
        { long n = android.os.SystemClock.uptimeMillis(); String wk = partner.working(); if (!wk.isEmpty() && n - worked > 2500 && works < 160) { worked = n; works++; Native.note("[nxlaunch] companion: at work: " + wk + "; presses " + held + String.format(java.util.Locale.ROOT, ", stick %.2f %.2f, %.0f from the player; at %.0f %.0f %.0f", a.x, a.y, Math.hypot(lead.x - me.x, lead.y - me.y), me.x, me.y, me.z)); } }
        boolean go = a.x != 0 || a.y != 0 || a.lx != 0 || a.ly != 0 || held.contains(SoloPads.L2) || held.contains(SoloPads.R2); if (go || pushing) { solo.drive(a.x, a.y, a.lx, a.ly); pushing = go; }
        long t = android.os.SystemClock.uptimeMillis(); if (partner.busy() && t - traced > 2000 && traces < 300) { traced = t; traces++; Native.note(String.format(java.util.Locale.ROOT, "[nxlaunch] companion: the partner goes: %s; speed %.0f, looks %.0f, stick %.2f %.2f; player at %.0f %.0f %.0f", partner.going(me), Math.hypot(me.vx, me.vy), me.look, a.x, a.y, lead.x, lead.y, lead.z)); }
        if (partner.minded != mindSaid) { mindSaid = partner.minded; if (marks < 200) { marks++; Native.note(String.format(java.util.Locale.ROOT, "[nxlaunch] companion: the partner minds their objective: %s at %.0f %.0f %.0f", partner.pin() != 0 ? "a thing" : "the place", partner.task.mx, partner.task.my, partner.task.mz)); } }
        if (partner.copied() != copied) { copied = partner.copied(); if (marks < 200) { marks++; Native.note("[nxlaunch] companion: the partner repeats " + partner.playing() + String.format(java.util.Locale.ROOT, ", at %.0f %.0f %.0f, speed %.0f", me.x, me.y, me.z, Math.hypot(me.vx, me.vy))); } }
        if (partner.state() != was && marks < 200) { marks++; Native.note(String.format(java.util.Locale.ROOT, "[nxlaunch] companion: partner %d -> %d (order %d), at %.0f %.0f %.0f mode %d, player at %.0f %.0f %.0f mode %d", was, partner.state(), partner.order(), me.x, me.y, me.z, me.mode, lead.x, lead.y, lead.z, lead.mode)); } say();
    }
    /** Every 10 s in the log what they are at, so that nothing they do, or do not, goes unsaid */
    private void beat(OrbitalsPartner.Body lead, OrbitalsPartner.Body me) {
        long t = android.os.SystemClock.uptimeMillis(); if (lastWalk != 0 && t - lastWalk < 5000) gap = Math.max(gap, t - lastWalk); lastWalk = t; if (partner.charged != chargeSaid) { chargeSaid = partner.charged; beatAt = 0; } if (t - beatAt < 10000 || beats >= 700) return; beatAt = t; beats++;
        Native.note(String.format(java.util.Locale.ROOT, "[nxlaunch] companion: partner now: order %d, state %d%s, %.0f from the player, up %.0f; mode %d%s, the player's %d%s%s; robot %.1f of %.1f s, charged %d times%s; boosts %s; the longest wait for a reading %d ms", partner.order(), partner.state(), holds ? " (holds " + solo.kept() + ")" : "", Math.hypot(lead.x - me.x, lead.y - me.y), lead.z - me.z, me.mode, me.held ? " held" : "", lead.mode, lead.held ? " held" : "", lead.unknown ? " unknown" : "", partner.task.left, partner.task.most, partner.charged, ", tool " + partner.tool + ", the player's " + partner.yours + "; " + targets.size() + " to aim at, " + partner.worked + " worked on; sky " + partner.sky.all.size() + "/" + partner.sky.hits.size() + "; the player's hook " + partner.hooked(), partner.boosts(), gap)); gap = 0;
    }
    private int tagIn, tagGone, tagMiss; private String tagWord = ""; private long tagWordUntil;
    /** What came of the tags since the last reading: a word on the screen, a tick, and the log */
    private void tagged(OrbitalsPartner.Body lead) {
        String w = partner.tagged != tagIn ? "Got it." : partner.tagsDone != tagGone ? "Done." : partner.tagsMissed != tagMiss ? "Nothing they can do there." : ""; if (w.isEmpty()) return;
        tagIn = partner.tagged; tagGone = partner.tagsDone; tagMiss = partner.tagsMissed; tagWord = w; tagWordUntil = android.os.SystemClock.uptimeMillis() + 1800; saidState = -1; performHapticFeedback(android.view.HapticFeedbackConstants.KEYBOARD_TAP);
        if (marks < 260) { marks++; StringBuilder b = new StringBuilder(); for (OrbitalsPartner.Tag t : partner.tags) b.append(String.format(java.util.Locale.ROOT, " %.0f %.0f %.0f (needs %d)", t.x, t.y, t.z, t.need)); double[] cm = cams[lead == body2[0] ? 0 : 1]; if (cm != null) { float[] at = new float[2]; for (OrbitalsPartner.Tag t : partner.tags) { OrbitalsGunner.seen(cm, t.x, t.y, t.z, at); b.append(String.format(java.util.Locale.ROOT, " on the screen at %.2f %.2f", at[0], at[1])); } b.append(String.format(java.util.Locale.ROOT, " (its part %.2f %.2f %.2f %.2f)", cm[6], cm[7], cm[8], cm[9])); } if (partner.go != null) b.append(String.format(java.util.Locale.ROOT, " %s %.0f %.0f %.0f", word(partner.go), partner.go.x, partner.go.y, partner.go.z)); Native.note(String.format(java.util.Locale.ROOT, "[nxlaunch] companion: %s Command:%s; player at %.0f %.0f %.0f looks %.0f %.0f, %d to aim at", w, b, lead.x, lead.y, lead.z, lead.look, lead.pitch, targets.size())); }
    }
    private boolean taking; private long worked; private int works; private final double[][] cams = new double[2][];
    // ---------- The tags in the game's picture ----------
    private boolean pointed; private int points; private final String[] drawn = {"", ""}; private static final int[] SLOT = {2, 6};
    private static final int TOLD = 0xFFFFD34A, BUSY = 0xFF5BE3FF, CANNOT = 0xFFFF7A5C, WHITE = 0xFFFFFFFF;
    /** The command as a word: what the other one does there */
    private String word(OrbitalsPartner.Point p) { return p.kind == OrbitalsPartner.GO ? "GO HERE" : p.kind == OrbitalsPartner.USES ? "USE" : p.kind != OrbitalsPartner.SHOOT ? "" : p.need != 0 ? "NEEDS " + (p.need == OrbitalsPartner.HOOK ? "HOOK" : p.need == OrbitalsPartner.BEAM ? "BEAM" : "SPRAY") : partner.tool == OrbitalsPartner.HOOK ? "HOOK" : partner.tool == OrbitalsPartner.BEAM ? "BEAM" : "SPRAY"; }
    /** The command that is on, and, while the button for orders is held, what a new one would be; seen through the player's camera. Yellow: told; blue: at it; red: cannot; white: would be */
    private void marks(OrbitalsPartner.Body lead, OrbitalsPartner.Body me, double[] cam) {
        boolean sees = cam != null && lead.cam; if (!partner.tags.isEmpty()) { OrbitalsPartner.Tag t = partner.tags.get(0); OrbitalsPartner.Point p = new OrbitalsPartner.Point(); p.kind = OrbitalsPartner.SHOOT; p.need = t.need; int k = partner.tagSays(); show(0, sees ? cam : null, t.x, t.y, t.z, word(p), k == OrbitalsPartner.TAG_ON ? BUSY : t.need != 0 ? CANNOT : TOLD); }
        else if (partner.go != null) show(0, sees ? cam : null, partner.go.x, partner.go.y, partner.go.z, partner.go.kind == OrbitalsPartner.GO ? partner.there ? "HERE" : "GOING" : "USE", partner.state() == OrbitalsPartner.LOST ? CANNOT : partner.there || partner.state() == OrbitalsPartner.HOLDING ? BUSY : TOLD); else show(0, null, 0, 0, 0, "", 0);
        OrbitalsPartner.Point p = partner.points ? partner.point(lead, me) : null; show(1, sees && p != null && p.kind != 0 ? cam : null, p == null ? 0 : p.x, p == null ? 0 : p.y, p == null ? 0 : p.z, p == null ? "" : word(p), p != null && p.need != 0 ? CANNOT : WHITE);
        if (partner.points && !pointed && points < 80) { points++; Native.note(String.format(java.util.Locale.ROOT, "[nxlaunch] companion: a command here would be %s at %.0f %.0f %.0f; %d to aim at, %d to use, looks %.0f %.0f, partner mode %d", p.kind == 0 ? "nothing" : word(p), p.x, p.y, p.z, targets.size(), partner.things.size(), lead.look, lead.pitch, me.mode)); } pointed = partner.points;
    }
    private final float[] xy = new float[2];
    private void show(int i, double[] cam, double x, double y, double z, String word, int color) {
        String w = cam == null ? "" : word + color; if (!w.equals(drawn[i])) { drawn[i] = w; if (w.isEmpty()) { Native.overlayAt(SLOT[i], -1, -1); Native.overlaySet(SLOT[i], null, 0, 0, 0); } else mark(SLOT[i], color, word); } if (w.isEmpty()) return; OrbitalsGunner.seen(cam, x, y, z, xy); Native.overlayAt(SLOT[i], xy[0], xy[1]);
    }
    /** Four corners round the place, which is in the middle of the block, and the word under them */
    private void mark(int slot, int color, String word) {
        int s = 72, bw = 260, bh = 150; android.graphics.Bitmap b = android.graphics.Bitmap.createBitmap(bw, bh, android.graphics.Bitmap.Config.ARGB_8888); android.graphics.Canvas c = new android.graphics.Canvas(b); android.graphics.Paint p = new android.graphics.Paint(android.graphics.Paint.ANTI_ALIAS_FLAG); p.setStyle(android.graphics.Paint.Style.STROKE); p.setStrokeCap(android.graphics.Paint.Cap.ROUND); c.save(); c.translate((bw - s) / 2f, (bh - s) / 2f); c.rotate(45, s / 2f, s / 2f); float a = s * .24f, e = s - a, l = s * .16f;
        for (int k = 0; k < 2; k++) { p.setColor(k == 0 ? 0xB0101828 : color); p.setStrokeWidth(k == 0 ? 11 : 6); for (float[] q : new float[][] {{a, a, 1, 1}, {e, a, -1, 1}, {a, e, 1, -1}, {e, e, -1, -1}}) { c.drawLine(q[0], q[1], q[0] + l * q[2], q[1], p); c.drawLine(q[0], q[1], q[0], q[1] + l * q[3], p); } } c.restore();
        p.setTypeface(OrbitalsLook.face()); p.setTextSize(28); p.setTextAlign(android.graphics.Paint.Align.CENTER); p.setStrokeWidth(7); p.setColor(0xD0101828); c.drawText(word, bw / 2f, bh - 8, p); p.setStyle(android.graphics.Paint.Style.FILL); p.setColor(color); c.drawText(word, bw / 2f, bh - 8, p);
        java.nio.ByteBuffer d = java.nio.ByteBuffer.allocateDirect(b.getRowBytes() * bh); b.copyPixelsToBuffer(d); Native.overlaySet(slot, d, bw, bh, b.getRowBytes()); b.recycle();
    }
    private void unmark() { for (int i = 0; i < 2; i++) show(i, null, 0, 0, 0, "", 0); }
    private void tag() { partner.mark(android.os.SystemClock.uptimeMillis()); }
    private static String tool(int t) { return t == OrbitalsPartner.HOOK ? "Scrap Hook" : t == OrbitalsPartner.BEAM ? "Beam Cannon" : t == OrbitalsPartner.LIQUID ? "Liquid Launcher" : "other tool"; }
    private int marks, traces; private long traced;
    private void rest() { if (pushing) solo.drive(0, 0, 0, 0); for (int k : held) solo.drive(k, false); held.clear(); pushing = false; }
    private void order(int o) { if (o == OrbitalsPartner.USE && about.at == 0 && about.other == 0) { partner.cue(android.os.SystemClock.uptimeMillis()); return; } rest(); if (partner.post != 0 && o != OrbitalsPartner.STAY) { solo.drop(); holds = false; } else if (o != OrbitalsPartner.STAY && !solo.kept().isEmpty()) { holds = true; holdsSince = android.os.SystemClock.uptimeMillis(); } if (marks < 200) { marks++; Native.note("[nxlaunch] companion: told " + o); } if (o == OrbitalsPartner.USE) partner.order(o, about.other != 0 ? about.other : about.at); else partner.order(o); orders(); say(); }
    private void told(int arrow) { post(() -> { if (!reads || now == null || !now.play) return; if (arrow == SoloPads.TAG) { tag(); return; } order(arrow == SoloPads.UP ? OrbitalsPartner.FOLLOW : arrow == SoloPads.DOWN ? OrbitalsPartner.STAY : arrow == SoloPads.RIGHT ? OrbitalsPartner.COME : OrbitalsPartner.USE); if (pad.ticks) performHapticFeedback(android.view.HapticFeedbackConstants.KEYBOARD_TAP); }); }
    /** Stay, follow, come here, use this: for the one the player's controller is not on */
    private View orders() {
        if (orders == null) orders = row(); orders.removeAllViews(); ordersSay = text("", 14.5f, SOFT, OrbitalsLook.plain()); ordersSay.setMaxLines(2);
        if (inSeats != 0) {   // in the ship: how the one controller is shared there
            int how = prefs.getInt(key("inship"), 0); String gun = inSeats == 1 ? "Omura" : "Maki"; ordersSay.setText(how == 0 ? gun + " has the gun. You fly." : how == 1 ? "Left stick and ZL fly, right stick and ZR shoot." : "One seat at a time, and " + trigger() + " swaps."); orders.addView(ordersSay, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1));
            String[] ways = {"You fly", "Do both", "Take turns"}; for (int i = 0; i < 3; i++) { final int k = i; TextView b = pick(ways[i], how == i, v -> { prefs.edit().putInt(key("inship"), k).apply(); seats(); }); b.setMinHeight(0); b.setPadding(dp(11), 0, dp(11), 0); LayoutParams p = left(5); p.height = dp(36); orders.addView(b, p); } ordersSay = null; return orders;
        }
        orders.addView(ordersSay, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1)); String[] name = {"Stay", "Follow", "Come", "Use"};
        for (int i = 0; i < 4; i++) { final int o = i; TextView b = pick(name[i], partner.order() == i, v -> order(o)); b.setMinHeight(0); b.setPadding(dp(11), 0, dp(11), 0); LayoutParams p = left(5); p.height = dp(36); orders.addView(b, p); } TextView g = pick(idle() ? "Tell" : "Cancel", !idle(), v -> { if (idle()) tag(); else { partner.untag(); say(); } }); g.setMinHeight(0); g.setPadding(dp(11), 0, dp(11), 0); LayoutParams q = left(5); q.height = dp(36); orders.addView(g, q); tagShown = !idle(); saidState = -1; say(); return orders;
    }
    private boolean tagShown; private boolean idle() { return partner.tags.isEmpty() && partner.go == null; }
    private void say() {
        if (ordersSay == null) return; if (tagShown == idle()) { orders(); return; } if (!tagWord.isEmpty()) { if (android.os.SystemClock.uptimeMillis() < tagWordUntil) { ordersSay.setText(tagWord); return; } tagWord = ""; saidState = -1; } int st = partner.tagSays() * 512 + partner.tagNeeds() * 4096 + partner.tags.size() * 32768 + (partner.go == null ? 0 : 65536 * (partner.go.kind + (partner.there ? 4 : 0))) + (partner.post != 0 ? 1 << 20 : 0) + partner.order() * 16 + partner.state() + (solo.second() ? 128 : 0) + (partner.fetching() ? 256 : 0); if (st == saidState) return; boolean came = saidState >= 0 && saidState % 128 / 16 != partner.order(); saidState = st; if (came) { orders(); return; }
        int id = is(solo.second() ? 1 : 2); String who = id == 0 ? "The other one" : id == OrbitalsLive.MAKI ? "Maki" : "Omura"; String[] s = {" waits here.", " is on the way.", " is right with you.", " can\u2019t find a way. Go on a bit, or swap.", " can\u2019t walk right now.", " goes to help.", " is on it.", " keeps the robot powered.", " is working on it.", " goes ahead with the robot."}; if (partner.post != 0 && partner.state() == OrbitalsPartner.HOLDING) { ordersSay.setText(who + " keeps holding it. " + cut(SoloPads.UP) + " calls them off."); return; } if (partner.go != null) { ordersSay.setText(partner.go.kind == OrbitalsPartner.USES ? who + " goes to use it." : partner.there ? who + " is there and waits. " + cut(SoloPads.UP) + " to follow." : partner.state() == OrbitalsPartner.LOST ? who + " can\u2019t find a way there." : who + " is on the way there."); return; } if (partner.tagSays() != 0 && partner.state() != OrbitalsPartner.POWERING) { int k = partner.tagSays(), n = partner.tags.size(); ordersSay.setText((k == OrbitalsPartner.TAG_ON ? who + " is working on it." : k == OrbitalsPartner.TAG_GOING ? who + " is on the way to it." : k == OrbitalsPartner.TAG_TOOL ? partner.tool == 0 ? who + " has no tool for that." : "That needs the " + tool(partner.tagNeeds()) + "." : who + " can\u2019t reach it yet.") + (n > 1 ? " " + (n - 1) + " more." : "")); return; } ordersSay.setText(who + (partner.fetching() ? " gets the other tool." : partner.state() == OrbitalsPartner.LOST && partner.order() == OrbitalsPartner.USE ? " can\u2019t get at it." : s[partner.state()]));
    }
    /** What the running game says now */
    void take(OrbitalsLive l) {
        boolean first = now == null || now.play != l.play; now = l; solo.playing(l.play); say(); int mp = l.maki.pad >= 1 && l.maki.pad <= 2 ? l.maki.pad : l.omura.pad >= 1 && l.omura.pad <= 2 ? 3 - l.omura.pad : 0; if (l.play && mp != 0 && l.maki.pad != l.omura.pad && mp != prefs.getInt(key("makiPad"), 0)) { prefs.edit().putInt(key("makiPad"), mp).apply(); if (tab == PAD) show(); }
        boolean heardNew = kept.hear(l, System.currentTimeMillis()); OrbitalsLive.Game g = kept.over(l);
        if (g != null) { int k = OrbitalsStory.game(g.title + " " + g.id); if (k >= 0) { tally.win(g.maki > g.omura, k); prefs.edit().putString(key("wins"), tally.kept()).apply(); if (tab == GAMES) show(); } }
        String p = OrbitalsLive.place(l.area); if (!p.isEmpty() && !p.equals(here)) { here = p; prefs.edit().putString(key("here"), p).apply(); if (tab == STORY) show(); }
        if (tab == NOW) { if (first || (board == null) == l.play) show(); if (board != null) board.show(l, kept, you(), here); } else if (tab == SAID && heardNew) show();
    }
    /** Whose character the player's own controller moves now: 0 with two players, or when the game has not said */
    private int you() { if (now == null || solo.mode() != SoloPads.SWITCH || solo.both()) return 0; int pad = solo.second() ? 2 : 1; return now.maki.pad == pad ? OrbitalsLive.MAKI : now.omura.pad == pad ? OrbitalsLive.OMURA : 0; }
    private void console() {
        if (now != null && now.play) { if (solo.mode() == SoloPads.SWITCH) { View o = orders(); if (o.getParent() != null) ((android.view.ViewGroup) o.getParent()).removeView(o); LayoutParams p = below(0); p.bottomMargin = dp(2); body.addView(o, p); } board = new OrbitalsBoard(getContext(), new OrbitalsBoard.Taps() { @Override public void swap(int who) { int y = you(); if (y != 0 && y != who) solo.change(); } @Override public void comms() { open(SAID); } }); body.addView(board, new LayoutParams(LayoutParams.MATCH_PARENT, 0, 1)); board.show(now, kept, you(), here); return; }
        LinearLayout l = scroll(); l.setGravity(Gravity.CENTER_HORIZONTAL); if (OrbitalsLook.own()) l.addView(pic((g, w, h) -> OrbitalsLook.piece(g, "T_UI_OrbitalsLogo", 60, 220, 1000, 740, (w - h * 1.808f) / 2, 0, (w + h * 1.808f) / 2, h, 0, 255)), new LayoutParams(LayoutParams.MATCH_PARENT, dp(118))); TextView a = text("Ready when you are", 30, CREAM, OrbitalsLook.loud()); a.setGravity(Gravity.CENTER); l.addView(a, below(OrbitalsLook.own() ? 6 : 70)); TextView b = text("Pick up where you left off, and this becomes your ship\u2019s console: what to do, where the other one is, and what was said.", 17, SOFT, OrbitalsLook.plain()); b.setGravity(Gravity.CENTER); l.addView(b, below(8));
        l.addView(text("The game waits for two controllers.", 17, SUN, OrbitalsLook.face()), below(30)); LinearLayout r = row(); boolean one = solo.mode() != SoloPads.OFF; r.addView(button(one ? "Add player 2" : "Just me", SUN, v -> { if (solo.mode() == SoloPads.OFF) alone(prefs.getInt(key("how"), SoloPads.SWITCH)); else pad.join(); show(); }), new LayoutParams(0, dp(54), 1)); LayoutParams q = new LayoutParams(0, dp(54), 1); q.leftMargin = dp(8); r.addView(button("I\u2019m player 2", CARD, v -> { alone(SoloPads.OFF); pad.plug(true); open(PAD); }), q); l.addView(r, below(8));
        l.addView(text(one ? "Press L + R yourself on the controller screen, then add the other one here." : "Just me plays both with one controller, and R swaps between them.", 15, SOFT, OrbitalsLook.plain()), below(8));
    }
    /** What was said, the newest first */
    private void said() {
        LinearLayout l = scroll(); if (kept.said.isEmpty()) { l.addView(text("Comms are quiet", 27, CREAM, OrbitalsLook.loud())); l.addView(text("Lines you miss while playing are kept here until you close the game.", 16, SOFT, OrbitalsLook.plain()), below(2)); return; }
        for (OrbitalsLive.Kept.Said s : kept.said) {
            LinearLayout r = row(), c = column(); r.setPadding(dp(12), dp(10), dp(14), dp(8)); r.setBackground(card(CARD, s.color(), 12)); if (s.head() != null && OrbitalsLook.own()) r.addView(pic((g, w, h) -> OrbitalsLook.head(g, s.head(), 0, 0, 0, w, false)), new LayoutParams(dp(56), dp(56)));
            c.addView(text(s.name(), 15, s.color(), OrbitalsLook.face())); c.addView(text(s.line, 18, CREAM, OrbitalsLook.plain())); LayoutParams q = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1); q.leftMargin = dp(10); r.addView(c, q); l.addView(r, below(6));
        }
    }
    /** The cutscenes the game opened (Native.gameArea: "<n> movie <film>") */
    void follow(String raw) {
        if (raw == null || raw.isEmpty() || raw.equals(heard)) return; heard = raw; int was = scene;
        for (String l : raw.split("\n")) { String[] w = l.split(" ", 3); if (w.length == 3 && w[1].equals("movie")) { int n = OrbitalsStory.scene(w[2]); if (n > 0) scene = n; } }
        if (scene != was) { prefs.edit().putInt(key("scene"), scene).apply(); if (tab == STORY) show(); }
    }

    // ---------- Screens ----------
    private void show() {
        for (int i = 0; i < tabs.length; i++) { boolean on = i == tab; tabs[i].setBackground(tap(new OrbitalsLook.Box(on ? SUN : CARD, on ? 0 : EDGE, dp(1) * .5f))); tabs[i].setTextColor(on ? NIGHT : CREAM); tabs[i].setSelected(on); }
        if (catching != 0 && tab != OPTIONS) { catching = 0; solo.onNext(null); } body.removeAllViews(); padSays = null; board = null; if (tab == NOW) console(); else if (tab == PAD) controller(); else if (tab == SAID) said(); else if (tab == STORY) story(); else if (tab == GAMES) games(); else options();
    }
    /** How it is played: two people, or one with a controller for both (SoloPads) */
    private void controller() {
        boolean one = solo.mode() != SoloPads.OFF; LinearLayout top = row();
        top.addView(pick("Two players", !one, v -> alone(SoloPads.OFF)), new LayoutParams(0, dp(42), 1)); LayoutParams p = new LayoutParams(0, dp(42), 1); p.leftMargin = dp(6); top.addView(pick("Just me", one, v -> alone(prefs.getInt(key("how"), SoloPads.SWITCH))), p); body.addView(top, below(2));
        if (one) { by1(); return; }
        LinearLayout r = row(); padSays = text("", 15, SOFT, OrbitalsLook.plain()); padSays.setMaxLines(2); r.addView(padSays, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1));
        if (pad.plugged()) { r.addView(button("Press L + R", SUN, v -> pad.join())); r.addView(button("Leave", CARD, v -> { pad.plug(false); show(); }), left(6)); } else r.addView(button("Use this screen", SUN, v -> { pad.plug(true); show(); }));
        LayoutParams q = below(5); q.height = dp(46); body.addView(r, q); body.addView(pad, new LayoutParams(LayoutParams.MATCH_PARENT, 0, 1)); says();
    }
    private void alone(int m) {
        prefs.edit().putInt(key("solo"), m).putInt(key("how"), m == SoloPads.OFF ? prefs.getInt(key("how"), SoloPads.SWITCH) : m).apply(); solo.mode(m); if (inSeats != 0) seats(); pad.plug(m != SoloPads.OFF); if (tab == PAD || tab == NOW) show();
    }
    private void turned() { say(); if (tab == NOW && board != null && now != null) board.show(now, kept, you(), here); if (tab == PAD && solo.mode() != SoloPads.OFF) show(); if (pad.ticks) performHapticFeedback(android.view.HapticFeedbackConstants.KEYBOARD_TAP); }
    private void by1() {
        LinearLayout l = scroll(), w = row(); int m = solo.mode(); boolean two = solo.second(), both = solo.both();
        w.addView(who(1, both || m == SoloPads.THUMBS || !two), new LayoutParams(0, dp(112), 1)); LayoutParams p = new LayoutParams(0, dp(112), 1); p.leftMargin = dp(8); w.addView(who(2, both || m == SoloPads.THUMBS || two), p); l.addView(w);
        if (m == SoloPads.SWITCH) { TextView b = button("Switch to " + (is(two ? 1 : 2) == 0 ? "player " + (two ? 1 : 2) : is(two ? 1 : 2) == OrbitalsLive.MAKI ? "Maki" : "Omura"), SUN, v -> solo.change()); b.setTextSize(20); LayoutParams q = below(8); q.height = dp(60); l.addView(b, q); View o = orders(); if (o.getParent() != null) ((android.view.ViewGroup) o.getParent()).removeView(o); o.setPadding(dp(2), 0, 0, 0); l.addView(o, below(8)); }
        String[] name = {"Take turns", "Both together", "One for each thumb"}, says = {"You play one of them, and " + trigger() + " swaps. What you\u2019re holding when you swap stays held. Hold L3 and R3 in to move both, or tell the other one what to do: " + cut(SoloPads.TAG) + " tells them what to do where you point, " + cut(SoloPads.UP) + " is follow and " + cut(SoloPads.DOWN) + " is stay. In the ship you fly and the other one shoots.", "Both get everything you press, for walking along or pressing two things at once.", "Left stick and arrows for one, right stick and A, B, X, Y for the other. No camera while it\u2019s on."};
        for (int i = 0; i < 3; i++) { final int k = i + 1; LinearLayout r = row(); r.setPadding(dp(14), dp(8), dp(14), dp(8)); r.setBackground(tap(card(m == k ? ON : CARD, m == k ? SUN : EDGE, 12))); LinearLayout c = column(); c.addView(text(name[i], 18, CREAM, OrbitalsLook.face())); c.addView(text(says[i], 14.5f, SOFT, OrbitalsLook.plain())); r.addView(c, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1)); r.setSelected(m == k); r.setOnClickListener(v -> alone(k)); l.addView(r, below(i == 0 ? 10 : 6)); }
        LinearLayout j = row(); j.addView(text("On the game\u2019s controller screen, press L + R yourself, then add the other one.", 14.5f, SOFT, OrbitalsLook.plain()), new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1)); j.addView(button("Add player 2", CARD, v -> pad.join()), left(8)); l.addView(j, below(10));
    }
    private String chord() { int i = Math.max(0, Math.min(4, prefs.getInt(key("swap"), 0))); return i == 4 ? "the swap button" : SWITCH_NAME[i]; }
    private String trigger() { int i = Math.max(0, Math.min(4, prefs.getInt(key("swap"), 0))); return i == 4 ? "the button above" : i == 3 ? "a tap of \u2212" : (i == 0 ? "a tap of " : "a click of ") + SWITCH_NAME[i]; }
    /** Who player n is: either of the two, as they chose on the game's own screen (what the running game says, kept for the next start); 0 before it said so once */
    private int is(int n) { int p = prefs.getInt(key("makiPad"), 0); return p < 1 || p > 2 ? 0 : p == n ? OrbitalsLive.MAKI : OrbitalsLive.OMURA; }
    private View who(int n, boolean on) {
        int id = is(n); boolean maki = id == OrbitalsLive.MAKI; int color = id == 0 ? SUN : maki ? MAKI : OMURA; String name = id == 0 ? "Player " + n : maki ? "Maki" : "Omura";
        LinearLayout c = column(); c.setGravity(Gravity.CENTER); c.setBackground(tap(card(on ? ON : CARD, on ? color : EDGE, 14))); TextView a = text(id == 0 ? name : "P" + n + "  " + name, 17, on ? CREAM : SOFT, OrbitalsLook.face()); a.setGravity(Gravity.CENTER); c.addView(a);
        if (OrbitalsLook.own()) { c.setPadding(dp(88), dp(6), dp(6), 0); c.setForeground(new OrbitalsLook.Pic((g, w, h) -> { if (id == 0) OrbitalsLook.sign(g, "SDFIcon_GenericController", dp(48), h / 2, dp(34), on ? CREAM : SOFT, SUN); else OrbitalsLook.head(g, maki ? "Maki" : "Omura", on ? 0 : 3, dp(10), dp(14), h - dp(24), false); })); }
        TextView t = text(on ? "You" : "Waiting", 30, on ? color : SOFT, OrbitalsLook.loud()); t.setIncludeFontPadding(false); t.setGravity(Gravity.CENTER); c.addView(t); String k = on ? "" : solo.kept(); if (!k.isEmpty()) { TextView h = text("Holding " + k, 15, CYAN, OrbitalsLook.plain()); h.setGravity(Gravity.CENTER); c.addView(h); }
        if (solo.mode() == SoloPads.SWITCH && !on) c.setOnClickListener(v -> solo.change()); return c;
    }
    private TextView pick(String s, boolean on, OnClickListener f) { TextView b = button(s, on ? CYAN : CARD, f); b.setSelected(on); return b; }
    private void says() {
        int n = pad.player(); String s = !pad.plugged() ? "No second controller? This screen can be one." : n == 0 ? "Press L + R when the game asks for controllers." : n == 1 ? "This is player 1. Press a button on your other controller first, then join again." : "You\u2019re " + (is(n) == 0 ? "player " + n : is(n) == OrbitalsLive.MAKI ? "Maki" : "Omura") + ". Slide a thumb anywhere on the left to walk, on the right to look.";
        if (!s.contentEquals(padSays.getText())) padSays.setText(s);
    }
    private void story() {
        int at = OrbitalsStory.at(here); LinearLayout l = scroll(); List<OrbitalsStory.Place> all = OrbitalsStory.PLACES;
        l.addView(text(all.get(at).name, 27, CREAM, OrbitalsLook.loud())); l.addView(text("Stop " + (at + 1) + " of " + all.size() + (scene > 0 ? "  \u2022  Cutscene " + scene + " of " + OrbitalsStory.SCENES : "") + "\nIt moves along with the game. Tap a place to set it yourself.", 15, SOFT, OrbitalsLook.plain()), below(2));
        for (int i = 0; i < all.size(); i++) {
            OrbitalsStory.Place p = all.get(i); boolean now = i == at, seen = i <= at, shown = seen || ahead || i == at + 1; LinearLayout r = row(); r.setPadding(dp(12), dp(8), dp(12), dp(8)); r.setMinimumHeight(dp(54)); r.setBackground(tap(card(now ? ON : CARD, now ? SUN : EDGE, 12)));
            TextView n = text(seen && !now ? "\u2713" : String.valueOf(i + 1), 18, now ? SUN : seen ? CYAN : SOFT, OrbitalsLook.plain()); n.setGravity(Gravity.CENTER); r.addView(n, new LayoutParams(dp(30), LayoutParams.WRAP_CONTENT));
            LinearLayout c = column(); c.addView(text(shown ? p.name : "Still ahead", 18, shown ? CREAM : SOFT, OrbitalsLook.plain())); if (seen || ahead) c.addView(text(p.about, 14.5f, SOFT, OrbitalsLook.plain())); LayoutParams q = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1); q.leftMargin = dp(10); r.addView(c, q);
            if (seen && OrbitalsLook.own()) r.setForeground(new OrbitalsLook.Pic((g, w, h) -> OrbitalsLook.arrival(g, p.id, w - dp(14), dp(12), dp(24), 170))); if (shown) r.setOnClickListener(v -> { here = p.id; prefs.edit().putString(key("here"), here).apply(); show(); }); l.addView(r, below(i == 0 ? 10 : 6));
        }
    }
    private void games() {
        LinearLayout l = scroll(), top = row(); top.addView(score("Maki", tally.all(true), MAKI), new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1)); TextView m = text(tally.says(), 16, CREAM, OrbitalsLook.face()); m.setGravity(Gravity.CENTER); top.addView(m, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1.3f)); top.addView(score("Omura", tally.all(false), OMURA), new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1)); l.addView(top);
        for (int i = 0; i < OrbitalsStory.GAME.length; i++) {
            final int g = i; LinearLayout r = row(); r.setPadding(dp(6), dp(5), dp(6), dp(5)); r.setBackground(card(CARD, EDGE, 12)); r.addView(win(true, g), new LayoutParams(dp(70), dp(44))); LinearLayout f = row(); f.setGravity(Gravity.CENTER); f.setMinimumHeight(dp(56)); if (OrbitalsLook.own()) { f.setBackground(new OrbitalsLook.Pic((q, w, h) -> { Bitmap b = OrbitalsLook.gamePic(g); if (b == null) return; float k = w / b.getWidth(); q.save(); q.clipRect(0, 0, w, h); q.translate(0, (h - b.getHeight() * k) * .55f); q.scale(k, k); q.drawBitmap(b, 0, 0, null); q.drawColor(0x900B0E26); q.restore(); })); f.addView(pic((q, w, h) -> OrbitalsLook.sign(q, OrbitalsLook.gameSign(g), w / 2, h / 2, w / 2, CREAM, SUN)), new LayoutParams(dp(42), dp(42))); } TextView n = text(OrbitalsStory.GAME[i], 17, CREAM, OrbitalsLook.face()); f.addView(n, left(6)); LayoutParams fp = new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1); fp.leftMargin = fp.rightMargin = dp(6); r.addView(f, fp); r.addView(win(false, g), new LayoutParams(dp(70), dp(44))); l.addView(r, below(6));
        }
        if (!tally.wins.isEmpty()) { TextView u = button("Undo the last one", CARD, v -> { tally.undo(); keep(); }); LayoutParams p = below(8); p.width = LayoutParams.WRAP_CONTENT; p.gravity = Gravity.CENTER_HORIZONTAL; l.addView(u, p); }
    }
    private TextView win(boolean maki, int g) { TextView b = button(String.valueOf(tally.of(maki, g)), maki ? MAKI : OMURA, v -> { tally.win(maki, g); keep(); }); b.setTextSize(20); b.setContentDescription((maki ? "Maki" : "Omura") + " won " + OrbitalsStory.GAME[g]); return b; }
    private View score(String who, int n, int color) { LinearLayout c = column(); if (OrbitalsLook.own()) { boolean maki = color == MAKI; int d = tally.all(maki) - tally.all(!maki); c.addView(pic((g, w, h) -> OrbitalsLook.head(g, who, d > 0 ? 4 : 0, (w - h) / 2, 0, h, false)), new LayoutParams(LayoutParams.MATCH_PARENT, dp(64))); } TextView w = text(who, 16, SOFT, OrbitalsLook.plain()); w.setGravity(Gravity.CENTER); c.addView(w); TextView t = text(String.valueOf(n), 38, color, OrbitalsLook.digits()); t.setIncludeFontPadding(false); t.setGravity(Gravity.CENTER); c.addView(t); return c; }
    private void keep() { prefs.edit().putString(key("wins"), tally.kept()).apply(); show(); }
    private void options() {
        LinearLayout l = scroll(); l.addView(toggle("Show what\u2019s ahead", "Names of places you haven\u2019t reached yet.", ahead, v -> { ahead = !ahead; prefs.edit().putBoolean(key("ahead"), ahead).apply(); show(); }));
        l.addView(text("Playing on your own", 16, SUN, OrbitalsLook.face()), below(12)); l.addView(text("The button that swaps players. A quick press swaps, a longer one still goes to the game.", 14.5f, SOFT, OrbitalsLook.plain()), below(1)); LinearLayout b = row();
        for (int i = 0; i < SWITCHES.length; i++) { final int k = i; LayoutParams p = new LayoutParams(0, dp(44), i == 4 ? 1.9f : 1); if (i > 0) p.leftMargin = dp(5); TextView t = pick(SWITCH_NAME[i], prefs.getInt(key("swap"), 0) == i, v -> { prefs.edit().putInt(key("swap"), k).apply(); solo.button(SWITCHES[k]); show(); }); t.setPadding(dp(4), 0, dp(4), 0); b.addView(t, p); } l.addView(b, below(6));
        l.addView(text("Aim help", 16, SUN, OrbitalsLook.face()), below(12)); l.addView(text("How easily both of you snap onto a target, and how well it holds.", 14.5f, SOFT, OrbitalsLook.plain()), below(1)); LinearLayout h = row(); String[] much = {"The game\u2019s", "Strong", "Strongest"};
        for (int i = 0; i < 3; i++) { final int k = i; LayoutParams p = new LayoutParams(0, dp(44), 1); if (i > 0) p.leftMargin = dp(5); h.addView(pick(much[i], help() == i, v -> { prefs.edit().putInt(key("aimhelp"), k).apply(); Native.note("[nxlaunch] companion: aim help " + k); show(); }), p); } l.addView(h, below(6)); l.addView(text("Commands: hold " + chord() + " and point. The word on the screen says what the other one would do there: use their tool on it, use it, or go there. Press " + cut(SoloPads.TAG) + " to tell them, and " + cut(SoloPads.UP) + " to have them follow you again.", 14.5f, SOFT, OrbitalsLook.plain()), below(8));
        shortcuts(l);
        boolean keep = prefs.getBoolean(key("keep"), true); l.addView(toggle("Keep holding after a swap", "Whoever you leave keeps the buttons you were pressing.", keep, v -> { prefs.edit().putBoolean(key("keep"), !keep).apply(); solo.keep(!keep); show(); }), below(6));
        l.addView(toggle("Buzz on a press", "A small tick for each button on this screen.", pad.ticks, v -> { pad.ticks = !pad.ticks; prefs.edit().putBoolean(key("ticks"), pad.ticks).apply(); show(); }), below(6));
        l.addView(text("Orbitals is made for two, so it waits on its controller screen until a second one joins. A second paired controller works as ever.", 15, SOFT, OrbitalsLook.plain()), below(12));
    }
    private int catching;   // the order whose new button is waited for
    /** The button an order is on, as the player reads it */
    private String cut(int o) { int c = solo.on(o), b = c & ~SoloPads.ALONE; String n = b == SoloPads.L3 ? "L3" : b == SoloPads.R3 ? "R3" : SoloPads.name(b); return (c & SoloPads.ALONE) != 0 ? n : chord() + " + " + n; }
    /** What the other one is told, each with a button of the player's choice */
    private void shortcuts(LinearLayout l) {
        if (solo.mode() != SoloPads.SWITCH) return; l.addView(text("Shortcuts", 16, SUN, OrbitalsLook.face()), below(12)); l.addView(text("Tap one, then press the button you want with " + chord() + ". L, R, L3, R3 and \u2212 can also work alone: press just that one. It then stops doing what it does in the game.", 14.5f, SOFT, OrbitalsLook.plain()), below(1));
        String[] name = {"Do that (where you point)", "Follow me", "Stay", "Come here", "Use this"}; for (int i = 0; i < SoloPads.ORDERS.length; i++) {
            final int o = SoloPads.ORDERS[i]; boolean now = catching == o; LinearLayout r = row(); r.setPadding(dp(14), dp(9), dp(14), dp(9)); r.setBackground(tap(card(now ? ON : CARD, now ? SUN : EDGE, 12))); r.addView(text(name[i], 18, CREAM, OrbitalsLook.face()), new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1)); r.addView(text(now ? "Press a button\u2026" : cut(o), 18, now ? SUN : CYAN, OrbitalsLook.plain()));
            r.setOnClickListener(v -> { if (catching == o) { catching = 0; solo.onNext(null); } else { catching = o; solo.onNext(c -> post(() -> { if (catching != o) return; catching = 0; solo.cut(o, c); prefs.edit().putString(key("cuts"), solo.cuts()).apply(); Native.note("[nxlaunch] companion: shortcuts " + solo.cuts()); show(); })); } show(); }); l.addView(r, below(5));
        }
        TextView u = button("Back to the first ones", CARD, v -> { catching = 0; solo.onNext(null); solo.cuts(""); prefs.edit().remove(key("cuts")).apply(); show(); }); LayoutParams p = below(6); p.width = LayoutParams.WRAP_CONTENT; l.addView(u, p);
    }
    private View toggle(String s, String about, boolean on, OnClickListener f) {
        LinearLayout r = row(); r.setPadding(dp(14), dp(10), dp(14), dp(10)); r.setBackground(tap(card(CARD, on ? CYAN : EDGE, 12))); LinearLayout c = column(); c.addView(text(s, 18, CREAM, OrbitalsLook.face())); c.addView(text(about, 14.5f, SOFT, OrbitalsLook.plain())); r.addView(c, new LayoutParams(0, LayoutParams.WRAP_CONTENT, 1));
        r.addView(text(on ? "On" : "Off", 18, on ? CYAN : SOFT, OrbitalsLook.plain())); r.setOnClickListener(f); return r;
    }

    // ---------- Pieces ----------
    private View pic(OrbitalsLook.Draws d) { View v = new View(getContext()); v.setBackground(new OrbitalsLook.Pic(d)); return v; }
    private int dp(float v) { return Math.round(v * getResources().getDisplayMetrics().density); }
    private LinearLayout row() { LinearLayout l = new LinearLayout(getContext()); l.setGravity(Gravity.CENTER_VERTICAL); return l; }
    private LinearLayout column() { LinearLayout l = new LinearLayout(getContext()); l.setOrientation(VERTICAL); return l; }
    private LinearLayout scroll() { ScrollView s = new ScrollView(getContext()); s.setVerticalScrollBarEnabled(false); LinearLayout l = column(); l.setPadding(dp(4), dp(6), dp(4), dp(14)); s.addView(l); body.addView(s, new LayoutParams(LayoutParams.MATCH_PARENT, 0, 1)); return l; }
    private LayoutParams below(float d) { LayoutParams p = new LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT); p.topMargin = dp(d); return p; }
    private LayoutParams left(float d) { LayoutParams p = new LayoutParams(LayoutParams.WRAP_CONTENT, LayoutParams.WRAP_CONTENT); p.leftMargin = dp(d); return p; }
    private TextView text(String s, float size, int color, Typeface t) { TextView v = new TextView(getContext()); v.setText(s); v.setTextSize(size * OrbitalsLook.size(t)); v.setTextColor(color); v.setTypeface(t); if (t == OrbitalsLook.face() && OrbitalsLook.own()) v.setLineSpacing(0, 1.18f); return v; }
    private TextView button(String s, int color, OnClickListener f) { TextView b = text(s, 16, color == CARD ? CREAM : NIGHT, OrbitalsLook.face()); b.setGravity(Gravity.CENTER); b.setPadding(dp(14), 0, dp(14), 0); b.setMinHeight(dp(42)); b.setBackground(tap(card(color, color == CARD ? EDGE : color, 12))); b.setOnClickListener(f); return b; }
    private Drawable card(int fill, int edge, float r) { return new OrbitalsLook.Box(fill, edge == fill ? 0 : edge, dp(1) * .8f); }
    private Drawable tap(Drawable d) { return new RippleDrawable(android.content.res.ColorStateList.valueOf(0x40FFFFFF), d, null); }
}
