package dev.nxnative.android;

import java.util.ArrayList;
import java.util.List;

/**
 * Star Fox's companion without its screen (StarFoxCompanionView): the stages, their exits and medal goals, which stage a level of the game is, and the flight log (runs of
 * mission results). No Android types, so StarFoxLogJvmTest runs it on the JVM.
 * Routes, goals and advice: published guides for the Switch 2 game (Nintendo Life, Shacknews, VGC, Game8, 2026): 25 routes, 14 to Venom and 11 to Venom 2; medals the same
 * on Normal and Expert, none on Easy.
 * Sector Y and Katina have 150 hits in most of them (135 and 130 in one): 150 here, enough either way.
 */
final class StarFoxLog {
    static final int EASY = 0, MEDIUM = 1, HARD = 2;

    /** How a mission can end, in the remake's own words: accomplished (its special goal met: the player picks where to go), complete, or a warp */
    static final int ACCOMPLISHED = 0, COMPLETE = 1, WARP = 2;
    static final class Exit {
        final String to, how; final int end;
        Exit(String to, int end, String how) { this.to = to; this.end = end; this.how = how; }
    }
    /** A stage: its column on the map (0-6), its lane (the route's difficulty), medal goal and exits; row: the map's height (0 top) */
    static final class Stage {
        final String name, tip; final int col, lane, hits, color; final float row; final Exit[] exits;
        Stage(String name, int col, int lane, float row, int hits, int color, String tip, Exit... exits) {
            this.name = name; this.col = col; this.lane = lane; this.row = row; this.hits = hits; this.color = color; this.tip = tip; this.exits = exits;
        }
    }
    static final Stage[] STAGES = {
        new Stage("Corneria", 0, MEDIUM, .5f, 150, 0xFF3FA7D6, "About 70 hits by the checkpoint keeps the medal in reach. One charged shot into a group scores extra.",
            new Exit("Sector Y", ACCOMPLISHED, "Save Falco, fly through all 7 stone arches, follow him behind the waterfall and beat the Attack Carrier."),
            new Exit("Meteo", COMPLETE, "Beat Granga on the normal path.")),
        new Stage("Sector Y", 1, HARD, .2f, 150, 0xFF59C28B, "Shogun Troopers and the ships that cross your path fill the count. Save bombs for the big groups.",
            new Exit("Aquas", ACCOMPLISHED, "Finish with 100 hits or more."),
            new Exit("Katina", COMPLETE, "Finish with fewer than 100 hits.")),
        new Stage("Meteo", 1, EASY, .8f, 200, 0xFFB08968, "Most of the hits are in the second half, and the energy anomalies lead into its busiest part.",
            new Exit("Katina", WARP, "Fly through all 7 energy anomalies."),
            new Exit("Fichina", COMPLETE, "Beat the Meteo Crusher.")),
        new Stage("Aquas", 2, HARD, .1f, 150, 0xFF2F6FED, "One way out. Clams, squid and shells all count on the way down to Bacoon.",
            new Exit("Zoness", COMPLETE, "Beat Bacoon.")),
        new Stage("Katina", 2, MEDIUM, .5f, 150, 0xFFD9A441, "Keep on the Invader IIs while the Saucerer closes in, and mind the friendly fighters in the crowd.",
            new Exit("Solar", ACCOMPLISHED, "Destroy the Saucerer before time runs out."),
            new Exit("Sector X", COMPLETE, "Time runs out and the base is lost.")),
        new Stage("Fichina", 2, EASY, .9f, 50, 0xFFBFE3F2, "The lowest medal goal there is. Star Wolf arrives with a clock running.",
            new Exit("Solar", ACCOMPLISHED, "Beat all of Star Wolf before time runs out."),
            new Exit("Sector X", COMPLETE, "Time runs out first.")),
        new Stage("Zoness", 3, HARD, .1f, 250, 0xFF6BA368, "One of the hardest medals. A single sighting closes the way to Sector Z, so take each radar buoy from far off.",
            new Exit("Sector Z", ACCOMPLISHED, "Destroy all 36 radar buoys without being spotted."),
            new Exit("Macbeth", COMPLETE, "A buoy spots you.")),
        new Stage("Solar", 3, MEDIUM, .5f, 100, 0xFFF9703E, "One way out. Bombs break up the plasma waves. Vulcain waits at the end.",
            new Exit("Macbeth", COMPLETE, "Beat Vulcain.")),
        new Stage("Sector X", 3, EASY, .9f, 150, 0xFF8E7CC3, "The right-hand path has more to shoot. Bring Spyborg down fast, before it reaches Slippy.",
            new Exit("Sector Z", WARP, "Shoot open and fly through all 4 warp gates."),
            new Exit("Macbeth", ACCOMPLISHED, "Beat Spyborg before it takes Slippy down."),
            new Exit("Titania", COMPLETE, "Spyborg takes Slippy down: you go after him.")),
        new Stage("Sector Z", 4, HARD, .1f, 100, 0xFF5FD0C5, "The Copperheads are worth a lot each. What Katt shoots down does not count for you.",
            new Exit("Area 6", ACCOMPLISHED, "Destroy all 6 Copperhead missiles before one hits the Great Fox."),
            new Exit("Bolse", COMPLETE, "The Great Fox takes a hit.")),
        new Stage("Macbeth", 4, MEDIUM, .5f, 150, 0xFFA3704C, "About 100 hits before the train's last stretch is a good pace. The rail switch ends the fight at once.",
            new Exit("Area 6", ACCOMPLISHED, "Shoot all 8 rail locks, then the rail switch."),
            new Exit("Bolse", COMPLETE, "Beat the boss without the switch.")),
        new Stage("Titania", 4, EASY, .9f, 150, 0xFFE07A5F, "One way out. Everything living in the desert counts. Goras has Slippy, so mind your aim.",
            new Exit("Bolse", COMPLETE, "Beat Goras.")),
        new Stage("Area 6", 5, HARD, .2f, 300, 0xFF7B8CDE, "The highest goal of all. Arrive with bombs and spend them on the first minefield. The missiles that chase you count too.",
            new Exit("Venom 2", COMPLETE, "Beat Gorgon.")),
        new Stage("Bolse", 5, EASY, .8f, 150, 0xFF8D99AE, "One way out. Six energy towers first, then the Core.",
            new Exit("Venom", COMPLETE, "Destroy the Core.")),
        new Stage("Venom 2", 6, HARD, .2f, 200, 0xFFB5179E, "Shoot down all four of Star Wolf yourself, each one is worth 50. The true ending is behind them."),
        new Stage("Venom", 6, EASY, .8f, 200, 0xFF6A994E, "The normal ending. The true one is through Area 6."),
    };
    static Stage stage(String name) { for (Stage s : STAGES) if (s.name.equals(name)) return s; return null; }

