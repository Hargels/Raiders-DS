package dev.nxnative.android;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashSet;
import java.util.List;
import java.util.Set;
import java.util.TreeSet;

/**
 * How much of Ocarina's companion guide is open (2.0.763, alpine-releases issue #11). BLIND: the map under Link's feet, what the player already found, songs already learned and
 * their own notes. PLAY (default): an area's things open once Link has been there, as a kind first, then a hint, then the whole note. FULL: everything.
 *
 * What counts as reached comes only from what the companion reads anyway: the areas Link has stood in (as a child, as an adult), what is in the bags, and what those places take to
 * get into. A guess is always late, never early: a song that no place proves stays closed until the player puts in its notes. No Android classes: a JVM test runs it.
 */
final class OotGuide {
    static final int BLIND = 0, PLAY = 1, FULL = 2;
    static final int CHILD = CompanionData.ERA_CHILD, ADULT = CompanionData.ERA_ADULT;
    /** The longest song's notes: as many as the songbook takes at once. */
    static final int MOST_NOTES = 8;

    int level = PLAY;
    int version;                                         // goes up with every change: the pages are built again
    private final Set<String> seen = new TreeSet<>();    // "kokiri:1" (stood there as a child), ":2" as an adult
    private final Set<String> songs = new TreeSet<>();   // put in by their notes
    private final Set<String> has = new TreeSet<>();     // bags that were not empty once: bombs, bow, slingshot, beans
    private final Set<String> notes = new TreeSet<>();   // items whose whole note was opened
    private final Set<String> pins = new TreeSet<>();    // areas whose pins were opened
    private final Set<String> maps = new TreeSet<>();    // dungeons whose whole map was opened
    private String liveRegion; private boolean liveAdult;

    // ---- kept between runs: one line per set ----
    String save() { return level + "\n" + String.join(",", seen) + "\n" + String.join(",", songs) + "\n" + String.join(",", has) + "\n" + String.join(",", notes) + "\n" + String.join(",", pins) + "\n" + String.join(",", maps); }

    void load(String s) {
        if (s == null || s.isEmpty()) return;
        String[] l = s.split("\n", -1); int v = PLAY;
        try { v = Integer.parseInt(l[0].trim()); } catch (NumberFormatException ignored) { }
        level = v < BLIND || v > FULL ? PLAY : v; int i = 1;
        for (Set<String> t : Arrays.asList(seen, songs, has, notes, pins, maps)) { t.clear(); if (i < l.length) for (String e : l[i].split(",")) if (!e.isEmpty()) t.add(e); i++; }
        version++;
    }

    /** A new game: nothing is reached. What the player marked as found is theirs and stays. */
    void startOver() { for (Set<String> t : Arrays.asList(seen, songs, has, notes, pins, maps)) t.clear(); version++; }

    private boolean put(Set<String> t, String e) { boolean n = e != null && !e.isEmpty() && t.add(e); if (n) version++; return n; }

    // ---- what the player reaches ----
    boolean stoodIn(String region, boolean adult) { return region != null && put(seen, region + ":" + (adult ? ADULT : CHILD)); }
    /** Where Link is right now: open while he is there, kept only through stoodIn (a cutscene's places don't count). */
    void now(String region, boolean adult) { boolean same = region == null ? liveRegion == null : region.equals(liveRegion); if (same && adult == liveAdult) return; liveRegion = region; liveAdult = adult; version++; }
    boolean bags(int bombs, int arrows, int seeds, int beans) {
        boolean n = false; if (bombs > 0) n = put(has, "bombs"); if (arrows > 0) n |= put(has, "bow"); if (seeds > 0) n |= put(has, "slingshot"); if (beans > 0) n |= put(has, "beans"); return n;
    }
    boolean openNote(String item) { return put(notes, item); }
    boolean openPins(String region) { return put(pins, region); }
    boolean wholeMap(String region, boolean on) { if (on) return put(maps, region); boolean n = maps.remove(region); if (n) version++; return n; }

    boolean was(String region, boolean adult) { return seen.contains(region + ":" + (adult ? ADULT : CHILD)); }
    boolean reached(String region) { return level == FULL || region != null && (region.equals(liveRegion) || was(region, false) || was(region, true)); }
    boolean adult() {
        if (level == FULL || liveRegion != null && liveAdult) return true;
        for (String s : seen) if (s.endsWith(":" + ADULT)) return true;
        return false;
    }
    boolean noteOpen(String item) { return level == FULL || notes.contains(item); }
    boolean pinsOpen(String region) { return level == FULL || level == PLAY && pins.contains(region); }
    boolean mapWhole(String region) { return level == FULL || maps.contains(region); }
    boolean beans() { return level == FULL || has.contains("beans") || reached("river"); }
    int reachedCount() { int n = 0; for (CompanionData.Region r : CompanionData.REGIONS) if (reached(r.id)) n++; return n; }

