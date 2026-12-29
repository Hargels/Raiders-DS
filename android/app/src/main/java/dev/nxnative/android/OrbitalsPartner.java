// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import java.util.ArrayDeque;

/**
 * The one the player does not move, playing along (Orbitals): where to push their sticks and which buttons to hold, from where both are and what can be used (orb_companion.c). They go the way the player
 * went, not straight at them, so they come round a wall, and where the player left the ground they do what the player did: the same run-up, the same buttons at the same moments, the same way through the air; when the player takes hold of a thing for two they go to its other place and hold on there too; and they can be
 * sent to use a thing. Nothing of the game is written: what comes out of here is a controller's sticks and buttons (SoloPads.drive).
 * One tick for each reading of the two (some 15 a second). No Android classes: OrbitalsPartnerJvmTest
 */
final class OrbitalsPartner {
    static final int STAY = 0, FOLLOW = 1, COME = 2, USE = 3;
    static final int RESTING = 0, WALKING = 1, THERE = 2, LOST = 3, HELD = 4, HELPING = 5, HOLDING = 6, POWERING = 7, WORKING = 8, LEADING = 9;   // what they are doing (state)
    static final int JUMP = 0, TAKE = 1, CANCEL = 2, SPRINT = 3, BUTTONS = 4;
    /** One of the two as the game has them: centimetres, degrees; mode is Unreal's (1 and 2 walking, 3 in the air, 4 and up swim, float or are the game's own) */
    static final class Body { boolean cam; double cx, cy, cz, cross;   // cross: how many degrees below the middle of the picture the crosshair is
        /** The game draws it at 0.539 of the height, in the middle from side to side; wide: the camera's width of view in degrees */
        void sees(double wide) { cross = Math.toDegrees(Math.atan(.039 * 2 * 9 / 16 * Math.tan(Math.toRadians(wide) / 2))); }
       // where the camera is, when that is known
       
        boolean here, held, unknown; double x, y, z, vx, vy, vz, look, pitch; int mode, pad, place = -1, left = -1;   // place: where in the ways they are (-1: not on foot); left: where they left the ground
       
        boolean ground() { return mode == 1 || mode == 2; }
        boolean feet() { return here && !held && (ground() || mode == 3); }
        boolean floats() { return here && !held && mode > 3; }
    }
    /** What the player is at, the other place of it, and the place the partner is to go to: pin() when that is not 0, else the other place */
    static final class Spots { double at, other; boolean using, here, reach, mine, fetch; int state; double x, y, z; }
    /** What they could be doing (orb_companion.c orb_task): the little robot that runs on the beam cannon and its state (1 flying, 2 about to blow up) and the seconds of power it has left, and at most, the place of an objective of theirs, whether it is theirs alone, the
     *  thing to use there, a tool to take */
    static final class Task { boolean marked, own; double robot, rx, ry, rz, mx, my, mz, thing, tool, left, most; int state; }
    final Task task = new Task();
    /** The tools, theirs and the player's (0 none); what can be aimed at about them; whether the player shoots, and where the player's walking stick is */
    static final int HOOK = 1, BEAM = 2, LIQUID = 3; int tool, yours; final java.util.List<OrbitalsGunner.Target> targets = new java.util.ArrayList<>(); boolean shoots, aimsToo; float sx, sy; final OrbitalsSky sky = new OrbitalsSky();
    /** Whether an objective of theirs is to pick up a tool, and whether the player carries one */
    boolean picks, armed;
    static final class Act { float x, y, lx, ly; final boolean[] hold = new boolean[BUTTONS]; final java.util.Set<Integer> keys = new java.util.TreeSet<>(); }   // keys: the player's own buttons, repeated
    /** One time the player was off the ground: where and how fast they set off, a place to run up from, the buttons {code, down 1 or 0, ms after the start}, the way {ms, x, y, z, look, pitch}, and where they came down.
     *  open while the player is still in the air */
    static final class Move { double x, y, z, dx, dy, speed, rx, ry, rz, ex, ey, ez; long at, off, took; boolean open = true, aims; final java.util.List<long[]> keys = new java.util.ArrayList<>(); final java.util.List<double[]> way = new java.util.ArrayList<>(); }

    private static final double NEAR = 230, CLOSE = 130, FAR = 380, STEP = 70, REACH = 85, UP = 130, SPACE = 350, BOOST = 900;   // stops there (closer when called), sets off past that; a crumb each so far, taken from that near; as much higher or lower is another floor
    private static final int CRUMBS = 400, STUCK = 700, HOP = 260;
    private static final class Crumb { final double x, y, z; final Move move; int from = -1, to = -1; Crumb(double x, double y, double z, Move move) { this.x = x; this.y = y; this.z = z; this.move = move; } }

    private final ArrayDeque<Crumb> trail = new ArrayDeque<>(); private int order = STAY, state = RESTING, hops, tries; private final int[] keys = {SoloPads.A, -1, -1, -1}; private final int[][] votes = new int[2][256];
    private boolean moving, running, wasGround, wasUsing, had, working, done; private double lx, ly, lz, best, goneX, goneY, pin, lookWas, pitchWas; private long bestAt, hopUntil, pushSince, pressAt, idleSince, cancelUntil, closeSince; private Crumb goal; private int yawSays = 3, pitchSays = 3; private float lxWas, lyWas;

    private final ArrayDeque<Crumb> later = new ArrayDeque<>();   // the player's way while the partner is at a thing
    private final ArrayDeque<double[]> steps = new ArrayDeque<>(); private final ArrayDeque<SoloPads.Press> pressed = new ArrayDeque<>();   // the player's last places on the ground {ms, x, y, z, vx, vy} and last buttons
    final OrbitalsWays ways = new OrbitalsWays(); private long lookedAt;
    /** A door the player went through and was somewhere else (the ship's): the thing used, and where that led from and to */
    private static final class Door { double thing, x, y, z, tx, ty, tz; boolean near, air; } private final java.util.List<Door> doors = new java.util.ArrayList<>(); private Door through; private double usedThing; private long usedAt, throughAt, notBefore, lostAt, veerUntil; private int fresh, veers; private double veer; private static final double ELSEWHERE = 20000;
    /** Whether they carry no tool: one is fetched when the player takes theirs */
    boolean empty; private boolean errand; private long errandAt, fetchedAt = -60000, asideUntil, lookAt; private double asideX, asideY; private boolean looking;
    boolean fetching() { return errand; }
    private double mx, my, mz, qx, qy, qz;
    private Move air, play; private Crumb airAt, playOf; private boolean flew, runUp, ranUp; private int falls, copied; private long playAt, playT, lastNow, leadAt; private double pace, px, py, pz;
    int order() { return order; }
    /** How often a crossing of the player's was repeated, and how the last one went (the log) */
    int copied() { return copied; }
    String playing() { Move m = play; if (m == null) return "a crossing"; StringBuilder b = new StringBuilder(); for (long[] k : m.keys) b.append(b.length() == 0 ? "" : " ").append(SoloPads.name((int) k[0])).append(k[1] == 1 ? "+" : "-").append(k[2]); return String.format(java.util.Locale.ROOT, "%s from %.0f %.0f %.0f at speed %.0f to %.0f %.0f %.0f in %d ms%s", b.length() == 0 ? "a drop" : b, m.x, m.y, m.z, m.speed, m.ex, m.ey, m.ez, m.took, falls > 0 ? ", try " + (falls + 1) : ""); }
    boolean busy() { return play != null || moving; }
    boolean replaying() { return play != null; }
    /** Whether they aim at something: then every reading counts */
    boolean aims() { return state == POWERING || state == WORKING || state == LEADING; }
    int state() { return state; }
    /** The button for one of JUMP, TAKE, CANCEL and SPRINT; -1 when it is not known. Jump is B (the lower one) until the game or the player says otherwise */
    int key(int what) { return keys[what]; }
    double pin() { return pin; }
    void order(int o) { order(o, 0); }
    /** what: for USE, the thing to use (Spots.at or other) */
    void untag() { clear(); }
    void order(int o, double what) { clear(); order = o == USE && what == 0 ? STAY : o; mark = false; moving = working = done = false; hops = tries = 0; goal = null; best = 1e9; state = RESTING; through = null; errand = false; notBefore = lostAt = 0; veers = 0; pin = o == USE ? what : 0; pressAt = closeSince = 0; }
    /** The two changed places, or the game is somewhere else: the way there is no longer known */
    void forget() { for (Tag t : tags) t.seen = now0; there = false; tagWay = 0; tagPlace = -1; holding = false; jobs(); trail.clear(); later.clear(); steps.clear(); pressed.clear(); air = play = null; airAt = playOf = null; runUp = ranUp = false; falls = 0; leadAt = 0; had = moving = working = done = running = wasUsing = false; goal = null; best = 1e9; hops = tries = 0; hopUntil = pressAt = cancelUntil = closeSince = 0; state = RESTING; pin = 0; through = null; errand = false; lostAt = 0; veers = 0; if (order == USE) order = STAY; }

    /** The game's own table of buttons, "<context> <action> <key>" a line: walking about counts more than a tool's or a minigame's */
    void buttons(String table) {
        String[] act = {"IA_Jump", "IA_InteractPress", "IA_InteractCancel", "IA_Sprint"}, from = {"IMC_Default_PlatformSwitch", "IMC_Default", "IMC_InteractionPress"};
        for (int i = 0; i < BUTTONS; i++) { int found = -1, rank = 99; for (String l : table.split("\n")) { String[] w = l.trim().split(" "); if (w.length != 3 || !(w[1].equals(act[i]) || i == SPRINT && w[1].equals("IA_SprintPress"))) continue; int k = button(w[2]), r = 9; for (int c = 0; c < from.length; c++) if (w[0].equals(from[c])) r = c; if (k >= 0 && r < rank) { rank = r; found = k; } } if (found >= 0) { keys[i] = found; if (i < 2) votes[i][found]++; } }
    }
    static int button(String k) {
        switch (k) { case "Gamepad_FaceButton_Bottom": return SoloPads.A; case "Gamepad_FaceButton_Right": return SoloPads.B; case "Gamepad_FaceButton_Left": return SoloPads.X; case "Gamepad_FaceButton_Top": return SoloPads.Y; case "Gamepad_LeftShoulder": return SoloPads.L1; case "Gamepad_RightShoulder": return SoloPads.R1; case "Gamepad_LeftTrigger": case "Gamepad_LeftTriggerAxis": return SoloPads.L2; case "Gamepad_RightTrigger": case "Gamepad_RightTriggerAxis": return SoloPads.R2; case "Gamepad_LeftThumbstick": return SoloPads.L3; case "Gamepad_RightThumbstick": return SoloPads.R3; case "Gamepad_DPad_Up": return SoloPads.UP; case "Gamepad_DPad_Down": return SoloPads.DOWN; case "Gamepad_DPad_Left": return SoloPads.LEFT; case "Gamepad_DPad_Right": return SoloPads.RIGHT; default: return -1; }
    }