    private static String plain(String t) { return t.toLowerCase(java.util.Locale.ROOT).replaceAll("[^a-z0-9]", ""); }
    /** The stage a name of the game's means ("sector_y", "sectory", "map_area6"), null for none. before: the stage flown before it, which tells the two Venoms apart where the
     *  name does not */
    static Stage named(String name, String before) {
        String b = plain(name.replaceAll("^map_", ""));
        if (b.startsWith("venom")) return stage(b.contains("2") || b.contains("hard") || b.contains("alt") || "Area 6".equals(before) ? "Venom 2" : "Venom");
        for (Stage s : STAGES) if (b.startsWith(plain(s.name))) return s;
        return null;
    }
    /** What a level path of the game is (Native.gameArea's "level"): a stage's name, "menu" for the menus and the map screen, "tutorial", or "" (none, or not known) */
    static String areaOf(String path, String before) {
        if (path == null || path.isEmpty()) return "";
        String p = path.toLowerCase(java.util.Locale.ROOT);
        if (p.contains("/frontend")) return "menu";
        if (p.contains("tutorial")) return "tutorial";
        if (p.startsWith("mp/") || p.contains("/mp/") || p.contains("/mp_") || p.contains("battle")) return "";   // the battle mode has Corneria, Sector Y and Fichina too
        Stage s = named(p.substring(p.lastIndexOf('/') + 1), before);
        return s == null ? "" : s.name;
    }

    /** The last fight's own level ("enemies/andross/levels/map_andross"), a part of either Venom */
    static boolean finalBoss(String path) { return path.toLowerCase(java.util.Locale.ROOT).contains("andross"); }

    static final int NORMAL = 0, EXPERT = 1, EASY_MODE = 2;   // the campaign's difficulty (Easy has no medals)

    /** One mission of a run: hits (-1: not reported yet) and which wingmates came back (Falco, Peppy, Slippy) */
    static final class Result {
        final String stage; int hits = -1; final boolean[] back = {true, true, true}; String next = "";   // next: where the game said it goes from here
        Result(String stage) { this.stage = stage; }
        boolean medal() { Stage s = stage(stage); return s != null && hits >= s.hits && back[0] && back[1] && back[2]; }
    }
    /** A run: its missions from the first one seen (Corneria, or later from a save), when it began (ms) and its difficulty */
    static final class Run {
        final long at; int mode; final List<Result> missions = new ArrayList<>();
        Run(long at, int mode) { this.at = at; this.mode = mode; }
        int total() { int n = 0; for (Result r : missions) if (r.hits > 0) n += r.hits; return n; }
        Result last() { return missions.isEmpty() ? null : missions.get(missions.size() - 1); }
        Result of(String stage) { for (Result r : missions) if (r.stage.equals(stage)) return r; return null; }
    }
    static final int KEEP = 40;   // runs kept
    final List<Run> runs = new ArrayList<>();   // oldest first; the last one is the current

