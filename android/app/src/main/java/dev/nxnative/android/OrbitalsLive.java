// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Deque;
import java.util.List;
import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

/** What the running game of Orbitals says (Native.orbRead, orb_companion.c) in the companion's terms: one reading, and what is kept over readings (what was said, who won) */
final class OrbitalsLive {
    static final int MAKI = 1, OMURA = 2;
    static final class Step { String text = ""; int of, done; boolean ticked; boolean same(Step o) { return text.equals(o.text) && of == o.of && done == o.done && ticked == o.ticked; } }
    static final class Who { boolean here, placed, looks; String tool = ""; Step goal = new Step(); final List<Step> steps = new ArrayList<>(); float x, y, z, look; float air = -1, health = -1; int pad; boolean hidden;
        boolean sameGoal(Who o) { if (!goal.same(o.goal) || steps.size() != o.steps.size()) return false; for (int i = 0; i < steps.size(); i++) if (!steps.get(i).same(o.steps.get(i))) return false; return true; } }
    static final class Game { String id = "", title = ""; float maki, omura; int makiLives, omuraLives; }

    boolean play; String chapter = "", sub = "", spot = ""; int area; final Who maki = new Who(), omura = new Who(); boolean ship; float shipX, shipY, shipZ, hull = -1; Game game; final List<String[]> said = new ArrayList<>();   // {who, line, the box they speak from}

    static OrbitalsLive of(String json) throws JSONException {
        OrbitalsLive l = new OrbitalsLive(); JSONObject o = new JSONObject(json); l.play = o.optInt("play") == 1; l.spot = o.optString("spot"); l.area = o.optInt("area");
        JSONArray c = o.optJSONArray("chapters"); JSONObject best = null; int close = 0;
        for (int i = 0; c != null && i < c.length(); i++) { JSONObject x = c.getJSONObject(i); if (x.optString("title").isEmpty()) continue; int n = alike(x.optString("spot"), l.spot); if (n > close) { close = n; best = x; } }
        if (best != null) { l.chapter = clean(best.optString("title")); l.sub = clean(best.optString("sub")); }
        who(o.optJSONObject("maki"), l.maki); who(o.optJSONObject("omura"), l.omura);
        JSONObject s = o.optJSONObject("ship"); if (s != null) { JSONArray a = s.optJSONArray("at"); if (a != null) { l.ship = true; l.shipX = (float) a.getDouble(0); l.shipY = (float) a.getDouble(1); l.shipZ = (float) a.getDouble(2); } if (s.optDouble("of", 0) > 0) l.hull = (float) (s.optDouble("health") / s.optDouble("of")); }
        JSONArray t = o.optJSONArray("said"); for (int i = 0; t != null && i < t.length(); i++) { JSONObject x = t.getJSONObject(i); String line = clean(x.optString("line")); if (!line.isEmpty()) l.said.add(new String[] {String.valueOf(x.optInt("who")), line, x.optString("by")}); }
        JSONObject g = o.optJSONObject("game");
        if (g != null) { Game m = l.game = new Game(); m.id = g.optString("id"); m.title = clean(g.optString("title")); JSONArray p = g.optJSONArray("score"); for (int i = 0; p != null && i < p.length(); i++) { JSONObject x = p.getJSONObject(i); if (x.optInt("who") == MAKI) { m.maki = (float) x.optDouble("points", 0); m.makiLives = x.optInt("lives"); } else if (x.optInt("who") == OMURA) { m.omura = (float) x.optDouble("points", 0); m.omuraLives = x.optInt("lives"); } } }
        return l;
    }
    private static void who(JSONObject o, Who w) throws JSONException {
        if (o == null) return; w.here = o.optInt("here") == 1; JSONArray a = o.optJSONArray("at"); if (a != null) { w.placed = true; w.x = (float) a.getDouble(0); w.y = (float) a.getDouble(1); w.z = (float) a.getDouble(2); }
        w.looks = o.has("look"); w.look = (float) o.optDouble("look", 0); w.pad = o.optInt("pad"); w.tool = tool(o.optString("tool")); w.hidden = o.optInt("hide") == 1; if (o.optDouble("airOf", 0) > 0) w.air = Math.max(0, Math.min(1, (float) (o.optDouble("air") / o.optDouble("airOf")))); if (o.has("health")) { float h = (float) o.optDouble("health", 0); w.health = Math.max(0, Math.min(1, h > 1 ? h / 100 : h)); }
        JSONObject g = o.optJSONObject("goal"); if (g != null) step(g, w.goal); JSONArray s = o.optJSONArray("steps"); for (int i = 0; s != null && i < s.length(); i++) { Step x = new Step(); step(s.getJSONObject(i), x); if (!x.text.isEmpty()) w.steps.add(x); }
    }
    private static void step(JSONObject o, Step s) { s.text = clean(o.optString("text")); s.of = o.optInt("of"); s.done = o.optInt("done"); s.ticked = o.optInt("state", 2) == 0 && !s.text.isEmpty(); if (s.of > 0 && s.done >= s.of) s.ticked = true; }
    /** Without the marks the game's own texts carry for their style ("<Bold>Go</>") */
    static String clean(String s) { return s.replaceAll("<[^<>]{0,60}>", "").replace("\r", "").replaceAll("[ \\t]+", " ").trim(); }
    /** The tool by its class ("BP_BeamCannon_C"); an unknown one keeps a readable form of its own name */
    static String tool(String c) {
        String s = c.toLowerCase(java.util.Locale.ROOT); if (s.isEmpty()) return ""; if (s.contains("beam")) return "Beam cannon"; if (s.contains("liquid")) return "Liquid launcher"; if (s.contains("scrap") || s.contains("hook")) return "Scrap hook"; if (s.contains("spirit")) return "Spirit ejector";
        return c.replaceAll("^(BP_|Orb)+|_C$", "").replaceAll("([a-z])([A-Z])", "$1 $2").replace('_', ' ').trim();
    }
    /** How far two names begin alike */
    static int alike(String a, String b) { int n = Math.min(a.length(), b.length()), i = 0; while (i < n && Character.toLowerCase(a.charAt(i)) == Character.toLowerCase(b.charAt(i))) i++; return i; }