    /** key and ago: the last button the player pressed, and how many ms ago */
    Act tick(Body lead, Body me, Spots s, long now, int key, long ago, java.util.List<SoloPads.Press> said) {
        Act a = new Act(); if (!lead.here || !me.here) { forget(); ways.clear(); lead.place = me.place = lead.left = me.left = -1; return a; } long dt = Math.max(0, Math.min(60, now - lastNow)); lastNow = now; pressed.addAll(said); while (!pressed.isEmpty() && now - pressed.peek().at > 4000) pressed.poll();
        now0 = now; turned(me); lastLead = lead; tags(lead, me, now); if (!lead.unknown) went(lead, s, now, key, ago); Move crossed = air; if (!lead.unknown) remember(lead, now, key, ago); note(lead, crossed != null && air == null && !crossed.open && !none ? crossed : null); note(me, null); none = false; learnSky(lead, me, now); learnHook(said, now); if (play != null) { if (order == STAY && !flew) stop(); else if (replay(a, me, now, dt)) { lxWas = a.lx; lyWas = a.ly; return a; } } if (state == LOST && order != STAY && !working && !me.floats() && Math.hypot(lead.x - goneX, lead.y - goneY) < 300) { if (lostAt == 0) lostAt = now; if (now - lostAt < 6000) return a; }
        if (paused(lead, me)) { if (bestAt != 0) bestAt += dt; if (pressAt != 0) pressAt += dt; if (closeSince != 0) closeSince += dt; return a; }   // (nothing moves though they have speed: the game is paused)
        if (lead.unknown && !working) { if (order != STAY && !me.held) state = THERE; moving = false; return a; }   // (in a seat, at a place that is not known: they wait)
        if (s.using && !wasUsing) learn(TAKE, key, ago); wasUsing = s.using;
        if (Math.hypot(lead.vx, lead.vy) > 40 || lead.held || s.using) stillSince = now;
        if (holding && post != 0 && !keeps(a, me, now)) { post = 0; dropped = true; }
        if (holding && order != COME) { state = HOLDING; moving = false; if (post != 0) { lxWas = a.lx; lyWas = a.ly; } return a; }
        if (state == HOLDING && !working) state = WALKING;
        if (go != null && go.kind == GO && !working && play == null && goes(a, lead, me, now)) return a;
        boolean apart = apart(lead, me, now); if (!working && play == null && (order == FOLLOW || order == STAY) && (apart || !s.using)) { if (power(a, lead, me, apart, now)) return a; if ((order == FOLLOW || now < cueUntil || !tags.isEmpty()) && duty(a, lead, me, apart, now)) return a; if (order == FOLLOW && apart) { escort(a, lead, me, now); return a; } }
        if (wasApart && !apart && order == FOLLOW && !working && play == null) { moving = false; return a; }   // (for the moment it takes to see that it is so)
        if (state == POWERING || state == WORKING || state == LEADING) { state = WALKING; moving = false; goal = null; best = 1e9; if (me.floats()) ahead(me, lead); else if (me.feet()) join(me); }
        if (now < cancelUntil) { a.hold[CANCEL] = true; return a; }
        if (s.using) idleSince = 0; else if (idleSince == 0) idleSince = now;
        if (order == FOLLOW && !working && s.using && s.other != 0 && s.fetch) { if (empty && !me.held && now - fetchedAt > 20000) { errand = working = true; done = false; pin = s.other; tries = 0; pressAt = closeSince = 0; errandAt = fetchedAt = now; fresh = 3; return a; } }
        else if (order == FOLLOW && !working && s.using && s.other != 0) { working = true; done = false; pin = s.other; tries = 0; pressAt = closeSince = 0; begin(me, s); return a; }   // (the place itself comes with the next reading, pinned)
        if (order == FOLLOW && !working && !me.held && !lead.held && now > mindAt && !away(lead, me)) {   // their own objective: the tool they are to have, the thing they are to use, or the place they are to be at
            double what = picks && empty && armed && task.tool != 0 && now - fetchedAt > 20000 ? task.tool : 0; boolean go = what != 0; int hold = task.own && task.thing != 0 ? 2000 : 5000; double off = Math.hypot(task.mx - me.x, task.my - me.y);
            if (!go && task.marked && now - stillSince > hold && me.feet() && lead.feet() && off > 160 && off < 2500 && Math.abs(task.mz - me.z) < 300 && !(task.mx == doneX && task.my == doneY)) { what = task.own ? task.thing : 0; go = true; mark = what == 0; doneX = task.mx; doneY = task.my; }
            if (go) { errand = working = true; done = false; pin = what; tries = 0; pressAt = closeSince = 0; errandAt = now; if (!mark && what == task.tool) fetchedAt = now; mindAt = now + 8000; minded++; fresh = mark ? 0 : 3; if (mark) begin(me, place(s)); return a; }
        }
        if ((order == FOLLOW || order == COME) && !working && now > notBefore && !me.held && !lead.held && away(lead, me)) { Door d = door(me); if (d != null) { through = d; throughAt = now; working = true; done = false; pin = d.thing; tries = 0; pressAt = closeSince = 0; fresh = 3; return a; } state = LOST; lostAt = now; moving = false; goneX = lead.x; goneY = lead.y; return a; }   // (no known door to them: they wait)
        if (order == COME && apart && !working && now > notBefore) { Door d = lock(lead, me); if (d != null) { through = d; throughAt = now; working = true; done = false; pin = d.thing; tries = 0; pressAt = closeSince = 0; fresh = 3; return a; } }
        if (order == USE && !working && useWait > 0) { useWait--; state = HELPING; return a; }   // (the place itself comes with one of the next readings)
        if (order == USE && !working) { working = true; done = false; tries = 0; pressAt = closeSince = 0; begin(me, s); }
        if (working && through != null) {   // after the player through a door: to it, use it, and on from the other side
            if (fresh > 0) { if (--fresh == 0) begin(me, s); return a; } boolean here = !away(lead, me) && lead.floats() == me.floats(); if (here || !s.here || state == LOST || now - throughAt > 60000) { through = null; working = false; pin = 0; trail.clear(); trail.addAll(later); later.clear(); moving = false; goal = null; if (!here) notBefore = now + 6000; state = here ? WALKING : LOST; lostAt = now; goneX = lead.x; goneY = lead.y; return a; }
            work(a, me, s, now); lxWas = a.lx; lyWas = a.ly; return a;
        }
        if (working && errand && mark) {   // at the place of their objective, ahead of the player
            boolean at = Math.hypot(task.mx - me.x, task.my - me.y) < 130; if (order == FOLLOW && task.marked && task.mx == doneX && task.my == doneY && state != LOST && !at && me.feet() && !s.using && now - errandAt < 15000) { state = HELPING; walk(a, me, doneX, doneY, task.mz, 1, now); if (state == WALKING) state = HELPING; lxWas = a.lx; lyWas = a.ly; return a; }
            if (at && order == FOLLOW && !s.using && now - stillSince > 300 && now - errandAt < 60000) { state = THERE; return a; }   // (waits there until the player moves)
            mark = errand = working = false; trail.clear(); trail.addAll(later); later.clear(); moving = false; goal = null; state = WALKING; return a;
        }
        if (working && errand) {   // the other tool, or a thing of their own objective, while the player goes on
            if (fresh > 0) { if (--fresh == 0) begin(me, s); return a; } if (order == FOLLOW && !(done && !s.mine) && s.here && state != LOST && now - errandAt < 20000) { work(a, me, s, now); if (!done) { lxWas = a.lx; lyWas = a.ly; return a; } if (now - errandAt < 20000 && s.mine) return a; }
            errand = working = false; pin = 0; trail.clear(); trail.addAll(later); later.clear(); moving = false; goal = null; state = WALKING; if (s.mine && keys[CANCEL] >= 0) cancelUntil = now + 150; return a;
        }
        if (working) {
            boolean over = order == USE ? done && !s.mine || !s.here : order != FOLLOW || !s.here || idleSince != 0 && now - idleSince > 600;
            if (!over) { work(a, me, s, now); lxWas = a.lx; lyWas = a.ly; return a; }
            working = false; pin = 0; trail.clear(); trail.addAll(later); later.clear(); moving = false; goal = null; if (s.mine && keys[CANCEL] >= 0) cancelUntil = now + 150; if (order == USE) { order = go != null && go.kind == USES ? after : STAY; go = null; } state = RESTING; return a;
        }
        if (order == STAY) { state = RESTING; return a; }
        double d = Math.hypot(lead.x - me.x, lead.y - me.y), up = Math.abs(lead.z - me.z);
        if (state == LOST) { if (lostAt == 0) lostAt = now; if (Math.hypot(lead.x - goneX, lead.y - goneY) < 300 && now - lostAt < 6000) return a; lostAt = 0; veers = 0; state = WALKING; moving = true; hops = falls = 0; goal = null; best = 1e9; ways.open(); if (!plan(me, lead)) join(me); }   // (tried again once the player went on)
        if (me.floats()) { double far = Math.hypot(d, up); if (far < SPACE) { state = THERE; moving = false; if (order == COME) { order = STAY; state = RESTING; } return a; } if (!moving && far < SPACE + 200) { state = THERE; return a; } if (!moving) { moving = true; best = 1e9; } if (trail.size() < 2 && far > 1500 && now - skyAt > 2500) { skyAt = now; java.util.List<double[]> w = sky.way(me.x, me.y, me.z, lead.x, lead.y, lead.z); if (w != null && w.size() > 1) { trail.clear(); for (double[] q : w) trail.add(new Crumb(q[0], q[1], q[2], null)); } } state = WALKING; fly(a, me, lead.x, lead.y, lead.z, now); if (state == LOST) { goneX = lead.x; goneY = lead.y; } lxWas = a.lx; lyWas = a.ly; return a; }
        if (!me.feet()) { state = HELD; moving = false; best = 1e9; return a; }
        boolean ahead = ahead(), there = d < (order == COME ? CLOSE : NEAR) && up < UP && !ahead;
        if (there) { trail.clear(); if (airAt != null) trail.add(airAt); moving = running = false; hops = 0; goal = null; state = THERE; pushSince = 0; if (order == COME) { order = STAY; state = RESTING; } idle(a, lead, me, d, now); return a; }
        if (!moving) { if (order == FOLLOW && d < FAR && up < UP && !ahead || air != null && d < FAR) { state = THERE; idle(a, lead, me, d, now); return a; } if (lead.place < 0 && Math.abs(lead.z - me.z) > UP + 60 && air == null) { if (waitAt == 0 || now - waitAt > 4000) waitAt = now; if (now - waitAt < 2000) return a; } waitAt = 0; moving = true; hops = 0; best = 1e9; goal = null; if (!plan(me, lead)) join(me); lookedAt = now; }   // (just out of a seat it is not known yet where the player stands)
        if (now - lookedAt > 1500 && air == null) { lookedAt = now; shorter(me, lead); }
        state = WALKING; running = d > (running ? 450 : 900) || hurry(); walk(a, me, lead.x, lead.y, lead.z, d < FAR ? .65 : 1, now); a.hold[SPRINT] = running && state == WALKING; if (state == LOST) { goneX = lead.x; goneY = lead.y; } lxWas = a.lx; lyWas = a.ly; return a;
    }
    private boolean mark; private long stillSince, mindAt, litAt, tendAt; private double doneX, doneY; int minded;
    private Spots place(Spots s) { Spots p = new Spots(); p.here = true; p.x = task.mx; p.y = task.my; p.z = task.mz; return p; }
    // ---------- A job of their own ----------
    private int skyMe = -1, skyLead = -1; private boolean charging, wasApart; private double leftWas; private long firedAt, fireSince, apartAt, spotAt, skyAt, cueUntil, giveUp, onAt, hookAt; private double[] spot; private final ArrayDeque<double[]> path = new ArrayDeque<>(); private final java.util.List<double[]> shut = new java.util.ArrayList<>();
    private static final class Try { int n; long banned; } private final java.util.Map<Double, Try> tried = new java.util.HashMap<>(); private double at; private int goal2 = -1; private long goalAt;
    private void jobs() { charging = false; fireSince = spotAt = onAt = hookAt = 0; at = 0; spot = null; path.clear(); shut.clear(); goal2 = -1; skyMe = skyLead = -1; giveUp = 0; }
    /** The player says: that one, now (what the player looks at) */
    void cue(long now) { cueUntil = now + 5000; tried.clear(); at = 0; mark(now); }
    // ---------- Tags: the player looks at a thing and says so; it stays marked until it is gone, tagged again or left far behind, and whoever the player does not move does their half of it ----------
    static final int TAGS = 1, TAG_ON = 1, TAG_GOING = 2, TAG_TOOL = 3, TAG_WAITS = 4; private static final double SAME = 300;
    static final class Tag { double id, own, x, y, z; long seen; int need; boolean left; }   // left: made of what the player was at when they changed over; it goes when the player goes on
     final java.util.List<Tag> tags = new java.util.ArrayList<>(); private long markUntil, tagWay; private int tagPlace = -1, tagSays; int tagged, tagsDone, tagsMissed; double snap = 12;   // snap: within how many degrees the game's own aiming takes hold
    void mark(long now) { markUntil = now + 1500; }
    // ---------- One command at a time, for what the crosshair is on: shoot it, use it, or go there ----------
    static final int NOTHING = 0, SHOOT = 1, USES = 2, GO = 3; final java.util.List<OrbitalsGunner.Target> things = new java.util.ArrayList<>();   // things: what can be used near by
    static final class Point { int kind, need; double x, y, z; OrbitalsGunner.Target k; } Point go; boolean there; private int after = STAY, useWait; private long goAt; String told = "";
    /** What a command would be for what the player points at now */
    Point point(Body lead, Body me) {
        Point p = new Point(); OrbitalsGunner.Target t = nearest(lead, targets, true), u = nearest(lead, things, false); double a = t == null ? 1e9 : offNearest, b = u == null ? 1e9 : off(lead, u.x, u.y, u.z) + 1; if (t != null) a = off(lead, t.x, t.y, t.z);
        if (t != null && a <= b) {
            p.k = t; if (t.tool != 0 && t.tool != tool) { OrbitalsGunner.Target half = null; for (OrbitalsGunner.Target k : targets) if (k.tool == tool && tool != 0 && same(k, tag(t, 0))) half = k; if (half != null) p.k = half; else p.need = t.tool; } p.kind = SHOOT; p.x = p.k.x; p.y = p.k.y; p.z = p.k.z; return p;
        }
        if (u != null) { p.kind = USES; p.k = u; p.x = u.x; p.y = u.y; p.z = u.z; return p; }
        if (me.feet()) {   // on foot: of the places that are known the one the crosshair is on
            double least = 6; int by = -1; for (int i = 0; i < ways.all.size(); i++) { OrbitalsWays.Place w = ways.all.get(i); if (Math.abs(w.x - me.x) > 5000 || Math.abs(w.y - me.y) > 5000 || Math.abs(w.z - me.z) > 1500) continue; double o = off(lead, w.x, w.y, w.z - 80); if (o < least) { least = o; by = i; } }
            if (by >= 0) { OrbitalsWays.Place w = ways.all.get(by); p.kind = GO; p.x = w.x; p.y = w.y; p.z = w.z; } return p;
        }
        if (!me.floats()) return p;   // in space: that way, as far as what is seen there, or 25 m
        double deep = 2500, w = Math.toRadians(lead.look), q = Math.toRadians(turn(lead.pitch) - (lead.cam ? lead.cross : 0)), ox = lead.cam ? lead.cx : lead.x, oy = lead.cam ? lead.cy : lead.y, oz = lead.cam ? lead.cz : lead.z + 60, close = 14;
        for (java.util.List<OrbitalsGunner.Target> l : java.util.List.of(targets, things)) for (OrbitalsGunner.Target k : l) { double o = off(lead, k.x, k.y, k.z), d = OrbitalsSky.far(k.x - ox, k.y - oy, k.z - oz); if (o < close && d > 700 && d < 9000) { close = o; deep = Math.max(500, d - 350); } }
        p.kind = GO; p.x = ox + deep * Math.cos(q) * Math.cos(w); p.y = oy + deep * Math.cos(q) * Math.sin(w); p.z = oz + deep * Math.sin(q); return p;
    }
    private double offNearest;
    private static double off(Body b, double x, double y, double z) { x -= b.cam ? b.cx : b.x; y -= b.cam ? b.cy : b.y; z -= b.cam ? b.cz : b.z + 60; return Math.hypot(turn(Math.toDegrees(Math.atan2(y, x)) - b.look), Math.toDegrees(Math.atan2(z, Math.hypot(x, y))) + (b.cam ? b.cross : 0) - turn(b.pitch)); }
    /** The player's word: what is to be done where they point */
    private void command(Body lead, Body me, long now) {
        Point p = point(lead, me); if (p.kind == NOTHING) { tagsMissed++; return; } int was = order; clear(); tagged++; if (p.kind == SHOOT) { tags.add(tag(p.k, now)); tried.clear(); return; }
        if (p.kind == USES) { order(USE, p.k.id); useWait = 3; after = was == USE ? after : was; go = p; there = false; return; } go = p; there = false; goAt = now; best = 1e9; spotAt = tagWay = 0; giveUp = 0; path.clear(); if (working) { working = errand = mark = false; pin = 0; }
    }
    /** No command any more, and nothing they were left at */
    void clear() { tags.clear(); go = null; there = false; at = 0; post = 0; }
    /** To the place, and there they stay until told something else; the robot is kept going from there */
    private boolean goes(Act a, Body lead, Body me, long now) {
        if (me.held) return false; double d = OrbitalsSky.far(go.x - me.x, go.y - me.y, go.z - me.z); if (there && d > 500) there = false;
        if (there || (me.floats() ? d < 190 : Math.hypot(go.x - me.x, go.y - me.y) < 95 && Math.abs(go.z - me.z) < 150)) { there = true; moving = false; int o = order; order = STAY; boolean p = power(a, lead, me, false, now); order = o; if (!p) state = THERE; return true; }
        state = WALKING; if (me.floats()) { if (now >= spotAt || path.isEmpty()) { spotAt = now + 1500; path.clear(); if (d > 3000) { java.util.List<double[]> w = sky.way(me.x, me.y, me.z, go.x, go.y, go.z); if (w != null) path.addAll(w); } path.add(new double[] {go.x, go.y, go.z}); } go(a, me, true, now); lxWas = a.lx; lyWas = a.ly; return true; }
        if (!me.feet()) return true; if (now >= tagWay) { tagWay = now + 1500; tagPlace = ways.near(go.x, go.y, go.z, 150, 120); if (tagPlace >= 0 && !plan(me, tagPlace)) tagPlace = -1; } if (now < giveUp) { state = LOST; return true; } if (tagPlace < 0 && d > 700) { state = LOST; return true; }
        moving = true; walk(a, me, go.x, go.y, go.z, 1, now); if (state == LOST) giveUp = now + 4000; lxWas = a.lx; lyWas = a.ly; return true;
    }
    // ---------- Left at something when the player changed over: they stay there and keep the trigger down, for as long as the player wants ----------
    double post; boolean dropped; private long postSeen, lockedAt;
    /** Only the aim is seen to, and only once the game's own has lost it. False: it is gone */
    private boolean keeps(Act a, Body me, long now) {
        for (OrbitalsGunner.Target k : targets) if (k.id == post) { postSeen = now; if (k.held > 0) lockedAt = now; if (now - lockedAt > 500) aimAt(a, me, k.x - me.x, k.y - me.y, k.z - me.z - 60); return true; } return now - postSeen < 2500;
    }
    boolean tagging(long now) { return post != 0 || !tags.isEmpty() || now < markUntil || now < takeUntil || points; }
    boolean points; private long takeUntil;   // points: the player holds the button for the orders, so what a tag would take is shown
    /** What the player points at: the nearest to their crosshair, seen from the camera; of two as near, what their own tool has hold of or the nearer one */
    private OrbitalsGunner.Target nearest(Body lead, java.util.List<OrbitalsGunner.Target> from, boolean tools) {
        OrbitalsGunner.Target by = null; double least = 1e9; for (OrbitalsGunner.Target k : from) { if (!tools && OrbitalsSky.far(k.x - lead.x, k.y - lead.y, k.z - lead.z) > 4500) continue;
            double x = k.x - (lead.cam ? lead.cx : lead.x), y = k.y - (lead.cam ? lead.cy : lead.y), z = k.z - (lead.cam ? lead.cz : lead.z + 60), d = OrbitalsSky.far(x, y, z), off = Math.hypot(turn(Math.toDegrees(Math.atan2(y, x)) - lead.look), Math.toDegrees(Math.atan2(z, Math.hypot(x, y))) + (lead.cam ? lead.cross : 0) - turn(lead.pitch)); boolean has = k.held > 0 && k.tool == yours && yours != 0;
            if (d > 15000 || off > Math.max(lead.cam ? 6 : 12, Math.min(12, Math.toDegrees(Math.atan2(130, d))))) continue; off += d / 8000 - (has ? 1.5 : 0); if (off < least) { least = off; by = k; }
        } offNearest = least; return by;
    }
    /** The player changed over with a tool in use: whoever is left goes on with that, aiming, for as long as the player stays about */
    void takeOver(long now) { takeUntil = now + 1200; }
    /** 0: nothing yet, 1: the robot, which is their job, 2: there is nothing (they only keep the buttons down for a while), 3: a target: they stay and keep them down */
    int took(Body lead, Body me, long now) {
        if (takeUntil == 0) return 2; if (tool == BEAM && robot() && task.state != 0) { double e = turn(Math.toDegrees(Math.atan2(task.ry - me.y, task.rx - me.x)) - me.look); if (Math.abs(e) < 40 && OrbitalsSky.far(task.rx - me.x, task.ry - me.y, task.rz - me.z) < 9000) { takeUntil = 0; return 1; } }
        if (tool != 0) { OrbitalsGunner.Target by = null; double least = 1e9; for (OrbitalsGunner.Target k : targets) { if (k.tool != tool) continue; double x = k.x - (me.cam ? me.cx : me.x), y = k.y - (me.cam ? me.cy : me.y), z = k.z - (me.cam ? me.cz : me.z + 60), d = OrbitalsSky.far(x, y, z), off = Math.hypot(turn(Math.toDegrees(Math.atan2(y, x)) - me.look), Math.toDegrees(Math.atan2(z, Math.hypot(x, y))) + (me.cam ? me.cross : 0) - turn(me.pitch)) - (k.held > 0 ? 6 : 0); if (d < (k.reach > 0 ? k.reach : 3000) * 1.1 && off < 14 && off < least) { least = off; by = k; } }
            if (by != null) { takeUntil = 0; post = by.id; postSeen = lockedAt = now; return 3; } }
        if (now >= takeUntil) { takeUntil = 0; return 2; } return 0;
    }
    private static Tag tag(OrbitalsGunner.Target k, long now) { Tag t = new Tag(); t.id = k.id; t.own = k.own; t.x = k.x; t.y = k.y; t.z = k.z; t.seen = now; return t; }
    private static boolean same(OrbitalsGunner.Target k, Tag t) { return k.id == t.id || (k.own != 0 && t.own != 0 ? k.own == t.own : OrbitalsSky.far(k.x - t.x, k.y - t.y, k.z - t.z) < SAME); }   // (both halves of one bar, not the bar beside it)
    int tagSays() { return tags.isEmpty() ? 0 : tagSays; }
    int tagNeeds() { return tags.isEmpty() ? 0 : tags.get(0).need; }
    private int tagOf(OrbitalsGunner.Target k) { for (int i = 0; i < tags.size(); i++) { Tag t = tags.get(i); if (same(k, t)) return i; } return -1; }
    private void tags(Body lead, Body me, long now) {
        if (markUntil != 0) {
            if (!targets.isEmpty() || !things.isEmpty() || now >= markUntil - 1200) { markUntil = cueUntil = 0; command(lead, me, now); }
        }
        for (java.util.Iterator<Tag> i = tags.iterator(); i.hasNext(); ) {
            Tag t = i.next(); boolean here = tool == 0, fits = false; int need = 0; for (OrbitalsGunner.Target k : targets) { if (!same(k, t)) continue; here = true; if (k.id == t.id) { t.x = k.x; t.y = k.y; t.z = k.z; } if (k.tool == tool || k.tool == 0) fits = true; else need = k.tool; }
            t.need = fits ? 0 : need; if (here) t.seen = now; if (now - t.seen > 1300) { i.remove(); tagsDone++; at = 0; } else if (OrbitalsSky.far(t.x - lead.x, t.y - lead.y, t.z - lead.z) > (t.left ? 2500 : 12000)) { i.remove(); at = 0; }
        }
        tagSays = tags.isEmpty() ? 0 : tags.get(0).need != 0 || tool == 0 ? TAG_TOOL : TAG_WAITS;
    }
    /** Too far off for their tool: nearer. In space straight there, on foot by the ways that are known; false when there is none (then on after the player) */
    private boolean nearer(Act a, Body me, OrbitalsGunner.Target k, double d, double reach, int round, long now) {
        tagSays = TAG_GOING; if (me.floats()) {
            if (now >= spotAt || path.isEmpty()) { spotAt = now + 1200; path.clear(); double w = Math.atan2(me.y - k.y, me.x - k.x) + Math.toRadians(28) * ((round + 1) / 2) * (round % 2 == 0 ? 1 : -1), up = Math.max(-.5, Math.min(.5, (me.z - k.z) / d)), out = reach * .75, flat = out * Math.sqrt(1 - up * up); spot = new double[] {k.x + flat * Math.cos(w), k.y + flat * Math.sin(w), k.z + out * up};   // (from another side each time it did not give way)
                if (d > 3000) { java.util.List<double[]> q = sky.way(me.x, me.y, me.z, spot[0], spot[1], spot[2]); if (q != null) path.addAll(q); } path.add(spot); } go(a, me, true, now); return true;
        }
        if (!me.feet() || now < giveUp) return false; if (now >= tagWay) { tagWay = now + 1500; tagPlace = ways.near(k.x, k.y, k.z, Math.min(reach * .8, 3000), 900); if (tagPlace >= 0 && !plan(me, tagPlace)) tagPlace = -1; }
        if (tagPlace < 0 || tagPlace >= ways.all.size()) return false; OrbitalsWays.Place g = ways.all.get(tagPlace); if (Math.hypot(g.x - me.x, g.y - me.y) < 90) return false; moving = true; state = LEADING; walk(a, me, g.x, g.y, g.z, 1, now); if (state == LOST) { giveUp = now + 5000; state = THERE; moving = false; return false; } state = WORKING; lxWas = a.lx; lyWas = a.ly; return true;
    }
    boolean cued(long now) { return now < cueUntil; }
    /** One is out in space and the other inside, and not only for a moment: nobody can come after the other there */
    private boolean apart(Body l, Body me, long now) { boolean p = !l.held && !me.held && !l.unknown && l.floats() != me.floats() && !away(l, me); if (!p) { wasApart = false; return false; } if (!wasApart) { wasApart = true; apartAt = now; } return now - apartAt > 700; }
    private boolean robot() { return task.robot != 0 && task.most > 0; }
    /** Where both fly, and from where the robot was seen to be filled up, by either of them */
    private void learnSky(Body l, Body me, long now) {
        skyMe = me.floats() ? sky.at(skyMe, me.x, me.y, me.z) : -1; skyLead = l.floats() ? sky.at(skyLead, l.x, l.y, l.z) : -1; Task t = task; if (!robot()) { leftWas = 0; return; }
        if (leftWas > 0 && leftWas < t.most * .93 && t.left > t.most * .97) { if (me.floats() && now - firedAt < 500) filled(me, t); else if (l.floats() && yours == BEAM && shoots) { double e = turn(Math.toDegrees(Math.atan2(t.ry - l.y, t.rx - l.x)) - l.look); if (Math.abs(e) < 25) filled(l, t); } } leftWas = t.left;
    }
    private boolean sights, sure; private long sightsAt;   // whether the beam is aimed with the other trigger too: as it was when it worked, the player's way first
    private void filled(Body b, Task t) { if (b == lastLead) sights = aimsToo; sure = true; sky.hit(b.x, b.y, b.z, t.rx, t.ry, t.rz); side = new double[] {b.x - t.rx, b.y - t.ry, b.z - t.rz}; shut.clear(); fireSince = 0; spotAt = 0; }
    /** The little robot runs down and blows up; one hit of the beam cannon fills it up (seconds, in the game's own numbers). Beside the player they turn to it when it is low; from outside it is their job: from where it was reached before, or else from another side */
    private boolean power(Act a, Body lead, Body me, boolean apart, long now) {
        Task t = task; if (tool != BEAM || !robot() || me.held || !(me.floats() || me.ground())) { charging = false; return false; } double dx = t.rx - me.x, dy = t.ry - me.y, dz = t.rz - me.z - 60, d = OrbitalsSky.far(dx, dy, dz), part = t.left / t.most;
        boolean need = t.state == 2 || part < (charging ? .97 : apart ? t.most < 11 ? .88 : .75 : state == THERE ? .75 : .5); if (!need || d > 12000 || now < tendAt) { charging = false; return false; } if (!charging) { charging = true; charged++; litAt = now; fireSince = 0; shut.clear(); moving = running = false; if (!apart) { trail.clear(); goal = null; } } state = POWERING;
        double off = aimAt(a, me, dx, dy, dz); offNow = off; farNow = d; if (sights && d < 7800) a.keys.add(SoloPads.L2); boolean fire = off < 9 && d < 7600; if (fire) { a.keys.add(SoloPads.R2); firedAt = now; if (fireSince == 0) fireSince = now; } double r = Math.toRadians(turn(Math.toDegrees(Math.atan2(dy, dx)) - me.look)); boolean blocked = fire && now - fireSince > 1400; if (blocked && !sure && now - sightsAt > 2600) { sights = !sights; sightsAt = now; }
        if (order == STAY) return true;
        if (!me.floats() || !apart) {
            if (now - litAt > 7000) { tendAt = now + 2500; charging = false; return false; }   // (not reached from here: on after the player, and again from there)
            if (blocked) { int w = (int) ((now - fireSince) / 1100 % 4); a.x = w == 0 ? -1 : w == 1 ? 1 : 0; a.y = w == 2 ? -1 : w == 3 ? 1 : 0; } else if (d > 900) { a.x = (float) Math.sin(r); a.y = (float) -Math.cos(r); } else if (d < 180) { a.x = (float) -Math.sin(r) * .6f; a.y = (float) Math.cos(r) * .6f; } return true;
        }
        if (blocked) { shut.add(new double[] {me.x, me.y, me.z}); if (shut.size() > 14) shut.remove(0); fireSince = now; spotAt = 0; }
        if (d > 6800 || !shut.isEmpty()) { seek(me, t.rx, t.ry, t.rz, now); go(a, me, d > 7600 || part > .45, now); }
        return true;
    }
    private boolean behind; private double offNow, farNow; private int heldNow;
    /** How it goes with what they work on, for the log */
    String working() { if (state == POWERING && charging) return String.format(java.util.Locale.ROOT, "the robot, %.0f away, %.0f degrees off, %.1f of %.1f s, %d places tried%s", farNow, offNow, task.left, task.most, shut.size(), sights ? ", with ZL" : ""); return at == 0 && tags.isEmpty() ? "" : String.format(java.util.Locale.ROOT, "%s, tag %d, %.0f away, %.0f degrees off, %d aim at it, push %.2f, tries %d%s", at == 0 ? "nothing" : "a target", tagSays(), farNow, offNow, heldNow, push, at != 0 && tried.containsKey(at) ? tried.get(at).n : 0, behind ? ", behind" : ""); }
    /** At a place, from where the camera is: that is what the middle of the picture is about */
    private double aimAt(Act a, Body me, double dx, double dy, double dz) {
        if (me.cam && OrbitalsSky.far(dx, dy, dz) > 400) { double x = me.x + dx - me.cx, y = me.y + dy - me.cy, z = me.z + 60 + dz - me.cz, up = Math.toRadians(Math.min(85, Math.toDegrees(Math.atan2(z, Math.hypot(x, y))) + me.cross)); return aim(a, me, x, y, Math.tan(up) * Math.hypot(x, y)); }   // (onto the crosshair)
        return aim(a, me, dx, dy, dz);
    }
    private double aim(Act a, Body me, double dx, double dy, double dz) {
        double ey = turn(Math.toDegrees(Math.atan2(dy, dx)) - me.look), ep = Math.toDegrees(Math.atan2(dz, Math.hypot(dx, dy))) - turn(me.pitch); a.lx = (yawSays < 0 ? -1 : 1) * OrbitalsGunner.stick(ey, 1); a.ly = (pitchSays < 0 ? 1 : -1) * OrbitalsGunner.stick(ep, 1); double off = Math.hypot(ey, ep), m = Math.hypot(a.lx, a.ly); boolean still = Math.abs(turn(me.look - pushLook)) + Math.abs(turn(me.pitch - pushPitch)) < .4;
        if (off < 2 || now0 - pushAt > 600) push = 0; else if (now0 - pushAt >= 90) push = still ? Math.min(.75, push + .08) : Math.max(0, push - .1); if (off < 2 || now0 - pushAt >= 90) { pushAt = now0; pushLook = me.look; pushPitch = me.pitch; }   // (it does not turn: harder, until it does)
        if (m > 0 && push > 0) { double k = Math.min(1, m + push) / m; a.lx *= k; a.ly *= k; } lxWas = a.lx; lyWas = a.ly; return off;
    }
    private double push, pushLook, pushPitch; private long pushAt;
    /** A place from where that can be reached, and the way there */
    private void seek(Body me, double x, double y, double z, long now) {
        if (now < spotAt && spot != null) return; spotAt = now + (shut.isEmpty() ? 1200 : 3000); path.clear(); spot = sky.window(me.x, me.y, me.z, x, y, z, shut); int n = shut.size(); if (spot == null && (side == null || n > 6)) spot = sky.spot(me.x, me.y, me.z, x, y, z, shut);
        if (spot == null) {   // the side it was reached from the last time, as far off, beside it as it goes along; not from there: a little further round, one way and the other
            double dx = side != null ? side[0] : me.x - x, dy = side != null ? side[1] : me.y - y, dz = side != null ? side[2] : (me.z - z) * .4, d = Math.hypot(dx, dy), w = Math.atan2(dy, dx) + Math.toRadians(24) * ((n + 1) / 2) * (n % 2 == 0 ? 1 : -1), far = Math.max(700, Math.min(1700, d)); spot = new double[] {x + far * Math.cos(w), y + far * Math.sin(w), z + Math.max(-900, Math.min(900, dz))};
        }
        if (OrbitalsSky.far(spot[0] - me.x, spot[1] - me.y, spot[2] - me.z) > 1200) { java.util.List<double[]> w = sky.way(me.x, me.y, me.z, spot[0], spot[1], spot[2]); if (w != null) path.addAll(w); } path.add(spot);
    }
    private double[] side;   // from the robot to where it was filled up from last
    /** Along it, looking where they aim; or with the camera ahead when that is free, which is the only way up and down */
    private void go(Act a, Body me, boolean free, long now) {
        while (!path.isEmpty() && OrbitalsSky.far(path.peek()[0] - me.x, path.peek()[1] - me.y, path.peek()[2] - me.z) < (path.size() > 1 ? 260 : 140)) path.poll(); if (path.isEmpty()) return; double[] p = path.peek(), end = path.peekLast(); double rest = OrbitalsSky.far(end[0] - me.x, end[1] - me.y, end[2] - me.z); double x = p[0] - me.x, y = p[1] - me.y, z = p[2] - me.z, d = OrbitalsSky.far(x, y, z); x /= d; y /= d; z /= d;
        double w = Math.toRadians(me.look), q = Math.toRadians(turn(me.pitch)), f = x * Math.cos(q) * Math.cos(w) + y * Math.cos(q) * Math.sin(w) + z * Math.sin(q), r = -x * Math.sin(w) + y * Math.cos(w), up = Math.sqrt(Math.max(0, 1 - f * f - r * r));
        if (free && (up > .45 || d > 900)) { double off = aim(a, me, x, y, z); if (off < (boosting(now) ? 45 : 20) && (Math.max(d, rest) > (boosting(now) ? 700 : 1200) || path.size() > 6)) a.hold[JUMP] = boost(me, now); if (off > 70) return; } double m = Math.max(.3, Math.hypot(f, r)); a.x = (float) (r / m); a.y = (float) (-f / m);
    }
    /** One outside, one inside: out there they keep by the robot (or the player), inside they go on ahead with the robot while the player outside keeps it powered */
    private boolean escort(Act a, Body lead, Body me, long now) {
        Task t = task; trail.clear(); if (me.floats()) {
            moving = false; double x = robot() ? t.rx : lead.x, y = robot() ? t.ry : lead.y, z = robot() ? t.rz : lead.z, d = OrbitalsSky.far(x - me.x, y - me.y, z - me.z); state = robot() && tool == BEAM ? POWERING : THERE;
            boolean known = robot() && tool == BEAM && side != null; if (known) { seek(me, x, y, z, now); if (OrbitalsSky.far(spot[0] - me.x, spot[1] - me.y, spot[2] - me.z) > 450 && now >= giveUp) { double k = OrbitalsSky.far(spot[0] - me.x, spot[1] - me.y, spot[2] - me.z); if (k < best - 60 || best > 1e8) { best = k; bestAt = now; } if (now - bestAt > 5000) { giveUp = now + 4000; best = 1e9; } go(a, me, d > 3000, now); if (a.lx == 0 && a.ly == 0) { double off = aim(a, me, x - me.x, y - me.y, z - me.z); if (off < 10) a.lx = a.ly = 0; } return true; } best = 1e9; }
            if (d < 2400) { spotAt = 0; path.clear(); if (d > 200) { double off = aim(a, me, x - me.x, y - me.y, z - me.z); if (off < 10) a.lx = a.ly = 0; } return true; } if (now < giveUp) return true; if (path.isEmpty() || spotAt == 0) best = 1e9; seek(me, x, y, z, now); if (d < best - 60 || best > 1e8) { best = d; bestAt = now; } if (now - bestAt > 9000) { giveUp = now + 5000; best = 1e9; return true; } go(a, me, true, now); return true;
        }
        if (!me.feet()) return true; state = THERE; if (!robot() || t.state != 1 || yours != BEAM || now < giveUp) { moving = false; return true; } double off = OrbitalsSky.far(t.rx - me.x, t.ry - me.y, t.rz - me.z); if (t.left < t.most * .4 || off > 1500) { moving = false; return true; }   // (it is not left behind, nor led on while it runs down)
        if (task.marked && Math.abs(task.mz - me.z) < 400) { int k = ways.near(task.mx, task.my, task.mz, 400, 200); if (k >= 0) goal2 = k; } else if (now - goalAt > 3000 || goal2 < 0) { goalAt = now; goal2 = ways.last(me.place, 12000); }
        if (goal2 < 0 || goal2 >= ways.all.size()) { moving = false; return true; } OrbitalsWays.Place g = ways.all.get(goal2); if (Math.hypot(g.x - me.x, g.y - me.y) < 90) { moving = false; return true; }
        if (!plan(me, goal2)) { giveUp = now + 4000; moving = false; return true; } moving = true; state = LEADING; walk(a, me, g.x, g.y, g.z, 1, now); if (state == LOST) { giveUp = now + 5000; state = THERE; moving = false; } else if (state == WALKING) state = LEADING; lxWas = a.lx; lyWas = a.ly; return true;
    }
    /** What only their tool is for. At once where the player is at the other half of it (a bar the player hooks, they heat), where the player shoots, or when told; else once the player stands and waits */
    private boolean duty(Act a, Body lead, Body me, boolean apart, long now) {
        if (tool == 0 || me.held || !(me.floats() || me.ground()) || targets.isEmpty()) { at = 0; return false; } boolean called = now < cueUntil, waits = now - stillSince > 1500 && (!moving || apart); if (me.z > OrbitalsWays.SHIP && !called && tags.isEmpty()) { at = 0; return false; } double off0 = OrbitalsSky.far(lead.x - me.x, lead.y - me.y, lead.z - me.z); if (off0 > 1500 || !me.here) behind = true; else if (off0 < 650) behind = false;   // (the player goes on: after them first, whatever there is to shoot. A tag is the player's word and comes before that)
        OrbitalsGunner.Target by = null; double least = 1e9; boolean pair = false, tag = false;
        for (OrbitalsGunner.Target k : targets) {
            if (k.tool != tool && !(k.tool == 0 && shoots)) continue; double dx = k.x - me.x, dy = k.y - me.y, dz = k.z - me.z - 60, d = OrbitalsSky.far(dx, dy, dz), reach = (k.reach > 0 ? Math.min(k.reach, 6000) : 3000) * .96; int nth = tagOf(k); if (k.kind == OrbitalsGunner.USED) continue; if (nth < 0 && robot() && OrbitalsSky.far(k.x - task.rx, k.y - task.ry, k.z - task.rz) < 300) continue; if (d > reach && nth < 0 || d < 60) continue; if (k.kind == OrbitalsGunner.MINE && (d < 700 || OrbitalsSky.far(k.x - lead.x, k.y - lead.y, k.z - lead.z) < 900)) continue; Try q = tried.get(k.id); if (q != null && now < q.banned) continue;
            boolean both = false; if (shoots && yours != 0 && yours != tool) for (OrbitalsGunner.Target o : targets) if (o.tool == yours && o.held > 0 && k.id != o.id && (o.own != 0 && k.own != 0 ? o.own == k.own : OrbitalsSky.far(o.x - k.x, o.y - k.y, o.z - k.z) < 260)) both = true;
            if (nth < 0 && !called && !apart && !both && behind) continue;
            double lx = k.x - lead.x, ly = k.y - lead.y, lz = k.z - lead.z - 60, far = OrbitalsSky.far(lx, ly, lz), seen = Math.hypot(turn(Math.toDegrees(Math.atan2(ly, lx)) - lead.look), Math.toDegrees(Math.atan2(lz, Math.hypot(lx, ly))) - turn(lead.pitch));
            if (!(both || nth >= 0 || called && seen < 28 || shoots && seen < 15 && yours == tool || shoots && k.tool == 0 || waits && far < 4500 || k.kind == OrbitalsGunner.WINDOW && apart && far < 5000)) continue; if (k.kind == OrbitalsGunner.GUESS && !called && nth < 0 && far > 2500) continue; double v = (nth >= 0 ? nth * 500 - 5000 : 0) + (called ? seen * 4 : 0) - (both ? 1000 : 0) + (k.kind == OrbitalsGunner.GUESS ? 80 : 0) + d / 100 + Math.abs(turn(Math.toDegrees(Math.atan2(dy, dx)) - me.look)) * .2 - (k.id == at ? 40 : 0); if (v < least) { least = v; by = k; pair = both; tag = nth >= 0; }
        }
        if (by == null) { if (at != 0 && tried.size() > 200) tried.clear(); at = 0; return false; } if (by.id != at) { at = by.id; onAt = hookAt = 0; lockAt = now; worked++; } state = WORKING; Try q = tried.computeIfAbsent(by.id, k -> new Try()); double bx = by.x - me.x, bz = by.z - me.z - 60, y = by.y - me.y, d = OrbitalsSky.far(bx, y, bz), reach = (by.reach > 0 ? Math.min(by.reach, 6000) : 3000) * .96;
        if (me.floats() && (tag || pair && order != STAY)) reach = Math.min(reach, Math.max(700, 1300 - 200 * q.n)); else if (tag) reach = Math.min(reach, 2600);   // (as near as the player goes for it: from further the aiming may take hold and the tool still does nothing)
        if ((tag || pair && me.floats() && order != STAY) && d > reach) { if (nearer(a, me, by, d, reach, q.n, now)) { lockAt = now; return true; } a.x = a.y = a.lx = a.ly = 0; at = 0; tagSays = TAG_WAITS; return false; } if (tag) { tagSays = TAG_ON; moving = false; }
        double off = aimAt(a, me, bx, y, bz); offNow = off; farNow = d; heldNow = by.held; boolean on = off < 5 || by.held > 0 && off < snap, guess = by.kind == OrbitalsGunner.GUESS;
        // the game says when its aiming has hold of it. Not from here: nearer, and then from beside, in space where that is safe
        if (by.held > 0 || off > 10) lockAt = now; if (me.floats() && order != STAY && now - lockAt > (d > 2600 ? 250 : 900) && !(guess && d < 1500)) { if (d > 1000) a.y = -1; else a.x = (now - lockAt) / 1500 % 2 == 0 ? 1 : -1; }
        else if (tag && me.feet() && order != STAY && by.held == 0 && now - lockAt > 1500) a.x = (now - lockAt) / 700 % 2 == 0 ? .5f : -.5f;   // (something is in the way: a step to the side, and back)
        if (tool == HOOK) {   // shot with one trigger, which stays down, and pulled with the other, as the player does it: until it gives way
            if (hookAt == 0) { if (!on || by.held == 0 && now - lockAt < 1500) return true; hookAt = now; lockAt = now; } long t = now - hookAt, hold = by.kind == OrbitalsGunner.WINDOW ? 12000 : hookPull + 3000; lockAt = now; if (t < hold) { a.keys.add(SoloPads.R2); if (t > hookPull) a.keys.add(SoloPads.L2); return true; }
            hookAt = 0; q.banned = now + (++q.n >= 4 && !pair && !tag ? 45000 : 350); at = 0; return true;
        }
        if (tool != BEAM || sights) a.keys.add(SoloPads.L2);
        if (on) { a.keys.add(SoloPads.R2); if (onAt == 0) onAt = now; if (now - onAt > (pair ? 8000 : 3500)) { ++q.n; q.banned = now + (pair || tag ? 300 : q.n >= (guess ? 2 : 4) ? 60000 : 4000); at = 0; } } return true;
    }
    private long lockAt, waitAt, hookPull = 700;
    int worked; double at() { return at; }
    /** How the player uses the hook on something the game lets one aim at: the triggers and where the stick goes after, done the same way when they have the hook */
    private java.util.List<long[]> hook, rec; private float hookX, hookY; private double rx2, ry2; private int rn; private long rec0, aimedAt;
    private void learnHook(java.util.List<SoloPads.Press> said, long now) {
        if (yours != HOOK) { rec = null; return; } for (OrbitalsGunner.Target k : targets) if (k.tool == HOOK && k.held > 0) aimedAt = now;
        for (SoloPads.Press p : said) { if (p.code != SoloPads.R2 && p.code != SoloPads.L2) continue; if (rec == null) { if (p.code != SoloPads.R2 || !p.down || now - aimedAt > 500) continue; rec = new java.util.ArrayList<>(); rec0 = p.at; rx2 = ry2 = rn = 0; } rec.add(new long[] {p.code, p.down ? 1 : 0, p.at - rec0}); }
        if (rec == null) return; boolean down = false; long last = 0; for (long[] k : rec) { if (k[0] == SoloPads.R2) down = k[1] == 1; last = k[2]; } long t = now - rec0; if (t > 300 && Math.hypot(sx, sy) > .4) { rx2 += sx; ry2 += sy; rn++; }
        if (!down && t - last > 500 || t > 8000) { long p = 0; for (long[] k : rec) if (p == 0 && k[0] == SoloPads.L2 && k[1] == 1) p = k[2]; if (p > 0) { hookPull = Math.max(300, Math.min(1200, p)); hook = rec; hookX = rn > 0 ? (float) (rx2 / rn) : 0; hookY = rn > 0 ? (float) (ry2 / rn) : 0; hooks++; } rec = null; }
    }
    int hooks; String hooked() { if (hook == null) return "none"; StringBuilder b = new StringBuilder(); for (long[] k : hook) b.append(SoloPads.name((int) k[0])).append(k[1] == 1 ? "+" : "-").append(k[2]).append(' '); return b + String.format(java.util.Locale.ROOT, "stick %.1f %.1f", hookX, hookY); }
    int charged;   // how often they turned to the robot (the log)
    /** Left with a hand on something when the player changed over: they stay at it for as long as that lasts, and follow again after */
    boolean holding;
    /** The boost in space is held down, as the player does it, for as long as there is any left: it runs empty and fills up again while the button is up (the game's own numbers; charge: 0 to 1, below 0 when it
     *  is not known, then by the speed, which falls back when it is empty). Once it is on it stays on over a turn */
    double charge = -1, fastest; private boolean on; private long onSince, offSince, askedAt; int boosted;
    private boolean boost(Body me, long now) {
        double v = far(me.vx, me.vy, me.vz); if (now - askedAt > 400) { if (on) offSince = now; on = false; } askedAt = now; if (on) fastest = Math.max(fastest, v);
        if (on && (charge >= 0 ? charge < .02 : now - onSince > 900 && v < 720)) { on = false; offSince = now; } else if (!on && (charge >= 0 ? charge > .45 : offSince == 0 || now - offSince > 1600)) { on = true; onSince = now; boosted++; }
        return on;
    }
    private boolean boosting(long now) { return on && now - askedAt < 400; }
    String boosts() { return String.format(java.util.Locale.ROOT, "%d, up to %.0f, %s left", boosted, fastest, charge < 0 ? "unknown" : Math.round(charge * 100) + " %"); }
    /** On the way to a thing: along the player's way as far as it leads there, the rest straight */
    private void begin(Body me, Spots s) {
        later.clear(); goal = null; best = 1e9; hops = 0; state = HELPING; if (s.here && me.feet() && plan(me, ways.near(s.x, s.y, s.z, 350, 300))) return; join(me); double most = 350; Crumb by = null; for (Crumb c : trail) { double d = Math.hypot(c.x - s.x, c.y - s.y); if (d < most && Math.abs(c.z - s.z) < 300) { most = d; by = c; } }
        if (by == null) trail.clear(); else while (trail.peekLast() != by) trail.pollLast(); state = HELPING;
    }
    private void work(Act a, Body me, Spots s, long now) {
        if (s.mine) { state = HOLDING; done = true; a.hold[TAKE] = true; return; }   // (held for as long as it lasts: some let go with the button)
        if (done) { state = HOLDING; return; }   // (it was done, the player's part still goes on)
        if (state == LOST) return;
        double d = Math.hypot(s.x - me.x, s.y - me.y); if (d < 70) { if (closeSince == 0) closeSince = now; } else closeSince = 0;
        if (s.reach || closeSince != 0 && now - closeSince > 1200) {   // at it: press, a little while, and again
            state = HELPING; if (keys[TAKE] < 0) { state = LOST; return; } if (pressAt == 0 || now - pressAt > 1100) { if (++tries > 5) { state = LOST; return; } pressAt = now; } a.hold[TAKE] = now - pressAt < 750; return;
        }
        state = WALKING; if (me.floats()) fly(a, me, s.x, s.y, s.z, now); else if (me.feet()) walk(a, me, s.x, s.y, s.z, d < 200 ? .5 : 1, now); if (state == WALKING) state = HELPING;
    }
    private void walk(Act a, Body me, double x, double y, double z, double much, long now) {
        while (!trail.isEmpty()) { Crumb c = trail.peek(); if (c.move != null || Math.hypot(c.x - me.x, c.y - me.y) > (trail.size() > 1 && next().move != null ? 50 : REACH) || Math.abs(c.z - me.z) > UP + 60) break; trail.poll(); }
        Crumb c = trail.peek(); boolean jump = false; if (c == null) c = new Crumb(x, y, z, null); Move m = c.move; double tx = c.x, ty = c.y;
        if (m != null) {   // where the player left the ground
            if (runUp) { tx = m.rx; ty = m.ry; if (Math.hypot(tx - me.x, ty - me.y) < 50) { runUp = false; ranUp = true; goal = null; tx = m.x; ty = m.y; } }
            if (!runUp) {
                double rx = me.x - m.x, ry = me.y - m.y, v = Math.hypot(me.vx, me.vy), d = Math.hypot(rx, ry), along = rx * m.dx + ry * m.dy, side = Math.abs(rx * m.dy - ry * m.dx); boolean run = m.speed > 150, at = Math.abs(me.z - m.z) < UP && (d < 25 + v * .05 || run && along > -(5 + v * .07) && along < 140 && side < 90);
                if (at && me.ground()) {
                    if (run && !ranUp && me.vx * m.dx + me.vy * m.dy < m.speed * .7 && Math.hypot(m.rx - m.x, m.ry - m.y) > 80) { runUp = true; goal = null; tx = m.rx; ty = m.ry; }   // (too slow to get over: back a little, and run)
                    else if (m.open && now - m.at < 250) return; else { begin(c, now); replay(a, me, now, 0); return; }
                } else if (run && d < 260) { tx += m.dx * 60; ty += m.dy * 60; } else if (!run && d < 130) much = .45;
            }
        }
        double left = Math.hypot(tx - me.x, ty - me.y); if (goal == null || trail.peek() != null && goal != c) { goal = c; best = left; bestAt = now; hops = 0; }
        if (left < best - 15) { best = left; bestAt = now; hops = 0; if (now > veerUntil) veers = 0; }
        if (now < veerUntil && me.ground()) { double w = Math.toRadians(veer); push(a, me, me.x + 200 * Math.cos(w), me.y + 200 * Math.sin(w), 1, now); return; }   // (round what is in the way)
        if (now - bestAt > STUCK && me.ground()) {   // no nearer for a while: a hop, then the next place of the way, then no further
            bestAt = now; best = left; if (runUp) { runUp = false; ranUp = true; goal = null; } else if (m != null && left < 200) { begin(c, now); replay(a, me, now, 0); return; } else if (hops++ < 2) jump = true; else if (c.to >= 0 && around(c, me)) return; else if (trail.size() > 1) { trail.poll(); hops = 0; goal = null; } else if (trail.isEmpty() && veers < 6) { int[] by = {55, -55, 95, -95, 135, -135}; veer = Math.toDegrees(Math.atan2(ty - me.y, tx - me.x)) + by[veers]; veerUntil = now + 700 + 250 * veers++; bestAt = veerUntil; hops = 1; return; } else { state = LOST; moving = false; hopUntil = 0; return; }
        }
        if (jump && me.ground()) hopUntil = now + HOP;
        push(a, me, tx, ty, trail.isEmpty() || m != null && !runUp && m.speed <= 150 ? much : 1, now); a.hold[JUMP] = now < hopUntil;
    }
    private Crumb next() { java.util.Iterator<Crumb> i = trail.iterator(); i.next(); return i.next(); }
    /** The walking stick towards a place */
    private void push(Act a, Body me, double x, double y, double much, long now) {
        double way = Math.toDegrees(Math.atan2(y - me.y, x - me.x)), v = Math.hypot(me.vx, me.vy); if (me.ground() && !running) pace = Math.max(pace, v);
        // A stick pushed forward goes where the camera looks (seen in the game, 2.0.829). What they do is no measure of it: they come round late and slide along walls
        double off = turn(way - me.look), r = Math.toRadians(off); a.x = (float) (Math.sin(r) * much); a.y = (float) (-Math.cos(r) * much); if (Math.abs(off) > 50) look(a, off, 0, .5);   // (the camera comes round after them)
    }

