// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import java.util.HashMap;
import java.util.List;
import java.util.Map;

/**
 * Whoever the player does not move, aiming and shooting (Orbitals): at the ship's gun while the player flies, and on foot beside the player. The targets are the game's own, the ones its aiming helps with
 * (orb_companion.c orb_aims). What comes out is a controller's camera stick and its triggers. No Android classes: OrbitalsPartnerJvmTest
 */
final class OrbitalsGunner {
    /** reach: how far the game lets one aim at it (cm; 0 not known); held: how many aim at it now, as the game says; tool: whose it is (OrbitalsPartner.HOOK, BEAM, LIQUID; 0 anyone's); kind: WINDOW a flap that falls shut again, MINE one that blows up, GUESS something the beam does something to, not known what */
    static final int WINDOW = 1, MINE = 2, GUESS = 3, USED = 4;   // USED: nothing to shoot, something to use
   
    static final class Target { double id, own, x, y, z, reach; int held, tool, kind; }
    static final class Act { float lx, ly; boolean fire, second; double id; }
    private static final class Seen { double far, closing; long at, banned; }
    private static final int LONG = 2600, OTHER = 1100, ENOUGH = 11000, BAN = 7000;   // ms: that long with the one weapon, then the other for so long; and a target that stays after so much is left alone for a while

    private final Map<Double, Seen> seen = new HashMap<>(); private double now, yawWas, pitchWas; private long since, clear; private float lxWas, lyWas; private int yawSays = 2, pitchSays = 2, shots, changes;
    int changes() { return changes; }
    double at() { return now; }
    void rest() { now = 0; lxWas = lyWas = 0; seen.clear(); }

    /** From where, where the camera looks, where to look with nothing to do, and how far a target may be that does not say */
    Act tick(double x, double y, double z, double yaw, double pitch, double home, List<Target> l, double most, long t) {
        Act a = new Act(); turned(yaw, pitch); Target best = null; double score = 1e9, by = 0, bp = 0; for (Target k : l) {
            double dx = k.x - x, dy = k.y - y, dz = k.z - z, flat = Math.hypot(dx, dy), far = Math.hypot(flat, dz); Seen s = seen.get(k.id); if (s == null) { s = new Seen(); s.far = far; s.at = t; seen.put(k.id, s); } if (t - s.at > 150) { s.closing = (s.far - far) * 1000 / (t - s.at); s.far = far; s.at = t; }
            double reach = k.reach > 0 ? k.reach : most; if (far > reach || far < 60 || t < s.banned) continue; double ey = turn(Math.toDegrees(Math.atan2(dy, dx)) - yaw), ep = Math.toDegrees(Math.atan2(dz, flat)) - turn(pitch); if (Math.abs(ep + turn(pitch)) > 75) continue;
            double v = Math.hypot(ey, ep) * .6 + 50 * far / reach - (s.closing > 400 ? far / s.closing < 4 ? 120 : 45 : 0) - (k.id == now ? 25 : 0); if (v < score) { score = v; best = k; by = ey; bp = ep; }
        }
        if (seen.size() > 300) seen.clear();
        if (best == null) { if (now != 0) { now = 0; clear = t; } double e = turn(home - yaw); if (t - clear > 1500 && Math.abs(e) > 12) a.lx = way(yawSays) * stick(e, .5); if (t - clear > 1500 && Math.abs(turn(pitch)) > 12) a.ly = -way(pitchSays) * stick(-turn(pitch), .4); keep(a); return a; }
        if (best.id != now) { now = best.id; since = 0; changes++; } a.id = now; a.lx = way(yawSays) * stick(by, 1); a.ly = -way(pitchSays) * stick(bp, 1); double off = Math.hypot(by, bp);
        if (off < 4 || best.held > 0 && off < 12) { if (since == 0) since = t; long on = t - since; if (on > ENOUGH) { seen.get(now).banned = t + BAN; keep(a); return a; } boolean other = on % (LONG + OTHER) >= LONG; if (on % 620 < 500) { if (other) a.second = true; else a.fire = true; } }
        keep(a); return a;
    }
    private void keep(Act a) { lxWas = a.lx; lyWas = a.ly; }
    private static float way(int says) { return says < 0 ? -1 : 1; }
    /** Quick from far off, slow close to it: the game answers a picture or two late */
    static float stick(double e, double most) { double m = Math.abs(e); if (m < 1.2) return 0; m = Math.min(most, m > 40 ? 1 : .16 + m / 60); return (float) (e < 0 ? -m : m); }
    /** Where a place is on the screen, 0 to 1 from the top left, seen by a camera ({x, y, z, pitch, yaw, degrees from side to side of a whole screen, | the part of the screen it has: left, top, width,
     *  height}): the two players share the screen side by side, and half of it shows as much from top to bottom as all of it would. Out of the picture: at the edge on that side */
    static void seen(double[] cam, double x, double y, double z, float[] out) {
        x -= cam[0]; y -= cam[1]; z -= cam[2]; double p = Math.toRadians(cam[3]), w = Math.toRadians(cam[4]), f = x * Math.cos(p) * Math.cos(w) + y * Math.cos(p) * Math.sin(w) + z * Math.sin(p), r = -x * Math.sin(w) + y * Math.cos(w), u = -x * Math.sin(p) * Math.cos(w) - y * Math.sin(p) * Math.sin(w) + z * Math.cos(p), t = Math.tan(Math.toRadians(cam[5]) / 2);
        double a, b, d = Math.max(Math.abs(f), 1); a = r / d / t; b = -u / d / t * 16 / 9; if (f < 1) { double m = Math.max(1e-6, Math.max(Math.abs(a), Math.abs(b))); a /= m; b /= m; } double pw = cam.length > 9 && cam[8] > 0 ? cam[8] : 1, ph = cam.length > 9 && cam[9] > 0 ? cam[9] : 1, px = cam.length > 9 ? cam[6] : 0, py = cam.length > 9 ? cam[7] : 0; a *= ph / pw; double m = Math.max(1, Math.max(Math.abs(a) / .92, Math.abs(b) / .9)); out[0] = (float) (px + pw * (.5 + a / m / 2)); out[1] = (float) (py + ph * (.5 + b / m / 2));
    }
    /** Which way the camera goes for a stick: the player may have it turned round in the game's options */
    private void turned(double yaw, double pitch) {
        double y = turn(yaw - yawWas), p = turn(pitch - pitchWas); yawWas = yaw; pitchWas = pitch; if (Math.abs(lxWas) > .3 && Math.abs(y) > 1 && Math.abs(y) < 40) yawSays = Math.max(-8, Math.min(8, yawSays + (y > 0 == lxWas > 0 ? 1 : -1)));
        if (Math.abs(lyWas) > .3 && Math.abs(p) > 1 && Math.abs(p) < 40) pitchSays = Math.max(-8, Math.min(8, pitchSays + (p > 0 == lyWas < 0 ? 1 : -1)));
    }
    private static double turn(double d) { d %= 360; return d > 180 ? d - 360 : d < -180 ? d + 360 : d; }
}
