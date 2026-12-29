package dev.nxnative.android;

import java.util.ArrayList;
import java.util.Comparator;
import java.util.List;

/**
 * What the Bananza companion says about a banana that is still missing, and which way it lies. How it is got and where it is come from the table (companion/bananza.tsv, made by
 * dm/games/040074A01BF12000/companion_places.py: kinds and places, numbers only); the words are Alpine's own. No Android classes: BananzaSaveJvmTest runs it on the JVM.
 */
final class BananzaHint {
    private static final int[] NONE = null;

    /** How a banana is got, in a sentence or three */
    static String how(BananzaSave.Gem g) { return how(g, false); }
    /** in: its room is the one being played, so no word of the door */
    static String how(BananzaSave.Gem g, boolean in) {
        if (in && !g.room.isEmpty()) return g.room.equals("battle") || g.room.equals("rush") ? "Win the fight in here." : g.kind.equals("smash") ? said(g.kind) : inside(g.kind);
        String k = g.kind; boolean told = k.endsWith("+told"); if (told) k = k.substring(0, k.length() - 5);
        String s;
        if (g.room.equals("trial")) s = "Part of the Elder's rehearsal. It opens once you have finished the story.";
        else if (g.room.equals("rush")) s = "Win it in the rushes on Ingot Isle Cave-In. They open after the story.";
        else if (g.room.equals("battle")) s = "Win the fight in the battle room behind this door.";
        else if (g.room.equals("room")) s = "In the challenge room behind this door. " + inside(k);
        else s = said(k);
        if (g.late && g.room.isEmpty()) s = "Opens after the story. " + s;
        if (!g.style.isEmpty()) s += " You need the " + g.style + " form.";
        return told ? s + " Someone close by knows about it, so talk to the locals." : s;
    }
    private static String inside(String k) {
        switch (k) {
            case "goal": return "Reach the end.";
            case "goalfast": return "Reach the end before the time is up.";
            case "wreck": return "Smash up enough of the place.";
            case "wreckfast": return "Smash up enough of the place, and be quick.";
            case "deliver": return "Bring the delivery to the end.";
            case "deliverfast": return "Bring the delivery to the end, and be quick.";
            case "balloons": return "Pop every balloon.";
            case "buried": return "It's buried, so dig.";
            case "hangs": return "It's hanging up high, so look up.";
            default: return "Keep an eye out for it on the way through.";
        }
    }
    private static String said(String k) {
        switch (k) {
            case "buried": return "Buried here. Slap the ground nearby to spot it, then dig.";
            case "hangs": return "Hanging here, off the ground. Look up.";
            case "void": return "The void covers this spot at first. Clear the void, then come back for it.";
            case "smash": return "Set off the smash challenge here and break every target in time.";
            case "cranky": return "Find Cranky Kong here and hear him out.";
            case "stats": return "Smash loads of this layer's terrain, then talk to the one here who keeps count.";
            case "frag1": return "The Fragmentone here lost three pieces nearby. Bring one back.";
            case "frag3": return "The Fragmentone here lost three pieces nearby. Bring back all three.";
            case "hide": return "Four of them are hiding around here. Find them all.";
            case "grow1": return "Feed gold to the Growtone here. This is its first banana.";
            case "grow2": return "Keep feeding gold to the Growtone here. This is its second banana.";
            case "grow3": return "Feed the Growtone here until it's full. This is its last banana.";
            case "quiz": return "Get the quiz here right.";
            case "outfit": return "Come back dressed the way this one likes. The banana's name is your clue.";
            case "light": return "The flowers here need sunlight. Dig them a hole to the sky.";
            case "fights": return "Win every round of the fight here.";
            case "race": return "Win the race that starts here.";
            case "balloons": return "Pop every balloon around here.";
            case "cart": return "The big mine cart here is in the way. Deal with it first.";
            case "fossils": return "Find every fossil in the game, then come to the museum here.";
            case "music": return "Bring the music back to the big speaker here.";
            case "gift": return "It's a present. Talk to the Kong here.";
            case "story": return "Comes with the story. Keep going and it's yours.";
            case "boss": return "Beat the boss here.";
            case "shop": return "Trade Banandium chips for it at a chip exchange.";
            default: return "It's sitting right here. Check the ledges, and behind walls you can break.";
        }
    }

    /** The place in the layer that leads to a banana: its own, or its room's door; null when there is none */
    static int[] place(BananzaSave.Gem g) { return g.room.isEmpty() ? g.at : g.door; }

    /** Where that is by the nearest place with a name ("Near Snowy Crossroads, 40 m below it"); "" when nothing is known */
    static String where(BananzaSave.World w, BananzaSave.Gem g) {
        int[] p = place(g); if (p == NONE) return "";
        BananzaSave.Flag best = null; double bd = 0;
        for (List<BananzaSave.Flag> l : List.of(w.checkpoints, w.getaways)) for (BananzaSave.Flag f : l) if (f.layer == g.layer && f.at != null && !f.name.isEmpty()) { double d = far(p, f.at); if (best == null || d < bd) { best = f; bd = d; } }
        if (best == null || bd > 400) return "";
        int up = p[1] - best.at[1]; String high = Math.abs(up) < 12 ? "" : ", " + Math.abs(up) + " m " + (up > 0 ? "above" : "below") + " it";
        return (flat(p, best.at) < 70 ? "Near " : round(bd) + " m from ") + best.name + high;
    }
    private static double flat(int[] a, int[] b) { return Math.hypot(a[0] - b[0], a[2] - b[2]); }
    private static double far(int[] a, int[] b) { return Math.sqrt(Math.pow(a[0] - b[0], 2) + Math.pow(a[1] - b[1], 2) + Math.pow(a[2] - b[2], 2)); }
    static int round(double d) { return d < 100 ? (int) Math.round(d) : (int) Math.round(d / 10) * 10; }