    // ---------- What the player did where they left the ground, done again ----------
    /** Beside the player: out of their way when they walk into them, and after a moment looking where they look */
    private void idle(Act a, Body lead, Body me, double d, long now) {
        double v = Math.hypot(lead.vx, lead.vy); if (d < 85 && v > 150 && me.ground() && ((me.x - lead.x) * lead.vx + (me.y - lead.y) * lead.vy) > 0 && now > asideUntil) { double side = (me.x - lead.x) * lead.vy - (me.y - lead.y) * lead.vx > 0 ? 1 : -1; asideX = lead.vy / v * side; asideY = -lead.vx / v * side; asideUntil = now + 380; }
        if (now < asideUntil && me.ground()) { double way = Math.toRadians(turn(Math.toDegrees(Math.atan2(asideY, asideX)) - me.look)); a.x = (float) (Math.sin(way) * .8); a.y = (float) (-Math.cos(way) * .8); return; }
        double e = turn(lead.look - me.look); if (Math.abs(e) < 12) looking = false; if (Math.abs(e) < 35 || v > 60) { if (!looking) lookAt = now; } if (now - lookAt > 1400) looking = true; if (looking) look(a, e, 0, .4); lxWas = a.lx; lyWas = a.ly;
    }
    // ---------- Doors to somewhere else ----------
    private static double far(double x, double y, double z) { return Math.hypot(Math.hypot(x, y), z); }
    private static boolean away(Body l, Body me) { return far(l.x - me.x, l.y - me.y, l.z - me.z) > ELSEWHERE; }
    /** What the player last used, and whether that took them somewhere else */
    private void went(Body l, Spots s, long now, int key, long ago) {
        if (leadAt != 0 && !l.held && usedThing != 0 && now - usedAt < 6000 && (l.ground() || l.floats()) && l.floats() != usedAir && far(l.x - ux, l.y - uy, l.z - uz) < 3000) { Door d = new Door(); d.near = true; d.air = usedAir; d.thing = usedThing; d.x = ux; d.y = uy; d.z = uz; d.tx = l.x; d.ty = l.y; d.tz = l.z; doors.removeIf(o -> o.thing == d.thing && o.air == d.air); doors.add(d); if (doors.size() > 12) doors.remove(0); usedThing = 0; }
        if (leadAt != 0 && !l.held && usedThing != 0 && now - usedAt < 6000 && far(l.x - ux, l.y - uy, l.z - uz) > ELSEWHERE) { Door d = new Door(); d.thing = usedThing; d.x = ux; d.y = uy; d.z = uz; d.tx = l.x; d.ty = l.y; d.tz = l.z; doors.removeIf(o -> o.thing == d.thing); doors.add(d); if (doors.size() > 12) doors.remove(0); usedThing = 0; }
        if (s.at != 0 && (s.using || key == keys[TAKE] && ago < 300)) { usedThing = s.at; usedAt = now; ux = l.x; uy = l.y; uz = l.z; usedAir = l.floats(); }
    }
    private double ux, uy, uz; private long now0; private boolean usedAir;
    /** An airlock: the way in or out the player took from where the partner is */
    private Door lock(Body l, Body me) { for (int i = doors.size() - 1; i >= 0; i--) { Door d = doors.get(i); if (d.near && d.air == me.floats() && d.air != l.floats() && far(d.x - me.x, d.y - me.y, d.z - me.z) < ELSEWHERE) return d; } return null; }
    /** The last one the player took from where the partner is */
    private Door door(Body me) { for (int i = doors.size() - 1; i >= 0; i--) { Door d = doors.get(i); if (!d.near && far(d.x - me.x, d.y - me.y, d.z - me.z) < ELSEWHERE) return d; } return null; }
    /** Both exactly where they were at the last look though one of them has speed */
    private boolean paused(Body l, Body me) { boolean p = me.x == mx && me.y == my && me.z == mz && l.x == qx && l.y == qy && l.z == qz && (Math.hypot(me.vx, me.vy) > 100 || Math.hypot(l.vx, l.vy) > 100) && !me.held; still = p ? still + 1 : 0; mx = me.x; my = me.y; mz = me.z; qx = l.x; qy = l.y; qz = l.z; return still > 12; }
    private int still;