    // ---- songs ----
    /** Known because the player put it in, or because Link stood somewhere only that song opens. */
    boolean knows(CompanionData.Song s) {
        if (level == FULL || songs.contains(s.name)) return true;
        switch (s.name) {
            case "Zelda's Lullaby":    return reached("trail") || reached("goron");           // the guard wants the letter the lesson comes with
            case "Saria's Song":       return reached("dodongo");                             // the Goron chief wants to hear it first
            case "Song of Time":       return adult();                                        // the door in the Temple of Time
            case "Song of Storms":     return reached("well");
            case "Epona's Song":       return reached("fortress");
            case "Minuet of Forest":   return reached("forest");
            case "Bolero of Fire":     return reached("fire");
            case "Serenade of Water":  return reached("water");
            case "Nocturne of Shadow": return reached("shadow");
            case "Requiem of Spirit":  return was("colossus", false) || was("spirit", false);  // the desert as a child: only that song goes there
            case "Prelude of Light":   return reached("shadow") && was("spirit", true);
            default: return false;                                                            // Sun's Song: nothing needs it
        }
    }
    private boolean knows(String name) { for (CompanionData.Song s : CompanionData.SONGS) if (s.name.equals(name)) return knows(s); return true; }

    static List<String> keys(CompanionData.Song s) { List<String> out = new ArrayList<>(); for (String t : s.notes.split("[^A-Za-z]+")) if (!t.isEmpty()) out.add(t); return out; }
    /** The song with exactly these notes, null when there is none. All of them, not the first few: three taps gave away songs the player had not learned (alpine-releases issue #12). */
    static CompanionData.Song byNotes(List<String> played) {
        for (CompanionData.Song s : CompanionData.SONGS) if (keys(s).equals(played)) return s;
        return null;
    }
    /** Only in the book because the player put it in: he can take it out again. */
    boolean putIn(CompanionData.Song s) { if (level == FULL || !songs.contains(s.name)) return false; songs.remove(s.name); boolean only = !knows(s); songs.add(s.name); return only; }
    boolean takeOut(CompanionData.Song s) { if (!putIn(s)) return false; songs.remove(s.name); version++; return true; }
    /** What a song does, as far as the player can know it; null for nothing. BLIND says nothing at all. done: things ticked off or found. */
    String use(CompanionData.Song s, java.util.function.Predicate<String> done) {
        if (level == FULL) return s.effect;
        if (level == BLIND) return null;
        switch (s.name) {
            case "Zelda's Lullaby": for (int i = 1; i <= 6; i++) if (done.test("up_gf" + i)) return s.effect; return "Royal switches";
            case "Epona's Song":    return adult() ? "Summon Epona" : null;
            case "Saria's Song":    return reached("dodongo") ? s.effect : "Talk to Saria";
            case "Song of Time":    return reached("spirit") ? s.effect : null;
            case "Song of Storms":  return "Summon rain";
            default: return s.effect;
        }
    }
    boolean learn(CompanionData.Song s) { return s != null && put(songs, s.name); }