    // ---------- The radar ----------
    /** Something missing near the player: its place, and as turn() last saw it how far ahead, to the right and above, in metres. door: the way into the room that holds it (and rest more) */
    static final class Blip { int gem, rest; boolean door; int[] p; float ahead, right, up; float flat() { return (float) Math.hypot(ahead, right); } float far() { return (float) Math.sqrt(ahead * ahead + right * right + up * up); } }

    /**
     * What is missing where the player is. stage: the one being played ("IceLevelStage", or a room's name); in a room, its own bananas; in the layer, those lying there and the doors of the
     * rooms that still hold some (one blip a door). after: the story is over, so the ones that open then count; skip: left out by the player
     */
    static List<Blip> here(BananzaSave.World w, boolean[] got, String stage, boolean after, java.util.Set<Integer> skip) {
        List<Blip> out = new ArrayList<>(); int lay = layer(w, stage);
        for (int i = 0; i < w.gems.size(); i++) {
            BananzaSave.Gem g = w.gems.get(i); if (got[i] || g.late && !after || skip.contains(i)) continue;
            boolean in = !g.room.isEmpty() && g.stage.equals(stage), door = !in && !g.room.isEmpty(); int[] p = in ? g.at : lay == g.layer && lay >= 0 ? place(g) : null; if (p == null) continue;
            Blip same = null; if (door) for (Blip o : out) if (o.door && java.util.Arrays.equals(o.p, p)) same = o;
            if (same != null) { same.rest++; continue; }
            Blip b = new Blip(); b.gem = i; b.door = door; b.p = p; out.add(b);
        }
        return out;
    }
    /** A blip as seen by the player: me is their place and the way the camera looks */
    static void turn(Blip b, float[] me) {
        double n = Math.hypot(me[3], me[5]); if (n < 1e-3) n = 1; double fx = me[3] / n, fz = me[5] / n, dx = b.p[0] - me[0], dz = b.p[2] - me[2];
        b.ahead = (float) (dx * fx + dz * fz); b.right = (float) (dz * fx - dx * fz); b.up = b.p[1] - me[1];
    }
    /** All of them, nearest first */
    static void turn(List<Blip> l, float[] me) { for (Blip b : l) turn(b, me); l.sort(Comparator.comparingDouble(Blip::far)); }
    /** Whether the story is over: the last boss's banana is there */
    static boolean after(BananzaSave.World w, boolean[] got) { for (int i = 0; i < w.gems.size(); i++) if (got[i] && w.gems.get(i).name.equals("Rocked King K. Rool!")) return true; return false; }
    /** The layer whose own stage this is ("IceLevelStage"); -1: a room, or none */
    static int layer(BananzaSave.World w, String stage) {
        if (stage != null) for (int i = 0; i < w.layers.size(); i++) if (stage.equals(w.layers.get(i).id + "LevelStage")) return i;
        return -1;
    }
    /**
     * The stage being played, from what the game's camera says ("<stage>|<layer's stage>|<1: opened for this camera>|<number>") and the player's place. Coming out of a room the game opens no
     * file, so the camera may be the layer's or the room's once more: the layer when its door is nearer than what the room holds. Many rooms hold no banana (a bonus room, a getaway's wardrobe): then
     * the layer when the player is nearer to where they left it (left) than to where the room began (began); either may be null, not seen. "" = not known
     */
    static String stage(BananzaSave.World w, String cam, float[] p, float[] left, float[] began) {
        String[] f = cam == null ? new String[0] : cam.split("\\|", -1); if (f.length < 4) return ""; String s = f[0], l = f[1]; int lay = layer(w, l);
        if (s.equals(l) || layer(w, s) >= 0 || lay < 0) return s;
        if (f[2].equals("1")) return left != null && began != null && !holds(w, s) && far(left, p) < 30 ? l : s;   // (out of a room while a passage to the next layer had been loaded)
        double in = 1e9, out = 1e9;
        for (BananzaSave.Gem g : w.gems) if (g.stage.equals(s) && !g.room.isEmpty()) { if (g.at != null) in = Math.min(in, far(g.at, p)); if (g.door != null) out = Math.min(out, far(g.door, p)); }
        if (in < 1e8 && out < 1e8) return out < in ? l : s;
        if (left == null || began == null) return l;
        return far(left, p) <= far(began, p) ? l : s;
    }
    private static double far(float[] a, float[] p) { return Math.sqrt(Math.pow(a[0] - p[0], 2) + Math.pow(a[1] - p[1], 2) + Math.pow(a[2] - p[2], 2)); }
    /** Whether a stage is a layer or holds a banana, so the radar has something to say about it */
    static boolean holds(BananzaSave.World w, String stage) { if (layer(w, stage) >= 0) return true; for (BananzaSave.Gem g : w.gems) if (!g.room.isEmpty() && g.stage.equals(stage)) return true; return false; }
    private static double far(int[] a, float[] p) { return Math.sqrt(Math.pow(a[0] - p[0], 2) + Math.pow(a[1] - p[1], 2) + Math.pow(a[2] - p[2], 2)); }
    /** How far up or down a blip lies, in words; "" when it is about level */
    static String high(Blip b) { return Math.abs(b.up) < 8 ? "" : round(Math.abs(b.up)) + " m " + (b.up > 0 ? "above you" : "below you"); }
}
