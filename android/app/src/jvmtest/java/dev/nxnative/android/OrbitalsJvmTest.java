// SPDX-License-Identifier: GPL-3.0-or-later
package dev.nxnative.android;

import java.util.HashSet;
import java.util.Set;

/** Orbitals' companion without its screen */
public final class OrbitalsJvmTest {
    private static void check(boolean ok, String what) { if (!ok) throw new AssertionError(what); }
    public static void main(String[] a) {
        check(OrbitalsStory.scene("BK2_Orbitals_S05_Animatics") == 5 && OrbitalsStory.scene("BK2_Orbitals_S15_Animatics") == 15, "a cutscene's number");
        for (String s : new String[] {null, "", "Movie_Startup_Logos", "Orbitals_S", "Orbitals_Sxx", "Orbitals_S99_x"}) check(OrbitalsStory.scene(s) == 0, "no cutscene: " + s);
        Set<String> ids = new HashSet<>(); for (OrbitalsStory.Place p : OrbitalsStory.PLACES) check(ids.add(p.id) && OrbitalsStory.at(p.id) == ids.size() - 1, "place " + p.id); check(OrbitalsStory.at("gone") == 0, "an unknown place is the first");
        check(OrbitalsStory.GAME.length == OrbitalsStory.GAME_ID.length, "the games' names");
        OrbitalsStory.Tally t = OrbitalsStory.Tally.of("m0 o1 junk m9 m0"); check(t.wins.size() == 3 && t.of(true, 0) == 2 && t.of(false, 1) == 1, "kept wins: " + t.wins); check(t.says().equals("Maki leads by 1"), t.says());
        t.win(false, 7); check(t.says().equals("All even") && t.kept().equals("m0 o1 m0 o7"), t.kept()); check(t.undo() && t.wins.size() == 3 && !OrbitalsStory.Tally.of(null).undo(), "undo"); System.out.println("ok");
    }
}