    // ---- things to find ----
    /** Shown at all? A found one always is; the rest once Link was in the area, is old enough for it and has what it takes. */
    boolean shows(CompanionData.Item it, boolean done) {
        if (level == FULL || done) return true;
        return level == PLAY && reached(it.regionId) && !later(it);
    }
    /** Not yet: it needs something the player hasn't come across. */
    boolean later(CompanionData.Item it) {
        if (level == FULL) return false;
        if (!adult() && (it.era == ADULT || it.clue.contains("Adult") || told(CompanionData.hintWithoutRequires(it)).isEmpty())) return true;
        if (it.kind == CompanionData.KIND_BEAN && !beans()) return true;
        String req = CompanionData.extractRequires(it); if (req.isEmpty()) return false;
        for (String part : req.split("[,&]")) { boolean one = false; for (String alt : part.split(" or ")) one |= met(alt.trim()); if (!one) return true; }
        return false;
    }
    /** One thing a note asks for. What isn't listed (rupees, bugs, a stick) is never held back. */
    boolean met(String r) {
        for (CompanionData.Song s : CompanionData.SONGS) if (r.startsWith(s.name)) return knows(s);
        switch (r) {
            case "All 6 Non-Warp Songs": for (CompanionData.Song s : CompanionData.SONGS) if (!s.warp && !knows(s)) return false; return true;
            case "Bombs": return has.contains("bombs") || adult();
            case "Slingshot": case "Fairy Slingshot": return has.contains("slingshot") || reached("deku");
            case "Magic Beans": return beans();
            case "Fairy Ocarina": return knows("Zelda's Lullaby") || knows("Saria's Song");
            case "Goron Bracelet": return reached("dodongo");
            case "Zelda's Letter": return reached("trail");
            case "Skull Mask": case "Mask of Truth": return reached("trail");
            case "Boomerang": return reached("jabu");
            case "Silver Scale": return reached("domain");
            case "learned as Adult": return adult();
            case "Epona": return knows("Epona's Song") && adult();
            case "Fairy Bow": return has.contains("bow");
            case "Hookshot": return reached("forest") || reached("fire") || reached("water");   // the forest temple can't be entered without it
            case "Megaton Hammer": return reached("fire");
            case "Blue Fire": return reached("ice");
            case "Iron Boots": case "Zora Tunic": case "Longshot": return reached("water");
            case "Water Temple Cleared": return reached("water") && reached("shadow");
            case "Golden Scale": return was("lake", true);
            case "Scarecrow's Song": return was("lake", false) && was("lake", true);
            case "Lens of Truth": return reached("well");
            case "Hover Boots": return reached("shadow");
            case "Gerudo Membership Card": return reached("fortress");
            case "Silver Gauntlets": return reached("spirit");
            case "Golden Gauntlets": return was("spirit", true) && was("castle", true);
            case "Spirit": case "Shadow Medallions": return reached("spirit") && reached("shadow");
            default: return true;
        }
    }
    /** Does this area keep something back for later? */
    boolean holdsBack(String region, java.util.function.Predicate<String> done) {
        if (level != PLAY) return false;
        for (CompanionData.Item[] a : new CompanionData.Item[][]{CompanionData.SKULLTULAS, CompanionData.HEART_PIECES, CompanionData.UPGRADES, CompanionData.BEANS})
            for (CompanionData.Item it : a) if (it.regionId.equals(region) && !done.test(it.id) && later(it)) return true;
        return false;
    }
    static String kindName(int kind) { return kind == CompanionData.KIND_SKULLTULA ? "Gold Skulltula" : kind == CompanionData.KIND_HEART ? "Piece of Heart" : kind == CompanionData.KIND_BEAN ? "Soft soil" : "Something useful"; }
    /** A note without its sentences about growing up, for a player who hasn't, and without the other way to do it when that is still to come. */
    String told(String note) {
        if (!knows("Sun's Song")) note = note.replace(" (or play Sun's Song)", "");
        if (!met("Hookshot")) note = note.replace("Boomerang or Hookshot", "Boomerang");
        if (adult() || note.indexOf("Adult") < 0) return note;
        StringBuilder b = new StringBuilder(); for (String s : note.split("(?<=[.!])\\s+")) if (!s.contains("Adult")) b.append(b.length() > 0 ? " " : "").append(s);
        return b.toString();
    }
    /** The area's name as far as the player knows it. */
    String name(CompanionData.Region r) { return r == null ? "" : "castle".equals(r.id) && !adult() ? "Hyrule Castle" : r.name; }

    /** The first start of a version that hides things: places with something marked as found were reached. */
    void seed(java.util.function.Predicate<String> done) {
        Set<String> was = new HashSet<>();
        for (CompanionData.Item[] a : new CompanionData.Item[][]{CompanionData.SKULLTULAS, CompanionData.HEART_PIECES, CompanionData.UPGRADES, CompanionData.BEANS})
            for (CompanionData.Item it : a) if (done.test(it.id)) was.add(it.regionId + ":" + (it.era == ADULT ? ADULT : CHILD));
        if (seen.addAll(was)) version++;
    }

    // ---- a dungeon's map, open where Link has been ----
    static final int FOG_W = 60, FOG_H = 44;
    /** The veil over the parts of a dungeon Link hasn't seen: its rooms still show through, except with No spoilers. */
    static int fogColor(int dark, boolean hide) { return (hide ? 0xF2000000 : 0x8C000000) | dark & 0xFFFFFF; }
    static final class Fog {
        final java.util.BitSet on = new java.util.BitSet(FOG_W * FOG_H); boolean dirty;
        /** Opens a circle around (u, v), both 0..1 of the map; r is its radius in map widths. True when something new opened. */
        boolean walk(float u, float v, float r, float aspect) {
            if (!(u >= -0.02f && u <= 1.02f && v >= -0.02f && v <= 1.02f)) return false;
            boolean n = false; int x0 = Math.max(0, (int) ((u - r) * FOG_W)), x1 = Math.min(FOG_W - 1, (int) ((u + r) * FOG_W));
            float rv = r * aspect; int y0 = Math.max(0, (int) ((v - rv) * FOG_H)), y1 = Math.min(FOG_H - 1, (int) ((v + rv) * FOG_H));
            for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) {
                float dx = ((x + 0.5f) / FOG_W - u) / r, dy = ((y + 0.5f) / FOG_H - v) / rv; int i = y * FOG_W + x;
                if (dx * dx + dy * dy <= 1f && !on.get(i)) { on.set(i); n = true; }
            }
            if (n) dirty = true; return n;
        }
        String save() { return base64(on.toByteArray()); }
        static Fog of(String s) {
            Fog f = new Fog(); if (s == null || s.isEmpty()) return f;
            try { f.on.or(java.util.BitSet.valueOf(java.util.Base64.getDecoder().decode(s))); } catch (IllegalArgumentException ignored) { }
            f.on.clear(FOG_W * FOG_H, Math.max(FOG_W * FOG_H, f.on.length())); return f;
        }
        private static String base64(byte[] b) { return java.util.Base64.getEncoder().encodeToString(b); }
    }
}