    // ---------- Where both have walked (OrbitalsWays) ----------
    private Body lastLead;
    /** Where one of them is now: walked there, or came over (m, the player's crossing that just ended) */
    private void note(Body b, Move m) {
        if (b.held || b.mode > 3 || b.unknown) { b.place = b.left = -1; return; } if (!b.ground()) { if (b.place >= 0) { b.left = b.place; b.place = -1; } return; }
        int from = b.place; if (from < 0 && b.left >= 0) { OrbitalsWays.Place p = ways.all.get(b.left); if (Math.hypot(p.x - b.x, p.y - b.y) < 120 && Math.abs(p.z - b.z) < 45) from = b.left; } if (from >= 0) { OrbitalsWays.Place p = ways.all.get(from); if (Math.hypot(p.x - b.x, p.y - b.y) > 300 || Math.abs(p.z - b.z) > 200) from = -1; }   // (put somewhere else)
        b.place = ways.at(from, b.x, b.y, b.z); if (b == lastLead && b.place >= 0) ways.all.get(b.place).led = true; if (m != null && b.left >= 0) ways.cross(b.left, b.place, m); b.left = -1;
    }
    private boolean plan(Body me, Body lead) { return air == null && lead.place >= 0 && plan(me, lead.place); }
    /** The known way there instead of the trail; false when there is none */
    private boolean plan(Body me, int to) { ArrayDeque<Crumb> t = way(me, to, new double[1]); if (t == null) { int in = ways.entry(me.x, me.y, me.z, to, 2500); if (in < 0) return false; int was = me.place; me.place = in; t = way(me, to, new double[1]); me.place = was; if (t == null) return false; OrbitalsWays.Place p = ways.all.get(in); t.addFirst(new Crumb(p.x, p.y, p.z, null)); } trail.clear(); trail.addAll(t); goal = null; runUp = ranUp = false; return true; }
    private ArrayDeque<Crumb> way(Body me, int to, double[] length) {
        int from = me.place >= 0 ? me.place : ways.near(me.x, me.y, me.z, 300, UP); java.util.List<int[]> w = ways.way(from, to, length); if (w == null) return null; ArrayDeque<Crumb> t = new ArrayDeque<>();
        for (int[] k : w) { OrbitalsWays.Link l = ways.all.get(k[0]).links.get(k[1]); OrbitalsWays.Place p = ways.all.get(l.to); if (l.move != null) { Crumb c = new Crumb(l.move.x, l.move.y, l.move.z, l.move); c.from = k[0]; c.to = l.to; t.add(c); } Crumb c = new Crumb(p.x, p.y, p.z, null); if (l.move == null) { c.from = k[0]; c.to = l.to; } t.add(c); } return t;
    }
    /** The player walked a long way round, and a much shorter one is known */
    private void shorter(Body me, Body lead) {
        if (lead.place < 0 || runUp) return; Crumb f = trail.peek(); if (Math.abs((f == null ? lead.z : f.z) - me.z) > UP + 60 && (f == null || f.move == null) && plan(me, lead)) return;   // (straight at another floor is no way)
        if (trail.size() < 6) return; double long_ = 0, x = me.x, y = me.y; for (Crumb c : trail) { long_ += Math.hypot(c.x - x, c.y - y) + (c.move != null ? 250 : 0); x = c.x; y = c.y; }
        double[] n = new double[1]; ArrayDeque<Crumb> t = way(me, lead.place, n); if (t != null && n[0] < long_ * .7) { trail.clear(); trail.addAll(t); goal = null; }
    }
    /** No way along there: round it, when something else is known */
    private boolean around(Crumb c, Body me) { ways.shut(c.from, c.to, c.move); ways.shut(c.to, c.from, null); Crumb end = trail.peekLast(); if (end == null || end.to < 0) return lastLead != null && plan(me, lastLead); return plan(me, end.to); }
    /** Where they are on their way, for the log */
    String going(Body me) { Crumb c = trail.peek(); int m = 0; for (Crumb k : trail) if (k.move != null) m++; return String.format(java.util.Locale.ROOT, "%sat %.0f %.0f %.0f, next %s, %d places to go, %d crossings, %d known", through != null ? "to the door, " : "", me.x, me.y, me.z, c == null ? "the player" : String.format(java.util.Locale.ROOT, "%.0f %.0f %.0f", c.x, c.y, c.z), trail.size(), m, ways.all.size()); }

