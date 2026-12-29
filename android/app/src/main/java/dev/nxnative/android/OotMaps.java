// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import java.util.ArrayList;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Set;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/**
 * Where Ocarina of Time keeps a dungeon's map. Each floor has its own picture ("..._1F_State00_Main") and the shape of all its rooms in one brown ("..._1F_Back"); "..._All" is only the
 * shadow under the whole dungeon, black inside. A floor can have several pictures: one for each water level (_Lv1..3) and one before and after something changes (_State00..).
 */
final class OotMaps {
    private OotMaps() { }
    private static final Pattern ALL = Pattern.compile("(.*/Dungeon/[A-Za-z]+?)(_State\\d\\d)?_All\\.bntx\\.zs"), LEVEL = Pattern.compile("_Lv\\d"), STATE = Pattern.compile("_State\\d\\d");

    /** What every picture of a dungeon begins with, from its shadow's path; null for anything else */
    static String dungeon(String all) { Matcher m = all == null ? null : ALL.matcher(all); return m != null && m.matches() ? m.group(1) : null; }

    private static String part(Pattern p, String s) { Matcher m = s == null ? null : p.matcher(s); return m != null && m.find() ? m.group() : ""; }

    /** A floor's pictures in the order to try them (what: "Main" or "Back"): first the water level and the state in the path the game opened last (seen, or null) */
    static List<String> floor(String base, String floor, String seen, String what) {
        boolean here = seen != null && seen.startsWith(base + "_"); Set<String> level = new LinkedHashSet<>(), state = new LinkedHashSet<>(), o = new LinkedHashSet<>();
        if (here) { level.add(part(LEVEL, seen)); if (seen.startsWith(base + "_" + floor + "_")) state.add(part(STATE, seen)); }
        level.add(""); for (int i = 1; i <= 3; i++) level.add("_Lv" + i); state.add(""); for (int i = 0; i <= 3; i++) state.add("_State0" + i);
        for (String l : level) for (String s : state) o.add(base + "_" + floor + l + s + "_" + what + ".bntx.zs"); return new ArrayList<>(o);
    }
    /** What of seen decides which picture a floor shows: another answer means to look again */
    static String variant(String base, String floor, String seen) { return seen == null || !seen.startsWith(base + "_") ? "" : part(LEVEL, seen) + (seen.startsWith(base + "_" + floor + "_") ? part(STATE, seen) : ""); }
}