    Run now() { return runs.isEmpty() ? null : runs.get(runs.size() - 1); }

    private void begin(String name, long at, int mode) { Run n = new Run(at, mode); n.missions.add(new Result(name)); runs.add(n); while (runs.size() > KEEP) runs.remove(0); }
    /** The game entered a stage: the last mission again is a retry, an exit of it goes on with the run, anything else begins one there (Corneria always, but for a retry; a later
     *  stage from a save) */
    void enter(String name, long at, int mode) {
        Run r = now(); Result l = r == null ? null : r.last();
        if (l != null) {
            if (l.stage.equals(name) && (l.hits < 0 || !name.equals(STAGES[0].name))) return;
            for (Exit e : stage(l.stage).exits) if (e.to.equals(name)) { l.next = name; r.missions.add(new Result(name)); return; }
        }
        begin(name, at, mode);
    }
    /** The game goes from one mission to the next ("sectory_debrief_to_aquas"; also when a save is continued, whose run begins with the mission before). Null: not two stages */
    Stage next(String text, long at, int mode) {
        int i = text.indexOf("_debrief_to_"); if (i < 0) return null;
        Stage from = named(text.substring(0, i), ""); if (from == null) return null;
        Stage to = named(text.substring(i + 12), from.name); if (to == null) return null;
        boolean exit = false; for (Exit e : from.exits) exit |= e.to.equals(to.name);
        if (!exit) return null;
        Run r = now();
        if (r != null && r.missions.size() > 1 && r.last().hits < 0 && r.last().stage.equals(to.name) && r.missions.get(r.missions.size() - 2).stage.equals(from.name)) return to;   // back at it from the save
        if (r == null || !r.last().stage.equals(from.name)) begin(from.name, at, mode);
        now().last().next = to.name;
        return to;
    }

    /** The last mission is not to count (not finished, or flown in Challenge Mode): it leaves the run (alone in it: the run goes) */
    void drop() { Run r = now(); if (r == null || r.missions.isEmpty()) return; r.missions.remove(r.missions.size() - 1); if (r.missions.isEmpty()) runs.remove(r); else r.last().next = ""; }

    int record() { int n = 0; for (Run r : runs) n = Math.max(n, r.total()); return n; }
    int best(String stage, int mode) { int n = -1; for (Run r : runs) if (r.mode == mode) for (Result m : r.missions) if (m.stage.equals(stage)) n = Math.max(n, m.hits); return n; }

    /** Text for the preferences: a run a line, "<ms>;<mode>;<stage>:<hits>:<back as 0/1 x3>:<next>,..." */
    String save() {
        StringBuilder b = new StringBuilder();
        for (Run r : runs) {
            b.append(r.at).append(';').append(r.mode).append(';');
            for (int i = 0; i < r.missions.size(); i++) {
                Result m = r.missions.get(i);
                if (i > 0) b.append(',');
                b.append(m.stage).append(':').append(m.hits).append(':');
                for (boolean x : m.back) b.append(x ? 1 : 0);
                b.append(':').append(m.next);
            }
            b.append('\n');
        }
        return b.toString();
    }
    static StarFoxLog load(String text) {
        StarFoxLog l = new StarFoxLog();
        for (String line : (text == null ? "" : text).split("\n")) {
            String[] f = line.split(";", 3);
            if (f.length < 3) continue;
            try {
                Run r = new Run(Long.parseLong(f[0]), Math.max(0, Math.min(2, Integer.parseInt(f[1]))));
                for (String m : f[2].split(",")) {
                    String[] g = m.split(":");
                    if (g.length < 3 || stage(g[0]) == null || g[2].length() != 3) continue;
                    Result x = new Result(g[0]); x.hits = Integer.parseInt(g[1]);
                    for (int i = 0; i < 3; i++) x.back[i] = g[2].charAt(i) == '1';
                    if (g.length > 3 && stage(g[3]) != null) x.next = g[3];
                    r.missions.add(x);
                }
                if (!r.missions.isEmpty()) l.runs.add(r);
            } catch (NumberFormatException e) { /* a damaged line: left out */ }
        }
        return l;
    }
}