    /** Whether the way to the player leads over such a place */
    private boolean ahead() { for (Crumb c : trail) if (c.move != null && (!c.move.open || moving)) return true; return false; }
    /** Whether the next one was taken faster than they walk */
    private boolean hurry() { int n = 0; for (Crumb c : trail) { if (c.move != null) return !runUp && pace > 0 && c.move.speed > pace * 1.12; if (++n > 8) break; } return false; }
    private void begin(Crumb c, long now) { trail.poll(); play = c.move; playOf = c; playAt = now; playT = 0; flew = runUp = false; copied++; goal = null; pushSince = 0; hopUntil = 0; }
    private void stop() { play = null; playOf = null; runUp = ranUp = false; }
    /** One moment of it; false once it is over. Its clock does not run on through a late reading, so no button is left out */
    private boolean replay(Act a, Body me, long now, long dt) {
        Move m = play; playT += dt; if (!m.open || playT < m.took) for (int c : new int[] {SoloPads.A, SoloPads.B, SoloPads.X, SoloPads.Y, SoloPads.R1, SoloPads.L2, SoloPads.R2}) if (pressed(m, c, playT)) a.keys.add(c);
        boolean up = !me.ground(); if (up) flew = true; boolean gone = me.held || me.mode > 3;
        if (gone || !up && playT > (flew ? 120 : m.off + 600) || playT > 12000 || !m.open && playT > m.took + 3000) { over(me, gone); a.keys.clear(); return false; }
        state = WALKING; moving = true; double tx = m.ex, ty = m.ey; double[] w = null; for (double[] q : m.way) if (q[0] >= playT + 180) { w = q; break; } if (w == null && m.open && !m.way.isEmpty()) w = m.way.get(m.way.size() - 1); if (w != null) { tx = w[1]; ty = w[2]; }
        double d = Math.hypot(tx - me.x, ty - me.y); if (!up && m.speed > 150) { tx = me.x + m.dx * 200; ty = me.y + m.dy * 200; d = 200; }   // (on the ground still: on, the way the player ran)
        a.hold[SPRINT] = running; if (d > 12) push(a, me, tx, ty, Math.min(1, .25 + d / 60), now); a.lx = a.ly = 0; if (m.aims && w != null) look(a, turn(w[4] - me.look), turn(w[5]) - turn(me.pitch), 1); return true;
    }
    /** At least 70 ms each, so that a tap is not missed */
    private static boolean pressed(Move m, int code, long t) { long from = -1; for (long[] k : m.keys) { if (k[0] != code) continue; if (k[1] == 1) from = k[2]; else { if (from >= 0 && t >= from && t < Math.max(k[2], from + 70)) return true; from = -1; } } return from >= 0 && t >= from && (m.open || t < m.took + 100); }
    private void over(Body me, boolean gone) {
        Move m = play; Crumb c = playOf; stop(); goal = null; best = 1e9; hops = 0; if (gone) return;
        boolean across = !m.open && Math.hypot(me.x - m.ex, me.y - m.ey) < 300 && Math.abs(me.z - m.ez) < UP; if (m.open || across) { falls = 0; return; }
        if (Math.hypot(me.x - m.x, me.y - m.y) < 900 && Math.abs(me.z - m.z) < UP) { trail.addFirst(c); runUp = m.speed > 150; ranUp = false; if (++falls > 3) { falls = 0; runUp = false; ways.shut(c.from, c.to, m); state = LOST; lostAt = now0 + 1000000000L; moving = false; goneX = px; goneY = py; }   // (not again by itself: only once the player went on)
            return; }   // (short of it, and back where it starts: once more, with a run)
        falls = 0; if (me.place < 0 || lastLead == null || !plan(me, lastLead)) join(me);
    }
    private static final int BEFORE = 600;   // ms: a roll or a jump that long before leaving the ground belongs to it
    private void remember(Body l, long now, int key, long ago) {
        ArrayDeque<Crumb> to = working ? later : trail; double far = Math.hypot(l.x - px, l.y - py), high = Math.abs(l.z - pz); long since = now - leadAt; boolean first = leadAt == 0; leadAt = now; px = l.x; py = l.y; pz = l.z;
        if (!first && (far > 900 || high > 900 && far > 300)) { trail.clear(); later.clear(); steps.clear(); had = false; air = null; airAt = null; wasGround = l.ground() && l.feet(); return; }   // (put somewhere else by the game)
        if (air != null && !first && Math.hypot(far, high) > 250 + 2 * Math.hypot(Math.hypot(l.vx, l.vy), l.vz) * Math.max(66, since) / 1000) { drop(); had = false; steps.clear(); }   // (fell, and put back: not a way over)
        boolean ground = l.feet() && l.ground();
        if (air != null) {
            long t = now - air.at; for (SoloPads.Press p : pressed) if (p.at > airSaid) add(air, p); airSaid = now; air.way.add(new double[] {t, l.x, l.y, l.z, l.look, l.pitch}); air.took = t; air.ex = l.x; air.ey = l.y; air.ez = l.z;
            if (ground || !l.feet() || t > 12000) {
                air.open = false; double d = Math.hypot(l.x - air.x, l.y - air.y); boolean flat = Math.abs(l.z - air.z) < 60, none = air.keys.isEmpty();
                if (d < 100 && Math.abs(l.z - air.z) < 40 || none && flat && t - air.off < 300) drop();   // (a hop on the spot, a step of a stair)
                air = null; airAt = null; had = false;
            }
        } else if (wasGround && l.feet() && l.mode == 3 && !steps.isEmpty()) {
            if (l.vz > 120) learn(JUMP, key, ago); Move m = new Move(); double[] last = steps.peekLast(); m.at = (long) last[0];
            for (SoloPads.Press p : pressed) if (p.down && now - p.at < (p.code == SoloPads.A || p.code == keys[JUMP] ? 350 : BEFORE) && (p.code == SoloPads.A || p.code == keys[JUMP] || p.code == SoloPads.X || p.code == SoloPads.R2) && p.at < m.at) m.at = p.at;
            double[] s = last, r = last; for (double[] q : steps) if (q[0] <= m.at) s = q; double k = Math.max(0, Math.min(150, m.at - s[0])) / 2000; m.x = s[1] + s[4] * k; m.y = s[2] + s[5] * k; m.z = s[3]; m.speed = Math.hypot(s[4], s[5]); if (m.speed > 1) { m.dx = s[4] / m.speed; m.dy = s[5] / m.speed; }
            for (double[] q : steps) if (q[0] <= m.at - 500) r = q; if (r == last) r = steps.peek(); m.rx = r[1]; m.ry = r[2]; m.rz = r[3]; m.off = now - m.at; m.took = m.off;
            for (SoloPads.Press p : pressed) if (p.at >= m.at) add(m, p); airSaid = now; for (double[] q : steps) if (q[0] > m.at) m.way.add(new double[] {q[0] - m.at, q[1], q[2], q[3], l.look, l.pitch}); m.way.add(new double[] {m.off, l.x, l.y, l.z, l.look, l.pitch}); m.ex = l.x; m.ey = l.y; m.ez = l.z;
            air = m; airAt = new Crumb(m.x, m.y, m.z, m); to.add(airAt);
        }
        wasGround = ground; if (ground) { steps.add(new double[] {now, l.x, l.y, l.z, l.vx, l.vy}); while (now - (long) steps.peek()[0] > 1100) steps.poll(); } else if (!l.floats()) return; else steps.clear();
        double step = ground ? STEP : 220; if (had && Math.hypot(l.x - lx, l.y - ly) < step && Math.abs(l.z - lz) <= (ground ? 40 : 220)) return;
        if (ground && play == null) { Crumb back = null; boolean over = false; for (Crumb c : to) { if (back == null) { if (c.move == null && Math.hypot(c.x - l.x, c.y - l.y) < 60 && Math.abs(c.z - l.z) < 40) back = c; } else if (c.move != null) over = true; } if (over) while (to.peekLast() != back) to.pollLast(); }   // (over and back again: neither)
        to.add(new Crumb(l.x, l.y, l.z, null)); had = true; lx = l.x; ly = l.y; lz = l.z; while (to.size() > CRUMBS) to.poll();
    }
    private long airSaid;
    private void add(Move m, SoloPads.Press p) { if (!p.down) { boolean on = false; for (long[] k : m.keys) if (k[0] == p.code) on = k[1] == 1; if (!on) return; } if (p.code == SoloPads.L2 || p.code == SoloPads.R2) m.aims = true; m.keys.add(new long[] {p.code, p.down ? 1 : 0, Math.max(0, p.at - m.at)}); }
    /** The one just noted is no way over anything */
    private boolean none; private void drop() { none = true; trail.remove(airAt); later.remove(airAt); air = null; airAt = null; }