    /** The place of the companion's story list the game's own area is, "" for one it does not name */
    static String place(int area) { switch (area) { case 1: return "cannon"; case 2: return "music"; case 3: return "colour"; case 4: return "gravity"; case 5: return "pump"; case 6: return "trench"; case 7: return "tower"; case 8: return "gardens"; default: return ""; } }

    /** What is kept while the game runs */
    static final class Kept {
        static final class Said { final int who; final String line, by; final long at; Said(int who, String line, String by, long at) { this.who = who; this.line = line; this.by = by; this.at = at; }
            private String[] crew() { return OrbitalsLook.crew(by); }
            String name() { return who == MAKI ? "Maki" : who == OMURA ? "Omura" : crew() != null ? crew()[1] : "Comms"; }
            /** The name of their heads among the game's pictures, null without any */
            String head() { return who == MAKI ? "Maki" : who == OMURA ? "Omura" : crew() != null ? crew()[0] : null; }
            int color() { return who == MAKI ? OrbitalsLook.MAKI : who == OMURA ? OrbitalsLook.OMURA : OrbitalsLook.SUN; } }
        final Deque<Said> said = new ArrayDeque<>(); private Game last; private final List<String> up = new ArrayList<>();
        /** Lines that were not on the screen a moment ago are new; the same line said again later is one again */
        boolean hear(OrbitalsLive l, long now) {
            boolean any = false; List<String> next = new ArrayList<>(); for (String[] s : l.said) { String k = s[0] + s[1]; next.add(k); if (up.contains(k)) continue; said.addFirst(new Said(Integer.parseInt(s[0]), s[1], s[2], now)); if (said.size() > 80) said.removeLast(); any = true; }
            up.clear(); up.addAll(next); return any;
        }
        /** A game that is over: its last score, once; null while it runs, or when nobody scored */
        Game over(OrbitalsLive l) { Game was = last; last = l.game; return was != null && l.game == null && (was.maki > 0 || was.omura > 0) && was.maki != was.omura ? was : null; }
    }
}