    /** In space: the camera at it, up and down too, and forward */
    private void fly(Act a, Body me, double x, double y, double z, long now) {
        double end = Math.hypot(Math.hypot(x - me.x, y - me.y), z - me.z); while (!trail.isEmpty()) { Crumb c = trail.peek(); if (Math.hypot(Math.hypot(c.x - me.x, c.y - me.y), c.z - me.z) > 380) break; trail.poll(); best = 1e9; } if (trail.peek() != null) { Crumb c = trail.peek(); if (trail.size() > 2 && next().move == null) c = next(); x = c.x; y = c.y; z = c.z; }   // (the player's way, as on the ground)
        double flat = Math.hypot(x - me.x, y - me.y), d = Math.hypot(flat, z - me.z), ey = turn(Math.toDegrees(Math.atan2(y - me.y, x - me.x)) - me.look), ep = Math.toDegrees(Math.atan2(z - me.z, flat)) - turn(me.pitch); if (flat < 60) ey = 0;
        if (goal != null || best > 1e8) { goal = null; best = d; bestAt = now; } if (d < best - 25) { best = d; bestAt = now; } if (now - bestAt > 5000) { state = LOST; moving = false; return; }
        look(a, ey, Math.max(-80, Math.min(80, ep)), 1); if (Math.abs(ep) < 50) { a.x = (float) Math.sin(Math.toRadians(ey)); a.y = (float) -Math.cos(Math.toRadians(ey)); running = end > (running ? 550 : BOOST); if (running && Math.abs(ey) < (boosting(now) ? 45 : 20) && Math.abs(ep) < (boosting(now) ? 45 : 20)) a.hold[JUMP] = boost(me, now); }   // (far behind: the boost, which is on the jump button)
    }
    private void look(Act a, double ey, double ep, double much) { a.lx = (yawSays < 0 ? -1 : 1) * stick(ey, much); a.ly = (pitchSays < 0 ? 1 : -1) * stick(ep, much); }
    private static float stick(double e, double much) { if (Math.abs(e) < 7) return 0; double m = Math.min(1, .3 + Math.abs(e) / 60) * much; return (float) (e < 0 ? -m : m); }
    /** Which way the camera goes for a stick: the player may have it turned round in the game's options */
    private void turned(Body me) {
        double y = turn(me.look - lookWas), p = turn(me.pitch - pitchWas); lookWas = me.look; pitchWas = me.pitch;
        if (Math.abs(lxWas) > .25 && Math.abs(y) > 1.5) yawSays = Math.max(-8, Math.min(8, yawSays + (y > 0 == lxWas > 0 ? 1 : -1))); if (Math.abs(lyWas) > .25 && Math.abs(p) > 1.5) pitchSays = Math.max(-8, Math.min(8, pitchSays + (p > 0 == lyWas < 0 ? 1 : -1))); lxWas = lyWas = 0;
    }
    private void learn(int what, int key, long ago) { if (key != SoloPads.A && key != SoloPads.B && key != SoloPads.X && key != SoloPads.Y || ago > 400) return; if (++votes[what][key] > (keys[what] < 0 ? 0 : votes[what][keys[what]])) keys[what] = key; }
    /** Onto the player's way at the last place of it that is close by, or at its nearest one; without any near enough, straight at them */
    private void join(Body me) {
        int at = -1, by = -1, i = 0; double most = 900; for (Crumb c : trail) { double d = Math.hypot(c.x - me.x, c.y - me.y); if (Math.abs(c.z - me.z) < UP) { if (d < 260) at = i; if (d < most) { most = d; by = i; } } i++; if (c.move != null && at >= 0) break; }   // (never past a place where the player left the ground)
        if (at < 0) at = by; if (at < 0) { trail.clear(); return; } for (i = 0; i < at; i++) trail.poll();
    }
    /** Afloat: what lies behind on the player's way is left out, up to the place of it nearest to them; all of it when the player is about */
    private void ahead(Body me, Body lead) {
        if (OrbitalsSky.far(lead.x - me.x, lead.y - me.y, lead.z - me.z) < 1200) { trail.clear(); return; } int at = 0, i = 0; double most = 1e18; for (Crumb c : trail) { double d = OrbitalsSky.far(c.x - me.x, c.y - me.y, c.z - me.z); if (d <= most) { most = d; at = i; } i++; } while (at-- > 0) trail.poll();
    }
    private static double turn(double d) { d %= 360; return d > 180 ? d - 360 : d < -180 ? d + 360 : d; }
}
